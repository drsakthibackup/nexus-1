#include "fm1dock_link.h"
#include <Arduino.h>
#include <tusb.h>
#include <string.h>

namespace nexus::fm1dock {
namespace {
constexpr uint8_t CMD_HELLO = 0x01;
constexpr uint8_t CMD_INFO = 0x03;
constexpr size_t FRAME_CAP = 160;
constexpr size_t RX_CAP = 160;
enum class Phase : uint8_t { Offline, WaitHello, WaitInfo, Ready, NoResponse, BadReply };
uint8_t midiIndex = 0xFF;
uint8_t sequence = 0;
Phase phase = Phase::Offline;
uint32_t deadline = 0;
uint8_t tx[FRAME_CAP];
size_t txLength = 0, txOffset = 0;
uint8_t rx[RX_CAP];
size_t rxLength = 0;
char version[20] = "";
char status[40] = "Waiting for FM1";

uint32_t crc32(const uint8_t* p, size_t n) {
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i=0;i<n;i++) { c ^= p[i]; for(uint8_t b=0;b<8;b++) c=(c>>1)^(0xEDB88320u & (0u-(c&1u))); }
  return c ^ 0xFFFFFFFFu;
}
size_t pack7(const uint8_t* in,size_t n,uint8_t* out,size_t cap) {
  uint32_t acc=0; uint8_t bits=0; size_t w=0;
  for(size_t i=0;i<n;i++){acc|=(uint32_t)in[i]<<bits;bits+=8;while(bits>=7){if(w>=cap)return 0;out[w++]=(uint8_t)(acc&0x7F);acc>>=7;bits-=7;}}
  if(bits){if(w>=cap)return 0;out[w++]=(uint8_t)(acc&0x7F);} return w;
}
size_t unpack7(const uint8_t* in,size_t n,uint8_t* out,size_t cap) {
  uint32_t acc=0; uint8_t bits=0; size_t w=0;
  for(size_t i=0;i<n;i++){if(in[i]&0x80)return 0;acc|=(uint32_t)in[i]<<bits;bits+=7;if(bits>=8){if(w>=cap)return 0;out[w++]=(uint8_t)acc;acc>>=8;bits-=8;}}
  return w;
}
bool queueFrame(uint8_t cmd) {
  uint8_t raw[8] = {}; const size_t payload=0;
  const uint32_t crc=crc32(raw,payload);
  raw[0]=(uint8_t)crc;raw[1]=(uint8_t)(crc>>8);raw[2]=(uint8_t)(crc>>16);raw[3]=(uint8_t)(crc>>24);
  tx[0]=0xF0;tx[1]=0x7D;tx[2]=0x48;tx[3]=0x42;tx[4]=cmd;tx[5]=sequence++ & 0x7F;
  size_t packed=pack7(raw,4,tx+6,sizeof(tx)-7);
  if(!packed)return false;
  tx[6+packed]=0xF7;txLength=7+packed;txOffset=0;
  return true;
}
void sendNext(uint8_t cmd,const char* waiting) {
  if(!queueFrame(cmd)){phase=Phase::BadReply;strlcpy(status,"SysEx encode error",sizeof(status));return;}
  phase=(cmd==CMD_HELLO)?Phase::WaitHello:Phase::WaitInfo;
  strlcpy(status,waiting,sizeof(status));
  deadline=millis()+2200;
}
bool handleFrame(const uint8_t* f,size_t n) {
  if(n<12 || f[0]!=0xF0 || f[n-1]!=0xF7 || f[1]!=0x7D || f[2]!=0x48 || f[3]!=0x42)return false;
  uint8_t cmd=f[4], seq=f[5]; if(seq!=((sequence-1)&0x7F))return false;
  uint8_t raw[128]; size_t rawN=unpack7(f+6,n-7,raw,sizeof(raw));
  if(rawN<4)return false;
  size_t payloadN=rawN-4;
  uint32_t got=(uint32_t)raw[payloadN]|((uint32_t)raw[payloadN+1]<<8)|((uint32_t)raw[payloadN+2]<<16)|((uint32_t)raw[payloadN+3]<<24);
  if(crc32(raw,payloadN)!=got)return false;
  if(phase==Phase::WaitHello && (cmd==CMD_HELLO || cmd==(uint8_t)(CMD_HELLO|0x40)) && payloadN>=68 && raw[0]==0){
    sendNext(CMD_INFO,"FM1 replied; reading device info");
    return true;
  }
  if(phase==Phase::WaitInfo && (cmd==CMD_INFO || cmd==(uint8_t)(CMD_INFO|0x40)) && payloadN>=96 && raw[0]==0 && raw[1]>=1){
    size_t k=0;for(size_t i=44;i<60 && raw[i] && k<sizeof(version)-1;i++)version[k++]=(char)raw[i];version[k]=0;
    if(!k)strlcpy(version,"unknown",sizeof(version));
    phase=Phase::Ready;snprintf(status,sizeof(status),"FM1 DOCK READY");
    return true;
  }
  return false;
}
} // namespace

