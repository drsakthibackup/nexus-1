#include "fm1dock_session.h"
#include "fm1dock_sysex.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
using namespace nexus::dock;
using namespace nexus1::fm1dock;
static uint32_t now=0;
static bool mounted=true;
static std::vector<uint8_t> sent;
uint32_t millis(){return now;}
bool tuh_midi_mounted(uint8_t index){return mounted&&index==1;}
uint32_t tuh_midi_stream_write(uint8_t index,uint8_t cable,const uint8_t*p,uint32_t n){
 assert(index==1&&cable==0);sent.assign(p,p+n);return n;
}
uint32_t tuh_midi_write_flush(uint8_t){return 0;}
static void tick(uint32_t ms=0){now+=ms;poll();}
static void expect(uint8_t command){assert(sent.size()>=7&&sent[4]==command);}
static void reply(uint8_t command,const std::vector<uint8_t>&payload){
 uint8_t frame[160]{};const size_t n=encode(command|0x40,sent[5],payload.data(),payload.size(),frame,sizeof(frame));
 assert(n);std::vector<uint8_t> packets;
 for(size_t i=0;i<n;){
  const size_t left=n-i;const size_t k=left>3?3:left;
  packets.push_back(left>3?4:static_cast<uint8_t>(4+k));
  for(size_t j=0;j<3;j++)packets.push_back(j<k?frame[i+j]:0);
  i+=k;
 }
 onMidiPackets(1,packets.data(),packets.size());tick();
}
static void hello(uint8_t active,bool busy=false){
 std::vector<uint8_t> p(68);p[1]=1;p[2]=2;p[3]=2;p[4]=active;p[5]=busy;
 reply(1,p);
}
static void info(bool branded=true){
 expect(3);std::vector<uint8_t> p(96);p[1]=1;
 const char* ver=branded?"NEXUS OS 0.1":"upstream";
 std::memcpy(p.data()+44,ver,std::strlen(ver));reply(3,p);
}
static void entry(uint8_t index,const char*name,uint8_t kind=1){
 expect(2);std::vector<uint8_t> p(40);p[1]=index;p[3]=kind;
 std::memcpy(p.data()+16,name,std::strlen(name));reply(2,p);
}
static void complete(){entry(0,"SINE",0);entry(1,"KEYS");reply(2,{0,255});assert(listComplete());}
static void connect(uint8_t active=0,bool busy=false,bool branded=true){
 begin(1);tick();tick(101);expect(1);hello(active,busy);info(branded);complete();
}
int main(){
 connect();assert(activeModuleIndex()==0&&listedModuleCount()==2);
 assert(selectModule("KEYS"));expect(0x22);
 uint8_t buf[96];Message m{};
 assert(decode(sent.data(),sent.size(),buf,sizeof(buf),m)==DecodeResult::Ok);
 assert(m.payload_size==24&&!std::strcmp(reinterpret_cast<char*>(buf),"KEYS"));
 assert(activeModuleIndex()==0);
 reply(0x22,{0,1});assert(!listComplete());tick(101);expect(1);hello(1);info();complete();
 assert(activeModuleIndex()==1&&!std::strcmp(switchResult(),"SWAP CONFIRMED"));
 // Built-in SINE is a normal SELECT on branded resident host.
 assert(selectModule("SINE"));expect(0x22);reply(0x22,{0,0});
 tick(101);hello(0);info();complete();assert(!std::strcmp(switchResult(),"SWAP CONFIRMED"));
 // A successful acknowledgement with fallback to SINE is not a success.
 assert(selectModule("KEYS"));reply(0x22,{0,0});tick(101);hello(0);info();complete();
 assert(!std::strcmp(switchResult(),"SWAP NOT CONFIRMED"));
 // User changes synth on FM1 HOME; periodic HELLO detects actual active slot.
 setMonitoring(true);tick(1201);expect(1);hello(1);
 assert(activeModuleIndex()==1&&!std::strcmp(switchResult(),"CHANGED ON FM1"));
 // Busy FM1 and wrong names cannot send SELECT.
 tick(1201);hello(1,true);assert(!selectModule("SINE"));
 tick(1201);hello(1);assert(!selectModule("MISSING"));
 // Lost SELECT reply triggers read-back, but is never reported confirmed.
 assert(selectModule("SINE"));expect(0x22);tick(1801);tick(101);expect(1);hello(0);info();complete();
 assert(!std::strcmp(switchResult(),"SWAP NOT CONFIRMED"));
 // Duplicate slots are rejected and manual refresh recovers.
 assert(requestList());tick(101);hello(0);info();entry(0,"SINE",0);entry(0,"SINE",0);
 assert(!listComplete()&&!selectModule("SINE"));assert(requestList());
 tick(101);hello(0);info();complete();
 // Missing terminator invalidates partial list and permits refresh.
 assert(requestList());tick(101);hello(0);info();entry(0,"SINE",0);tick(1801);
 assert(!listComplete()&&requestList());
 // Disconnect clears identity, list and pending selections.
 end(1);tick();assert(!helloValid()&&!infoValid()&&!listComplete()&&!selectModule("KEYS"));
 connect(1,false,false);assert(selectModule("SINE"));expect(0x21);
 reply(0x21,{0,0});tick(101);hello(0);info(false);complete();
 assert(!std::strcmp(switchResult(),"SWAP CONFIRMED"));
 puts("NEXUS OS session tests passed");
}
