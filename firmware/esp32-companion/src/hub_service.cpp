#include "hub_service.h"

#include <Arduino.h>
#include <SD_MMC.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

namespace nexus {
namespace hub {
namespace {
constexpr char kCatalogueUrl[] = "https://mutant.cloud/catalog.json";
constexpr char kCacheDir[] = "/NEXUS/HUB";
constexpr char kCachePath[] = "/NEXUS/HUB/catalog.json";
constexpr char kTempPath[] = "/NEXUS/HUB/catalog.tmp";
constexpr char kEtagPath[] = "/NEXUS/HUB/catalog.etag";
constexpr size_t kMaxBytes = 512 * 1024;
}

void FirmwareHubService::begin(bool sdReady) {
  sdReady_ = sdReady;
  if (!mutex_) mutex_ = xSemaphoreCreateMutex();
  if (!mutex_) {
    state_ = HubState::Failed;
    status_ = "Hub memory init failed";
    return;
  }
  if (sdReady_) {
    xSemaphoreTake(mutex_, portMAX_DELAY);
    loadCacheLocked();
    xSemaphoreGive(mutex_);
  }
}

bool FirmwareHubService::loadCacheLocked() {
  if (!sdReady_) return false;
  File file = SD_MMC.open(kCachePath, FILE_READ);
  if (!file) return false;
  const size_t size = file.size();
  if (!size || size > kMaxBytes) {
    file.close();
    status_ = "Cached catalogue has invalid size";
    return false;
  }
  String json;
  json.reserve(size + 1);
  while (file.available()) json += static_cast<char>(file.read());
  file.close();
  String error;
  Catalogue parsed;
  if (!parseCatalogueJson(json, parsed, error)) {
    status_ = "Cache rejected: " + error;
    return false;
  }
  catalogue_ = parsed;
  hasCache_ = true;
  state_ = HubState::Cached;
  status_ = "SD cache: " + String(catalogue_.firmwares.size()) + " entries";
  return true;
}

bool FirmwareHubService::loadEtag(String& etag) const {
  File file = SD_MMC.open(kEtagPath, FILE_READ);
  if (!file) return false;
  etag = file.readString();
  file.close();
  etag.trim();
  return !etag.isEmpty();
}

bool FirmwareHubService::saveCache(const String& json, const String& etag) {
  if (!sdReady_) return false;
  if (!SD_MMC.exists("/NEXUS")) SD_MMC.mkdir("/NEXUS");
  if (!SD_MMC.exists(kCacheDir)) SD_MMC.mkdir(kCacheDir);
  File tmp = SD_MMC.open(kTempPath, FILE_WRITE);
  if (!tmp) return false;
  const size_t written = tmp.write(reinterpret_cast<const uint8_t*>(json.c_str()), json.length());
  tmp.flush();
  tmp.close();
  if (written != json.length()) {
    SD_MMC.remove(kTempPath);
    return false;
  }
  if (SD_MMC.exists(kCachePath)) SD_MMC.remove(kCachePath);
  if (!SD_MMC.rename(kTempPath, kCachePath)) {
    SD_MMC.remove(kTempPath);
    return false;
  }
  File tag = SD_MMC.open(kEtagPath, FILE_WRITE);
  if (tag) {
    tag.print(etag);
    tag.flush();
    tag.close();
  }
  return true;
}

bool FirmwareHubService::refresh(bool wifiConnected) {
  if (!wifiConnected) {
    status_ = "Connect Wi-Fi before refreshing";
    return false;
  }
  if (!sdReady_) {
    status_ = "SD card required for catalogue cache";
    return false;
  }
  if (taskRunning_) return false;
  taskRunning_ = true;
  state_ = HubState::Fetching;
  status_ = "Connecting to Firmware Hub...";
  BaseType_t ok = xTaskCreatePinnedToCore(taskEntry, "nexus_hub", 8192, this, 1, nullptr, 0);
  if (ok != pdPASS) {
    taskRunning_ = false;
    state_ = hasCache_ ? HubState::Cached : HubState::Failed;
    status_ = "Could not start Hub task";
    return false;
  }
  return true;
}

void FirmwareHubService::taskEntry(void* arg) {
  auto* self = static_cast<FirmwareHubService*>(arg);
  self->fetchTask();
  self->taskRunning_ = false;
  vTaskDelete(nullptr);
}

void FirmwareHubService::fetchTask() {
  String etag;
  loadEtag(etag);
  WiFiClientSecure client;
  client.useBuiltinCACertBundle();
  HTTPClient http;
  http.setConnectTimeout(12000);
  http.setTimeout(15000);
  if (!http.begin(client, kCatalogueUrl)) {
    state_ = hasCache_ ? HubState::Cached : HubState::Failed;
    status_ = "Could not start HTTPS request";
    return;
  }
  http.addHeader("Accept", "application/json");
  const char* responseHeaders[] = {"ETag"};
  http.collectHeaders(responseHeaders, 1);
  if (!etag.isEmpty()) http.addHeader("If-None-Match", etag);
  const int code = http.GET();
  if (code == HTTP_CODE_NOT_MODIFIED) {
    http.end();
    state_ = hasCache_ ? HubState::Ready : HubState::Failed;
    status_ = hasCache_ ? "Online: catalogue unchanged" : "Server says unchanged, but no cache";
    return;
  }
  if (code != HTTP_CODE_OK) {
    http.end();
    state_ = hasCache_ ? HubState::Cached : HubState::Failed;
    status_ = "HTTPS request failed: " + String(code);
    return;
  }
  const int length = http.getSize();
  if (length > static_cast<int>(kMaxBytes)) {
    http.end();
    state_ = hasCache_ ? HubState::Cached : HubState::Failed;
    status_ = "Catalogue exceeds size limit";
    return;
  }
  String json = http.getString();
  String newEtag = http.header("ETag");
  http.end();
  if (json.isEmpty() || json.length() > kMaxBytes) {
    state_ = hasCache_ ? HubState::Cached : HubState::Failed;
    status_ = "Empty or oversized catalogue response";
    return;
  }
  Catalogue parsed;
  String error;
  if (!parseCatalogueJson(json, parsed, error)) {
    state_ = hasCache_ ? HubState::Cached : HubState::Failed;
    status_ = "Catalogue rejected: " + error;
    return;
  }
  if (!saveCache(json, newEtag)) {
    state_ = hasCache_ ? HubState::Cached : HubState::Failed;
    status_ = "Parsed online, but SD cache write failed";
    return;
  }
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  catalogue_ = parsed;
  hasCache_ = true;
  state_ = HubState::Ready;
  status_ = "Online catalogue: " + String(catalogue_.firmwares.size()) + " entries";
  if (mutex_) xSemaphoreGive(mutex_);
}

HubState FirmwareHubService::state() const { return state_; }
String FirmwareHubService::status() const { return status_; }
uint16_t FirmwareHubService::entryCount() const {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  const uint16_t count = static_cast<uint16_t>(catalogue_.firmwares.size());
  if (mutex_) xSemaphoreGive(mutex_);
  return count;
}
bool FirmwareHubService::entryAt(uint16_t index, FirmwareEntry& out) const {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  const bool valid = index < catalogue_.firmwares.size();
  if (valid) out = catalogue_.firmwares[index];
  if (mutex_) xSemaphoreGive(mutex_);
  return valid;
}
bool FirmwareHubService::hasCache() const { return hasCache_; }

}  // namespace hub
}  // namespace nexus
