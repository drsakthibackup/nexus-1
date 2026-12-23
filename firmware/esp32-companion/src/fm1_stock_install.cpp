// SPDX-License-Identifier: GPL-3.0-only
// Protocol ported from konsumer/fm1buddy fm1.cpp (GPL-3.0-only), itself a
// port of foma's M-UPGRADE implementation. This uses the FM1's supported
// updater protocol; it does not issue guessed ROM flash commands.
#include "fm1_stock_install.h"
#include "fm1_os_protocol.h"
#include "fm1_package_validator.h"
#include <SD_MMC.h>
#include <tusb.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <strings.h>
#include <mutex>

namespace nexus::fm1install {
namespace {
constexpr uint8_t kNone=255;
constexpr unsigned kMaxMidi=4;
constexpr uint32_t kFinishVerify=0xe0000000u;
constexpr uint32_t kFinishWrite=0xf0000000u;
constexpr uint8_t kQuery[]={0xf0,0,0x32,0x45,0,0,0,0x40,0x7f,0xf7};
constexpr uint8_t kUpgrade[]={0xf0,0x22,0x24,0x35,0x7f,0xf7};
constexpr uint8_t kSuccess[8]={'s','u','c','c','e','s','s',0};

struct Endpoint {
  uint16_t vid=0,pid=0;
  Port path{};
  bool present=false,candidate=false;
};
struct Link {
  uint32_t epoch=0;
  uint8_t count=0,index=kNone;
  Endpoint ep{};
};

std::mutex lock;
std::atomic<bool> romMounted{false};
Endpoint devices[kMaxMidi]{};
uint32_t epoch=0;
uint8_t listener=kNone;
uint8_t queue[96][4]{};
unsigned head=0,queued=0;
bool overflow=false;

Stage state=Stage::Idle;
const char* detail="READY - TAP INSTALL";
Link bound{};
File package;
fm1pkg::ValidationResult validation{};
uint32_t since=0,lastQuery=0,lastFrame=0,served=0;
unsigned queries=0,percent=0;
char installed[32]{};
fm1os::wire::Decoder decoder;
uint8_t reply[fm1os::wire::kMaxReply]{};

Link current(bool candidatesOnly=true) {
  std::lock_guard<std::mutex> guard(lock);
  Link result{}; result.epoch=epoch;
  for(uint8_t i=0;i<kMaxMidi;++i) {
    if(!devices[i].present || (candidatesOnly && !devices[i].candidate)) continue;
    ++result.count; result.index=i; result.ep=devices[i];
  }
  return result;
}
void listen(uint8_t index) {
  std::lock_guard<std::mutex> guard(lock);
  listener=index; head=queued=0; overflow=false;
}
void changed(){++epoch;listener=kNone;head=queued=0;overflow=false;}
void move(Stage next,const char* text){
  // Keep the last phase progress visible across the verification -> loader handoff.
  // Only a new install or an explicit reset should clear the progress display.
  state=next;detail=text;since=millis();
}
void releaseFile(){if(package)package.close();listen(kNone);}
void fail(const char* text){releaseFile();move(Stage::Error,text);}
bool send(const uint8_t* bytes,size_t size){
  std::lock_guard<std::mutex> guard(lock);
  if(!bytes||!size||listener!=bound.index||epoch!=bound.epoch||overflow||
     !tuh_midi_mounted(bound.index))return false;
  const uint32_t wrote=tuh_midi_stream_write(bound.index,0,bytes,size);
  tuh_midi_write_flush(bound.index);
  return wrote==size;
}
bool readLogical(uint32_t address,uint8_t* output,size_t count){
  if(!package||!output||!count)return false;
  const uint32_t blocks=validation.interleaveBlocks;
  constexpr uint32_t rawBlock=48,kept=47;
  const uint64_t logicalSize=validation.imageSize;
  if(uint64_t(address)+count>logicalSize)return false;
  size_t done=0;
  while(done<count){
    const uint32_t logical=address+uint32_t(done);
    uint32_t physical=0;
    size_t chunk=count-done;
    if(logical<blocks*kept){
      const uint32_t block=logical/kept,within=logical%kept;
      physical=block*rawBlock+within;
      chunk=std::min<size_t>(chunk,kept-within);
    }else physical=logical+blocks;
    if(!package.seek(physical)||package.read(output+done,chunk)!=int(chunk))return false;
    done+=chunk;
  }
  return true;
}
bool fm1Identity(const char* identity,bool& ota){
  ota=false;if(!identity||!*identity)return false;
  const char* model=identity;
  if(!strncmp(model,"ota-",4)){ota=true;model+=4;}
  const char* split=strrchr(model,'_');
  const size_t n=split?size_t(split-model):strlen(model);
  return n==4&&!strncasecmp(model,"FM-1",4);
}
void query(Stage next,const char* text){
  move(next,text);decoder={};queries=0;listen(bound.index);
}
void waitFor(Stage next,const char* text){listen(kNone);move(next,text);}
void beginServe(bool writing){
  served=0;lastFrame=millis();
  if(!send(kUpgrade,sizeof(kUpgrade))){fail("UPGRADE COMMAND FAILED");return;}
  move(writing?Stage::Writing:Stage::Verifying,
       writing?"WRITING FIRMWARE FROM SD":"VERIFYING PACKAGE WITH FM1");
  lastFrame=millis();
}
void identity(const fm1os::wire::Message& message){
  bool ota=false;
  if(!fm1Identity(message.identity,ota)){fail("WRONG DEVICE IDENTITY");return;}
  if(state==Stage::IdentifyApp){
    if(ota){beginServe(true);return;}
    beginServe(false);return;
  }
  if(state==Stage::IdentifyLoader){
    if(!ota){fail("UPDATE LOADER ID MISSING");return;}
    beginServe(true);return;
  }
  if(state==Stage::IdentifyResult){
    if(ota){fail("FM1 REMAINED IN UPDATE MODE");return;}
    strlcpy(installed,message.identity,sizeof(installed));
    if(strcmp(installed,validation.product)){
      releaseFile();move(Stage::Error,"INSTALLED ID DOES NOT MATCH PACKAGE");return;
    }
    releaseFile();move(Stage::Complete,"INSTALL VERIFIED - RESTART COMPLETE");
  }
}
void request(const fm1os::wire::Message& message){
  const bool writing=state==Stage::Writing;
  if(!writing&&state!=Stage::Verifying)return;
  const uint32_t finish=writing?kFinishWrite:kFinishVerify;
  if(message.address==finish&&message.length==8){
    const size_t n=fm1os::wire::response(message.address,kSuccess,sizeof(kSuccess),reply);
    if(!n||!send(reply,n)){fail("FINAL ACK FAILED");return;}
    if(writing)waitFor(Stage::WaitApp,"FIRMWARE WRITTEN - WAITING FOR RESTART");
    else waitFor(Stage::WaitLoader,"PACKAGE VERIFIED - WAITING FOR LOADER");
    return;
  }
  if(!message.length||message.length>512||message.address>=validation.imageSize||
     message.length>validation.imageSize-message.address){fail("FM1 REQUESTED INVALID PACKAGE RANGE");return;}
  uint8_t data[512];
  if(!readLogical(message.address,data,message.length)){fail("SD READ FAILED DURING INSTALL");return;}
  const size_t n=fm1os::wire::response(message.address,data,message.length,reply);
  if(!n||!send(reply,n)){fail("USB SEND FAILED DURING INSTALL");return;}
  served=std::min<uint32_t>(validation.imageSize,served+message.length);
  percent=validation.imageSize?unsigned(uint64_t(served)*100u/validation.imageSize):0;
  lastFrame=millis();
}
void reenumerate(const Link& link){
  if(millis()-since>45000u){
    if(link.epoch==bound.epoch)fail("FM1 DID NOT RE-ENUMERATE");
    else if(link.count==0)fail("FM1 LOADER MIDI NOT DETECTED");
    else fail("FM1 RECONNECT PORT MISMATCH");
    return;
  }
  if(link.epoch==bound.epoch)return;
  if(link.count!=1||!(link.ep.path==bound.ep.path)){
    // A detach is an expected half of re-enumeration. Wait for the new MIDI endpoint.
    if(link.count==0)return;
    fail("USB DEVICE OR PORT CHANGED");return;
  }
  bound=link;
  query(state==Stage::WaitLoader?Stage::IdentifyLoader:Stage::IdentifyResult,
        state==Stage::WaitLoader?"CHECKING UPDATE LOADER":"VERIFYING INSTALLED FIRMWARE");
}
}

void attach(uint8_t i,uint16_t vid,uint16_t pid,Port path){
  std::lock_guard<std::mutex> guard(lock);
  if(i<kMaxMidi){devices[i]={vid,pid,path,true,false};changed();}
}
void candidate(uint8_t i,bool isFm1){
  std::lock_guard<std::mutex> guard(lock);
  if(i<kMaxMidi&&devices[i].present&&devices[i].candidate!=isFm1){devices[i].candidate=isFm1;changed();}
}
void romBootloader(bool present){romMounted.store(present);}
void detach(uint8_t i){
  std::lock_guard<std::mutex> guard(lock);
  if(i<kMaxMidi&&devices[i].present){devices[i]={};changed();}
}
bool receive(uint8_t i,const uint8_t* data,uint32_t n){
  std::lock_guard<std::mutex> guard(lock);
  if(listener!=i||!data)return false;
  for(uint32_t at=0;at+4<=n;at+=4){
    if((data[at]&0x0f)<4||(data[at]&0x0f)>7)continue;
    if(queued==96){overflow=true;return true;}
    memcpy(queue[(head+queued)%96],data+at,4);++queued;
  }
  return true;
}
bool start(const char* path){
  if(busy()||!path||!*path)return false;
  close();percent=0;move(Stage::Checking,"RECHECKING SD PACKAGE");
  package=SD_MMC.open(path,FILE_READ);
  if(!package){fail("CANNOT OPEN PACKAGE ON SD");return false;}
  if(!fm1pkg::validate(package,validation)||!validation.integrityValid||
     strncmp(validation.product,"FM-1",4)){
    fail("PACKAGE IS NOT A VALID FM1 FIRMWARE");return false;
  }
  bound=current();
  if(bound.count!=1){fail("CONNECT ONE FM1 ONLY");return false;}
  installed[0]=0;
  query(Stage::IdentifyApp,"CHECKING FM1 IDENTITY");
  return true;
}
void close(){
  if(busy())return;
  releaseFile();validation={};installed[0]=0;percent=0;move(Stage::Idle,"READY - TAP INSTALL");
}
bool ownsMidi(){return state>=Stage::IdentifyApp&&state<=Stage::IdentifyResult;}
bool busy(){return state>=Stage::Checking&&state<=Stage::IdentifyResult;}
Stage stage(){return state;}
const char* status(){return detail;}
unsigned progress(){return percent;}
const char* installedIdentity(){return installed;}
void poll(){
  if(!busy())return;
  const Link link=current();
  if(state==Stage::WaitLoader||state==Stage::WaitApp){
    if(romMounted.load()){
      fail("FM1 ROM BOOTLOADER DETECTED - NO MIDI LOADER");return;
    }
    reenumerate(link);return;
  }
  if(link.epoch!=bound.epoch){fail("USB LINK CHANGED");return;}
  if(state==Stage::Verifying||state==Stage::Writing){
    if(millis()-lastFrame>180000u){fail("FM1 TRANSFER TIMEOUT");return;}
  }else if(state==Stage::IdentifyApp||state==Stage::IdentifyLoader||state==Stage::IdentifyResult){
    const uint32_t elapsed=millis()-since;
    if(elapsed>15000u){fail("FM1 ID REQUEST FAILED");return;}
    const uint32_t settle=state==Stage::IdentifyResult?2400u:state==Stage::IdentifyLoader?450u:250u;
    if((!queries&&elapsed>=settle)||(queries&&millis()-lastQuery>=1200u&&queries<6)){
      lastQuery=millis();++queries;
      if(!send(kQuery,sizeof(kQuery))&&queries>=6){fail("FM1 ID REQUEST FAILED");return;}
    }
  }
  for(unsigned i=0;i<96;++i){
    uint8_t packet[4];bool bad=false;
    {
      std::lock_guard<std::mutex> guard(lock);
      bad=overflow;
      if(!bad){if(!queued)return;memcpy(packet,queue[head],4);head=(head+1)%96;--queued;}
    }
    if(bad){fail("FM1 RECEIVE OVERFLOW");return;}
    fm1os::wire::Message message{};
    if(!decoder.packet(packet,message))continue;
    if(message.cmd==0x11&&(state==Stage::IdentifyApp||state==Stage::IdentifyLoader||state==Stage::IdentifyResult)){
      identity(message);return;
    }
    if(message.cmd==0x30&&(state==Stage::Verifying||state==Stage::Writing)){
      request(message);return;
    }
  }
}
}
