#include "hub_service.h"

#include <Arduino.h>
#include <SD_MMC.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_heap_caps.h>
#include <HTTPClient.h>
#include <esp_err.h>
#include <strings.h>
#include <mbedtls/sha256.h>
#include <memory>
#include <ctype.h>
#include <stdio.h>

namespace nexus {
namespace hub {
namespace {
constexpr char kCatalogueUrl[] = "https://mutant.cloud/catalog.json";
constexpr char kCacheDir[] = "/NEXUS/HUB";
constexpr char kCachePath[] = "/NEXUS/HUB/catalog.json";
constexpr char kTempPath[] = "/NEXUS/HUB/catalog.tmp";
constexpr char kBackupPath[] = "/NEXUS/HUB/catalog.bak";
constexpr char kEtagPath[] = "/NEXUS/HUB/catalog.etag";
constexpr char kIndexPath[] = "/NEXUS/HUB/catalog.idx";
constexpr char kIndexTempPath[] = "/NEXUS/HUB/catalog.idx.tmp";
constexpr char kIndexBackupPath[] = "/NEXUS/HUB/catalog.idx.bak";
constexpr char kIndexHeader[] = "NEXUS-HUB-INDEX-1";

String cleanIndexField(String value) {
  value.replace("\t", " ");
  value.replace("\r", " ");
  value.replace("\n", " ");
  return value;
}

bool writeIndexCache(const Catalogue& catalogue) {
  if (!SD_MMC.exists("/NEXUS")) SD_MMC.mkdir("/NEXUS");
  if (!SD_MMC.exists(kCacheDir)) SD_MMC.mkdir(kCacheDir);
  if (SD_MMC.exists(kIndexTempPath)) SD_MMC.remove(kIndexTempPath);
  File file = SD_MMC.open(kIndexTempPath, FILE_WRITE);
  if (!file) return false;
  String header = String(kIndexHeader) + "\t" + cleanIndexField(catalogue.updated) + "\n";
  bool ok = file.print(header) == header.length();
  for (const FirmwareEntry& e : catalogue.firmwares) {
    String fields[] = {e.key,e.name,e.author,e.version,e.date,e.description,e.packageUrl,
                       e.fileName,e.product,e.sha256,e.kind,String(e.size),
                       String((e.beta ? 1 : 0) | (e.stock ? 2 : 0) |
                              (e.keyboard ? 4 : 0) | (e.mouse ? 8 : 0))};
    String line;
    for (size_t i=0;i<sizeof(fields)/sizeof(fields[0]);++i) {
      if (i) line += '\t';
      line += cleanIndexField(fields[i]);
    }
    line += '\n';
    if (file.print(line) != line.length()) { ok=false; break; }
  }
  file.flush();
  file.close();
  if (!ok) { SD_MMC.remove(kIndexTempPath); return false; }
  if (SD_MMC.exists(kIndexBackupPath)) SD_MMC.remove(kIndexBackupPath);
  const bool hadOld = SD_MMC.exists(kIndexPath);
  if (hadOld && !SD_MMC.rename(kIndexPath,kIndexBackupPath)) {
    SD_MMC.remove(kIndexTempPath); return false;
  }
  if (!SD_MMC.rename(kIndexTempPath,kIndexPath)) {
    if (hadOld) SD_MMC.rename(kIndexBackupPath,kIndexPath);
    SD_MMC.remove(kIndexTempPath); return false;
  }
  if (hadOld) SD_MMC.remove(kIndexBackupPath);
  return true;
}

bool isFm1IndexProduct(const String& product) {
  return product.startsWith("FM-1_") || product.equalsIgnoreCase("FM-1") ||
         product.startsWith("ota-FM-1_");
}

bool isValidIndexHash(const String& value) {
  if(value.length()!=64) return false;
  for(size_t i=0;i<value.length();++i){
    const char c=value[i];
    if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F'))) return false;
  }
  return true;
}

bool readIndexCache(const char* path, Catalogue& catalogue, String& error) {
  File file=SD_MMC.open(path,FILE_READ);
  if(!file){error="Local firmware index is missing.";return false;}
  String header=file.readStringUntil('\n');
  header.trim();
  if(!header.startsWith(String(kIndexHeader)+"\t")){
    file.close();error="Local firmware index version is invalid.";return false;
  }
  catalogue.clear();
  catalogue.updated=header.substring(strlen(kIndexHeader)+1);
  while(file.available()){
    String line=file.readStringUntil('\n');
    if(line.isEmpty()) continue;
    String fields[13];
    size_t field=0,start=0;
    for(size_t i=0;i<=line.length();++i){
      if(i==line.length() || line[i]=='\t'){
        if(field>=13){file.close();catalogue.clear();error="Local index row has too many fields.";return false;}
        fields[field++]=line.substring(start,i);start=i+1;
      }
    }
    if(field!=13){file.close();catalogue.clear();error="Local index row is incomplete.";return false;}
    FirmwareEntry e;
    e.key=fields[0];e.name=fields[1];e.author=fields[2];e.version=fields[3];
    e.date=fields[4];e.description=fields[5];e.packageUrl=fields[6];e.fileName=fields[7];
    e.product=fields[8];e.sha256=fields[9];e.kind=fields[10];
    e.size=static_cast<uint32_t>(strtoul(fields[11].c_str(),nullptr,10));
    const uint8_t flags=static_cast<uint8_t>(strtoul(fields[12].c_str(),nullptr,10));
    e.beta=flags&1;e.stock=flags&2;e.keyboard=flags&4;e.mouse=flags&8;
    if(e.name.isEmpty() || !e.packageUrl.startsWith("https://") || !isFm1IndexProduct(e.product) ||
       e.fileName.isEmpty() || e.fileName.indexOf("..")>=0 || !e.size || !isValidIndexHash(e.sha256)){
      file.close();catalogue.clear();error="Local index contains invalid firmware metadata.";return false;
    }
    if(catalogue.firmwares.size()>=1024){file.close();catalogue.clear();error="Local index exceeds 1024 entries.";return false;}
    catalogue.firmwares.push_back(e);
  }
  file.close();
  if(catalogue.firmwares.empty()){error="Local index contains no firmware entries.";return false;}
  return true;
}

constexpr size_t kMaxBytes = 4 * 1024 * 1024;
constexpr size_t kHttpBufferSize = 4096;

esp_err_t captureHttpHeader(esp_http_client_event_t* event) {
  if (event && event->event_id == HTTP_EVENT_ON_HEADER &&
      event->header_key && event->header_value &&
      strcasecmp(event->header_key, "ETag") == 0) {
    auto* etag = static_cast<String*>(event->user_data);
    if (etag) *etag = event->header_value;
  }
  return ESP_OK;
}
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

