// SPDX-License-Identifier: GPL-3.0-only
// Protocol derived from M-VAVE fm1_open sdk/WebUpdate.js and Adafruit's
// FM-1 Flasher fm1proto.py/fm1update.py, both GPL-3.0-only.
#include "fm1_stock_install.h"
#include "fm1_package_validator.h"
#include "fm1dock_session.h"
#include "../../../shared/protocol/fm1dock_sysex.h"
#include <SD_MMC.h>
#include <Preferences.h>
#include <tusb.h>
#include <algorithm>
#include <cstring>
#include <mutex>

namespace nexus::fm1stock {
namespace {
constexpr uint8_t kNone=255,kMaxMidi=4;
constexpr char kProduct[]="FM-1_015";
constexpr char kLoader[]="ota-FM-1_015";
constexpr char kStockSha[]="db1642b2b6fa5c2cccb11ffd13878068bb28601678d3644049f99dc40e7edb8a";
constexpr uint32_t kStageDone=0xe0000000u,kWriteDone=0xf0000000u,kConflict=0xf2000000u;
constexpr uint8_t kQuery[]={0xf0,0,0x32,0x45,0,0,0,0x40,0x7f,0xf7};
constexpr uint8_t kKick[]={0xf0,0x22,0x24,0x35,0x7f,0xf7};
constexpr uint8_t kSuccess[8]={'s','u','c','c','e','s','s',0};

struct Endpoint {uint16_t vid=0,pid=0;Port path{};bool present=false;};
struct Link {uint32_t epoch=0;uint8_t count=0,index=kNone;Endpoint ep{};};
std::mutex linkLock;
Endpoint devices[kMaxMidi]{};
uint32_t linkEpoch=0;
uint8_t listener=kNone,queue[128][4]{};
unsigned queueHead=0,queueCount=0;
bool queueOverflow=false;

Step phase=Step::Idle;
const char* detail="SELECT VERIFIED STOCK PACKAGE";
unsigned percent=0,queries=0;
uint32_t since=0,lastQuery=0,lastFrame=0,served=0,expected=1,settleEpoch=0;
Link bound{};
String packagePath;
File packageFile;
fm1pkg::ValidationResult package{};
fm1pkg::Entry flashEntry{},loaderEntry{},userEntry{};
char initialId[28]{};
bool resume=false,started=false;
uint32_t bankBase=0,bankOffset=0;
uint8_t decoded[527]{},reply[605]{},entryBytes[512]{};

struct Message {uint8_t cmd=0,data[32]{};uint16_t length=0;};
struct Decoder {
 uint8_t packed[64]{};size_t used=0;bool collecting=false;
 bool finish(Message& message){
  uint8_t raw[56]{};
  const size_t n=nexus1::fm1dock::unpack7(packed,used,raw,sizeof(raw));
  if(n<7||raw[0]!=0||raw[1]!=0x59)return false;
  const uint32_t payload=uint32_t(raw[3])|(uint32_t(raw[4])<<8)|(uint32_t(raw[5])<<16);
  if(payload>sizeof(message.data)||payload!=n-7)return false;
  uint8_t sum=0;for(size_t i=6;i<n;i++)sum+=raw[i];if(sum!=0xff)return false;
  message={};message.cmd=raw[2];message.length=payload;memcpy(message.data,raw+6,payload);return true;
 }
 bool packet(const uint8_t* p,Message& message){
  const uint8_t cin=p[0]&15;if(cin<4||cin>7)return false;
  const unsigned count=cin==4?3:cin-4;
  for(unsigned i=1;i<=count;i++){
   const uint8_t b=p[i];if(b>=0xf8)continue;
   if(b==0xf0){used=0;collecting=true;continue;}
   if(!collecting)continue;
   if(b==0xf7){collecting=false;return i==count&&cin!=4&&finish(message);}
   if((b&128)||used>=sizeof(packed)){collecting=false;continue;}
   packed[used++]=b;
  }
  if(cin!=4)collecting=false;return false;
 }
} decoder;

Link current(){
 std::lock_guard<std::mutex> guard(linkLock);Link out{linkEpoch,0,kNone,{}};
 for(uint8_t i=0;i<kMaxMidi;i++)if(devices[i].present){out.count++;out.index=i;out.ep=devices[i];}
 return out;
}
void listen(uint8_t index){
 std::lock_guard<std::mutex> guard(linkLock);listener=index;queueHead=queueCount=0;queueOverflow=false;decoder={};
}
void changed(){linkEpoch++;listener=kNone;queueHead=queueCount=0;queueOverflow=false;}
void move(Step next,const char* text){phase=next;detail=text;since=millis();percent=0;queries=0;}
void release(){listen(kNone);if(packageFile)packageFile.close();package={};flashEntry={};loaderEntry={};userEntry={};packagePath="";}
void fail(const char* text){release();move(started?Step::Unconfirmed:Step::Error,text);}
bool send(const uint8_t* data,size_t size){
 std::lock_guard<std::mutex> guard(linkLock);
 if(!data||!size||bound.epoch!=linkEpoch||listener!=bound.index||queueOverflow||!tuh_midi_mounted(bound.index))return false;
 const uint32_t written=tuh_midi_stream_write(bound.index,0,data,size);tuh_midi_write_flush(bound.index);return written==size;
}
uint8_t checksum(const uint8_t* data,size_t size){uint8_t sum=0;while(size--)sum+=*data++;return uint8_t(~sum);}
size_t frame(uint8_t command,const uint8_t* payload,size_t payloadSize,uint8_t* out,size_t capacity){
 if(payloadSize>520||capacity<4)return 0;
 uint8_t raw[527]={0,0x59,command};raw[3]=uint8_t(payloadSize);raw[4]=uint8_t(payloadSize>>8);
 if(payloadSize)memcpy(raw+6,payload,payloadSize);raw[6+payloadSize]=checksum(payload,payloadSize);
 out[0]=0xf0;const size_t packed=nexus1::fm1dock::pack7(raw,payloadSize+7,out+1,capacity-2);
 if(!packed)return 0;out[packed+1]=0xf7;return packed+2;
}
bool sendFrame(uint8_t command,const uint8_t* payload,size_t payloadSize){
 const size_t n=frame(command,payload,payloadSize,reply,sizeof(reply));return n&&send(reply,n);
}
bool sendReadReply(const uint8_t request[8],const uint8_t* bytes,uint32_t size){
 if(!bytes||!size||size>512)return false;
 memcpy(decoded,request,8);memcpy(decoded+8,bytes,size);return sendFrame(0x30,decoded,size+8);
}
bool identity(const Message& m,char out[28]){
 if(m.cmd!=0x11||m.length!=27)return false;
 memcpy(out,m.data,27);out[27]=0;const size_t n=strnlen(out,27);
 if(!n||n==27)return false;for(size_t i=n;i<27;i++)if(m.data[i])return false;return true;
}
void query(Step next,const char* text){move(next,text);listen(bound.index);lastQuery=0;}
bool samePort(const Link& link){return link.count==1&&link.ep.path==bound.ep.path;}
void savePending(){
 Preferences p;p.begin("fm1-stock",false);p.putBool("pending",true);p.putUInt("size",package.fileSize);
 p.putString("sha",package.sha256);p.putString("path",packagePath);p.end();
}
bool pendingMatches(){
 Preferences p;p.begin("fm1-stock",true);const bool ok=p.getBool("pending",false)&&p.getUInt("size",0)==package.fileSize&&
  p.getString("sha","")==package.sha256&&p.getString("path","")==packagePath;p.end();return ok;
}
void clearPending(){Preferences p;p.begin("fm1-stock",false);p.clear();p.end();}
bool officialPackage(){
 uint8_t signature[12];
 return !strcmp(package.product,kProduct)&&package.fileSize==699956&&!strcmp(package.sha256,kStockSha)&&
  fm1pkg::findEntry(packageFile,package,0,"flash.bin",flashEntry)&&
  fm1pkg::findEntry(packageFile,package,100,"ota.bin",loaderEntry)&&
  fm1pkg::findEntry(packageFile,package,50,"USR",userEntry)&&
  userEntry.size==73226&&userEntry.stored==73248&&userEntry.encrypted==73248&&
  fm1pkg::logicalRead(packageFile,package,loaderEntry.offset,signature,sizeof(signature))&&
  uint16_t(signature[0]|uint16_t(signature[1])<<8)==0xebaa&&
  uint16_t(signature[2]|uint16_t(signature[3])<<8)==0x5881&&
  (uint32_t(signature[8])|(uint32_t(signature[9])<<8)|(uint32_t(signature[10])<<16)|(uint32_t(signature[11])<<24))==0x4de1;
}
void beginStage(bool writing){
 served=0;expected=(writing?flashEntry.size:loaderEntry.size)+1024;lastFrame=millis();
 if(!send(kKick,sizeof(kKick))){fail("USB START FAILED");return;}
 move(writing?Step::Write:Step::Stage,writing?"WRITING STOCK FIRMWARE":"STAGING STOCK LOADER");lastFrame=since;
}
void handleIdentity(const Message& message){
 char id[28];if(!identity(message,id))return;
 if(phase==Step::Probing){
  if(!strcmp(id,kLoader)&&pendingMatches()){strlcpy(initialId,id,sizeof(initialId));resume=true;move(Step::Ready,"PENDING STOCK INSTALL FOUND");return;}
  if(strncmp(id,"FM-1_",5)){fail("CONNECTED DEVICE IS NOT FM1");return;}
  strlcpy(initialId,id,sizeof(initialId));resume=false;move(Step::Ready,"FM1 READY - BACKUP REQUIRED");return;
 }
 if(phase==Step::Recheck){
  if(resume){if(strcmp(id,kLoader)){fail("WRONG UPDATE LOADER");return;}beginStage(true);return;}
  if(strcmp(id,initialId)){fail("FM1 IDENTITY CHANGED");return;}savePending();beginStage(false);return;
 }
 if(phase==Step::ProbeLoader){if(strcmp(id,kLoader)){fail("WRONG STOCK LOADER ID");return;}beginStage(true);return;}
 if(phase==Step::ProbeApp){
  if(strcmp(id,kProduct)){fail("STOCK FIRMWARE NOT CONFIRMED");return;}
  settleEpoch=linkEpoch;listen(kNone);move(Step::SettleStock,"WAITING FOR STOCK RESTART");return;
 }
 if(phase==Step::ProbeStock){
  if(strcmp(id,kProduct)){fail("STOCK RESTART NOT CONFIRMED");return;}
  bankBase=bankOffset=0;uint8_t payload[5]={5,0,0,0,0};
  if(!sendFrame(0x21,payload,sizeof(payload))){fail("VOICE RESTORE START FAILED");return;}
  move(Step::BankBegin,"RESTORING STOCK VOICES");return;
 }
 if(phase==Step::Verify){
  if(strcmp(id,kProduct)){fail("FINAL STOCK CHECK FAILED");return;}
  clearPending();release();move(Step::Verified,"STOCK V15 INSTALLED AND VERIFIED");percent=100;
 }
}
void handleRead(const Message& message){
 if(message.cmd!=0x30||message.length!=8)return;
 const uint32_t address=uint32_t(message.data[1])|(uint32_t(message.data[2])<<8)|(uint32_t(message.data[3])<<16)|(uint32_t(message.data[4])<<24);
 const uint32_t size=uint32_t(message.data[5])|(uint32_t(message.data[6])<<8)|(uint32_t(message.data[7])<<16);
 const bool writing=phase==Step::Write;const uint32_t finish=writing?kWriteDone:kStageDone;
 if(address==kConflict&&size==8){fail("FM1 REFUSED STOCK PACKAGE");return;}
 if(address==finish&&size==8){
  if(!served||!sendReadReply(message.data,kSuccess,sizeof(kSuccess))){fail("STAGE FINISH FAILED");return;}
  listen(kNone);if(writing)move(Step::WaitApp,"WAITING FOR STOCK FM1");else{savePending();move(Step::WaitLoader,"WAITING FOR STOCK LOADER");}return;
 }
 if(!size||size>512||address>package.imageSize||size>package.imageSize-address||
    !fm1pkg::logicalRead(packageFile,package,address,entryBytes,size)||
    !sendReadReply(message.data,entryBytes,size)){fail("PACKAGE READ OR USB SEND FAILED");return;}
 served+=size;percent=std::min<unsigned>(99,uint64_t(served)*100/expected);lastFrame=millis();
}
void sendBankWrite(){
 if(!fm1pkg::decodedEntryRead(packageFile,package,userEntry,bankOffset,entryBytes,sizeof(entryBytes))){fail("STOCK VOICE READ FAILED");return;}
 decoded[0]=5;decoded[1]=uint8_t(bankOffset);decoded[2]=uint8_t(bankOffset>>8);decoded[3]=decoded[4]=decoded[5]=0;decoded[6]=2;decoded[7]=0;
 memcpy(decoded+8,entryBytes,sizeof(entryBytes));
 if(!sendFrame(0x22,decoded,520)){fail("STOCK VOICE SEND FAILED");return;}
 move(Step::BankWrite,"RESTORING STOCK VOICES");percent=90+unsigned((bankOffset+512)*9/16384);
}
void handleAck(const Message& message){
 if((phase!=Step::BankBegin&&phase!=Step::BankWrite)||message.cmd!=0||message.length!=1)return;
 if(message.data[0]){fail("FM1 REFUSED STOCK VOICE DATA");return;}
 if(phase==Step::BankBegin){bankOffset=bankBase;sendBankWrite();return;}
 bankOffset+=512;
 if(bankOffset<bankBase+4096){sendBankWrite();return;}
 bankBase+=4096;
 if(bankBase<16384){uint8_t payload[5]={5,0,uint8_t(bankBase>>8),0,0};if(!sendFrame(0x21,payload,sizeof(payload))){fail("VOICE BANK START FAILED");return;}move(Step::BankBegin,"RESTORING STOCK VOICES");return;}
 query(Step::Verify,"VERIFYING STOCK FM1");
}
void reenumerate(Step probe,const char* text){
 if(millis()-since>45000u){fail("FM1 RECONNECT TIMEOUT");return;}
 const Link link=current();if(linkEpoch==bound.epoch||!samePort(link))return;
 bound=link;query(probe,text);
}
}

void attach(uint8_t index,uint16_t vid,uint16_t pid,Port path){std::lock_guard<std::mutex> guard(linkLock);if(index<kMaxMidi){devices[index]={vid,pid,path,true};changed();}}
void detach(uint8_t index){std::lock_guard<std::mutex> guard(linkLock);if(index<kMaxMidi&&devices[index].present){devices[index]={};changed();}}
bool receive(uint8_t index,const uint8_t* packets,uint32_t size){
 std::lock_guard<std::mutex> guard(linkLock);if(listener!=index||!packets)return false;
 for(uint32_t i=0;i+4<=size;i+=4){const uint8_t cin=packets[i]&15;if(cin<4||cin>7)continue;if(queueCount==128){queueOverflow=true;return true;}memcpy(queue[(queueHead+queueCount)%128],packets+i,4);queueCount++;}
 return true;
}
Step step(){return phase;}const char* status(){return detail;}unsigned progress(){return percent;}const char* originalIdentity(){return initialId;}
bool ownsMidi(){return phase>=Step::Probing&&phase<=Step::Verify;}
bool busy(){return ownsMidi()&&phase!=Step::Ready&&phase!=Step::Armed;}
bool canLeave(){return phase==Step::Idle||phase==Step::Ready||phase==Step::Armed||phase==Step::Verified||phase==Step::Error||phase==Step::Unconfirmed;}
void close(){if(!canLeave())return;release();initialId[0]=0;resume=started=false;move(Step::Idle,"SELECT VERIFIED STOCK PACKAGE");}
bool start(const String& path){
 if(!canLeave())return false;close();packagePath=path;packageFile=SD_MMC.open(path,FILE_READ);
 if(!packageFile||!fm1pkg::validate(packageFile,package)||!officialPackage()){fail("ONLY GENUINE FM-1_015 IS ENABLED");return false;}
 bound=current();if(bound.count!=1){fail("CONNECT ONE FM1 BY USB");return false;}
 dock::end(bound.index);started=false;resume=false;query(Step::Probing,"CHECKING FM1 IDENTITY");return true;
}
bool acknowledgeBackup(){if(phase!=Step::Ready)return false;move(Step::Armed,"CONFIRM STOCK INSTALL IN 15 SEC");return true;}
bool confirm(){if(phase!=Step::Armed||millis()-since>=15000||current().epoch!=bound.epoch)return false;started=true;query(Step::Recheck,"RECHECKING FM1 BEFORE WRITE");return true;}
void poll(){
 if(phase==Step::Idle||phase==Step::Ready||phase==Step::Verified||phase==Step::Error||phase==Step::Unconfirmed)return;
 if(phase==Step::Armed){if(millis()-since>=15000)move(Step::Ready,"CONFIRMATION EXPIRED");return;}
 if(phase==Step::WaitLoader){reenumerate(Step::ProbeLoader,"CHECKING STOCK LOADER");return;}
 if(phase==Step::WaitApp){reenumerate(Step::ProbeApp,"CHECKING STOCK RESTART");return;}
 if(phase==Step::SettleStock){
  const Link link=current();
  if(linkEpoch!=settleEpoch&&samePort(link)){bound=link;settleEpoch=linkEpoch;since=millis();}
  if(samePort(link)&&millis()-since>=3500){bound=link;query(Step::ProbeStock,"CONFIRMING STABLE STOCK FM1");}
  else if(millis()-since>45000u)fail("STOCK FM1 DID NOT SETTLE");
  return;
 }
 if(current().epoch!=bound.epoch){fail("USB DISCONNECTED DURING INSTALL");return;}
 if((phase==Step::Stage||phase==Step::Write)&&(millis()-lastFrame>18000u||millis()-since>240000u)){fail("FM1 TRANSFER TIMEOUT");return;}
 if(phase!=Step::Stage&&phase!=Step::Write&&phase!=Step::BankBegin&&phase!=Step::BankWrite&&millis()-since>15000u){fail("FM1 RESPONSE TIMEOUT");return;}
 if(phase==Step::BankBegin||phase==Step::BankWrite){if(millis()-since>18000u)fail("STOCK VOICE RESTORE TIMEOUT");}
 else if(phase!=Step::Stage&&phase!=Step::Write&&((!queries&&millis()-since>=250u)||(queries<5&&millis()-lastQuery>=1200u))){lastQuery=millis();queries++;if(!send(kQuery,sizeof(kQuery))&&queries>=5){fail("FM1 ID REQUEST FAILED");return;}}
 for(unsigned i=0;i<128;i++){
  uint8_t packet[4];bool overflow=false;
  {std::lock_guard<std::mutex> guard(linkLock);overflow=queueOverflow;if(!overflow){if(!queueCount)return;memcpy(packet,queue[queueHead],4);queueHead=(queueHead+1)%128;queueCount--;}}
  if(overflow){fail("FM1 RECEIVE OVERFLOW");return;}
  Message message{};if(!decoder.packet(packet,message))continue;
  if(message.cmd==0x11){handleIdentity(message);return;}
  if(message.cmd==0x30&&(phase==Step::Stage||phase==Step::Write)){handleRead(message);return;}
  if(message.cmd==0){handleAck(message);return;}
 }
}
}
