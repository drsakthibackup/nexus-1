#include "fm1_os_protocol.h"
#include <array>
#include <cassert>
#include <cstring>
#include <vector>

using namespace nexus::fm1os::wire;

static std::vector<std::array<uint8_t,4>> packets(const uint8_t* frame, size_t size) {
  std::vector<std::array<uint8_t,4>> out;
  size_t at=0;
  while (at<size) {
    const size_t left=size-at;
    const size_t count=left>3?3:left;
    std::array<uint8_t,4> p{};
    p[0]=(at+count==size)?static_cast<uint8_t>(4+count):4;
    for (size_t i=0;i<count;++i) p[i+1]=frame[at+i];
    out.push_back(p); at+=count;
  }
  return out;
}

int main() {
  uint8_t responseFrame[605]{};
  uint8_t identity[34]{};
  identity[1]=0x59; identity[2]=0x11; identity[3]=27;
  std::memcpy(identity+6,"FM-1_921",8);
  identity[33]=check(identity+6,27);
  const size_t packed=nexus1::fm1dock::pack7(identity,sizeof(identity),responseFrame+1,sizeof(responseFrame)-2);
  responseFrame[0]=0xf0; responseFrame[packed+1]=0xf7;
  Decoder decoder; Message message{};
  for (const auto& packet:packets(responseFrame,packed+2))
    assert(!decoder.packet(packet.data(),message) || message.cmd==0x11);
  assert(message.cmd==0x11);
  assert(std::strcmp(message.identity,"FM-1_921")==0);

  uint8_t bytes[512]; for (unsigned i=0;i<sizeof(bytes);++i) bytes[i]=uint8_t(i);
  const size_t n=response(0x4000,bytes,sizeof(bytes),responseFrame);
  assert(n>0 && responseFrame[0]==0xf0 && responseFrame[n-1]==0xf7);
  return 0;
}