  String error;
  Catalogue parsed;
  bool loaded = readIndexCache(kIndexPath, parsed, error);
  if (!loaded && SD_MMC.exists(kIndexBackupPath)) {
    String backupError;
    Catalogue backup;
    if (readIndexCache(kIndexBackupPath, backup, backupError)) {
      if (SD_MMC.exists(kIndexPath)) SD_MMC.remove(kIndexPath);
      if (SD_MMC.rename(kIndexBackupPath,kIndexPath)) {
        parsed=backup; loaded=true; error="";
      }
    }
  }
  // Older builds stored only catalog.json. Convert it once into the compact
  // FM Buddy-style row index so subsequent boots do not parse the full JSON.
  if (!loaded) {
    String jsonError;
    if (parseCatalogueFile(kCachePath,parsed,jsonError)) {
      loaded=true;
      writeIndexCache(parsed);
      error="";
    } else if (error.isEmpty()) error=jsonError;
  }
  if (!loaded && SD_MMC.exists(kBackupPath)) {
    // The primary file may have been truncated or corrupted during a write.
    // Retain the backup until it has itself passed full catalogue validation.
    String backupError;
    Catalogue backup;
    if (parseCatalogueFile(kBackupPath, backup, backupError)) {
      if (SD_MMC.exists(kCachePath)) SD_MMC.remove(kCachePath);
      if (SD_MMC.rename(kBackupPath, kCachePath)) {
        parsed = backup;
        loaded = true;
        writeIndexCache(parsed);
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

bool FirmwareHubService::promoteCache(const String& etag) {
  if (!sdReady_) return false;
  if (!SD_MMC.exists("/NEXUS")) SD_MMC.mkdir("/NEXUS");
  if (!SD_MMC.exists(kCacheDir)) SD_MMC.mkdir(kCacheDir);
  if (!SD_MMC.exists(kTempPath)) return false;
  const bool hadOld = SD_MMC.exists(kCachePath);
  if (SD_MMC.exists(kBackupPath)) SD_MMC.remove(kBackupPath);
  if (hadOld && !SD_MMC.rename(kCachePath, kBackupPath)) return false;
  if (!SD_MMC.rename(kTempPath, kCachePath)) {
    if (hadOld) SD_MMC.rename(kBackupPath, kCachePath);
    return false;
  }
  if (hadOld) SD_MMC.remove(kBackupPath);
  if (SD_MMC.exists(kEtagPath)) SD_MMC.remove(kEtagPath);
  if (!etag.isEmpty()) {
    File tag = SD_MMC.open(kEtagPath, FILE_WRITE);
    if (tag) {
      const size_t n = tag.write(reinterpret_cast<const uint8_t*>(etag.c_str()), etag.length());
      tag.flush(); tag.close();
      if (n != etag.length()) SD_MMC.remove(kEtagPath);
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
  if (hasCache()) loadEtag(etag);

  // Match FM1 Buddy's proven ESP-IDF transport: explicit redirect handling,
  // ETag capture, streaming reads, and the SDK's complete-body check.
  String responseEtag;
  esp_http_client_config_t config = {};
  config.url = kCatalogueUrl;
  config.event_handler = captureHttpHeader;
  config.user_data = &responseEtag;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.timeout_ms = 15000;
  config.buffer_size = kHttpBufferSize;
  config.buffer_size_tx = 8192;
  config.user_agent = "NEXUS-1-FirmwareHub/0.3.7";

  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (!client) {
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed,
                   "Could not initialise ESP-IDF HTTPS client");
    return;
  }

  esp_http_client_set_header(client, "Accept", "application/json");
  if (!etag.isEmpty()) {
    esp_http_client_set_header(client, "If-None-Match", etag.c_str());
  }

  int code = -1;
  int64_t contentLength = -1;
  String transportError;
  bool redirected = false;
  for (int hop = 0; hop < 5; ++hop) {
    const esp_err_t opened = esp_http_client_open(client, 0);
    if (opened != ESP_OK) {
      transportError = String("HTTPS open failed: ") + esp_err_to_name(opened);
      break;
    }
    contentLength = esp_http_client_fetch_headers(client);
    code = esp_http_client_get_status_code(client);

    if (code == 301 || code == 302 || code == 303 ||
        code == 307 || code == 308) {
      redirected = true;
      const esp_err_t redirectResult = esp_http_client_set_redirection(client);
      if (redirectResult != ESP_OK) {
        transportError = String("HTTPS redirect failed: ") + esp_err_to_name(redirectResult);
        code = -1;
        break;
      }
      esp_http_client_close(client);
      continue;
    }
    break;
  }

  if (code == HTTP_CODE_NOT_MODIFIED) {
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    setStateStatus(hasCache() ? HubState::Ready : HubState::Failed,
                   hasCache() ? "Online: catalogue unchanged" : "Server says unchanged, but no cache");
    return;
  }
  if (code != HTTP_CODE_OK) {
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    String detail = transportError.isEmpty()
        ? "HTTPS request failed: " + String(code)
        : transportError;
    if (redirected && transportError.isEmpty()) detail += " (redirect limit reached)";
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed, detail);
    return;
  }
  if (contentLength > static_cast<int64_t>(kMaxBytes)) {
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed,
                   "Catalogue exceeds 4 MiB safety limit");
    return;
  }

  if (!SD_MMC.exists("/NEXUS")) SD_MMC.mkdir("/NEXUS");
  if (!SD_MMC.exists(kCacheDir)) SD_MMC.mkdir(kCacheDir);
  if (SD_MMC.exists(kTempPath)) SD_MMC.remove(kTempPath);
  // Use buffered stdio writes like FM1 Buddy. Arduino File::write sends each
  // small HTTPS chunk straight through the SD layer and can throttle a large
  // catalogue transfer enough to hit an arbitrary overall deadline.
  FILE* out = fopen("/sdcard/NEXUS/HUB/catalog.tmp", "wb");
  if (!out) {
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed,
                   "Cannot create catalogue cache file");
    return;
  }

  // Keep the streaming buffer in PSRAM when available, matching FM1 Buddy.
  // A 4 KiB stack buffer competes with the HTTPS task stack and TLS call frames.
  std::unique_ptr<uint8_t, decltype(&free)> downloadBuffer(
      static_cast<uint8_t*>(heap_caps_malloc(kHttpBufferSize, MALLOC_CAP_SPIRAM)), free);
  if (!downloadBuffer) {
    downloadBuffer.reset(static_cast<uint8_t*>(heap_caps_malloc(kHttpBufferSize, MALLOC_CAP_INTERNAL)));
  }
  if (!downloadBuffer) {
    out.close();
    SD_MMC.remove(kTempPath);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed,
                   "Not enough RAM for HTTPS download buffer");
    return;
  }
  size_t received = 0;
  const uint32_t startedAt = millis();
  bool failed = false;
  String failureReason;
  for (;;) {
    // The ESP-IDF client's 15-second timeout is an idle-read timeout, not a
    // total-download deadline. Let a progressing transfer finish regardless
    // of catalogue size or connection speed.
    const int count = esp_http_client_read(client,
        reinterpret_cast<char*>(downloadBuffer.get()), kHttpBufferSize);
    if (count < 0) {
      failed = true;
      failureReason = "ESP-IDF HTTPS read failed";
      break;
    }
    if (count == 0) {
      if (!esp_http_client_is_complete_data_received(client)) {
        failed = true;
        failureReason = "ESP-IDF reports incomplete response body";
      }
      break;
    }
    const size_t bytes = static_cast<size_t>(count);
    if (received + bytes > kMaxBytes) {
      failed = true;
      failureReason = "4 MiB safety limit";
      break;
    }
    if (fwrite(downloadBuffer.get(), 1, bytes, out) != bytes) {
      failed = true;
      failureReason = "SD write failed";
      break;
    }
    received += bytes;
    if ((received & 0x3FFF) < bytes) {
      setStateStatus(HubState::Fetching,
                     "Caching catalogue: " + String(received) + " bytes");
    }
    vTaskDelay(1);
  }

  const bool flushOk = fflush(out) == 0;
  const long storedLength = ftell(out);
  const size_t storedBytes = storedLength >= 0 ? static_cast<size_t>(storedLength) : 0;
  const bool closeOk = fclose(out) == 0;
  const bool completeBody = esp_http_client_is_complete_data_received(client);
  esp_http_client_close(client);
  esp_http_client_cleanup(client);

  if (!failed && !completeBody) {
    failed = true;
    failureReason = "ESP-IDF reports incomplete response body";
  }
  if (!failed && contentLength >= 0 &&
      received != static_cast<size_t>(contentLength)) {
    failed = true;
    failureReason = "Content-Length mismatch";
  }
  if (!failed && (!flushOk || !closeOk)) {
    failed = true;
    failureReason = "SD flush/close failed";
  }
  if (!failed && storedBytes != received) {
    failed = true;
    failureReason = "SD file size mismatch";
  }
  if (!failed && received == 0) {
    failed = true;
    failureReason = "empty catalogue response";
  }
  if (failed) {
    SD_MMC.remove(kTempPath);
    String detail = "Catalogue incomplete: " + String(received) + "/" +
        (contentLength >= 0 ? String(contentLength) : String("unknown")) +
        " bytes (" + failureReason + "); old cache preserved";
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed, detail);
    return;
  }

  Catalogue parsed;
  String error;
  if (!parseCatalogueFile(kTempPath, parsed, error)) {
    SD_MMC.remove(kTempPath);
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed,
                   "Catalogue rejected: " + error);
    return;
  }
  if (!promoteCache(responseEtag)) {
    SD_MMC.remove(kTempPath);
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed,
                   "Catalogue parsed, but SD cache promotion failed");
    return;
  }
  writeIndexCache(parsed);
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
