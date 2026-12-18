#pragma once

#include <Arduino.h>
#include "hub_catalog.h"

namespace nexus {
namespace hub {

enum class HubState : uint8_t { Empty, Cached, Fetching, Downloading, Ready, Failed };

class FirmwareHubService {
 public:
  void begin(bool sdReady);
  bool refresh(bool wifiConnected);
  bool download(const FirmwareEntry& entry);
  HubState state() const;
  String status() const;
  uint16_t entryCount() const;
  bool entryAt(uint16_t index, FirmwareEntry& out) const;
  bool hasCache() const;
  bool busy() const;

 private:
  static void taskEntry(void* arg);
  static void downloadTaskEntry(void* arg);
  void downloadTask();
  void fetchTask();
  bool loadCacheLocked();
  void setStateStatus(HubState state, const String& status);
  bool promoteCache(const String& etag);
  bool loadEtag(String& etag) const;

  mutable SemaphoreHandle_t mutex_ = nullptr;
  Catalogue catalogue_; // temporary parser result; SD index is authoritative
  uint16_t entryCount_ = 0;
  HubState state_ = HubState::Empty;
  String status_ = "Open Firmware Hub to initialise";
  bool sdReady_ = false;
  bool hasCache_ = false;
  bool taskRunning_ = false;
  FirmwareEntry downloadEntry_;
};

}  // namespace hub
}  // namespace nexus
