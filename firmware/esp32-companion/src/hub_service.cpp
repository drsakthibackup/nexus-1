#include "hub_service.h"

#include <Arduino.h>
#include <SD_MMC.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <mbedtls/sha256.h>
#include <ctype.h>

namespace nexus {
namespace hub {
namespace {
constexpr char kCatalogueUrl[] = "https://mutant.cloud/catalog.json";
constexpr char kCacheDir[] = "/NEXUS/HUB";
constexpr char kCachePath[] = "/NEXUS/HUB/catalog.json";
constexpr char kTempPath[] = "/NEXUS/HUB/catalog.tmp";
constexpr char kBackupPath[] = "/NEXUS/HUB/catalog.bak";
constexpr char kEtagPath[] = "/NEXUS/HUB/catalog.etag";
constexpr size_t kMaxBytes = 4 * 1024 * 1024;
}

void FirmwareHubService::setStateStatus(HubState state, const String& status) {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  state_ = state;
  status_ = status;
  if (mutex_) xSemaphoreGive(mutex_);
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

  // A power loss can occur after the previous cache is renamed to .bak but
  // before the new temporary file is promoted. Recover that last-known-good
  // copy before attempting to read the primary cache.
  if (!SD_MMC.exists(kCachePath) && SD_MMC.exists(kBackupPath)) {
    SD_MMC.rename(kBackupPath, kCachePath);
  }

  auto readAndParse = [&](const char* path, Catalogue& parsed, String& error) -> bool {
    File file = SD_MMC.open(path, FILE_READ);
    if (!file) return false;
    const size_t size = file.size();
    if (!size || size > kMaxBytes) {
      file.close();
      error = "Cached catalogue has invalid size";
      return false;
    }
    String json;
    json.reserve(size + 1);
    while (file.available()) json += static_cast<char>(file.read());
    file.close();
    return parseCatalogueJson(json, parsed, error);
  };

  String error;
  Catalogue parsed;
  bool loaded = readAndParse(kCachePath, parsed, error);
  if (!loaded && SD_MMC.exists(kBackupPath)) {
    // The primary file may have been truncated or corrupted during a write.
    // Retain the backup until it has itself passed full catalogue validation.
    String backupError;
    Catalogue backup;
    if (readAndParse(kBackupPath, backup, backupError)) {
      if (SD_MMC.exists(kCachePath)) SD_MMC.remove(kCachePath);
      if (SD_MMC.rename(kBackupPath, kCachePath)) {
        parsed = backup;
        loaded = true;
        error = "";
      } else {
        error = "Backup is valid but could not be restored";
      }
    } else if (error.isEmpty()) {
      error = backupError;
    }
  }

  if (!loaded) {
    if (!error.isEmpty()) status_ = "Cache rejected: " + error;
    return false;
  }

  // A validated primary cache supersedes any leftover backup.
  if (SD_MMC.exists(kBackupPath)) SD_MMC.remove(kBackupPath);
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
  // Preserve the last known-good cache until the new file is in place.
  const bool hadOld = SD_MMC.exists(kCachePath);
  if (SD_MMC.exists(kBackupPath)) SD_MMC.remove(kBackupPath);
  if (hadOld && !SD_MMC.rename(kCachePath, kBackupPath)) {
    SD_MMC.remove(kTempPath);
    return false;
  }
  if (!SD_MMC.rename(kTempPath, kCachePath)) {
    if (hadOld) SD_MMC.rename(kBackupPath, kCachePath);
    SD_MMC.remove(kTempPath);
    return false;
  }
  if (hadOld) SD_MMC.remove(kBackupPath);
  // If the new ETag cannot be stored, discard any old validator. The next
  // refresh will fetch the full catalogue instead of risking a stale 304.
  if (SD_MMC.exists(kEtagPath)) SD_MMC.remove(kEtagPath);
  if (!etag.isEmpty()) {
    File tag = SD_MMC.open(kEtagPath, FILE_WRITE);
    if (tag) {
      const size_t tagWritten = tag.write(reinterpret_cast<const uint8_t*>(etag.c_str()), etag.length());
      tag.flush();
      tag.close();
      if (tagWritten != etag.length()) SD_MMC.remove(kEtagPath);
    }
  }
  return true;
}

bool FirmwareHubService::refresh(bool wifiConnected) {
  if (!wifiConnected) {
    setStateStatus(state(), "Connect Wi-Fi before refreshing");
    return false;
  }
  if (!sdReady_) {
    setStateStatus(state(), "SD card required for catalogue cache");
    return false;
  }
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  if (taskRunning_) {
    if (mutex_) xSemaphoreGive(mutex_);
    return false;
  }
  taskRunning_ = true;
  const HubState previous = hasCache_ ? HubState::Cached : HubState::Empty;
  state_ = HubState::Fetching;
  status_ = "Connecting to Firmware Hub...";
  if (mutex_) xSemaphoreGive(mutex_);
  const BaseType_t ok = xTaskCreatePinnedToCore(taskEntry, "nexus_hub", 20480, this, 1, nullptr, 0);
  if (ok != pdPASS) {
    if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
    taskRunning_ = false;
    state_ = previous == HubState::Empty ? HubState::Failed : previous;
    status_ = "Could not start Hub task";
    if (mutex_) xSemaphoreGive(mutex_);
    return false;
  }
  return true;
}

void FirmwareHubService::taskEntry(void* arg) {
  auto* self = static_cast<FirmwareHubService*>(arg);
  self->fetchTask();
  if (self->mutex_) xSemaphoreTake(self->mutex_, portMAX_DELAY);
  self->taskRunning_ = false;
  if (self->mutex_) xSemaphoreGive(self->mutex_);
  vTaskDelete(nullptr);
}

void FirmwareHubService::fetchTask() {
  String etag;
  loadEtag(etag);
  WiFiClientSecure client;
  client.useBuiltinCACertBundle();
  HTTPClient http;
  http.setConnectTimeout(10000);
  http.setTimeout(10000);
  http.setReuse(false);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, kCatalogueUrl)) {
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed, "Could not start HTTPS request");
    return;
  }
  http.addHeader("Accept", "application/json");
  http.addHeader("User-Agent", "NEXUS-1-FirmwareHub/0.3.5 (ESP32-S3)");
  const char* responseHeaders[] = {"ETag"};
  http.collectHeaders(responseHeaders, 1);
  if (!etag.isEmpty()) http.addHeader("If-None-Match", etag);
  const int code = http.GET();
  if (code == HTTP_CODE_NOT_MODIFIED) {
    http.end();
    setStateStatus(hasCache() ? HubState::Ready : HubState::Failed,
                   hasCache() ? "Online: catalogue unchanged" : "Server says unchanged, but no cache");
    return;
  }
  if (code != HTTP_CODE_OK) {
    http.end();
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed, "HTTPS request failed: " + String(code));
    return;
  }
  const int length = http.getSize();
  if (length > static_cast<int>(kMaxBytes)) {
    http.end();
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed, "Catalogue exceeds size limit");
    return;
  }
  String json;
  json.reserve(length > 0 ? static_cast<size_t>(length) + 1 : 4096);
  WiFiClient* stream = http.getStreamPtr();
  uint8_t chunk[512];
  bool oversized = false;
  uint32_t lastDataAt = millis();
  const uint32_t fetchStartedAt = lastDataAt;
  while (http.connected() || (stream && stream->available())) {
    if (millis() - fetchStartedAt > 30000) break;
    if (!stream) break;
    const int available = stream->available();
    if (available > 0) {
      const size_t want = static_cast<size_t>(min(available, static_cast<int>(sizeof(chunk))));
      const size_t got = stream->readBytes(chunk, want);
      if (json.length() + got > kMaxBytes) {
        oversized = true;
        break;
      }
      json.concat(reinterpret_cast<const char*>(chunk), got);
      lastDataAt = millis();
    } else {
      if (millis() - lastDataAt > 10000) break;
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
  String newEtag = http.header("ETag");
  http.end();
  if (oversized || json.isEmpty() || (length >= 0 && json.length() != static_cast<size_t>(length))) {
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed,
                   oversized ? "Catalogue exceeds size limit" : "Incomplete catalogue response");
    return;
  }
  Catalogue parsed;
  String error;
  if (!parseCatalogueJson(json, parsed, error)) {
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed, "Catalogue rejected: " + error);
    return;
  }
  if (!saveCache(json, newEtag)) {
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed, "Parsed online, but SD cache write failed");
    return;
  }
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  catalogue_ = parsed;
  hasCache_ = true;
  state_ = HubState::Ready;
  status_ = "Online catalogue: " + String(catalogue_.firmwares.size()) + " entries";
  if (mutex_) xSemaphoreGive(mutex_);
}


