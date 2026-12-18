#include "ota_update.h"

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <ArduinoJson.h>
#include <esp_ota_ops.h>
#include <esp_app_desc.h>
#include <mbedtls/sha256.h>

extern const uint8_t cacert_pem_start[] asm("_binary_data_cacert_pem_start");

#ifndef NEXUS_BUILD_NUMBER
#define NEXUS_BUILD_NUMBER 0
#endif

namespace nexus {
namespace ota {
namespace {
constexpr char MANIFEST_URL[] =
    "https://drsakthibackup.github.io/nexus-1/ota-es3c28p.json";
constexpr char IMAGE_PREFIX[] =
    "https://drsakthibackup.github.io/nexus-1/firmware/nexus1-es3c28p-ota.bin";
constexpr char BOARD_ID[] = "es3c28p";
constexpr size_t MIN_IMAGE_SIZE = 128 * 1024;
constexpr uint32_t HTTP_TIMEOUT_MS = 20000;

bool validSha256(const String& value) {
  if (value.length() != 64) return false;
  for (size_t i = 0; i < value.length(); ++i) {
    const char c = value[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
          (c >= 'A' && c <= 'F'))) return false;
  }
  return true;
}

bool otaPartitionReady(size_t imageSize, String& reason) {
  const esp_partition_t* running = esp_ota_get_running_partition();
  const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
  if (!running || !target) {
    reason = "No OTA app slots. USB recovery install required.";
    return false;
  }
  if (target->type != ESP_PARTITION_TYPE_APP ||
      (target->subtype != ESP_PARTITION_SUBTYPE_APP_OTA_0 &&
       target->subtype != ESP_PARTITION_SUBTYPE_APP_OTA_1)) {
    reason = "Partition table has no valid OTA target.";
    return false;
  }
  if (running->address == target->address) {
    reason = "OTA target matches running slot; update blocked.";
    return false;
  }
  if (imageSize && (imageSize > target->size || imageSize < MIN_IMAGE_SIZE)) {
    reason = "Firmware size does not fit the inactive OTA slot.";
    return false;
  }
  return true;
}

bool openSecure( WiFiClientSecure& client) {
  if (WiFi.status() != WL_CONNECTED) return false;
  client.setCACert(reinterpret_cast<const char*>(cacert_pem_start));
  client.setTimeout(HTTP_TIMEOUT_MS);
  return true;
}
}  // namespace

uint32_t OtaUpdate::currentBuild() const {
  return static_cast<uint32_t>(NEXUS_BUILD_NUMBER);
}

bool OtaUpdate::check() {
  if (WiFi.status() != WL_CONNECTED) {
    state_ = State::Failed;
    status_ = "Wi-Fi is not connected.";
    return false;
  }
  String partitionReason;
  if (!otaPartitionReady(0, partitionReason)) {
    state_ = State::Failed;
    status_ = partitionReason;
    return false;
  }

  state_ = State::Checking;
  status_ = "Checking update server...";
  WiFiClientSecure client;
  if (!openSecure(client)) {
    state_ = State::Failed;
    status_ = "Secure connection unavailable.";
    return false;
  }
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, MANIFEST_URL)) {
    state_ = State::Failed;
    status_ = "Could not open update manifest.";
    return false;
  }
  const int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    state_ = State::Failed;
    status_ = "Update server returned HTTP " + String(code);
    return false;
  }

  JsonDocument doc;
  const DeserializationError parseError = deserializeJson(doc, http.getStream());
  http.end();
  if (parseError) {
    state_ = State::Failed;
    status_ = "Update manifest is invalid JSON.";
    return false;
  }

  const String board = doc["board"] | "";
  const uint32_t build = doc["build"] | 0U;
  const String version = doc["version"] | "";
  const String imageUrl = doc["image_url"] | "";
  const String hash = doc["sha256"] | "";
  const size_t size = doc["size"] | 0U;
  const String notes = doc["notes"] | "";

  if (board != BOARD_ID || build == 0 || version.isEmpty() ||
      !imageUrl.startsWith(IMAGE_PREFIX) || !validSha256(hash) ||
      size < MIN_IMAGE_SIZE) {
    state_ = State::Failed;
    status_ = "Manifest failed board, URL, size or hash validation.";
    return false;
  }
  String reason;
  if (!otaPartitionReady(size, reason)) {
    state_ = State::Failed;
    status_ = reason;
    return false;
  }

  latestBuild_ = build;
  version_ = version;
  imageUrl_ = imageUrl;
  sha256_ = hash;
  imageSize_ = size;
  notes_ = notes;
  if (build <= currentBuild()) {
    state_ = State::UpToDate;
    status_ = "NEXUS-1 is up to date.";
    return true;
  }
  state_ = State::Available;
  status_ = "Update available: build " + String(build);
  return true;
}

