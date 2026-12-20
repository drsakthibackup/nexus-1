#include "fm1dock_session.h"
#include <Arduino.h>
#include <string.h>
#include <tusb.h>
#include "../../../shared/protocol/fm1dock_sysex.h"

namespace nexus::dock {
namespace {
enum class Phase:uint8_t {
  Idle,HelloPending,HelloWaiting,InfoPending,InfoWaiting,
  ListPending,ListWaiting,SelectWaiting,Ready,InfoUnavailable,
  Timeout,Rejected,Error
};
constexpr uint8_t kMaxSynthModules=32;
Phase phase=Phase::Idle;
uint8_t targetIndex=0xFF,sequence=0,expectedReplyCommand=0,expectedSequence=0;
uint32_t requestedAt=0;
uint8_t rx[160];size_t rxSize=0;uint8_t decoded[96];
uint8_t proto=0,abi=0,modules=0,activeIndex=0xFF;
char version[17]={},build[13]={},model[17]={},board[8]={};
uint32_t flashId=0,flashFree=0,flashLargest=0;
Module synths[kMaxSynthModules]{};uint8_t synthCount=0;
bool listDone=false,refreshAfterSelect=false;
void copyField(char*out,size_t cap,const uint8_t*in,size_t len){
 if(!cap)return;size_t n=0;while(n+1<cap&&n<len&&in[n]){out[n]=static_cast<char>(in[n]);++n;}out[n]=0;
}
uint32_t readU32(const uint8_t*p){
 return static_cast<uint32_t>(p[0])|(static_cast<uint32_t>(p[1])<<8)|
        (static_cast<uint32_t>(p[2])<<16)|(static_cast<uint32_t>(p[3])<<24);
}
void clearList(){synthCount=0;listDone=false;memset(synths,0,sizeof(synths));}
bool sendRequest(uint8_t command,const uint8_t*payload,size_t payloadSize,Phase waiting){
 sequence=static_cast<uint8_t>((sequence+1u)&0x7Fu);if(!sequence)sequence=1;
 uint8_t frame[64];
 const size_t n=nexus1::fm1dock::encode(command,sequence,payload,payloadSize,frame,sizeof(frame));
 if(!n||!tuh_midi_mounted(targetIndex)){phase=Phase::Error;return false;}
 const uint32_t queued=tuh_midi_stream_write(targetIndex,0,frame,n);tuh_midi_write_flush(targetIndex);
 if(queued!=n){phase=Phase::Error;return false;}
 expectedReplyCommand=static_cast<uint8_t>(command|0x40u);
 expectedSequence=sequence;requestedAt=millis();phase=waiting;return true;
}
void startList(){
 clearList();
 phase=Phase::ListPending;
 requestedAt=millis();
}
void consumeByte(uint8_t b){
 if(b==0xF0){rxSize=0;rx[rxSize++]=b;return;}
 if(!rxSize)return;
 if(rxSize<sizeof(rx))rx[rxSize++]=b;
 else{rxSize=0;phase=Phase::Rejected;return;}
 if(b!=0xF7)return;
 if(rxSize<8||rx[1]!=0x7D||rx[2]!=0x48||rx[3]!=0x42||
    rx[4]!=expectedReplyCommand||rx[5]!=expectedSequence){rxSize=0;return;}
 nexus1::fm1dock::Message message{};
 const auto result=nexus1::fm1dock::decode(rx,rxSize,decoded,sizeof(decoded),message);
 if(result!=nexus1::fm1dock::DecodeResult::Ok){
  phase=phase==Phase::InfoWaiting?Phase::InfoUnavailable:Phase::Rejected;
  rxSize=0;return;
 }
 const uint8_t*p=message.payload;const size_t n=message.payload_size;
 if(phase==Phase::HelloWaiting&&message.command==0x01){
  // Upstream HELLO: status, protocol, ABI, module count, current index, receive flag...
  if(n<44||p[0]!=0)phase=Phase::Rejected;
  else{
   proto=p[1];abi=p[2];modules=p[3];activeIndex=p[4];
   phase=Phase::InfoPending;requestedAt=millis();
  }
 }else if(phase==Phase::InfoWaiting&&message.command==0x03){
  if(n<88||p[0]!=0||p[1]<1)phase=Phase::InfoUnavailable;
  else{
   const uint8_t id=p[2];strlcpy(board,id==0?"FM-1":id==1?"SMK-37":"OTHER",sizeof(board));
   flashId=readU32(p+12);flashFree=readU32(p+16);flashLargest=readU32(p+20);
   copyField(version,sizeof(version),p+44,16);copyField(build,sizeof(build),p+60,12);
   copyField(model,sizeof(model),p+72,16);startList();
  }
 }else if(phase==Phase::ListWaiting&&message.command==0x02){
  if(n<2||p[0]!=0){phase=Phase::Rejected;rxSize=0;return;}
  if(p[1]==0xFF){listDone=true;phase=Phase::Ready;}
  else{
   if(n<40||synthCount>=kMaxSynthModules){phase=Phase::Rejected;rxSize=0;return;}
   const uint8_t kind=p[3],state=p[2];
   // Only built-in, image, deployed and boot synth modules belong in the picker.
   if(kind<=3&&state<=6){
    Module&m=synths[synthCount++];m.index=p[1];m.state=state;m.kind=kind;
    m.version=readU32(p+4);m.size=readU32(p+8);
    copyField(m.name,sizeof(m.name),p+16,24);
   }
   requestedAt=millis(); // LIST is a stream of replies sharing one sequence.
  }
 }else if(phase==Phase::SelectWaiting&&message.command==0x22){
  if(n<2||p[0]!=0){phase=Phase::Rejected;rxSize=0;return;}
  activeIndex=p[1];refreshAfterSelect=true;
  // Reconcile against the host after acknowledging SELECT; never optimistically
  // mark the requested module active in the touchscreen UI.
  phase=Phase::HelloPending;requestedAt=millis();
 }
 rxSize=0;
}
}
void begin(uint8_t midiIndex){
 targetIndex=midiIndex;phase=Phase::HelloPending;rxSize=0;
 requestedAt=millis();expectedReplyCommand=expectedSequence=0;
 proto=abi=modules=0;activeIndex=0xFF;
 version[0]=build[0]=model[0]=board[0]=0;
 flashId=flashFree=flashLargest=0;clearList();refreshAfterSelect=false;
}
void end(uint8_t midiIndex){
 if(targetIndex!=midiIndex)return;
 targetIndex=0xFF;phase=Phase::Idle;rxSize=0;
 expectedReplyCommand=expectedSequence=0;clearList();
}
void poll(){
 if(targetIndex==0xFF||phase==Phase::Idle||phase==Phase::Ready||
    phase==Phase::Timeout||phase==Phase::Rejected||phase==Phase::Error)return;
 if(phase==Phase::HelloPending){
  if(millis()-requestedAt<500)return;
  sendRequest(0x01,nullptr,0,Phase::HelloWaiting);return;
 }
 if(phase==Phase::InfoPending){
  sendRequest(0x03,nullptr,0,Phase::InfoWaiting);return;
 }
 if(phase==Phase::ListPending){
  sendRequest(0x02,nullptr,0,Phase::ListWaiting);return;
 }
 if((phase==Phase::HelloWaiting||phase==Phase::InfoWaiting||
     phase==Phase::ListWaiting||phase==Phase::SelectWaiting)&&
    millis()-requestedAt>1800){
  if(phase==Phase::InfoWaiting) {phase=Phase::InfoUnavailable;startList();}
  else phase=Phase::Timeout;
 }
}
void onMidiPackets(uint8_t midiIndex,const uint8_t*packets,uint32_t byteCount){
 if(midiIndex!=targetIndex||!packets)return;
 for(uint32_t i=0;i+4<=byteCount;i+=4){
  const uint8_t cin=packets[i]&0x0F;const uint8_t*p=packets+i+1;
  if(cin==0x04){consumeByte(p[0]);consumeByte(p[1]);consumeByte(p[2]);}
  else if(cin==0x05)consumeByte(p[0]);
  else if(cin==0x06){consumeByte(p[0]);consumeByte(p[1]);}
  else if(cin==0x07){consumeByte(p[0]);consumeByte(p[1]);consumeByte(p[2]);}
 }
}
bool requestList(){
 if(targetIndex==0xFF||phase!=Phase::Ready)return false;
 startList();return true;
}
bool selectModule(const char*name){
 if(!name||targetIndex==0xFF||phase!=Phase::Ready||!listDone)return false;
 size_t len=strnlen(name,24);if(!len||len>23)return false;
 bool found=false;
 for(uint8_t i=0;i<synthCount;i++)
  if(synths[i].state==0&&strncmp(synths[i].name,name,24)==0){found=true;break;}
 if(!found)return false;
 uint8_t payload[24]{};memcpy(payload,name,len);
 refreshAfterSelect=false;
 return sendRequest(0x22,payload,sizeof(payload),Phase::SelectWaiting);
}
const char*statusText(){
 switch(phase){
 case Phase::Idle:return"DOCK: WAITING";
 case Phase::HelloPending:return"DOCK: STARTING HELLO";
 case Phase::HelloWaiting:return"DOCK: HELLO SENT";
 case Phase::InfoPending:return"DOCK: READING DEVICE INFO";
 case Phase::InfoWaiting:return"DOCK: INFO REQUEST SENT";
 case Phase::ListPending:return"DOCK: REQUESTING SYNTH LIST";
 case Phase::ListWaiting:return"DOCK: RECEIVING SYNTH LIST";
 case Phase::SelectWaiting:return"DOCK: SWITCH REQUEST SENT";
 case Phase::Ready:return listDone?"DOCK: SYNTH LIST READY":"DOCK: IDENTIFIED";
 case Phase::InfoUnavailable:return"DOCK: INFO LIMITED";
 case Phase::Timeout:return"DOCK: DEVICE TIMEOUT";
 case Phase::Rejected:return"DOCK: REPLY INVALID";
 case Phase::Error:return"DOCK: MIDI SEND ERROR";
 }
 return"DOCK: UNKNOWN";
}
bool helloValid(){return proto!=0&&phase!=Phase::Idle&&phase!=Phase::Timeout&&phase!=Phase::Rejected&&phase!=Phase::Error;}
bool infoValid(){return board[0]!=0;}
bool listComplete(){return listDone;}
uint8_t protocolVersion(){return proto;}uint8_t abiVersion(){return abi;}
uint8_t moduleCount(){return modules;}uint8_t activeModuleIndex(){return activeIndex;}
uint8_t listedModuleCount(){return synthCount;}
bool moduleAt(uint8_t position,Module&out){if(position>=synthCount)return false;out=synths[position];return true;}
const char*boardName(){return board;}const char*firmwareVersion(){return version;}
const char*firmwareBuild(){return build;}const char*modelName(){return model;}
uint32_t flashIdValue(){return flashId;}uint32_t flashFreeBytes(){return flashFree;}
uint32_t flashLargestFreeBlock(){return flashLargest;}
}