bool FirmwareHubService::download(const FirmwareEntry& entry) {
  if (!sdReady_) { setStateStatus(state(), "SD card required to save firmware"); return false; }
  if (WiFi.status() != WL_CONNECTED) { setStateStatus(state(), "Connect Wi-Fi before downloading"); return false; }
  bool safeName = !entry.fileName.isEmpty() && entry.fileName.length() <= 96;
  for (size_t i = 0; safeName && i < entry.fileName.length(); ++i) {
    const char c = entry.fileName[i];
    safeName = (isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-');
  }
  String expectedHash = entry.sha256;
  expectedHash.toLowerCase();
  bool validHash = expectedHash.length() == 64;
  for (size_t i = 0; validHash && i < expectedHash.length(); ++i) {
    const char c = expectedHash[i];
    validHash = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
  }
  if (entry.packageUrl.isEmpty() || !entry.packageUrl.startsWith("https://") ||
      !safeName || !entry.fileName.endsWith(".fwsc") ||
      entry.size == 0 || entry.size > 16UL * 1024UL * 1024UL || !validHash) {
    setStateStatus(state(), "Firmware metadata failed safety checks"); return false;
  }
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  if (taskRunning_) { if (mutex_) xSemaphoreGive(mutex_); return false; }
  downloadEntry_ = entry;
  taskRunning_ = true;
  state_ = HubState::Downloading;
  status_ = "Preparing SD download...";
  if (mutex_) xSemaphoreGive(mutex_);
  if (xTaskCreatePinnedToCore(downloadTaskEntry, "nexus_fw_dl", 20480, this, 1, nullptr, 0) != pdPASS) {
    if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
    taskRunning_ = false; state_ = hasCache_ ? HubState::Cached : HubState::Failed;
    status_ = "Could not start download task";
    if (mutex_) xSemaphoreGive(mutex_);
    return false;
  }
  return true;
}

void FirmwareHubService::downloadTaskEntry(void* arg) {
  auto* self = static_cast<FirmwareHubService*>(arg);
  self->downloadTask();
  if (self->mutex_) xSemaphoreTake(self->mutex_, portMAX_DELAY);
  self->taskRunning_ = false;
  if (self->mutex_) xSemaphoreGive(self->mutex_);
  vTaskDelete(nullptr);
}

void FirmwareHubService::downloadTask() {
  const FirmwareEntry entry = downloadEntry_;
  if (!SD_MMC.exists("/fm1")) SD_MMC.mkdir("/fm1");
  const String finalPath = String("/fm1/") + entry.fileName;
  const String tempPath = finalPath + ".part";
  if (SD_MMC.exists(finalPath)) {
    setStateStatus(hasCache_ ? HubState::Cached : HubState::Failed,
                   "Package already exists on SD; existing file preserved");
    return;
  }
  if (SD_MMC.exists(tempPath)) SD_MMC.remove(tempPath);
  WiFiClientSecure client;
  client.useBuiltinCACertBundle();
  HTTPClient http;
  http.setConnectTimeout(12000);
  http.setTimeout(20000);
  http.setReuse(false);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, entry.packageUrl)) {
    setStateStatus(hasCache_ ? HubState::Cached : HubState::Failed, "Could not start firmware download"); return;
  }
  http.addHeader("Accept", "application/octet-stream");
  const int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    setStateStatus(hasCache_ ? HubState::Cached : HubState::Failed, "Firmware download HTTP " + String(code)); return;
  }
  const int length = http.getSize();
  if (length > 0 && static_cast<uint32_t>(length) != entry.size) {
    http.end();
    setStateStatus(hasCache_ ? HubState::Cached : HubState::Failed, "Firmware size does not match catalogue"); return;
  }
  File out = SD_MMC.open(tempPath, FILE_WRITE);
  if (!out) {
    http.end();
    setStateStatus(hasCache_ ? HubState::Cached : HubState::Failed, "Cannot create SD package file"); return;
  }
  WiFiClient* stream = http.getStreamPtr();
  uint8_t buffer[1024];
  uint32_t written = 0, lastDataAt = millis();
  uint32_t lastUiProgress = 0;
  bool failed = false;
  while (http.connected() || (stream && stream->available())) {
    if (!stream) { failed = true; break; }
    int available = stream->available();
    if (available > 0) {
      size_t want = static_cast<size_t>(min(available, static_cast<int>(sizeof(buffer))));
      size_t got = stream->readBytes(buffer, want);
      if (!got || written + got > entry.size || out.write(buffer, got) != got) { failed = true; break; }
      written += got; lastDataAt = millis();
      // Avoid repainting the full touchscreen for every 1 KiB network read.
      // Publish progress at 256 KiB intervals and once at completion.
      if (written == entry.size || written - lastUiProgress >= 256UL * 1024UL) {
        lastUiProgress = written;
        setStateStatus(HubState::Downloading, "Downloading " + String(written) + "/" + String(entry.size) + " bytes");
      }
      // The catalogue supplies the exact package length. Once that many bytes
      // have arrived, do not wait for a keep-alive server to close its socket.
      // The on-disk size and SHA-256 checks below remain the acceptance gate.
      if (written == entry.size) break;
    } else {
      if (millis() - lastDataAt > 20000) { failed = true; break; }
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
  out.flush(); out.close();
  http.end();
  if (failed || written != entry.size) {
    SD_MMC.remove(tempPath);
    setStateStatus(hasCache_ ? HubState::Cached : HubState::Failed, "Download incomplete; temporary file removed"); return;
  }
  setStateStatus(HubState::Downloading, "Verifying SHA-256...");
  File verify = SD_MMC.open(tempPath, FILE_READ);
  if (!verify || verify.size() != entry.size) {
    if (verify) verify.close();
    SD_MMC.remove(tempPath);
    setStateStatus(hasCache_ ? HubState::Cached : HubState::Failed, "Downloaded package size check failed"); return;
  }
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  int shaResult = mbedtls_sha256_starts(&sha, 0);
  uint8_t hashBuffer[1024];
  uint32_t hashedBytes = 0;
  while (shaResult == 0 && verify.available()) {
    const int got = verify.read(hashBuffer, sizeof(hashBuffer));
    if (got <= 0 || hashedBytes + static_cast<uint32_t>(got) > entry.size) {
      shaResult = -1;
      break;
    }
    shaResult = mbedtls_sha256_update(&sha, hashBuffer, static_cast<size_t>(got));
    if (shaResult == 0) hashedBytes += static_cast<uint32_t>(got);
    vTaskDelay(1);
  }
  uint8_t digest[32] = {};
  if (shaResult == 0 && hashedBytes != entry.size) shaResult = -1;
  if (shaResult == 0) shaResult = mbedtls_sha256_finish(&sha, digest);
  mbedtls_sha256_free(&sha);
  verify.close();
  if (shaResult != 0) {
    SD_MMC.remove(tempPath);
    setStateStatus(hasCache_ ? HubState::Cached : HubState::Failed, "SHA-256 calculation failed; temporary file removed"); return;
  }
  static const char hex[] = "0123456789abcdef";
  String actualHash;
  actualHash.reserve(64);
  for (uint8_t byte : digest) {
    actualHash += hex[(byte >> 4) & 0x0F];
    actualHash += hex[byte & 0x0F];
  }
  String expectedHash = entry.sha256;
  expectedHash.toLowerCase();
  if (actualHash != expectedHash) {
    SD_MMC.remove(tempPath);
    setStateStatus(hasCache_ ? HubState::Cached : HubState::Failed, "SHA-256 mismatch; package rejected"); return;
  }
  if (!SD_MMC.rename(tempPath, finalPath)) {
    SD_MMC.remove(tempPath);
    setStateStatus(hasCache_ ? HubState::Cached : HubState::Failed, "Verified, but could not save final package"); return;
  }
  setStateStatus(HubState::Ready, "Verified package saved: /fm1/" + entry.fileName);
}

HubState FirmwareHubService::state() const {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  const HubState value = state_;
  if (mutex_) xSemaphoreGive(mutex_);
  return value;
}
String FirmwareHubService::status() const {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  const String value = status_;
  if (mutex_) xSemaphoreGive(mutex_);
  return value;
}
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
bool FirmwareHubService::hasCache() const {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  const bool value = hasCache_;
  if (mutex_) xSemaphoreGive(mutex_);
  return value;
}
bool FirmwareHubService::busy() const {
  if (!mutex_) return false;
  xSemaphoreTake(mutex_, portMAX_DELAY);
  const bool value = taskRunning_;
  xSemaphoreGive(mutex_);
  return value;
}

}  // namespace hub
}  // namespace nexus
