#pragma once
#include <cstdint>
bool tuh_midi_mounted(uint8_t);
uint32_t tuh_midi_stream_write(uint8_t,uint8_t,const uint8_t*,uint32_t);
uint32_t tuh_midi_write_flush(uint8_t);
