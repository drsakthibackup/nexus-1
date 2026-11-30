#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>
#include "fm1dock_sysex.h"

int main() {
  using namespace nexus1::fm1dock;
  const uint8_t sample[] = {0x00, 0x7F, 0x80, 0xFF, 0x11, 0x22, 0x33};
  uint8_t frame[128]{};
  uint8_t decoded[32]{};
  Message message{};

  const size_t frame_size = encode(0x01, 0x35, sample, sizeof(sample), frame, sizeof(frame));
  assert(frame_size > 0);
  assert(frame[0] == 0xF0 && frame[frame_size - 1] == 0xF7);

  const auto result = decode(frame, frame_size, decoded, sizeof(decoded), message);
  assert(result == DecodeResult::Ok);
  assert(message.command == 0x01);
  assert(message.sequence == 0x35);
  assert(message.payload_size == sizeof(sample));
  for (size_t i = 0; i < sizeof(sample); ++i) assert(decoded[i] == sample[i]);

  frame[frame_size - 2] ^= 0x01;
  assert(decode(frame, frame_size, decoded, sizeof(decoded), message) == DecodeResult::BadCrc);

  std::puts("NEXUS-1 fm1-dock SysEx framing tests passed");
  return 0;
}