bool OtaUpdate::install(void (*progress)(size_t, size_t)) {
  if (state_ != State::Available || imageUrl_.isEmpty() ||
      imageSize_ < MIN_IMAGE_SIZE || !validSha256(sha256_)) {
    state_ = State::Failed;
    status_ = "Check for a valid update before installing.";
    return false;
  }
  String reason;
  if (!otaPartitionReady(imageSize_, reason)) {
    state_ = State::Failed;
    status_ = reason;
    return false;
  }

  state_ = State::Installing;
  progressPercent_ = 0;
  status_ = "Connecting to firmware server...";
  WiFiClientSecure client;
  if (!openSecure(client)) {
    state_ = State::Failed;
    status_ = "Secure connection unavailable.";
    return false;
  }
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, imageUrl_)) {
    state_ = State::Failed;
    status_ = "Could not open firmware image.";
    return false;
  }
  const int code = http.GET();
  const int contentLength = http.getSize();
  if (code != HTTP_CODE_OK || contentLength < 0 ||
      static_cast<size_t>(contentLength) != imageSize_) {
    http.end();
    state_ = State::Failed;
    status_ = "Firmware response size or HTTP status is invalid.";
    return false;
  }

  if (!Update.begin(imageSize_, U_FLASH)) {
    http.end();
    state_ = State::Failed;
    status_ = "Could not open inactive OTA slot: " + String(Update.errorString());
    return false;
  }

  mbedtls_sha256_context hashContext;
  mbedtls_sha256_init(&hashContext);
  const int hashStart = mbedtls_sha256_starts(&hashContext, 0);
  if (hashStart != 0) {
    mbedtls_sha256_free(&hashContext);
    Update.abort();
    http.end();
    state_ = State::Failed;
    status_ = "SHA-256 initialisation failed.";
    return false;
  }

  WiFiClient* stream = http.getStreamPtr();
  uint8_t buffer[2048];
  size_t written = 0;
  bool failed = false;
  const uint32_t startedAt = millis();
  while (written < imageSize_) {
    if (WiFi.status() != WL_CONNECTED ||
        millis() - startedAt > 180000UL) {
      failed = true;
      status_ = "Download interrupted; active firmware unchanged.";
      break;
    }
    const size_t remaining = imageSize_ - written;
    const int available = stream->available();
    if (available <= 0) {
      if (!http.connected()) {
        failed = true;
        status_ = "Server closed early; active firmware unchanged.";
        break;
      }
      delay(2);
      continue;
    }
    const size_t wanted = min(remaining, min(sizeof(buffer),
                                               static_cast<size_t>(available)));
    const int received = stream->readBytes(buffer, wanted);
    if (received <= 0) continue;
    if (mbedtls_sha256_update(&hashContext, buffer,
                                  static_cast<size_t>(received)) != 0 ||
        Update.write(buffer, static_cast<size_t>(received)) !=
            static_cast<size_t>(received)) {
      failed = true;
      status_ = "Flash write failed; active firmware unchanged.";
      break;
    }
    written += static_cast<size_t>(received);
    progressPercent_ = static_cast<uint8_t>((written * 100U) / imageSize_);
    if (progress) progress(written, imageSize_);
    delay(1);
  }

  uint8_t digest[32];
  const int hashFinish = mbedtls_sha256_finish(&hashContext, digest);
  mbedtls_sha256_free(&hashContext);
  http.end();

  if (failed || written != imageSize_ || hashFinish != 0) {
    Update.abort();
    state_ = State::Failed;
    if (!failed) status_ = "Download incomplete; active firmware unchanged.";
    return false;
  }

  static const char hex[] = "0123456789abcdef";
  String actualHash;
  actualHash.reserve(64);
  for (uint8_t byte : digest) {
    actualHash += hex[(byte >> 4) & 0x0F];
    actualHash += hex[byte & 0x0F];
  }
  if (!actualHash.equalsIgnoreCase(sha256_)) {
    Update.abort();
    state_ = State::Failed;
    status_ = "SHA-256 mismatch; update rejected.";
    return false;
  }

  if (!Update.end(true) || !Update.isFinished()) {
    state_ = State::Failed;
    status_ = "OTA finalisation failed: " + String(Update.errorString());
    return false;
  }

  state_ = State::Idle;
  progressPercent_ = 100;
  status_ = "Verified. Restarting into new firmware...";
  if (progress) progress(imageSize_, imageSize_);
  delay(700);
  ESP.restart();
  return true;
}

}  // namespace ota
}  // namespace nexus
