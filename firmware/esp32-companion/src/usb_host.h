#pragma once
#include <Arduino.h>
namespace nexus::usb {
enum class State : uint8_t { Waiting, Starting, HostReady, DeviceFound, MidiFound, MassStorageFound, Fm1RomFound, Fm1Found, Error };
void begin();
bool requestHost();
void poll();
State state();
const char* statusText();
const char* deviceName();
uint16_t vendorId();
uint16_t productId();
bool fm1Connected();
bool fm1Detected();
bool midiConnected();
uint32_t midiRxEventCount();
void midiLastMessage(char* out, uint8_t capacity);
void onUsbDeviceMount();
void onMidiMount(uint8_t index, uint8_t deviceAddress);
void onMidiUnmount(uint8_t index);
void onMscMount(uint8_t deviceAddress);
void onMscUnmount(uint8_t deviceAddress);
}
