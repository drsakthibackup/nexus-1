#include "hub_service.h"
#include "fm1_package_validator.h"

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

String canonicalFm1Product(String product) {
  product.trim();
  if (product.length() >= 4 && product.substring(0, 4).equalsIgnoreCase("ota-"))
    product = product.substring(4);
  return product;
}

bool isFm1IndexProduct(const String& product) {
  const String canonical = canonicalFm1Product(product);
  return canonical.equalsIgnoreCase("FM-1") ||
         canonical.substring(0, 5).equalsIgnoreCase("FM-1_");
}

bool sameFm1ProductIdentity(const String& catalogueProduct,
                            const String& packageProduct) {
  const String catalogue = canonicalFm1Product(catalogueProduct);
  const String packageId = canonicalFm1Product(packageProduct);
  if (catalogue.equalsIgnoreCase("FM-1")) {
    return packageId.equalsIgnoreCase("FM-1") ||
           packageId.substring(0, 5).equalsIgnoreCase("FM-1_");
  }
  return catalogue.equalsIgnoreCase(packageId);
}

bool isValidIndexHash(const String& value) {
  if(value.length()!=64) return false;
  for(size_t i=0;i<value.length();++i){
    const char c=value[i];
    if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F'))) return false;
  }
  return true;
}

struct StreamingIndexWriter {
  File file;
  uint16_t count = 0;
  bool begin() {
    if (!SD_MMC.exists("/NEXUS")) SD_MMC.mkdir("/NEXUS");
    if (!SD_MMC.exists(kCacheDir)) SD_MMC.mkdir(kCacheDir);
    if (SD_MMC.exists(kIndexTempPath)) SD_MMC.remove(kIndexTempPath);
    file = SD_MMC.open(kIndexTempPath, FILE_WRITE);
    if (!file) return false;
    String reserved = String(kIndexHeader) + "\t";
    for (uint8_t i = 0; i < 32; ++i) reserved += ' ';
    reserved += "\n";
    return file.print(reserved) == reserved.length();
  }
  bool append(const FirmwareEntry& e) {
    String fields[] = {e.key,e.name,e.author,e.version,e.date,e.description,e.packageUrl,
      e.fileName,e.product,e.sha256,e.kind,String(e.size),
      String((e.beta?1:0)|(e.stock?2:0)|(e.keyboard?4:0)|(e.mouse?8:0))};
    String line;
    for(size_t i=0;i<13;++i){if(i)line+='\t';line+=cleanIndexField(fields[i]);}
    line+='\n';
    if(file.print(line)!=line.length()) return false;
    ++count;
    if((count&15)==0) vTaskDelay(1);
    return true;
  }
  bool finish(const String& updated) {
    String date=cleanIndexField(updated);
    if(date.length()>32) date.remove(32);
    while(date.length()<32) date+=' ';
    String header=String(kIndexHeader)+"\t"+date+"\n";
    // Rewrite the fixed-size reserved header without shifting record bytes.
    if(!file.seek(0)) return false;
    if(file.print(header)!=header.length()) return false;
    file.flush();
    const size_t size=file.size();
    file.close();
    File check=SD_MMC.open(kIndexTempPath,FILE_READ);
    const bool verified=check && check.size()==size && size>header.length();
    if(check) check.close();
    if(!verified || !count) {SD_MMC.remove(kIndexTempPath);return false;}
    if(SD_MMC.exists(kIndexBackupPath)) SD_MMC.remove(kIndexBackupPath);
    const bool hadOld=SD_MMC.exists(kIndexPath);
    if(hadOld && !SD_MMC.rename(kIndexPath,kIndexBackupPath)){SD_MMC.remove(kIndexTempPath);return false;}
    if(!SD_MMC.rename(kIndexTempPath,kIndexPath)){if(hadOld)SD_MMC.rename(kIndexBackupPath,kIndexPath);SD_MMC.remove(kIndexTempPath);return false;}
    if(hadOld) SD_MMC.remove(kIndexBackupPath);
    return true;
  }
  void abort(){if(file)file.close();if(SD_MMC.exists(kIndexTempPath))SD_MMC.remove(kIndexTempPath);}
};

bool streamFirmwareToIndex(const FirmwareEntry& entry, void* context) {
  return static_cast<StreamingIndexWriter*>(context)->append(entry);
}

