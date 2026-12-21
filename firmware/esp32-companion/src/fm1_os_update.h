// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "fm1_os_image.h"

namespace nexus::fm1os {
enum class Step : uint8_t {
  Idle, Inspect, Identify, Available, Current, Download, Ready, Armed,
  Recheck, Reidentify, Stage, WaitLoader, FindLoader, Write, WaitApp, FindApp,
  Readback, Verified, Error, Unconfirmed
};
struct Port {
  uint8_t root, hub, port;
  bool operator==(Port o) const { return root==o.root && hub==o.hub && port==o.port; }
};

// TinyUSB host task only. All state changes and transmission occur in poll().
void attach(uint8_t index, uint16_t vid, uint16_t pid, Port path);
void detach(uint8_t index);
bool receive(uint8_t index, const uint8_t* packets, uint32_t size);

void poll();
bool ownsMidi();
bool busy();
bool startCheck();
bool download();
bool acknowledgeBackup();
bool confirm();
void close();
Step step();
const char* status();
unsigned progress();
const char* installed();
const char* target();
unsigned synthCount();

// Authenticated release channel. Tests replace only this boundary.
namespace channel {
using Progress = void (*)(unsigned);
const char* latest(Release& release);
const char* fetch(const Release& release, uint8_t*& image, Progress progress);
void releaseImage(uint8_t* image);
}
}

namespace nexus::fm1os {
struct Pending {
  Release release;
  Port port;
  uint32_t signature;
  unsigned count;
};
namespace journal {
  bool save(const Pending& pending);
  bool read(Pending& pending);
  void clear();
}
void setProgressCallback(channel::Progress repaint);
bool resuming();
}
