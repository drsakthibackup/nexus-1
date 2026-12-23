// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <Arduino.h>

namespace nexus::fm1install {
enum class Stage : uint8_t {
  Idle, Checking, IdentifyApp, Verifying, WaitLoader, IdentifyLoader,
  Writing, WaitApp, IdentifyResult, Complete, Error
};
struct Port {
  uint8_t root=0, hub=0, port=0;
  bool operator==(const Port& other) const {
    return root==other.root && hub==other.hub && port==other.port;
  }
};

void attach(uint8_t index, uint16_t vid, uint16_t pid, Port path);
void candidate(uint8_t index, bool isFm1);
void detach(uint8_t index);
// Called by USB host when the known FM1 ROM mass-storage interface mounts/unmounts.
void romBootloader(bool present);
bool receive(uint8_t index, const uint8_t* packets, uint32_t size);
void poll();

// Revalidates the SD package before touching the FM1. The selected package
// remains on SD and is served directly to the stock updater in 512-byte reads.
bool start(const char* path);
void close();
bool ownsMidi();
bool busy();
Stage stage();
const char* status();
unsigned progress();
const char* installedIdentity();
}
