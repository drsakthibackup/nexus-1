#pragma once

#include <Arduino.h>
#include "hub_catalog.h"

namespace nexus {
namespace hub {

enum class HubState : uint8_t { Empty, Cached, Fetching, Ready, Failed };

class FirmwareHubService {
 public:
  void begin(bool sdReady);
  bool refresh(bool wifiConnected);
  HubState state() const;
  String status() const;
  uint16_t entryCount() const;
  bool entryAt(uint16_t index, FirmwareEntry& out) const;
  bool hasCache() const;
  void scanLocalFiles();
  uint16_t localEntryCount() const;
  bool localEntryAt(uint16_t index, FirmwareEntry& out) const;

 private:
  static void taskEntry(void* arg);
  void fetchTask();
  bool loadCacheLocked();
  void setStateStatus(HubState state, const String& status);
  bool saveCache(const String& json, const String& etag);
  bool loadEtag(String& etag) const;

  mutable SemaphoreHandle_t mutex_ = nullptr;
  Catalogue catalogue_;
  std::vector<FirmwareEntry> localFirmwares_;
  HubState state_ = HubState::Empty;
  String status_ = "Open Firmware Hub to initialise";
  bool sdReady_ = false;
  bool hasCache_ = false;
  bool taskRunning_ = false;
};

}  // namespace hub
}  // namespace nexus
