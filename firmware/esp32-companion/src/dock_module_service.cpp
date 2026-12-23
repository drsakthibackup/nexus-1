#include "dock_module_service.h"

#include <SD_MMC.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <algorithm>
#include <cstring>

namespace nexus::modules {
namespace {
constexpr char kUrl[] =
    "https://raw.githubusercontent.com/joakimeriksson/fm1-dock/main/docs/modules/fmini.dock";
constexpr char kTempPath[] = "/nexus/modules/fmini.dock.part";

uint32_t readU32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) |
         (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

uint32_t crcUpdate(uint32_t crc, const uint8_t* data, size_t size) {
  while (size--) {
    crc ^= *data++;
    for (uint8_t bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return crc;
}

bool verifyFminiFile() {
  File file = SD_MMC.open(kFminiPath, FILE_READ);
  if (!file || file.size() != kFminiBytes) {
    if (file) file.close();
    return false;
  }
  uint8_t header[48]{};
  if (file.read(header, sizeof(header)) != sizeof(header) ||
      readU32(header) != 0x52425248u || readU32(header + 4) != 2u ||
      readU32(header + 8) != 0u || strcmp(reinterpret_cast<char*>(header + 12), kFminiName) ||
      readU32(header + 40) == 0u) {
    file.close();
    return false;
  }
  file.seek(0);
  uint8_t buffer[1024];
  uint32_t crc = 0xFFFFFFFFu, read = 0;
  while (file.available()) {
    const int got = file.read(buffer, sizeof(buffer));
    if (got <= 0 || read + static_cast<uint32_t>(got) > kFminiBytes) {
      file.close();
      return false;
    }
    crc = crcUpdate(crc, buffer, static_cast<size_t>(got));
    read += static_cast<uint32_t>(got);
    vTaskDelay(1);
  }
  file.close();
  return read == kFminiBytes && (crc ^ 0xFFFFFFFFu) == kFminiCrc;
}
}  // namespace

void Service::begin(bool sdReady) {
  sdReady_ = sdReady;
  if (!mutex_) mutex_ = xSemaphoreCreateMutex();
  if (sdReady_ && verifyFminiFile()) publish(State::Ready, "FMINI DOCK MODULE VERIFIED");
  else publish(State::Missing, sdReady_ ? "FMINI MODULE NOT ON SD" : "SD CARD REQUIRED");
}

bool Service::downloadFmini() {
  if (!sdReady_) { publish(State::Failed, "SD CARD REQUIRED"); return false; }
  if (WiFi.status() != WL_CONNECTED) { publish(State::Failed, "CONNECT WI-FI FIRST"); return false; }
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  if (taskRunning_) { if (mutex_) xSemaphoreGive(mutex_); return false; }
  taskRunning_ = true; state_ = State::Downloading; status_ = "DOWNLOADING FMINI...";
  if (mutex_) xSemaphoreGive(mutex_);
  if (xTaskCreatePinnedToCore(taskEntry, "nexus_dock_dl", 12288, this, 1, nullptr, 0) != pdPASS) {
    if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
    taskRunning_ = false; state_ = State::Failed; status_ = "DOWNLOAD TASK FAILED";
    if (mutex_) xSemaphoreGive(mutex_);
    return false;
  }
  return true;
}

void Service::taskEntry(void* arg) {
  auto* self = static_cast<Service*>(arg);
  self->downloadTask();
  if (self->mutex_) xSemaphoreTake(self->mutex_, portMAX_DELAY);
  self->taskRunning_ = false;
  if (self->mutex_) xSemaphoreGive(self->mutex_);
  vTaskDelete(nullptr);
}

void Service::downloadTask() {
  if (!SD_MMC.exists("/nexus")) SD_MMC.mkdir("/nexus");
  if (!SD_MMC.exists("/nexus/modules")) SD_MMC.mkdir("/nexus/modules");
  if (SD_MMC.exists(kTempPath)) SD_MMC.remove(kTempPath);
  if (SD_MMC.exists(kFminiPath) && verifyFminiFile()) {
    publish(State::Ready, "FMINI DOCK MODULE VERIFIED"); return;
  }
  if (SD_MMC.exists(kFminiPath)) SD_MMC.remove(kFminiPath);

  WiFiClientSecure client;
  client.useBuiltinCACertBundle();
  HTTPClient http;
  http.setConnectTimeout(12000);
  http.setTimeout(20000);
  http.setReuse(false);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, kUrl)) { publish(State::Failed, "DOWNLOAD START FAILED"); return; }
  http.addHeader("Accept", "application/octet-stream");
  const int code = http.GET();
  if (code != HTTP_CODE_OK || (http.getSize() > 0 && http.getSize() != static_cast<int>(kFminiBytes))) {
    http.end(); publish(State::Failed, "MODULE HTTP/_SIZE FAILED"); return;
  }
  File out = SD_MMC.open(kTempPath, FILE_WRITE);
  if (!out) { http.end(); publish(State::Failed, "CANNOT CREATE SD MODULE"); return; }
  WiFiClient* stream = http.getStreamPtr();
  uint8_t buffer[1024];
  uint32_t written = 0, lastData = millis();
  bool failed = false;
  while (written < kFminiBytes && (http.connected() || (stream && stream->available()))) {
    if (!stream) { failed = true; break; }
    const int available = stream->available();
    if (available > 0) {
      const size_t want = std::min<size_t>(sizeof(buffer),
          std::min<uint32_t>(static_cast<uint32_t>(available), kFminiBytes - written));
      const size_t got = stream->readBytes(buffer, want);
      if (!got || out.write(buffer, got) != got) { failed = true; break; }
      written += static_cast<uint32_t>(got); lastData = millis();
      publish(State::Downloading, "FMINI " + String((written * 100u) / kFminiBytes) + "%");
    } else {
      if (millis() - lastData > 20000u) { failed = true; break; }
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
  out.flush(); out.close(); http.end();
  if (failed || written != kFminiBytes || !SD_MMC.rename(kTempPath, kFminiPath) || !verifyFminiFile()) {
    SD_MMC.remove(kTempPath); SD_MMC.remove(kFminiPath);
    publish(State::Failed, "MODULE VERIFY FAILED"); return;
  }
  publish(State::Ready, "FMINI DOCK MODULE VERIFIED");
}

void Service::publish(State value, const String& text) {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  state_ = value; status_ = text;
  if (mutex_) xSemaphoreGive(mutex_);
}
bool Service::available() const { return state() == State::Ready; }
bool Service::busy() const {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  const bool value = taskRunning_;
  if (mutex_) xSemaphoreGive(mutex_);
  return value;
}
State Service::state() const {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  const State value = state_;
  if (mutex_) xSemaphoreGive(mutex_);
  return value;
}
String Service::status() const {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  const String value = status_;
  if (mutex_) xSemaphoreGive(mutex_);
  return value;
}

}  // namespace nexus::modules
