#pragma once
#include <stdint.h>

namespace nexus::dock {
void begin(uint8_t midiIndex);
void end(uint8_t midiIndex);
void poll();
void onMidiPackets(uint8_t midiIndex, const uint8_t* packets, uint32_t byteCount);
const char* statusText();
bool helloValid();
uint8_t protocolVersion();
uint8_t abiVersion();
uint8_t moduleCount();
}
