#include "hub_catalog.h"

#include <ArduinoJson.h>
#include <SD_MMC.h>
#include <algorithm>

namespace nexus {
namespace hub {
namespace {

constexpr size_t MAX_CATALOGUE_BYTES = 4 * 1024 * 1024;
constexpr size_t MAX_FIRMWARE_ENTRIES = 4096;

bool isHexSha256(const String& value) {
  if (value.length() != 64) return false;
  for (size_t i = 0; i < value.length(); ++i) {
    const char c = value[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
          (c >= 'A' && c <= 'F'))) return false;
  }
  return true;
}

String lastPathPart(const String& value) {
  const int slash = value.lastIndexOf('/');
  return slash >= 0 ? value.substring(slash + 1) : value;
}

String canonicalFm1Product(String product) {
  product.trim();
  if (product.length() >= 4 && product.substring(0, 4).equalsIgnoreCase("ota-"))
    product = product.substring(4);
  return product;
}

bool isSupportedDeviceProduct(const String& product) {
  const String canonical = canonicalFm1Product(product);
  const bool fm1 = canonical.equalsIgnoreCase("FM-1") || canonical.substring(0, 5).equalsIgnoreCase("FM-1_");
  const bool smk37 = canonical.startsWith("SMK-37") || canonical.startsWith("MKE-P37");
  return fm1 || smk37;
}

bool readEntry(const String& key, JsonObjectConst object, FirmwareEntry& entry) {
  entry.key = key;
  entry.name = object["name"] | "";
  entry.author = object["author"] | "";
  entry.version = object["version"] | "";
  entry.date = object["date"] | "";
  entry.description = object["what"] | "";
  entry.packageUrl = object["pkg"] | "";
  entry.fileName = object["file"] | "";
  entry.product = object["product"] | "";
  entry.sha256 = object["sha256"] | "";
  entry.size = object["size"] | 0;
  entry.beta = object["beta"] | false;
  entry.stock = object["stock"] | false;

  if (entry.fileName.isEmpty()) entry.fileName = lastPathPart(entry.packageUrl);

  JsonObjectConst hid = object["hid"].as<JsonObjectConst>();
  entry.keyboard = hid["keyboard"] | false;
  entry.mouse = hid["mouse"] | false;

  JsonVariantConst kind = object["kind"];
  if (kind.is<const char*>()) {
    entry.kind = kind.as<const char*>();
  } else if (kind.is<JsonArrayConst>()) {
    JsonArrayConst kinds = kind.as<JsonArrayConst>();
    for (JsonVariantConst item : kinds) {
      if (!entry.kind.isEmpty()) entry.kind += ", ";
      entry.kind += item.as<String>();
    }
  }

  return !entry.name.isEmpty() &&
         entry.packageUrl.startsWith("https://") &&
         !entry.fileName.isEmpty() &&
         entry.fileName.indexOf("..") < 0 &&
         isSupportedDeviceProduct(entry.product) &&
         entry.size > 0 &&
         isHexSha256(entry.sha256);
}

void configureFilter(JsonDocument& filter) {
  filter["updated"] = true;
  const char* fields[] = {"id", "kind", "name", "author", "what", "version",
                          "date", "pkg", "file", "product", "sha256",
                          "size", "beta", "stock"};
  for (const char* field : fields) {
    filter["firmwares"][0][field] = true;
    filter["stock"][field] = true;
  }
  filter["firmwares"][0]["hid"]["keyboard"] = true;
  filter["firmwares"][0]["hid"]["mouse"] = true;
  filter["stock"]["hid"]["keyboard"] = true;
  filter["stock"]["hid"]["mouse"] = true;
}

}  // namespace


namespace {
class HubJsonReader {
 public:
  explicit HubJsonReader(File& f): f_(f) {}
  int read() {
    // FM1 Buddy yields to the board's idle task every 16 KiB while parsing.
    // The catalogue is large enough that a tight SD/JSON loop can starve
    // the ESP32 scheduler and trigger watchdog resets before the list appears.
    if (++sinceYield_ >= 0x4000) {
      sinceYield_ = 0;
      vTaskDelay(1);
    }
    if (back_ >= 0) {
      int c = back_;
      back_ = -1;
      return c;
    }
    return f_.read();
  }
  size_t readBytes(char* b, size_t n) {
    size_t k = 0;
    while (k < n) {
      int c = read();
      if (c < 0) break;
      b[k++] = static_cast<char>(c);
    }
    return k;
  }
  void unread(int c) { back_ = c; }
  int next() {
    int c;
    do { c = read(); } while (c == ' ' || c == '\n' || c == '\r' || c == '\t');
    return c;
  }
 private:
  File& f_;
  int back_ = -1;
  size_t sinceYield_ = 0;
};
void entryFilter(JsonDocument& f){
 const char* keys[]={"id","kind","name","author","what","version","date","pkg","file","product","sha256","size","beta","stock"};
 for(const char* k:keys) f[k]=true;
 // Match FM1 Buddy: retain the complete HID object, whose schema may grow.
 f["hid"]=true;
}
// Skip one JSON value without asking ArduinoJson to read from the shared
// stream. Stream deserializers may read ahead to the delimiter; the outer
// catalogue parser must retain ownership of commas and closing braces.
bool skipJsonValue(HubJsonReader& in, int first) {
 if(first<0) return false;
 int depth=0;
 bool inString=false, escaped=false;
 if(first=='"') inString=true;
 else if(first=='{' || first=='[') depth=1;
 else if(first==',' || first=='}' || first==']') { in.unread(first); return false; }
 for(;;) {
  int ch=in.read();
  if(ch<0) return !inString && depth==0;
  if(inString) {
   if(escaped) escaped=false;
   else if(ch==92) escaped=true;
   else if(ch=='"') {
    inString=false;
    if(depth==0) return true;
   }
   continue;
  }
  if(ch=='"') { inString=true; continue; }
  if(ch=='{' || ch=='[') { ++depth; continue; }
  if(ch=='}' || ch==']') {
   if(depth==0) { in.unread(ch); return true; }
   --depth;
   if(depth==0) return true;
   continue;
  }
  if(depth==0 && (ch==',' || ch==32 || ch==10 || ch==13 || ch==9)) {
   in.unread(ch);
   return true;
  }
 }
}

// Read a complete JSON value into an isolated buffer. ArduinoJson can
// then parse it without reading the catalogue's comma/closing delimiters.
bool readJsonValueRaw(HubJsonReader& in, int first, String& raw) {
 raw = "";
 if (first != '{' && first != '[' && first != '"') return false;
 raw += static_cast<char>(first);
 if (first == '"') {
  bool escaped = false;
  for (;;) {
   int ch = in.read();
   if (ch < 0) return false;
   raw += static_cast<char>(ch);
   if (escaped) escaped = false;
   else if (ch == 92) escaped = true;
   else if (ch == '"') return true;
  }
 }
 int depth = 1;
 bool inString = false, escaped = false;
 while (depth > 0) {
  int ch = in.read();
  if (ch < 0) return false;
  raw += static_cast<char>(ch);
  if (inString) {
   if (escaped) escaped = false;
   else if (ch == 92) escaped = true;
   else if (ch == '"') inString = false;
   continue;
  }
  if (ch == '"') inString = true;
  else if (ch == '{' || ch == '[') ++depth;
  else if (ch == '}' || ch == ']') --depth;
  if (raw.length() > MAX_CATALOGUE_BYTES) return false;
 }
 return true;
}

bool jsonKey(HubJsonReader& in,String& key){
 if(in.read()!='"')return false; key="";
 for(;;){int c=in.read();if(c<0)return false;if(c=='"')return true;if(c=='\\'){c=in.read();if(c<0)return false;}key+=static_cast<char>(c);}
}
}

void Catalogue::clear() {
  updated = "";
  firmwares.clear();
  rejectedEntries = 0;
}

bool parseCatalogueJson(const String& json, Catalogue& out, String& error) {
  out.clear();
  error = "";

  if (json.isEmpty()) {
    error = "Catalogue response is empty.";
    return false;
  }
  if (json.length() > MAX_CATALOGUE_BYTES) {
    error = "Catalogue exceeds the 4 MiB safety limit.";
    return false;
  }

  JsonDocument filter;
  configureFilter(filter);
  JsonDocument document;
  const DeserializationError parseError =
      deserializeJson(document, json, DeserializationOption::Filter(filter));
  if (parseError) {
    error = String("Catalogue JSON is invalid: ") + parseError.c_str();
    return false;
  }

  JsonObjectConst root = document.as<JsonObjectConst>();
  if (root.isNull()) {
    error = "Catalogue root must be a JSON object.";
    return false;
  }
  out.updated = root["updated"] | "";

  auto appendEntry = [&](const String& key, JsonObjectConst object) {
    FirmwareEntry entry;
    if (readEntry(key, object, entry)) {
      if (out.firmwares.size() >= MAX_FIRMWARE_ENTRIES) return false;
      out.firmwares.push_back(entry);
    } else {
      ++out.rejectedEntries;
    }
    return true;
  };

  // Current mutant.cloud schema: { updated, count, firmwares: [...] }.
  // Filter to FM-1 and SMK-37 products so other device families do not consume the index.
  JsonArrayConst current = root["firmwares"].as<JsonArrayConst>();
  if (!current.isNull()) {
    uint16_t ordinal = 0;
    for (JsonVariantConst value : current) {
      JsonObjectConst object = value.as<JsonObjectConst>();
      if (object.isNull()) { ++ordinal; continue; }
      const String product = object["product"] | "";
      if (!isSupportedDeviceProduct(product)) { ++ordinal; continue; }
      if (!appendEntry(String(object["id"] | ordinal), object)) {
        error = "device firmware catalogue exceeds the 4096-entry safety limit.";
        out.clear();
        return false;
      }
      ++ordinal;
    }
  } else {
    // Backward compatibility with the earlier object-keyed catalogue format.
    JsonObjectConst stock = root["stock"].as<JsonObjectConst>();
    if (!stock.isNull() && isSupportedDeviceProduct(String(stock["product"] | ""))) {
      if (!appendEntry("stock", stock)) {
        error = "device firmware catalogue exceeds the 4096-entry safety limit.";
        out.clear();
        return false;
      }
      if (!out.firmwares.empty()) {
        FirmwareEntry& entry = out.firmwares.back();
        entry.stock = true;
        entry.name = "M-VAVE stock";
        if (entry.product.startsWith("FM-1_"))
          entry.name += String(" V") + entry.product.substring(5);
        entry.author = "M-VAVE";
        entry.kind = "stock";
      }
    }

    for (JsonPairConst pair : root) {
      const String key = pair.key().c_str();
      if (key == "updated" || key == "stock") continue;
      JsonObjectConst object = pair.value().as<JsonObjectConst>();
      if (object.isNull()) continue;
      if (!isSupportedDeviceProduct(String(object["product"] | ""))) continue;
      if (!appendEntry(key, object)) {
        error = "device firmware catalogue exceeds the 4096-entry safety limit.";
        out.clear();
        return false;
      }
    }
  }

  std::sort(out.firmwares.begin(), out.firmwares.end(),
            [](const FirmwareEntry& a, const FirmwareEntry& b) {
              if (a.name.equalsIgnoreCase(b.name))
                return a.version.compareTo(b.version) < 0;
              return a.name.compareTo(b.name) < 0;
            });

  if (out.firmwares.empty()) {
    error = "Catalogue parsed, but no supported device packages passed metadata validation.";
    return false;
  }
  return true;
}

bool parseCatalogueFileToSink(const char* path, String& updated, uint16_t& count,
                              String& error, FirmwareEntrySink sink, void* context) {
  updated = "";
  count = 0;
  error = "";
  File file = SD_MMC.open(path, FILE_READ);
  if (!file || !file.size() || file.size() > MAX_CATALOGUE_BYTES) {
    if (file) file.close();
    error = "Catalogue file has invalid size.";
    return false;
  }

  // Port of FM1 Buddy's hubToLines(): ArduinoJson reads directly from the
  // SD stream, retaining only one firmware record in memory at a time.
  HubJsonReader in(file);
  if (in.next() != '{') {
    file.close();
    error = "Catalogue root must be a JSON object.";
    return false;
  }

  JsonDocument firmwareFilter, stockFilter, skipFilter, allFilter;
  entryFilter(firmwareFilter);
  for (const char* field : {"pkg", "product", "sha256", "size"}) {
    stockFilter[field] = true;
  }
  skipFilter.set(false);
  allFilter.set(true);

  bool ok = true;
  uint16_t ordinal = 0;
  auto append = [&](const String& key, JsonObjectConst object, bool stock) -> bool {
    FirmwareEntry entry;
    // Keep this document alive until readEntry has copied every field.
    JsonDocument normalized;
    if (stock) {
      // The upstream stock object contains only the package identity fields.
      // Add the display metadata before passing it through the same validator.
      normalized["name"] = "M-VAVE stock";
      normalized["author"] = "M-VAVE";
      normalized["product"] = object["product"] | "";
      normalized["pkg"] = object["pkg"] | "";
      normalized["file"] = object["file"] | "";
      normalized["sha256"] = object["sha256"] | "";
      normalized["size"] = object["size"] | 0;
      normalized["stock"] = true;
      String product = normalized["product"] | "";
      if (product.startsWith("FM-1_")) {
        normalized["name"] = String("M-VAVE stock V") + product.substring(5);
      }
      object = normalized.as<JsonObjectConst>();
    }
    if (!readEntry(key, object, entry)) {
      // Invalid records are skipped exactly as in the regular parser.
      return true;
    }
    if (stock || entry.stock) {
      entry.stock = true;
      entry.kind = "stock";
      if (stock) entry.author = "M-VAVE";
    }
    if (count >= MAX_FIRMWARE_ENTRIES) return false;
    if (!sink || !sink(entry, context)) { error = "Could not write firmware entry to SD index."; return false; }
    ++count;
    return true;
  };

  for (;;) {
    int c = in.next();
    if (c == '}') break;
    if (c != '"') {
      error = "Invalid catalogue object key.";
      ok = false;
      break;
    }
    in.unread(c);
    String key;
    if (!jsonKey(in, key) || in.next() != ':') {
      error = "Invalid catalogue key/value pair.";
      ok = false;
      break;
    }
    c = in.next();

    if (key == "firmwares" && c == '[') {
      for (;;) {
        c = in.next();
        if (c == ']') break;
        if (c == ',') continue;
        if (c != '{') {
          error = "Invalid firmware record.";
          ok = false;
          break;
        }
        in.unread(c);
        JsonDocument document;
        const DeserializationError parseError =
            deserializeJson(document, in, DeserializationOption::Filter(firmwareFilter));
        if (parseError) {
          error = String("Firmware record JSON is invalid: ") + parseError.c_str();
          ok = false;
          break;
        }
        JsonObjectConst object = document.as<JsonObjectConst>();
        const String product = object["product"] | "";
        if (isSupportedDeviceProduct(product) &&
            !append(String(object["id"] | ordinal), object, false)) {
          error = "device firmware catalogue exceeds the 4096-entry safety limit.";
          ok = false;
          break;
        }
        ++ordinal;
      }
      if (!ok) break;
    } else if (key == "updated" && c == '"') {
      in.unread(c);
      JsonDocument document;
      if (deserializeJson(document, in)) {
        error = "Invalid catalogue update date.";
        ok = false;
        break;
      }
      updated = document.as<String>();
    } else if (key == "stock" && c == '{') {
      in.unread(c);
      JsonDocument document;
      if (deserializeJson(document, in, DeserializationOption::Filter(stockFilter))) {
        error = "Stock firmware JSON is invalid.";
        ok = false;
        break;
      }
      JsonObjectConst object = document.as<JsonObjectConst>();
      if (isSupportedDeviceProduct(String(object["product"] | "")) &&
          !append("stock", object, true)) {
        error = "device firmware catalogue exceeds the 4096-entry safety limit.";
        ok = false;
        break;
      }
    } else if (c == '{' || c == '[' || c == '"') {
      in.unread(c);
      JsonDocument ignored;
      const bool keep = key == "updated";
      const DeserializationError parseError = deserializeJson(
          ignored, in, DeserializationOption::Filter(keep ? allFilter : skipFilter));
      if (parseError) {
        error = "Invalid catalogue metadata JSON.";
        ok = false;
        break;
      }
    } else {
      // Root scalar fields (count, hub, etc.), as in FM1 Buddy.
      while (c >= 0 && c != ',' && c != '}') c = in.read();
      in.unread(c);
    }

    c = in.next();
    if (c == '}') break;
    if (c != ',') {
      error = "Invalid catalogue separator.";
      ok = false;
      break;
    }
  }

  file.close();
  if (!ok) return false;
  if (!count) {
    error = "Catalogue parsed, but no supported device packages passed metadata validation.";
    return false;
  }
  return true;
}


bool parseCatalogueFile(const char* path, Catalogue& out, String& error) {
  out.clear();
  String updated;
  uint16_t count = 0;
  auto collect = [](const FirmwareEntry& entry, void* context) -> bool {
    auto* catalogue = static_cast<Catalogue*>(context);
    catalogue->firmwares.push_back(entry);
    return true;
  };
  if (!parseCatalogueFileToSink(path, updated, count, error, collect, &out)) {
    out.clear();
    return false;
  }
  out.updated = updated;
  std::sort(out.firmwares.begin(), out.firmwares.end(),
            [](const FirmwareEntry& a, const FirmwareEntry& b) {
              if (a.name.equalsIgnoreCase(b.name))
                return a.version.compareTo(b.version) < 0;
              return a.name.compareTo(b.name) < 0;
            });
  return true;
}

}  // namespace hub
}  // namespace nexus
