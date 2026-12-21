#pragma once
#include <stdint.h>
namespace nexus::dock {
struct Module {
  uint8_t index;
  uint8_t state;
  uint8_t kind;
  uint32_t version;
  uint32_t size;
  char name[24];
};
void begin(uint8_t midiIndex);
void end(uint8_t midiIndex);
void poll();
void setMonitoring(bool enabled);
void onMidiPackets(uint8_t midiIndex,const uint8_t*packets,uint32_t byteCount);
bool requestList();
bool selectModule(const char*name);
const char*statusText();
const char*switchResult();
bool helloValid();
bool infoValid();
bool listComplete();
uint8_t protocolVersion();
uint8_t abiVersion();
uint8_t moduleCount();
uint8_t activeModuleIndex();
uint8_t listedModuleCount();
bool moduleAt(uint8_t position,Module&out);
const char*boardName();
const char*firmwareVersion();
const char*firmwareBuild();
const char*modelName();
uint32_t flashIdValue();
uint32_t flashFreeBytes();
uint32_t flashLargestFreeBlock();
}
