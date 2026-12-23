#include "fm1dock_session.h"
#include "nexus_trial_asset.h"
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
static unsigned commits=0,aborts=0;
uint32_t millis(){return now;}
bool tuh_midi_mounted(uint8_t index){return mounted&&index==1;}
uint32_t tuh_midi_stream_write(uint8_t index,uint8_t cable,const uint8_t*p,uint32_t n){
 assert(index==1&&cable==0);sent.assign(p,p+n);if(p[4]==0x12)++commits;if(p[4]==0x13)++aborts;return n;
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
static void put32(std::vector<uint8_t>& p,unsigned offset,uint32_t v){
 for(unsigned i=0;i<4;i++)p[offset+i]=static_cast<uint8_t>(v>>(8*i));
}
static void hello(uint8_t active,bool busy=false,uint8_t count=2,uint32_t maxFile=0x44000){
 std::vector<uint8_t> p(68);p[1]=1;p[2]=2;p[3]=count;p[4]=active;p[5]=busy;
 put32(p,16,maxFile);
 reply(1,p);
}
static void info(bool branded=true,uint32_t space=0x20000){
 expect(3);std::vector<uint8_t> p(96);p[1]=1;
 put32(p,16,space);put32(p,20,space);
 const char* ver=branded?"NEXUS OS 0.1":"upstream";
 std::memcpy(p.data()+44,ver,std::strlen(ver));reply(3,p);
}
static void entry(uint8_t index,const char*name,uint8_t kind=1,uint32_t version=0,uint32_t size=0){
 expect(2);std::vector<uint8_t> p(40);p[1]=index;p[3]=kind;
 put32(p,4,version);put32(p,8,size);std::memcpy(p.data()+16,name,std::strlen(name));reply(2,p);
}
static void complete(){entry(0,"SINE",0);entry(1,"KEYS");reply(2,{0,255});if(!trialActive())assert(listComplete());}
static void connect(uint8_t active=0,bool busy=false,bool branded=true){
 begin(1);tick();tick(101);expect(1);hello(active,busy);info(branded);complete();
}
static void preflight(uint8_t active=1,uint32_t space=0x20000){
 tick(101);expect(1);hello(active);info(true,space);complete();
}
static void verifyRam(uint8_t active=1){tick(101);expect(1);hello(active);info();complete();}
static void transferAll(){
 expect(0x10);
 uint8_t decoded[300];Message m{};
 assert(decode(sent.data(),sent.size(),decoded,sizeof(decoded),m)==DecodeResult::Ok);
 assert(m.payload_size==32&&!std::strcmp(reinterpret_cast<char*>(decoded+8),"ENSEMBLE"));
 assert(!trialAllowed()&&!selectModule("SINE")&&!requestList());
 reply(0x10,{0});
 for(unsigned off=0;off<nexus::trial::kSize;off+=256){
  expect(0x11);assert(decode(sent.data(),sent.size(),decoded,sizeof(decoded),m)==DecodeResult::Ok);
  unsigned n=static_cast<unsigned>(nexus::trial::kSize)-off;if(n>256)n=256;
  assert(m.payload_size==n+4&&std::memcmp(decoded+4,nexus::trial::bytes+off,n)==0);
  std::vector<uint8_t> ack(8);put32(ack,4,off);reply(0x11,ack);
 }
 assert(trialBytes()==nexus::trial::kSize);
}
static void ramTest(){
 assert(startTrial(nexus::trial::bytes,nexus::trial::kSize,false));
 preflight();transferAll();expect(0x13);reply(0x13,{0});verifyRam();
 assert(trialResult()==TrialResult::RamPassed&&activeModuleIndex()==1);
}
static void trialTests(){
 setMonitoring(false);
 connect(1);
 assert(trialAllowed());
 assert(!startTrial(nexus::trial::bytes,nexus::trial::kSize,true));
 auto wrong=std::vector<uint8_t>(nexus::trial::bytes,nexus::trial::bytes+nexus::trial::kSize);wrong[100]^=1;
 assert(!startTrial(wrong.data(),wrong.size(),false));
 assert(!startTrial(nexus::trial::bytes,nexus::trial::kSize-1,false));
 // Fresh capacity check blocks BEGIN even when cached capacity was good.
 assert(startTrial(nexus::trial::bytes,nexus::trial::kSize,false));preflight(1,4096);
 assert(trialResult()==TrialResult::Failed&&commits==0);
 connect(1);
 // A wrong chunk acknowledgement must ABORT, never COMMIT.
 assert(startTrial(nexus::trial::bytes,nexus::trial::kSize,false));preflight();
 expect(0x10);reply(0x10,{0});expect(0x11);
 std::vector<uint8_t> invalid(8);put32(invalid,4,256);reply(0x11,invalid);
 expect(0x13);reply(0x13,{0});verifyRam();assert(trialResult()==TrialResult::Failed&&commits==0);
 // Missing DATA acknowledgement recovers with ABORT; no automatic commit.
 assert(startTrial(nexus::trial::bytes,nexus::trial::kSize,false));preflight();reply(0x10,{0});
 expect(0x11);tick(1801);tick();expect(0x13);reply(0x13,{0});verifyRam();
 assert(trialResult()==TrialResult::Failed&&commits==0);
 ramTest();assert(commits==0);
 // A cable reconnect invalidates the test permission.
 end(1);tick();connect(1);assert(!startTrial(nexus::trial::bytes,nexus::trial::kSize,true));
 ramTest();assert(commits==0);
 // Commit is sent once only after an explicitly initiated second transfer.
 assert(startTrial(nexus::trial::bytes,nexus::trial::kSize,true));
 preflight();transferAll();expect(0x12);assert(commits==1);
 tick(30001);assert(trialResult()==TrialResult::Unknown&&commits==1);
 tick(101);expect(1);hello(1);info();complete();assert(commits==1);
 // Another fresh rehearsal may be made only after read-back confirms baseline.
 ramTest();assert(startTrial(nexus::trial::bytes,nexus::trial::kSize,true));
 preflight();transferAll();expect(0x12);assert(commits==2);
 reply(0x12,{0,2,0,0,0,0,0,0});tick(101);expect(1);hello(2,false,3);info();
 entry(0,"SINE",0);entry(1,"KEYS");entry(2,"ENSEMBLE",2,1,11020);reply(2,{0,255});
 assert(trialResult()==TrialResult::Installed&&listedModuleCount()==3&&activeModuleIndex()==2);
 // The host still has capacity for other modules, but duplicate ENSEMBLE is refused.
 assert(trialAllowed()&&!startTrial(nexus::trial::bytes,nexus::trial::kSize,true));
 assert(aborts>=4);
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
 trialTests();
 end(1);tick();connect();assert(!cueDuo(1));
 end(1);tick();begin(1);tick();tick(101);hello(2,false,3);info();
 entry(0,"SINE",0);entry(1,"KEYS");entry(2,"NEXUS DUO",2,1,72908);reply(2,{0,255});
 assert(!cueDuo(2)&&cueDuo(1));expect(0x23);
 assert(decode(sent.data(),sent.size(),buf,sizeof(buf),m)==DecodeResult::Ok);
 assert(m.payload_size==7&&buf[0]=='N'&&buf[1]=='X'&&buf[2]==1&&buf[3]=='P'&&buf[5]==1&&buf[6]==0);
 const auto id=buf[4];assert(!cueDuo(0));reply(0x23,{0});expect(0x23);
 assert(decode(sent.data(),sent.size(),buf,sizeof(buf),m)==DecodeResult::Ok);
 assert(m.payload_size==5&&buf[3]=='T'&&buf[4]==id);reply(0x23,{0});
 assert(!strcmp(switchResult(),"DUO CUE ACCEPTED"));
 assert(cueDuo(0));reply(0x23,{1});assert(!strcmp(switchResult(),"CHECK DUO / TRY SEL"));
 puts("NEXUS OS session and SD module deployment tests passed");
}
