#include "fm1_stock_write_plan.h"
#include <cassert>
#include <cstring>
#include <iostream>
#include <vector>
using namespace nexus::fm1stock;
static void p16(uint8_t*p,uint16_t v){p[0]=uint8_t(v);p[1]=uint8_t(v>>8);}
static void p32(uint8_t*p,uint32_t v){p[0]=uint8_t(v);p[1]=uint8_t(v>>8);p[2]=uint8_t(v>>16);p[3]=uint8_t(v>>24);}
static std::vector<uint8_t> fixture(bool bad=false,bool overlap=false){
 std::vector<uint8_t>x(0x240);for(uint32_t i=0;i<32;++i)x[0x180+i]=uint8_t(i*7+3);for(uint32_t i=0;i<16;++i)x[0x1c0+i]=uint8_t(i*11+1);
 uint8_t a[0x50]{},b[0x50]{};p16(a,0);p16(a+4,planCrc16(x.data()+0x180,32));p32(a+8,0x180);p32(a+12,32);
 p16(b,100);p16(b+4,planCrc16(x.data()+0x1c0,16));p32(b+8,overlap?0x190:0x1c0);p32(b+12,16);
 planCrypt(a,sizeof(a));planCrypt(b,sizeof(b));memcpy(x.data()+0x40,a,sizeof(a));memcpy(x.data()+0x90,b,sizeof(b));
 uint8_t h[0x40]{};p16(h+8,2);p16(h+2,planCrc16(x.data()+0x40,0xa0));p16(h,planCrc16(h+2,0x3e));planCrypt(h,sizeof(h));memcpy(x.data(),h,sizeof(h));
 if(bad)x[0x185]^=0x40;
 return x;
}
int main(){
 auto good=fixture();WritePlan p;auto read=[&](uint32_t at,uint8_t*out,size_t n){if(uint64_t(at)+n>good.size())return false;memcpy(out,good.data()+at,n);return true;};
 assert(buildWritePlan(read,uint32_t(good.size()),p)&&p.count==2&&!p.destructiveReady);
 auto bad=fixture(true);auto readBad=[&](uint32_t at,uint8_t*out,size_t n){if(uint64_t(at)+n>bad.size())return false;memcpy(out,bad.data()+at,n);return true;};
 assert(!buildWritePlan(readBad,uint32_t(bad.size()),p)&&!strcmp(p.reason,"SECTION DATA CRC FAILED"));
 auto cross=fixture(false,true);auto readCross=[&](uint32_t at,uint8_t*out,size_t n){if(uint64_t(at)+n>cross.size())return false;memcpy(out,cross.data()+at,n);return true;};
 assert(!buildWritePlan(readCross,uint32_t(cross.size()),p)&&!strcmp(p.reason,"OVERLAPPING SECTIONS"));
 std::cout<<"FM1 stock write-plan preflight tests passed\n";
}
