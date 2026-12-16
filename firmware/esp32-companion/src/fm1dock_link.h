#pragma once
#include <stdint.h>
namespace nexus::fm1dock {
void onMidiMount(uint8_t index);
void onMidiUnmount(uint8_t index);
void onMidiRx(uint8_t index);
void poll();
const char* statusText();
const char* firmwareVersion();
}
