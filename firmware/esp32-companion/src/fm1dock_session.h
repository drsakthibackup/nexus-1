#pragma once
#include <stdint.h>
#include <stddef.h>
namespace nexus::dock {
struct Module {
  uint8_t index;
  uint8_t state;
  uint8_t kind;
  uint32_t version;
  uint32_t size;
  uint32_t address;
  char name[24];
};
void begin(uint8_t midiIndex, uint32_t settleMs=100);
bool readyForOsCheck(uint8_t midiIndex);
void end(uint8_t midiIndex);
void poll();
void setMonitoring(bool enabled);
void onMidiPackets(uint8_t midiIndex,const uint8_t*packets,uint32_t byteCount);
bool requestList();
bool selectModule(const char*name);
enum class TrialResult:uint8_t { Idle, Running, RamPassed, Installed, Failed, Unknown };
// Transfers one validated ABI-2 .dock image. The first pass is always a RAM
// test (BEGIN/DATA/ABORT); installation requires a second explicit pass ending
// in COMMIT. Full .fwsc firmware packages must never enter this path.
bool startTrial(const uint8_t*data,size_t size,bool install);
bool startModule(const uint8_t*data,size_t size,uint32_t expectedCrc,bool install);
void resetTrialChoice(const char*name);
bool cueDuo(uint8_t engine);
bool trialAllowed();
bool trialActive();
TrialResult trialResult();
uint32_t trialBytes();
uint32_t trialSize();
const char*trialModuleName();
const char*trialStatus();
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
