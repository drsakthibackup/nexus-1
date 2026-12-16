#include "hub_catalog.h"

#include <ArduinoJson.h>
#include <algorithm>

namespace nexus {
namespace hub {
namespace {

constexpr size_t MAX_CATALOGUE_BYTES = 4 * 1024 * 1024;
constexpr size_t MAX_FIRMWARE_ENTRIES = 1024;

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

bool isFm1Product(const String& product) {
  return product.startsWith("FM-1_") || product.equalsIgnoreCase("FM-1") || product.startsWith("ota-FM-1_");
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
         isFm1Product(entry.product) &&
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
    error = "Catalogue exceeds the 6 MiB safety limit.";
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
  // Filter to FM-1 products so other device families do not consume the index.
  JsonArrayConst current = root["firmwares"].as<JsonArrayConst>();
  if (!current.isNull()) {
    uint16_t ordinal = 0;
    for (JsonVariantConst value : current) {
      JsonObjectConst object = value.as<JsonObjectConst>();
      if (object.isNull()) { ++ordinal; continue; }
      const String product = object["product"] | "";
      if (!isFm1Product(product)) { ++ordinal; continue; }
      if (!appendEntry(String(object["id"] | ordinal), object)) {
        error = "FM-1 catalogue exceeds the 1024-entry index limit.";
        out.clear();
        return false;
      }
      ++ordinal;
    }
  } else {
    // Backward compatibility with the earlier object-keyed catalogue format.
    JsonObjectConst stock = root["stock"].as<JsonObjectConst>();
    if (!stock.isNull() && isFm1Product(String(stock["product"] | ""))) {
      if (!appendEntry("stock", stock)) {
        error = "FM-1 catalogue exceeds the 1024-entry index limit.";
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
      if (!isFm1Product(String(object["product"] | ""))) continue;
      if (!appendEntry(key, object)) {
        error = "FM-1 catalogue exceeds the 1024-entry index limit.";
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
    error = "Catalogue parsed, but no FM-1 packages passed metadata validation.";
    return false;
  }
  return true;
}

}  // namespace hub
}  // namespace nexus