bool writeIndexCacheFromJson(const char* jsonPath, uint16_t& count, String& updated, String& error) {
  StreamingIndexWriter writer;
  if(!writer.begin()){error="Cannot create temporary firmware index.";return false;}
  if(!parseCatalogueFileToSink(jsonPath,updated,count,error,streamFirmwareToIndex,&writer)){
    writer.abort();return false;
  }
  if(!writer.finish(updated)){writer.abort();error="Could not verify or commit firmware index.";return false;}
  count=writer.count;
  return true;
}
bool readIndexCount(const char* path, uint16_t& count, String& updated, String& error) {
  count = 0;
  File file = SD_MMC.open(path, FILE_READ);
  if (!file) { error = "Local firmware index is missing."; return false; }
  String header = file.readStringUntil('\n'); header.trim();
  if (!header.startsWith(String(kIndexHeader) + "\t")) { file.close(); error = "Local firmware index version is invalid."; return false; }
  updated = header.substring(strlen(kIndexHeader) + 1);
  while (file.available()) {
    String line = file.readStringUntil('\n'); if (line.isEmpty()) continue;
    uint8_t fields = 1; for (size_t i=0;i<line.length();++i) if(line[i]=='\t') ++fields;
    if (fields != 13 || count == UINT16_MAX) { file.close(); count=0; error="Local index row is invalid or too numerous."; return false; }
    ++count; if ((count & 31) == 0) vTaskDelay(1);
  }
  file.close(); if (!count) { error="Local index contains no firmware entries."; return false; }
  return true;
}

