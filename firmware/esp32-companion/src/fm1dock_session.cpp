#include "fm1dock_session.h"
#include <Arduino.h>
#include <string.h>
#include <tusb.h>
#include "../../../shared/protocol/fm1dock_sysex.h"
namespace nexus::dock {
namespace {
enum class Phase:uint8_t{Idle,HelloPending,HelloWaiting,InfoPending,InfoWaiting,Ready,InfoUnavailable,Timeout,Rejected,Error};
Phase phase=Phase::Idle;
uint8_t targetIndex=0xFF,sequence=0,expectedReplyCommand=0,expectedSequence=0;
uint32_t requestedAt=0;
uint8_t rx[160];size_t rxSize=0;uint8_t decoded[96];
uint8_t proto=0,abi=0,modules=0;
char version[17]={},build[13]={},model[17]={},board[8]={};
uint32_t flashId=0,flashFree=0,flashLargest=0;
void copyField(char*out,size_t cap,const uint8_t*in,size_t len){if(!cap)return;size_t n=0;while(n+1<cap&&n<len&&in[n]){out[n]=static_cast<char>(in[n]);++n;}out[n]=0;}
uint32_t readU32(const uint8_t*p){return static_cast<uint32_t>(p[0])|(static_cast<uint32_t>(p[1])<<8)|(static_cast<uint32_t>(p[2])<<16)|(static_cast<uint32_t>(p[3])<<24);}
bool sendRequest(uint8_t command){
 sequence=static_cast<uint8_t>((sequence+1u)&0x7Fu);if(!sequence)sequence=1;
 uint8_t frame[16];const size_t n=nexus1::fm1dock::encode(command,sequence,nullptr,0,frame,sizeof(frame));
 if(!n||!tuh_midi_mounted(targetIndex)){phase=Phase::Error;return false;}
 const uint32_t queued=tuh_midi_stream_write(targetIndex,0,frame,n);tuh_midi_write_flush(targetIndex);
 if(queued!=n){phase=Phase::Error;return false;}
 expectedReplyCommand=static_cast<uint8_t>(command|0x40u);expectedSequence=sequence;requestedAt=millis();
 phase=command==0x01?Phase::HelloWaiting:Phase::InfoWaiting;return true;
}
void consumeByte(uint8_t b){
 if(b==0xF0){rxSize=0;rx[rxSize++]=b;return;}if(!rxSize)return;
 if(rxSize<sizeof(rx))rx[rxSize++]=b;else{rxSize=0;if(phase==Phase::HelloWaiting)phase=Phase::Rejected;else if(phase==Phase::InfoWaiting)phase=Phase::InfoUnavailable;return;}
 if(b!=0xF7)return;
 if(rxSize<8||rx[1]!=0x7D||rx[2]!=0x48||rx[3]!=0x42||rx[4]!=expectedReplyCommand||rx[5]!=expectedSequence){rxSize=0;return;}
 nexus1::fm1dock::Message message{};
 const auto result=nexus1::fm1dock::decode(rx,rxSize,decoded,sizeof(decoded),message);
 if(result!=nexus1::fm1dock::DecodeResult::Ok){phase=phase==Phase::HelloWaiting?Phase::Rejected:Phase::InfoUnavailable;rxSize=0;return;}
 if(message.command==0x01&&phase==Phase::HelloWaiting){
  // The 44-byte HELLO base is required; second-core and room fields are optional.
  if(message.payload_size<44||message.payload[0]!=0)phase=Phase::Rejected;
  else{proto=message.payload[1];abi=message.payload[2];modules=message.payload[3];phase=Phase::InfoPending;requestedAt=millis();}
 }else if(message.command==0x03&&phase==Phase::InfoWaiting){
  // INFO format 1 includes board, memory, SoC, firmware version, build and model.
  if(message.payload_size<88||message.payload[0]!=0||message.payload[1]<1)phase=Phase::InfoUnavailable;
  else{const uint8_t*p=message.payload;const uint8_t id=p[2];strlcpy(board,id==0?"FM-1":id==1?"SMK-37":"OTHER",sizeof(board));flashId=readU32(p+12);flashFree=readU32(p+16);flashLargest=readU32(p+20);copyField(version,sizeof(version),p+44,16);copyField(build,sizeof(build),p+60,12);copyField(model,sizeof(model),p+72,16);phase=Phase::Ready;}
 }
 rxSize=0;
}
}
void begin(uint8_t midiIndex){targetIndex=midiIndex;phase=Phase::HelloPending;rxSize=0;requestedAt=millis();expectedReplyCommand=expectedSequence=0;proto=abi=modules=0;version[0]=build[0]=model[0]=board[0]=0;flashId=flashFree=flashLargest=0;}
void end(uint8_t midiIndex){if(targetIndex!=midiIndex)return;targetIndex=0xFF;phase=Phase::Idle;rxSize=0;expectedReplyCommand=expectedSequence=0;}
void poll(){
 if(targetIndex==0xFF||phase==Phase::Idle||phase==Phase::Ready||phase==Phase::InfoUnavailable||phase==Phase::Timeout||phase==Phase::Rejected||phase==Phase::Error)return;
 if(phase==Phase::HelloPending){if(millis()-requestedAt<500)return;sendRequest(0x01);return;}
 if(phase==Phase::InfoPending){sendRequest(0x03);return;}
 if((phase==Phase::HelloWaiting||phase==Phase::InfoWaiting)&&millis()-requestedAt>1800)phase=phase==Phase::HelloWaiting?Phase::Timeout:Phase::InfoUnavailable;
}
void onMidiPackets(uint8_t midiIndex,const uint8_t*packets,uint32_t byteCount){
 if(midiIndex!=targetIndex||!packets)return;
 for(uint32_t i=0;i+4<=byteCount;i+=4){const uint8_t cin=packets[i]&0x0F;const uint8_t*p=packets+i+1;
  if(cin==0x04){consumeByte(p[0]);consumeByte(p[1]);consumeByte(p[2]);}
  else if(cin==0x05)consumeByte(p[0]);else if(cin==0x06){consumeByte(p[0]);consumeByte(p[1]);}
  else if(cin==0x07){consumeByte(p[0]);consumeByte(p[1]);consumeByte(p[2]);}
 }
}
const char*statusText(){switch(phase){
 case Phase::Idle:return"DOCK: WAITING";case Phase::HelloPending:return"DOCK: STARTING HELLO";
 case Phase::HelloWaiting:return"DOCK: HELLO SENT";case Phase::InfoPending:return"DOCK: READING DEVICE INFO";
 case Phase::InfoWaiting:return"DOCK: INFO REQUEST SENT";case Phase::Ready:return"DOCK: IDENTIFIED";
 case Phase::InfoUnavailable:return"DOCK: LINK OK / BASIC INFO";case Phase::Timeout:return"DOCK: NO HELLO REPLY";
 case Phase::Rejected:return"DOCK: REPLY INVALID";case Phase::Error:return"DOCK: MIDI SEND ERROR";}
 return"DOCK: UNKNOWN";}
bool helloValid(){return phase==Phase::InfoPending||phase==Phase::InfoWaiting||phase==Phase::Ready||phase==Phase::InfoUnavailable;}
bool infoValid(){return phase==Phase::Ready;}
uint8_t protocolVersion(){return proto;}uint8_t abiVersion(){return abi;}uint8_t moduleCount(){return modules;}
const char*boardName(){return board;}const char*firmwareVersion(){return version;}const char*firmwareBuild(){return build;}const char*modelName(){return model;}
uint32_t flashIdValue(){return flashId;}uint32_t flashFreeBytes(){return flashFree;}uint32_t flashLargestFreeBlock(){return flashLargest;}
}
