// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace nexus::fm1stock {
constexpr uint8_t kMaxWriteRegions=8;
struct WriteRegion { uint16_t type=0,expectedCrc=0; uint32_t address=0,length=0; };
struct WritePlan {
 WriteRegion regions[kMaxWriteRegions]{};
 uint8_t count=0; uint32_t logicalSize=0; bool destructiveReady=false;
 const char* reason="NOT CHECKED";
};
inline uint16_t planLe16(const uint8_t*p){return uint16_t(p[0])|(uint16_t(p[1])<<8);}
inline uint32_t planLe32(const uint8_t*p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
inline uint16_t planCrc16(const uint8_t*p,size_t n,uint16_t crc=0){
 while(n--){crc^=uint16_t(*p++)<<8;for(uint8_t b=0;b<8;++b)crc=(crc&0x8000)?uint16_t((crc<<1)^0x1021):uint16_t(crc<<1);}return crc;
}
inline void planCrypt(uint8_t*p,size_t n){
 uint16_t key=0xffff;for(size_t i=0;i<n;++i){p[i]^=uint8_t(key);key=uint16_t(key<<1)^((key&0x8000)?0x1021:0);}
}
template<class Reader> bool buildWritePlan(Reader&&read,uint32_t logicalSize,WritePlan&plan){
 plan=WritePlan{};plan.logicalSize=logicalSize;uint8_t header[0x40]{};
 if(logicalSize<sizeof(header)||!read(0,header,sizeof(header))){plan.reason="HEADER READ FAILED";return false;}
 planCrypt(header,sizeof(header));const uint16_t count=planLe16(header+8);
 if(planCrc16(header+2,sizeof(header)-2)!=planLe16(header)||!count||count>kMaxWriteRegions){plan.reason="INVALID INSTALL HEADER";return false;}
 const uint32_t tableBytes=uint32_t(count)*0x50u;
 if(logicalSize<sizeof(header)+tableBytes){plan.reason="TRUNCATED SECTION TABLE";return false;}
 uint8_t rawTable[kMaxWriteRegions*0x50]{};
 if(!read(sizeof(header),rawTable,tableBytes)||planCrc16(rawTable,tableBytes)!=planLe16(header+2)){plan.reason="SECTION TABLE CRC FAILED";return false;}
 for(uint16_t i=0;i<count;++i){
  uint8_t entry[0x50];memcpy(entry,rawTable+i*sizeof(entry),sizeof(entry));planCrypt(entry,sizeof(entry));
  WriteRegion r{planLe16(entry),planLe16(entry+4),planLe32(entry+8),planLe32(entry+12)};
  if((r.type!=0&&r.type!=100)||!r.length||r.address>logicalSize||r.length>logicalSize-r.address){plan.reason="UNSAFE SECTION RANGE";return false;}
  for(uint16_t j=0;j<i;++j){const auto&o=plan.regions[j];const uint64_t a0=r.address,a1=a0+r.length,b0=o.address,b1=b0+o.length;if(a0<b1&&b0<a1){plan.reason="OVERLAPPING SECTIONS";return false;}}
  uint8_t chunk[512];uint32_t at=r.address,left=r.length;uint16_t crc=0;
  while(left){const size_t n=left<sizeof(chunk)?left:sizeof(chunk);if(!read(at,chunk,n)){plan.reason="SECTION READ FAILED";return false;}crc=planCrc16(chunk,n,crc);at+=uint32_t(n);left-=uint32_t(n);}
  if(crc!=r.expectedCrc){plan.reason="SECTION DATA CRC FAILED";return false;}plan.regions[i]=r;
 }
 plan.count=uint8_t(count);plan.destructiveReady=false;plan.reason="PREFLIGHT VERIFIED; WRITE LOCKED";return true;
}
} // namespace nexus::fm1stock