void onMidiMount(uint8_t index) {
  midiIndex=index;rxLength=0;version[0]=0;
}
void onDeviceIdentified(uint8_t index, bool isFm1) {
  if(index!=midiIndex)return;
  if(isFm1) sendNext(CMD_HELLO,"Checking FM1 protocol...");
  else { phase=Phase::NoResponse;strlcpy(status,"Other MIDI device",sizeof(status)); }
}
void onMidiUnmount(uint8_t index) {
  if(index!=midiIndex)return;
  midiIndex=0xFF;phase=Phase::Offline;txLength=txOffset=rxLength=0;
  strlcpy(status,"FM1 disconnected",sizeof(status));version[0]=0;
}
void feedByte(uint8_t b) {
  if(b==0xF0)rxLength=0;
  if(rxLength<RX_CAP)rx[rxLength++]=b; else {rxLength=0;return;}
  if(b==0xF7 && rxLength){handleFrame(rx,rxLength);rxLength=0;}
}
void onMidiRx(uint8_t index) {
  if(index!=midiIndex || !tuh_midi_mounted(index))return;
  uint8_t packets[64];
  uint32_t n;
  while((n=tuh_midi_packet_read_n(index,packets,sizeof(packets)))){
    for(uint32_t i=0;i+3<n;i+=4){
      const uint8_t cin=packets[i]&0x0F;
      const uint8_t count=cin==0x5?1:(cin==0x6?2:((cin==0x4||cin==0x7)?3:0));
      for(uint8_t j=0;j<count;j++)feedByte(packets[i+1+j]);
    }
  }
}
void poll() {
  if(midiIndex==0xFF)return;
  if(txOffset<txLength && tuh_midi_mounted(midiIndex)){
    uint8_t packet[4]={};
    const size_t remaining=txLength-txOffset;
    const uint8_t count=(uint8_t)(remaining>=3?3:remaining);
    const bool finalPacket = tx[txOffset+count-1] == 0xF7;
    packet[0]=(uint8_t)(finalPacket?(0x04+count):0x04);
    for(uint8_t i=0;i<count;i++)packet[i+1]=tx[txOffset+i];
    if(tuh_midi_packet_write(midiIndex,packet)){
      txOffset+=count;
      tuh_midi_write_flush(midiIndex);
      if(txOffset==txLength)txLength=txOffset=0;
    }
  }
  if((phase==Phase::WaitHello || phase==Phase::WaitInfo) && (int32_t)(millis()-deadline)>=0){
    phase=Phase::NoResponse;
    strlcpy(status,"FM1 linked; no fm1-dock reply",sizeof(status));
  }
}
const char* statusText(){return status;}
const char* firmwareVersion(){return version;}
} // namespace nexus::fm1dock
