#pragma once
#include <Arduino.h>

namespace nexus::fm1rom {

enum class Stage : uint8_t {
  Detached,
  RomReady,
  Uploading,
  Starting,
  ReadingKey,
  ReadingFlash,
  LoaderReady,
  Error
};

void attach(uint8_t deviceAddress);
void detach(uint8_t deviceAddress);
bool startLoader();
void poll();

Stage stage();
const char* statusText();
uint8_t progress();
bool loaderReady();
uint16_t chipKey();
uint32_t flashId();

} // namespace nexus::fm1rom
