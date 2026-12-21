// SPDX-License-Identifier: GPL-3.0-only
#include "fm1_os_update.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <mbedtls/sha256.h>
#include <esp_heap_caps.h>

namespace nexus::fm1os::channel {
namespace {
constexpr char kOrigin[]="https://drsakthibackup.github.io/nexus-1/";
bool get(HTTPClient& http, WiFiClientSecure& client, const String& path) {
  client.useBuiltinCACertBundle();
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if (!http.begin(client,String(kOrigin)+path)) return false;
  http.addHeader("Cache-Control","no-cache");
  return http.GET()==HTTP_CODE_OK;
}
bool matches(const uint8_t* data,size_t n,const char* hash) {
  uint8_t digest[32];
  if (mbedtls_sha256(data,n,digest,0)!=0) return false;
  constexpr char hex[]="0123456789abcdef";
  for (unsigned i=0;i<32;++i)
    if (hash[i*2]!=hex[digest[i]>>4] || hash[i*2+1]!=hex[digest[i]&15]) return false;
  return true;
}
}

const char* latest(Release& release) {
  if (WiFi.status()!=WL_CONNECTED) return "CONNECT WI-FI IN SETTINGS";
  WiFiClientSecure client;
  HTTPClient http;
  if (!get(http,client,"nexus-os-fm1.json")) return "FM1 CHANNEL UNAVAILABLE";
  const int length=http.getSize();
  if (length<=0 || length>1024) return "INVALID FM1 RELEASE SIZE";
  char body[1025]{};
  if (http.getStream().readBytes(body,length)!=size_t(length)) return "RELEASE READ INTERRUPTED";
  http.end();
  JsonDocument doc;
  if (deserializeJson(doc,body,length) ||
      strcmp(doc["channel"]|"","nexus-os-fm1") || strcmp(doc["product"]|"",kProduct) ||
      strcmp(doc["loader"]|"",kLoader) || (doc["abi"]|0)!=2 ||
      (doc["size"]|0u)!=kPackageBytes ||
      !release.configure(doc["minor"]|0u,doc["build"]|0u,doc["sha256"]|""))
    return "UNSUPPORTED FM1 RELEASE";
  return nullptr;
}

void releaseImage(uint8_t* image) { heap_caps_free(image); }

const char* fetch(const Release& release, uint8_t*& image, Progress progress) {
  if (WiFi.status()!=WL_CONNECTED) return "CONNECT WI-FI IN SETTINGS";
  WiFiClientSecure client;
  HTTPClient http;
  // No server-provided URL, redirects, local file, or streaming while flashing.
  String path=String("firmware/nexus-os-fm1-")+release.id+".fwsc";
  if (!get(http,client,path) || http.getSize()!=int(kPackageBytes)) return "CHECK DOWNLOAD OR WI-FI";
  image=static_cast<uint8_t*>(heap_caps_malloc(kPackageBytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
  if (!image) return "NOT ENOUGH PSRAM";
  auto* stream=http.getStreamPtr();
  uint32_t start=millis(), last=start, have=0;
  while (have<kPackageBytes) {
    if (WiFi.status()!=WL_CONNECTED || millis()-start>120000 || millis()-last>15000) {
      http.end();
      releaseImage(image);
      image=nullptr;
      return "DOWNLOAD INTERRUPTED";
    }
    const int available=stream->available();
    if (available<=0) {
      if (!http.connected()) {
        http.end();
        releaseImage(image);
        image=nullptr;
        return "INCOMPLETE DOWNLOAD";
      }
      delay(2);
      continue;
    }
    uint32_t n=kPackageBytes-have;
    if (n>4096) n=4096;
    if (n>uint32_t(available)) n=uint32_t(available);
    int received=stream->read(image+have,n);
    if (received<=0) {
      http.end();
      releaseImage(image);
      image=nullptr;
      return "DOWNLOAD READ ERROR";
    }
    have+=uint32_t(received);
    last=millis();
    if (progress) progress(have*100u/kPackageBytes);
    delay(1);
  }
  http.end();
  if (!matches(image,kPackageBytes,release.digest)) {
    releaseImage(image); image=nullptr; return "PACKAGE HASH MISMATCH";
  }
  if (!unpackResident(image,kPackageBytes)) {
    releaseImage(image); image=nullptr; return "INVALID FM1 PACKAGE";
  }
  if (!matches(image+kLoaderStart,kLoaderBytes,kLoaderSha)) {
    releaseImage(image); image=nullptr; return "WRONG UPDATE LOADER";
  }
  return nullptr;
}
} // namespace nexus::fm1os::channel

#include <Preferences.h>
namespace nexus::fm1os::journal {
constexpr char kKey[]="fm1pending";
bool read(Pending& pending) {
  Preferences p;
  if (!p.begin("nx-os",true)) return false;
  const bool ok=p.getBytesLength(kKey)==sizeof(pending) &&
                p.getBytes(kKey,&pending,sizeof(pending))==sizeof(pending);
  p.end();
  return ok;
}
bool save(const Pending& pending) {
  Preferences p;
  if (!p.begin("nx-os",false)) return false;
  const bool wrote=p.putBytes(kKey,&pending,sizeof(pending))==sizeof(pending);
  p.end();
  Pending back{};
  return wrote && read(back) && !memcmp(&pending,&back,sizeof(pending));
}
void clear() {
  Preferences p;
  if (p.begin("nx-os",false)) {
    if (p.isKey(kKey)) p.remove(kKey);
    p.end();
  }
}
}