bool readIndexEntry(const char* path, uint16_t wanted, FirmwareEntry& out) {
  File file=SD_MMC.open(path,FILE_READ); if(!file) return false;
  String header=file.readStringUntil('\n');
  if(!header.startsWith(String(kIndexHeader)+"\t")){file.close();return false;}
  uint16_t index=0;
  while(file.available()){
    String line=file.readStringUntil('\n'); if(line.isEmpty()) continue;
    if(index++!=wanted) continue;
    String f[13]; size_t n=0,start=0;
    for(size_t i=0;i<=line.length();++i) if(i==line.length()||line[i]=='\t'){if(n>=13){file.close();return false;} f[n++]=line.substring(start,i);start=i+1;}
    file.close(); if(n!=13)return false;
    FirmwareEntry e; e.key=f[0];e.name=f[1];e.author=f[2];e.version=f[3];e.date=f[4];e.description=f[5];e.packageUrl=f[6];e.fileName=f[7];e.product=f[8];e.sha256=f[9];e.kind=f[10];
    e.size=strtoul(f[11].c_str(),nullptr,10); uint8_t flags=strtoul(f[12].c_str(),nullptr,10); e.beta=flags&1;e.stock=flags&2;e.keyboard=flags&4;e.mouse=flags&8;
    if(e.name.isEmpty()||!e.packageUrl.startsWith("https://")||!isFm1IndexProduct(e.product)||e.fileName.isEmpty()||e.fileName.indexOf("..")>=0||!e.size||!isValidIndexHash(e.sha256))return false;
    out=e; return true;
  }
  file.close(); return false;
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

struct CatalogueResponseHeaders {
  String etag;
  String contentRange;
};

esp_err_t captureHttpHeader(esp_http_client_event_t* event) {
  if (event && event->event_id == HTTP_EVENT_ON_HEADER &&
      event->header_key && event->header_value && event->user_data) {
    auto* headers = static_cast<CatalogueResponseHeaders*>(event->user_data);
    if (strcasecmp(event->header_key, "ETag") == 0) {
      headers->etag = event->header_value;
    } else if (strcasecmp(event->header_key, "Content-Range") == 0) {
      headers->contentRange = event->header_value;
    }
  }
  return ESP_OK;
}

bool parseContentRange(const String& value, size_t& start, size_t& total) {
  unsigned long long first = 0, last = 0, whole = 0;
  if (sscanf(value.c_str(), "bytes %llu-%llu/%llu", &first, &last, &whole) != 3 ||
      first > SIZE_MAX || last > SIZE_MAX || whole > SIZE_MAX ||
      last < first || whole <= last) return false;
  start = static_cast<size_t>(first);
  total = static_cast<size_t>(whole);
  return true;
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
  if (!SD_MMC.exists(kCachePath) && SD_MMC.exists(kBackupPath)) SD_MMC.rename(kBackupPath,kCachePath);
  String error, updated; uint16_t count=0;
  bool loaded=readIndexCount(kIndexPath,count,updated,error);
  if(!loaded && SD_MMC.exists(kIndexBackupPath)){
    String e,u; uint16_t n=0;
    if(readIndexCount(kIndexBackupPath,n,u,e)){
      if(SD_MMC.exists(kIndexPath)) SD_MMC.remove(kIndexPath);
      if(SD_MMC.rename(kIndexBackupPath,kIndexPath)){count=n;updated=u;loaded=true;error="";}
    }
  }
  // Migrate a legacy JSON cache once, then discard all parsed metadata from RAM.
  if(!loaded){
    Catalogue parsed; String parseError;
    if(parseCatalogueFile(kCachePath,parsed,parseError) && writeIndexCache(parsed)){
      count=static_cast<uint16_t>(parsed.firmwares.size()); updated=parsed.updated; loaded=count>0; error="";
    } else error=parseError.isEmpty()?"Catalogue parsed, but local firmware index could not be written.":parseError;
  }
  if(!loaded && SD_MMC.exists(kBackupPath)){
    Catalogue backup; String backupError;
    if(parseCatalogueFile(kBackupPath,backup,backupError) && writeIndexCache(backup)){
      if(SD_MMC.exists(kCachePath)) SD_MMC.remove(kCachePath);
      if(SD_MMC.rename(kBackupPath,kCachePath)){count=static_cast<uint16_t>(backup.firmwares.size());loaded=count>0;error="";}
      else error="Backup is valid but could not be restored";
    } else error=backupError;
  }
  if(!loaded){if(!error.isEmpty())status_="Cache rejected: "+error;return false;}
  if(SD_MMC.exists(kBackupPath)) SD_MMC.remove(kBackupPath);
  catalogue_.clear(); entryCount_=count; hasCache_=true; state_=HubState::Cached;
  status_="SD cache: "+String(entryCount_)+" entries"; return true;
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

  if (!SD_MMC.exists("/NEXUS")) SD_MMC.mkdir("/NEXUS");
  if (!SD_MMC.exists(kCacheDir)) SD_MMC.mkdir(kCacheDir);

  // Keep a validated partial response on SD. If the connection drops, retry
  // from its current byte offset using HTTP Range; only accept a 206 response
  // whose Content-Range begins at exactly that offset.
  size_t received = 0;
  if (SD_MMC.exists(kTempPath)) {
    File partial = SD_MMC.open(kTempPath, FILE_READ);
    if (partial) {
      received = partial.size();
      partial.close();
    }
    if (received > kMaxBytes) {
      SD_MMC.remove(kTempPath);
      received = 0;
    }
  }

  bool completed = false;
  String lastFailure = "connection interrupted";
  String acceptedEtag;
  for (int attempt = 0; attempt < 6 && !completed; ++attempt) {
    if (attempt > 0) {
      setStateStatus(HubState::Fetching,
          "Resuming catalogue at " + String(received) + " bytes (attempt " +
          String(attempt + 1) + "/6)");
      // Let the ESP32 station reconnect after a brief Wi-Fi interruption.
      const uint32_t waitStart = millis();
      while (WiFi.status() != WL_CONNECTED && millis() - waitStart < 20000) {
        vTaskDelay(pdMS_TO_TICKS(250));
      }
      if (WiFi.status() != WL_CONNECTED) {
        lastFailure = "Wi-Fi did not reconnect";
        continue;
      }
    }

    CatalogueResponseHeaders headers;
    esp_http_client_config_t config = {};
    config.url = kCatalogueUrl;
    config.event_handler = captureHttpHeader;
    config.user_data = &headers;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.timeout_ms = 30000;
    config.buffer_size = kHttpBufferSize;
    config.buffer_size_tx = 8192;
    config.user_agent = "NEXUS-1-FirmwareHub/0.3.8";

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
      lastFailure = "Could not initialise HTTPS client";
      continue;
    }
    esp_http_client_set_header(client, "Accept", "application/json");
    if (!etag.isEmpty()) esp_http_client_set_header(client, "If-None-Match", etag.c_str());
    if (received > 0) {
      const String range = "bytes=" + String(received) + "-";
      esp_http_client_set_header(client, "Range", range.c_str());
      if (!acceptedEtag.isEmpty()) {
        esp_http_client_set_header(client, "If-Range", acceptedEtag.c_str());
      }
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

    if (code == HTTP_CODE_NOT_MODIFIED && received == 0) {
      esp_http_client_close(client);
      esp_http_client_cleanup(client);
      if (hasCache()) {
        setStateStatus(HubState::Ready, "Online: catalogue unchanged");
      } else {
        setStateStatus(HubState::Failed, "Server says unchanged, but no cache exists");
      }
      return;
    }

    if (code != HTTP_CODE_OK && code != HTTP_CODE_PARTIAL_CONTENT) {
      if (code == 416 && received > 0) {
        // A server may answer 416 when the retained file is already complete.
        // The full JSON parser below remains the final validity check.
        File partial = SD_MMC.open(kTempPath, FILE_READ);
        const size_t size = partial ? partial.size() : 0;
        if (partial) partial.close();
        if (size == received) {
          completed = true;
          esp_http_client_close(client);
          esp_http_client_cleanup(client);
          break;
        }
      }
      lastFailure = transportError.isEmpty()
          ? "HTTPS response " + String(code) + (redirected ? " after redirect" : "")
          : transportError;
      esp_http_client_close(client);
      esp_http_client_cleanup(client);
      continue;
    }

    // A 206 response must match the exact offset requested. A normal 200
    // means the server ignored Range (or If-Range changed): safely restart.
    size_t rangeStart = 0, totalLength = 0;
    if (code == HTTP_CODE_PARTIAL_CONTENT) {
      if (!parseContentRange(headers.contentRange, rangeStart, totalLength) ||
          rangeStart != received || totalLength > kMaxBytes) {
        lastFailure = "Invalid or mismatched Content-Range";
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        continue;
      }
    } else {
      if (received > 0) {
        received = 0;
        if (SD_MMC.exists(kTempPath)) SD_MMC.remove(kTempPath);
      }
      if (contentLength > static_cast<int64_t>(kMaxBytes)) {
        lastFailure = "Catalogue exceeds 4 MiB safety limit";
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        break;
      }
      totalLength = contentLength >= 0 ? static_cast<size_t>(contentLength) : 0;
    }

    if (contentLength > static_cast<int64_t>(kMaxBytes) ||
        (totalLength && totalLength > kMaxBytes)) {
      lastFailure = "Catalogue exceeds 4 MiB safety limit";
      esp_http_client_close(client);
      esp_http_client_cleanup(client);
      break;
    }
    if (!headers.etag.isEmpty()) acceptedEtag = headers.etag;

    FILE* out = fopen("/sdcard/NEXUS/HUB/catalog.tmp", received > 0 ? "ab" : "wb");
    if (!out) {
      lastFailure = "Cannot open catalogue cache file";
      esp_http_client_close(client);
      esp_http_client_cleanup(client);
      break;
    }

    std::unique_ptr<uint8_t, decltype(&free)> downloadBuffer(
        static_cast<uint8_t*>(heap_caps_malloc(kHttpBufferSize, MALLOC_CAP_SPIRAM)), free);
    if (!downloadBuffer) {
      downloadBuffer.reset(static_cast<uint8_t*>(heap_caps_malloc(kHttpBufferSize, MALLOC_CAP_INTERNAL)));
    }
    if (!downloadBuffer) {
      fclose(out);
      lastFailure = "Not enough RAM for HTTPS download buffer";
      esp_http_client_close(client);
      esp_http_client_cleanup(client);
      break;
    }

    size_t attemptBytes = 0;
    bool failed = false;
    for (;;) {
      const int count = esp_http_client_read(client,
          reinterpret_cast<char*>(downloadBuffer.get()), kHttpBufferSize);
      if (count < 0) {
        failed = true;
        lastFailure = "HTTPS read interrupted: " + String(esp_http_client_get_errno(client));
        break;
      }
      if (count == 0) {
        if (!esp_http_client_is_complete_data_received(client)) {
          failed = true;
          lastFailure = "Server closed before the full catalogue arrived";
        }
        break;
      }
      const size_t bytes = static_cast<size_t>(count);
      if (received + bytes > kMaxBytes ||
          (totalLength && received + bytes > totalLength)) {
        failed = true;
        lastFailure = "Catalogue length exceeded server declaration";
        break;
      }
      if (fwrite(downloadBuffer.get(), 1, bytes, out) != bytes) {
        failed = true;
        lastFailure = "SD write failed";
        break;
      }
      received += bytes;
      attemptBytes += bytes;
      if ((received & 0x3FFF) < bytes) {
        setStateStatus(HubState::Fetching,
            "Caching catalogue: " + String(received) +
            (totalLength ? "/" + String(totalLength) : " bytes"));
      }
      vTaskDelay(1);
    }

    const bool flushOk = fflush(out) == 0;
    const long storedLength = ftell(out);
    const size_t storedBytes = storedLength >= 0 ? static_cast<size_t>(storedLength) : 0;
    const bool closeOk = fclose(out) == 0;
    const bool bodyComplete = esp_http_client_is_complete_data_received(client);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (!failed && (!bodyComplete || !flushOk || !closeOk || storedBytes != received)) {
      failed = true;
      lastFailure = "Incomplete HTTPS body or SD write";
    }
    if (!failed && contentLength >= 0 &&
        attemptBytes != static_cast<size_t>(contentLength)) {
      failed = true;
      lastFailure = "HTTP Content-Length mismatch";
    }
    if (!failed && totalLength && received != totalLength) {
      failed = true;
      lastFailure = "Catalogue transfer ended before Content-Range total";
    }

    if (failed) {
      // Keep the partial file for the next Range request. Never parse or
      // promote it until the entire declared response has arrived.
      continue;
    }
    completed = true;
  }

  if (!completed) {
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed,
        "Catalogue transfer paused at " + String(received) +
        " bytes; retry on next refresh (" + lastFailure + ")");
    return;
  }

  File finalTemp = SD_MMC.open(kTempPath, FILE_READ);
  const size_t finalSize = finalTemp ? finalTemp.size() : 0;
  if (finalTemp) finalTemp.close();
  if (!finalSize || finalSize > kMaxBytes || finalSize != received) {
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed,
                   "Partial catalogue file failed final size check");
    return;
  }

  String error, updated;
  uint16_t parsedCount = 0;
  if (!writeIndexCacheFromJson(kTempPath, parsedCount, updated, error)) {
    SD_MMC.remove(kTempPath);
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed,
                   "Catalogue rejected: " + error);
    return;
  }
  if (!promoteCache(acceptedEtag)) {
    setStateStatus(hasCache() ? HubState::Cached : HubState::Failed,
                   "Firmware index saved, but catalogue cache promotion failed");
    return;
  }
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  catalogue_.clear();
  entryCount_ = parsedCount;
  hasCache_ = true;
  state_ = HubState::Ready;
  status_ = "Online catalogue: " + String(entryCount_) + " entries";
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

  // Catalogue SHA-256 proves the downloaded bytes match the publisher's
  // manifest. Independently validate the FM1 package's own structure and
  // internal CRCs before promoting it into the usable SD firmware library.
  setStateStatus(HubState::Downloading, "Checking FM1 image structure and CRCs...");
  File packageCheck = SD_MMC.open(tempPath, FILE_READ);
  fm1pkg::ValidationResult packageResult;
  const bool packageOpened = static_cast<bool>(packageCheck);
  const bool packageValid = packageOpened &&
      fm1pkg::validate(packageCheck, packageResult) &&
      packageResult.integrityValid &&
      isFm1IndexProduct(String(packageResult.product));
  if (packageCheck) packageCheck.close();
  const bool catalogueIdentityMatches =
      packageValid && sameFm1ProductIdentity(entry.product,
                                             String(packageResult.product));
  if (!packageValid || !catalogueIdentityMatches) {
    SD_MMC.remove(tempPath);
    const String reason = !packageOpened ? "cannot reopen downloaded package" :
        (!packageResult.headerValid ? packageResult.reason :
         (!packageResult.integrityValid ? packageResult.reason :
          (!catalogueIdentityMatches ? "FM1 product identity differs from catalogue" :
           "package is not identified as FM1")));
    setStateStatus(hasCache_ ? HubState::Cached : HubState::Failed,
                   "Package rejected: " + reason);
    return;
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
  const uint16_t count = entryCount_;
  if (mutex_) xSemaphoreGive(mutex_);
  return count;
}
bool FirmwareHubService::entryAt(uint16_t index, FirmwareEntry& out) const {
  if (mutex_) xSemaphoreTake(mutex_, portMAX_DELAY);
  const bool valid = index < entryCount_;
  if (mutex_) xSemaphoreGive(mutex_);
  if (!valid) return false;
  return readIndexEntry(kIndexPath, index, out);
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
