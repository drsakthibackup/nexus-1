#pragma once
#include <Arduino.h>
namespace nexus::usb {
enum class State : uint8_t { Waiting, Starting, HostReady, DeviceFound, MidiFound, Fm1Found, BootloaderFound, Error };
void begin();
void poll();
State state();
const char* statusText();
const char* deviceName();
bool fm1Connected();
bool bootloaderConnected();
bool bootloaderStorageInterfaceFound();
bool bootloaderBulkEndpointsFound();
bool midiConnected();
void onUsbDeviceMount(uint8_t deviceAddress);
void onUsbDeviceUnmount(uint8_t deviceAddress);
void onMidiMount(uint8_t index, uint8_t deviceAddress);
void onMidiUnmount(uint8_t index);
}
