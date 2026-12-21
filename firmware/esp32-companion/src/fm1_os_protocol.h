// SPDX-License-Identifier: GPL-3.0-only
// USB-MIDI range service for the resident FM1 and its Felucca loader.
// Wire reference: fm1-dock 2358f4f, firmware/src/ota.c and loader/ldr_core.c.
#pragma once
#include "fm1_os_image.h"
#include "../../../shared/protocol/fm1dock_sysex.h"

namespace nexus::fm1os::wire {
constexpr uint8_t kQuery[] = {0xf0,0,0x32,0x45,0,0,0,0x40,0x7f,0xf7};
constexpr uint8_t kUpgrade[] = {0xf0,0x22,0x24,0x35,0x7f,0xf7};
constexpr uint32_t kStaged=0xe0000000u, kDone=0xf0000000u, kConflict=0xf2000000u;
constexpr size_t kMaxReply=605; // 527 decoded bytes, 7-bit packing and framing
inline uint32_t read24(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1])<<8 | uint32_t(p[2])<<16;
}
inline uint8_t check(const uint8_t* p, size_t n) {
  uint8_t sum=0;
  while (n--) sum += *p++;
  return uint8_t(~sum);
}

struct Message {
  uint8_t cmd = 0;
  uint32_t address = 0, length = 0;
  char identity[28]{};
};

// One decoder per active connection. Invalid, non-canonical and cross-cable
// traffic cannot authorize a write or advance a stage.
struct Decoder {
  uint8_t buf[39]{};
  size_t used=0;
  bool collecting=false;
  bool finish(Message& m) {
    uint8_t d[34]{};
    if (used!=18 && used!=39) return false;
    size_t n=nexus1::fm1dock::unpack7(buf,used,d,sizeof(d));
    if ((n!=15 && n!=34) || d[0]!=0 || d[1]!=0x59 ||
        read24(d+3)!=n-7 || check(d+6,n-7)!=d[n-1])
      return false;
    m={};
    m.cmd=d[2];
    if (m.cmd==0x11 && n==34) {
      // Both pinned IDs are zero-padded, with no JEDEC extension.
      memcpy(m.identity,d+6,27);
      size_t len=strlen(m.identity);
      if (!len || len>=27) return false;
      for (size_t i=len; i<27; ++i) if (m.identity[i]) return false;
      return true;
    }
    if (m.cmd!=0x30 || n!=15 || d[6]!=0) return false;
    m.address=read24(d+7) | uint32_t(d[10])<<24;
    m.length=read24(d+11);
    return true;
  }
  bool packet(const uint8_t* p, Message& m) {
    if (p[0]<4 || p[0]>7) return false; // CIN 4..7, cable 0
    const unsigned count=p[0]==4 ? 3 : p[0]-4;
    for (unsigned i=1;i<=count;++i) {
      const uint8_t b=p[i];
      if (b>=0xf8) continue;
      if (b==0xf0) { used=0; collecting=true; continue; }
      if (!collecting) continue;
      if (b==0xf7) {
        collecting=false;
        return i==count && p[0]!=4 && finish(m);
      }
      if ((b&128) || used>=sizeof(buf)) { collecting=false; continue; }
      buf[used++]=b;
    }
    if (p[0]!=4) collecting=false;
    return false;
  }
};

inline size_t response(uint32_t addr, const uint8_t* bytes, uint32_t len, uint8_t (&out)[kMaxReply]) {
  if (!bytes || !len || len>512) return 0;
  uint8_t d[527]={0,0x59,0x30};
  d[3]=uint8_t(len+8); d[4]=uint8_t((len+8)>>8);
  for (unsigned i=0;i<4;++i) d[7+i]=uint8_t(addr>>(8*i));
  d[11]=uint8_t(len); d[12]=uint8_t(len>>8);
  memcpy(d+14,bytes,len);
  d[14+len]=check(d+6,8+len);
  out[0]=0xf0;
  const size_t n=nexus1::fm1dock::pack7(d,15+len,out+1,sizeof(out)-2);
  out[1+n]=0xf7;
  return n ? n+2 : 0;
}

// Finish tokens require delivery of the whole staged loader or flash component
// in order. Duplicate reads (including loader CRC retries) are idempotent.
enum class Answer { Bytes, Finish, Conflict, Reject };
struct Ranges {
  uint32_t delivered=0;
  bool writing=false;
  uint32_t total() const { return writing ? kFlashBytes : kLoaderBytes-32; }
  Answer accept(uint32_t addr, uint32_t len) {
    if (addr==kConflict && len==8) return Answer::Conflict;
    if (addr==(writing?kDone:kStaged) && len==8 && delivered==total())
      return Answer::Finish;
    if (!len || len>512 || addr>=kImageBytes || len>kImageBytes-addr) return Answer::Reject;
    const uint32_t start=writing ? kFlashStart : kLoaderStart+32;
    if (addr==start+delivered && len<=total()-delivered) delivered+=len;
    return Answer::Bytes;
  }
};
} // namespace nexus::fm1os::wire
