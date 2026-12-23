#include "fm1dock_session.h"
#include "nexus_trial_asset.h"
#include <Arduino.h>
#if __has_include(<esp_heap_caps.h>)
#include <esp_heap_caps.h>
#else
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 0
#define MALLOC_CAP_INTERNAL 0
#define MALLOC_CAP_8BIT 0
static void* heap_caps_malloc(size_t size,int){return malloc(size);}
#endif
#include <string.h>
#include <mutex>
#include <tusb.h>
#include "../../../shared/protocol/fm1dock_sysex.h"

namespace nexus::dock {
namespace {
enum class Phase:uint8_t {
  Idle,HelloPending,HelloWaiting,InfoPending,InfoWaiting,ListPending,ListWaiting,
  DuoPrepare,DuoTrigger,SelectWaiting,MonitorWaiting,Ready,Timeout,Rejected,Error,
  TrialBeginPending,TrialBeginWaiting,TrialDataPending,TrialDataWaiting,
  TrialAbortPending,TrialAbortWaiting,TrialCommitPending,TrialCommitWaiting
};
constexpr uint8_t kMaxSynthModules=32;
constexpr uint32_t kTimeout=1800,kMonitorPeriod=1200;
// USB callbacks run in the host task. Only the Arduino loop mutates session
// state or transmits; callbacks enqueue bounded USB-MIDI packets.
std::mutex inboxLock;
constexpr unsigned kInboxPackets=1024;
uint8_t inbox[kInboxPackets][4]{};
unsigned inHead=0,inCount=0;
uint8_t inputTarget=0xFF;
bool linkChanged=false,overflow=false;
uint32_t mountDelay=100,helloDelay=100;
Phase phase=Phase::Idle;
uint8_t targetIndex=0xFF,sequence=0,expectedReplyCommand=0,expectedSequence=0;
uint32_t requestedAt=0,lastMonitor=0,listStarted=0;
uint8_t rx[160];size_t rxSize=0;uint8_t decoded[96];
uint8_t proto=0,abi=0,modules=0,activeIndex=0xFF;
char version[17]={},build[13]={},model[17]={},board[8]={};
uint32_t flashId=0,flashFree=0,flashLargest=0,maxFile=0;
Module synths[kMaxSynthModules]{};
uint8_t synthCount=0,seenCount=0;
uint16_t listEntries=0;
bool slotSeen[256]{};
bool listDone=false,hostBusy=false,monitoring=false;
bool verifying=false,ackGood=false;
uint8_t duoId=0;
uint8_t selectedIndex=0xFF,ackIndex=0xFF;
char selectedName[24]{};
const char* outcome="";
TrialResult trial=TrialResult::Idle;
bool trialInstall=false,trialReadback=false,trialTransferOk=false,trialAck=false;
uint8_t trialPrevious=0xFF;
uint8_t trialPreviousCount=0;
uint32_t trialOffset=0,trialLength=0,trialCrc=0,trialVersion=0,trialImageSize=0;
uint8_t* trialData=nullptr;
char trialName[24]{};
const char* trialDetail="SELECT SD MODULE";
bool runningTrial(){return trial==TrialResult::Running;}
void releaseTrialData(){if(trialData){free(trialData);trialData=nullptr;}}
void finishTrial(TrialResult r,const char* detail){releaseTrialData();trial=r;trialDetail=detail;trialReadback=false;}
void writeU32(uint8_t* p,uint32_t v){
 for(unsigned i=0;i<4;i++)p[i]=static_cast<uint8_t>(v>>(8*i));
}
void copyField(char*out,size_t cap,const uint8_t*in,size_t len){
  size_t n=0;
  while(n+1<cap&&n<len&&in[n]){out[n]=static_cast<char>(in[n]);++n;}
  out[n]=0;
}
uint32_t readU32(const uint8_t*p){
 return static_cast<uint32_t>(p[0])|(static_cast<uint32_t>(p[1])<<8)|
        (static_cast<uint32_t>(p[2])<<16)|(static_cast<uint32_t>(p[3])<<24);
}
void clearList(){
  synthCount=seenCount=0;listEntries=0;listDone=false;
  memset(synths,0,sizeof(synths));memset(slotSeen,0,sizeof(slotSeen));
}
void clearInfo(){
  version[0]=build[0]=model[0]=board[0]=0;
  flashId=flashFree=flashLargest=0;
}
bool terminal(){return phase==Phase::Timeout||phase==Phase::Rejected||phase==Phase::Error;}
bool readyLike(){return phase==Phase::Ready||phase==Phase::MonitorWaiting;}
void resetSession(uint8_t index){
 if(runningTrial())finishTrial(TrialResult::Unknown,"LINK CHANGED - CHECK FM1");
 else if(trial!=TrialResult::Unknown)finishTrial(TrialResult::Idle,"CHECK SD MODULE");
 helloDelay=mountDelay;targetIndex=index;phase=index==0xFF?Phase::Idle:Phase::HelloPending;
 requestedAt=millis();expectedReplyCommand=expectedSequence=0;rxSize=0;
 proto=abi=modules=0;activeIndex=0xFF;hostBusy=false;maxFile=0;
 clearInfo();clearList();verifying=ackGood=false;outcome="";
}
void fail(Phase p){
 if(verifying)outcome="SWAP NOT CONFIRMED";
 if(runningTrial())finishTrial(TrialResult::Unknown,"LINK ERROR - CHECK FM1");
 verifying=false;listDone=false;activeIndex=0xFF;phase=p;rxSize=0;
}
bool sendRequest(uint8_t command,const uint8_t*payload,size_t payloadSize,Phase waiting){
 sequence=static_cast<uint8_t>((sequence+1u)&0x7Fu);if(!sequence)sequence=1;
 uint8_t frame[320]; // 260-byte DATA plus CRC, pack7 and framing
 const size_t n=nexus1::fm1dock::encode(command,sequence,payload,payloadSize,frame,sizeof(frame));
 bool currentLink;
 {std::lock_guard<std::mutex> lock(inboxLock);currentLink=!linkChanged&&inputTarget==targetIndex&&!overflow;}
 if(!n||!currentLink||!tuh_midi_mounted(targetIndex)){fail(Phase::Error);return false;}
 expectedReplyCommand=static_cast<uint8_t>(command|0x40u);
 expectedSequence=sequence;requestedAt=millis();phase=waiting;rxSize=0;
 const uint32_t queued=tuh_midi_stream_write(targetIndex,0,frame,n);
 tuh_midi_write_flush(targetIndex);
 if(queued!=n){fail(Phase::Error);return false;}
 return true;
}
void startList(){clearList();phase=Phase::ListPending;requestedAt=millis();}
void refresh(){helloDelay=100;clearList();clearInfo();phase=Phase::HelloPending;requestedAt=millis();}
bool validName(const uint8_t* p){
 if(!p[0])return false;
 for(unsigned i=0;i<24;i++){
  if(!p[i])return true;
  if(p[i]<0x20||p[i]==0x7F)return false;
 }
 return false;
}
bool activeListed(uint8_t index){
 for(uint8_t i=0;i<synthCount;i++)if(synths[i].index==index)return true;
 return false;
}
bool baselineReady(uint32_t packageSize=0){
 const uint32_t flashNeed=(packageSize+4095u)&~4095u;
 if(!listDone||hostBusy||proto!=1||abi!=2||strcmp(board,"FM-1")||
    strncmp(version,"NEXUS OS ",9)||!modules||synthCount!=modules||listEntries!=modules||
    (packageSize&&(maxFile<packageSize||flashFree<flashNeed||flashLargest<flashNeed)))return false;
 bool sine=false;
 for(uint8_t i=0;i<synthCount;i++){
  const Module&m=synths[i];
  sine|=m.index==0&&m.kind==0&&m.state==0&&!strcmp(m.name,"SINE");
 }
 return sine&&activeListed(activeIndex);
}
bool moduleInstalled(){
 if(hostBusy||!listDone||modules!=static_cast<uint8_t>(trialPreviousCount+1u)||
    synthCount!=modules||listEntries!=modules)return false;
 bool found=false;
 for(uint8_t i=0;i<synthCount;i++){
  const Module&m=synths[i];
  found|=m.kind==2&&m.state==0&&m.index==activeIndex&&
      m.version==trialVersion&&m.size==trialImageSize&&!strcmp(m.name,trialName);
 }
 return baselineReady()&&found;
}
void verifyTrial(){
 trialReadback=true;refresh();
}
void handleTrialList(){
 if(!runningTrial())return;
 if(trialReadback){
  if(trialInstall&&trialAck&&trialTransferOk&&moduleInstalled())
   finishTrial(TrialResult::Installed,"MODULE ACTIVE");
  else if(!trialInstall&&trialAck&&trialTransferOk&&baselineReady()&&
          modules==trialPreviousCount&&activeIndex==trialPrevious)
   finishTrial(TrialResult::RamPassed,"RAM TEST PASSED");
  else if(!trialInstall&&baselineReady())
   finishTrial(TrialResult::Failed,"RAM TEST NOT VERIFIED");
  else finishTrial(TrialResult::Unknown,"CHECK FM1 SYNTH LIST");
  return;
 }
 if(!baselineReady(trialLength)){
  finishTrial(TrialResult::Failed,"PREFLIGHT REFUSED");return;
 }
 for(uint8_t i=0;i<synthCount;i++)if(!strcmp(synths[i].name,trialName)){
  finishTrial(TrialResult::Failed,"MODULE ALREADY INSTALLED");return;
 }
 trialPrevious=activeIndex;
 trialPreviousCount=modules;
 phase=Phase::TrialBeginPending;trialDetail="PREPARING RAM";
}
bool selectedMatches(){
 for(uint8_t i=0;i<synthCount;i++)
  if(synths[i].index==activeIndex&&synths[i].state==0&&
     strcmp(synths[i].name,selectedName)==0)return true;
 return false;
}
void consumeFrame(){
 if(rxSize<8||rx[1]!=0x7D||rx[2]!=0x48||rx[3]!=0x42||
    rx[4]!=expectedReplyCommand||rx[5]!=expectedSequence)return;
 if(!readyLike()&&terminal())return;
 nexus1::fm1dock::Message message{};
 if(nexus1::fm1dock::decode(rx,rxSize,decoded,sizeof(decoded),message)!=
    nexus1::fm1dock::DecodeResult::Ok){fail(Phase::Rejected);return;}
 const uint8_t*p=message.payload;const size_t n=message.payload_size;
 if((phase==Phase::HelloWaiting||phase==Phase::MonitorWaiting)&&message.command==0x01){
  if(n!=68||p[0]!=0||p[1]!=1||p[2]!=2||!p[3]||
     p[3]>kMaxSynthModules||p[4]>=p[3]||p[5]>1){fail(Phase::Rejected);return;}
  const bool wasMonitor=phase==Phase::MonitorWaiting;
  const uint8_t previousCount=modules,previousActive=activeIndex;
  proto=p[1];abi=p[2];modules=p[3];activeIndex=p[4];hostBusy=p[5]!=0;maxFile=readU32(p+16);
  if(wasMonitor&&listDone&&previousCount==modules&&activeListed(activeIndex)){
    if(previousActive!=activeIndex)outcome="CHANGED ON FM1";
    phase=Phase::Ready;lastMonitor=millis();
  }else{
    clearList();phase=Phase::InfoPending;requestedAt=millis();
  }
 }else if(phase==Phase::InfoWaiting&&message.command==0x03){
  if(n!=96||p[0]!=0||p[1]!=1||p[2]!=0){fail(Phase::Rejected);return;}
  strlcpy(board,"FM-1",sizeof(board));
  flashId=readU32(p+12);flashFree=readU32(p+16);flashLargest=readU32(p+20);
  copyField(version,sizeof(version),p+44,16);copyField(build,sizeof(build),p+60,12);
  copyField(model,sizeof(model),p+72,16);startList();
 }else if(phase==Phase::ListWaiting&&message.command==0x02){
  if(n<2||p[0]!=0){fail(Phase::Rejected);return;}
  if(p[1]==0xFF){
   if(n!=2||seenCount!=modules||!activeListed(activeIndex)){fail(Phase::Rejected);return;}
   listDone=true;phase=Phase::Ready;lastMonitor=millis();
   if(verifying){
    outcome=ackGood&&ackIndex==selectedIndex&&activeIndex==selectedIndex&&selectedMatches()
       ?"SWAP CONFIRMED":"SWAP NOT CONFIRMED";
    verifying=false;
   }
   handleTrialList();
  }else{
   if(n!=40||slotSeen[p[1]]){fail(Phase::Rejected);return;}
   slotSeen[p[1]]=true;++listEntries;
   const uint8_t kind=p[3],state=p[2];
   if(kind<=3){
    if(p[1]>=modules||state>6||!validName(p+16)){fail(Phase::Rejected);return;}
    ++seenCount;
    if(kind<3){
     for(uint8_t i=0;i<synthCount;i++)if(strcmp(synths[i].name,reinterpret_cast<const char*>(p+16))==0){
      fail(Phase::Rejected);return;
     }
     if(synthCount>=kMaxSynthModules){fail(Phase::Rejected);return;}
     Module&m=synths[synthCount++];m.index=p[1];m.state=state;m.kind=kind;
     m.version=readU32(p+4);m.size=readU32(p+8);m.address=readU32(p+12);copyField(m.name,sizeof(m.name),p+16,24);
    }
   }else if(kind>13||p[1]<0x80){fail(Phase::Rejected);return;}
   requestedAt=millis();
  }
 }else if(phase==Phase::TrialBeginWaiting&&message.command==0x10){
   if(n!=1||p[0]!=0){
    trialTransferOk=false;finishTrial(TrialResult::Failed,"BEGIN REFUSED");refresh();
   }else phase=Phase::TrialDataPending;
 }else if(phase==Phase::TrialDataWaiting&&message.command==0x11){
   const uint32_t left=trialLength-trialOffset;
   const uint32_t count=left<256u?left:256u;
   if(n!=8||p[0]!=0||readU32(p+4)!=trialOffset){
    trialTransferOk=false;trialDetail="DATA ACK INVALID";phase=Phase::TrialAbortPending;
   }else{
    trialOffset+=count;
    if(trialOffset==trialLength){
     trialTransferOk=true;
     phase=trialInstall?Phase::TrialCommitPending:Phase::TrialAbortPending;
    }else phase=Phase::TrialDataPending;
   }
 }else if(phase==Phase::TrialAbortWaiting&&message.command==0x13){
   trialAck=n==1&&p[0]==0;verifyTrial();
 }else if(phase==Phase::TrialCommitWaiting&&message.command==0x12){
   // An acknowledged commit may ask the host to restart. Never resend COMMIT.
   trialAck=n==8&&p[0]==0&&p[2]==0;
   if(!trialAck){finishTrial(TrialResult::Unknown,"COMMIT: CHECK FM1");refresh();}
   else verifyTrial();
 }else if((phase==Phase::DuoPrepare||phase==Phase::DuoTrigger)&&message.command==0x23){
   if(n&&p[0]==0&&phase==Phase::DuoPrepare){
    const uint8_t trigger[]={'N','X',1,'T',duoId};
    sendRequest(0x23,trigger,sizeof(trigger),Phase::DuoTrigger);
   }else{
    outcome=n&&p[0]==0?"DUO CUE ACCEPTED":"CHECK DUO / TRY SEL";
    phase=Phase::Ready;lastMonitor=millis();
   }
 }else if(phase==Phase::SelectWaiting&&
  (message.command==0x22||message.command==0x21)){
   ackGood=n==2&&p[0]==0;ackIndex=ackGood?p[1]:0xFF;
   // An OK reply can still report the fallback SINE. Only read-back confirms.
   refresh();
 }
}
void consumeByte(uint8_t b){
 if(b>=0xF8)return; // MIDI real-time bytes are not SysEx payload.
 if(b==0xF0){rxSize=0;rx[rxSize++]=b;return;}
 if(!rxSize)return;
 if(rxSize>=sizeof(rx)){rxSize=0;return;}
 rx[rxSize++]=b;
 if(b==0xF7){consumeFrame();rxSize=0;}
}
void consumePacket(const uint8_t* p){
 if((p[0]>>4)!=0)return; // commands use USB cable zero
 const uint8_t cin=p[0]&0x0F;
 if(cin==4||cin==7){consumeByte(p[1]);consumeByte(p[2]);consumeByte(p[3]);}
 else if(cin==5)consumeByte(p[1]);
 else if(cin==6){consumeByte(p[1]);consumeByte(p[2]);}
}
}
void begin(uint8_t midiIndex,uint32_t settleMs){
 std::lock_guard<std::mutex> lock(inboxLock);
 mountDelay=settleMs;inputTarget=midiIndex;inHead=inCount=0;linkChanged=true;overflow=false;
}
void end(uint8_t midiIndex){
 std::lock_guard<std::mutex> lock(inboxLock);
 if(inputTarget!=midiIndex)return;
 inputTarget=0xFF;inHead=inCount=0;linkChanged=true;overflow=false;
}
void onMidiPackets(uint8_t midiIndex,const uint8_t*packets,uint32_t byteCount){
 if(!packets)return;
 std::lock_guard<std::mutex> lock(inboxLock);
 if(midiIndex!=inputTarget||overflow)return;
 for(uint32_t i=0;i+4<=byteCount;i+=4){
  if((packets[i]>>4)!=0||(packets[i]&15)<4||(packets[i]&15)>7)continue;
  if(inCount==kInboxPackets){overflow=true;inHead=inCount=0;return;}
  memcpy(inbox[(inHead+inCount)%kInboxPackets],packets+i,4);++inCount;
 }
}
void setMonitoring(bool enabled){monitoring=enabled;}
void poll(){
 for(unsigned i=0;i<kInboxPackets;i++){
  uint8_t p[4];bool got=false;
  {
   std::lock_guard<std::mutex> lock(inboxLock);
   if(linkChanged){resetSession(inputTarget);linkChanged=false;}
   if(overflow){overflow=false;fail(Phase::Error);}
   if(inCount){memcpy(p,inbox[inHead],4);inHead=(inHead+1)%kInboxPackets;--inCount;got=true;}
  }
  if(!got)break;
  consumePacket(p);
 }
 if(targetIndex==0xFF||phase==Phase::Idle||terminal())return;
 if(phase==Phase::Ready){
  if(monitoring&&millis()-lastMonitor>=kMonitorPeriod)
   sendRequest(0x01,nullptr,0,Phase::MonitorWaiting);
  return;
 }
 if(phase==Phase::HelloPending){
  if(millis()-requestedAt<helloDelay)return;
  sendRequest(0x01,nullptr,0,Phase::HelloWaiting);return;
 }
 if(phase==Phase::InfoPending){sendRequest(0x03,nullptr,0,Phase::InfoWaiting);return;}
 if(phase==Phase::TrialBeginPending){
  uint8_t payload[32]{};
  writeU32(payload,trialLength);
  writeU32(payload+4,trialCrc);
  memcpy(payload+8,trialName,strnlen(trialName,sizeof(trialName)));
  trialDetail="SENDING TO FM1 RAM";
  sendRequest(0x10,payload,sizeof(payload),Phase::TrialBeginWaiting);return;
 }
 if(phase==Phase::TrialDataPending){
  uint8_t payload[260];writeU32(payload,trialOffset);
  const uint32_t left=trialLength-trialOffset,n=left<256u?left:256u;
  memcpy(payload+4,trialData+trialOffset,n);
  sendRequest(0x11,payload,n+4u,Phase::TrialDataWaiting);return;
 }
 if(phase==Phase::TrialAbortPending){
  trialDetail="RESTORING ORIGINAL SYNTH";
  sendRequest(0x13,nullptr,0,Phase::TrialAbortWaiting);return;
 }
 if(phase==Phase::TrialCommitPending){
  // Only reachable from a separately confirmed install, after the complete
  // second transfer was acknowledged. No automatic retry after this point.
  trialDetail="WRITING MODULE - KEEP POWER";
  sendRequest(0x12,nullptr,0,Phase::TrialCommitWaiting);return;
 }
 if(phase==Phase::TrialCommitWaiting){
  if(millis()-requestedAt>30000u){finishTrial(TrialResult::Unknown,"COMMIT: CHECK FM1");refresh();}
  return;
 }
 if(phase==Phase::ListPending){
  listStarted=millis();sendRequest(0x02,nullptr,0,Phase::ListWaiting);return;
 }
 if(phase==Phase::ListWaiting&&millis()-listStarted>8000){fail(Phase::Timeout);return;}
 if(millis()-requestedAt>kTimeout){
  if(phase==Phase::DuoPrepare||phase==Phase::DuoTrigger){
   outcome="DUO TIMEOUT / CHECK FM1";refresh();
  }else if(phase==Phase::SelectWaiting){ackGood=false;ackIndex=0xFF;refresh();}
  else if(phase==Phase::TrialBeginWaiting||phase==Phase::TrialDataWaiting){
   trialTransferOk=false;phase=Phase::TrialAbortPending;
  }else fail(Phase::Timeout);
 }
}
bool requestList(){
 if(runningTrial()||targetIndex==0xFF||(!readyLike()&&!terminal()))return false;
 verifying=false;outcome="";refresh();return true;
}
bool selectModule(const char*name){
 if(runningTrial()||!name||targetIndex==0xFF||!readyLike()||!listDone||hostBusy||!infoValid())return false;
 const size_t len=strnlen(name,24);if(!len||len>23)return false;
 const Module*found=nullptr;
 for(uint8_t i=0;i<synthCount;i++)
  if(synths[i].kind<3&&synths[i].state==0&&strcmp(synths[i].name,name)==0){found=&synths[i];break;}
 if(!found)return false;
 if(found->index==activeIndex){outcome="ALREADY ACTIVE";return true;}
 selectedIndex=found->index;strlcpy(selectedName,name,sizeof(selectedName));
 verifying=true;ackGood=false;ackIndex=0xFF;outcome="";
 // The NEXUS OS host fixes SELECT for slot zero. Older compatible hosts
 // need their documented D_SAFE command to reach the built-in SINE.
 if(found->kind==0&&strncmp(version,"NEXUS OS ",9)!=0)
  return sendRequest(0x21,nullptr,0,Phase::SelectWaiting);
 uint8_t payload[24]{};memcpy(payload,name,len);
 return sendRequest(0x22,payload,sizeof(payload),Phase::SelectWaiting);
}
bool readyForOsCheck(uint8_t index){
 std::lock_guard<std::mutex> lock(inboxLock);
 return !linkChanged&&!overflow&&inputTarget==index&&targetIndex==index&&
   !runningTrial()&&!verifying&&!hostBusy&&phase==Phase::Ready&&listDone&&infoValid()&&
   listEntries==modules&&synthCount==modules;
}
bool cueDuo(uint8_t engine){
 if(engine>1||!trialAllowed())return false;
 for(uint8_t i=0;i<synthCount;i++){
  const Module&m=synths[i];
  if(m.index!=activeIndex||m.state||m.version!=1||strcmp(m.name,"NEXUS DUO"))continue;
  const uint8_t prepare[]={'N','X',1,'P',++duoId,engine,0};
  outcome="DUO PREPARING";
  return sendRequest(0x23,prepare,sizeof(prepare),Phase::DuoPrepare);
 }
 return false;
}
void resetTrialChoice(const char*name){
 if(!runningTrial()&&strcmp(name,trialName))finishTrial(TrialResult::Idle,"CHECK MODULE");
}
bool trialAllowed(){return targetIndex!=0xFF&&readyLike()&&!runningTrial()&&baselineReady();}
bool startModule(const uint8_t*data,size_t size,uint32_t expectedCrc,bool install){
 // HRBR header: magic, ABI, flags, name[24], version, code size, data size.
 if(!data||size<80||size>UINT32_MAX||!trialAllowed()||
    (install&&trial!=TrialResult::RamPassed)||readU32(data)!=0x52425248u||
    readU32(data+4)!=2u||readU32(data+8)!=0u||!validName(data+12))return false;
 char candidateName[24]{};copyField(candidateName,sizeof(candidateName),data+12,24);
 for(uint8_t i=0;i<synthCount;i++)if(!strcmp(synths[i].name,candidateName))return false;
 const uint32_t codeSize=readU32(data+40),dataSize=readU32(data+44);
 if(!codeSize||codeSize>UINT32_MAX-dataSize)return false;
 const uint32_t crc=nexus1::fm1dock::crc32(data,size);
 if(!expectedCrc||crc!=expectedCrc||(install&&(crc!=trialCrc||size!=trialLength)))return false;
 uint8_t* copy=static_cast<uint8_t*>(heap_caps_malloc(size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 if(!copy)copy=static_cast<uint8_t*>(heap_caps_malloc(size,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
 if(!copy)return false;
 memcpy(copy,data,size);releaseTrialData();trialData=copy;trialOffset=0;
 trialLength=static_cast<uint32_t>(size);trialCrc=crc;trialVersion=readU32(data+36);
 trialImageSize=codeSize+dataSize;strlcpy(trialName,candidateName,sizeof(trialName));
 trial=TrialResult::Running;trialInstall=install;trialReadback=trialTransferOk=trialAck=false;
 trialPrevious=0xFF;trialDetail="CHECKING FM1 CAPACITY";outcome="";refresh();
 return true;
}
bool startTrial(const uint8_t*data,size_t size,bool install){
 if(!data||size!=nexus::trial::kSize||memcmp(data,nexus::trial::bytes,size)!=0)return false;
 return startModule(data,size,nexus::trial::kCrc,install);
}
bool trialActive(){return runningTrial();}
TrialResult trialResult(){return trial;}
uint32_t trialBytes(){return trialOffset;}
uint32_t trialSize(){return trialLength;}
const char*trialModuleName(){return trialName;}
const char*trialStatus(){return trialDetail;}
const char*statusText(){
 switch(phase){
 case Phase::Idle:return"NEXUS: WAITING";
 case Phase::HelloPending:return"NEXUS: STARTING HELLO";
 case Phase::HelloWaiting:return"NEXUS: HELLO SENT";
 case Phase::InfoPending:return"NEXUS: READING DEVICE INFO";
 case Phase::InfoWaiting:return"NEXUS: INFO REQUEST SENT";
 case Phase::ListPending:return"NEXUS: REQUESTING SYNTHS";
 case Phase::ListWaiting:return"NEXUS: RECEIVING SYNTHS";
 case Phase::DuoPrepare:case Phase::DuoTrigger:return"NEXUS: SWITCHING DUO";
 case Phase::SelectWaiting:return"NEXUS: SWITCH REQUEST SENT";
 case Phase::MonitorWaiting:
 case Phase::Ready:return hostBusy?"NEXUS: DEVICE BUSY":"NEXUS: SYNTH LIST READY";
 case Phase::Timeout:return"NEXUS: DEVICE TIMEOUT";
 case Phase::Rejected:return"NEXUS: REPLY INVALID";
 case Phase::Error:return"NEXUS: MIDI LINK ERROR";
 case Phase::TrialBeginPending: case Phase::TrialBeginWaiting:
 case Phase::TrialDataPending: case Phase::TrialDataWaiting:
 case Phase::TrialAbortPending: case Phase::TrialAbortWaiting:
 case Phase::TrialCommitPending: case Phase::TrialCommitWaiting:return"NEXUS: MODULE TRANSFER";
 }
 return"NEXUS: UNKNOWN";
}
const char*switchResult(){return outcome;}
bool helloValid(){return proto==1&&abi==2&&phase!=Phase::Idle&&!terminal();}
bool infoValid(){return board[0]!=0&&helloValid();}
bool listComplete(){return listDone&&!terminal();}
uint8_t protocolVersion(){return proto;}uint8_t abiVersion(){return abi;}
uint8_t moduleCount(){return modules;}uint8_t activeModuleIndex(){return activeIndex;}
uint8_t listedModuleCount(){return listDone?synthCount:0;}
bool moduleAt(uint8_t position,Module&out){if(!listComplete()||position>=synthCount)return false;out=synths[position];return true;}
const char*boardName(){return board;}const char*firmwareVersion(){return version;}
const char*firmwareBuild(){return build;}const char*modelName(){return model;}
uint32_t flashIdValue(){return flashId;}uint32_t flashFreeBytes(){return flashFree;}uint32_t flashLargestFreeBlock(){return flashLargest;}
}
