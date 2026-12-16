#include "hub_catalog.h"

#include <ArduinoJson.h>
#include <algorithm>

namespace nexus {
namespace hub {
namespace {

constexpr size_t MAX_CATALOGUE_BYTES = 2 * 1024 * 1024;
constexpr size_t MAX_FIRMWARE_ENTRIES = 2048;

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

  // Only list packages with enough metadata to verify before they can be offered
  // for download. This is not a substitute for validating the package contents.
  return !entry.name.isEmpty() &&
         entry.packageUrl.startsWith("https://") &&
         !entry.fileName.isEmpty() &&
         entry.fileName.indexOf("..") < 0 &&
         !entry.product.isEmpty() &&
         entry.size > 0 &&
         isHexSha256(entry.sha256);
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
    error = "Catalogue exceeds the 2 MiB safety limit.";
    return false;
  }

  JsonDocument document;
  const DeserializationError parseError = deserializeJson(document, json);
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

  // mutant.cloud stores the stock package separately from named releases.
  JsonObjectConst stock = root["stock"].as<JsonObjectConst>();
  if (!stock.isNull()) {
    FirmwareEntry entry;
    if (readEntry("stock", stock, entry)) {
      entry.stock = true;
      entry.name = "M-VAVE stock";
      if (entry.product.startsWith("FM-1_")) {
        entry.name += String(" V") + entry.product.substring(5);
      }
      entry.author = "M-VAVE";
      entry.kind = "stock";
      out.firmwares.push_back(entry);
    } else {
      ++out.rejectedEntries;
    }
  }

  // Current mutant.cloud catalogues use a "firmwares" array. Older snapshots
  // used named objects at the root, so accept both layouts.
  JsonArrayConst firmwareArray = root["firmwares"].as<JsonArrayConst>();
  if (!firmwareArray.isNull()) {
    uint16_t index = 0;
    for (JsonVariantConst value : firmwareArray) {
      if (out.firmwares.size() >= MAX_FIRMWARE_ENTRIES) {
        error = "Catalogue contains more than 2048 firmware entries; refusing partial index.";
        out.clear();
        return false;
      }
      JsonObjectConst object = value.as<JsonObjectConst>();
      FirmwareEntry entry;
      if (!object.isNull() && readEntry(String(index), object, entry)) {
        out.firmwares.push_back(entry);
      } else {
        ++out.rejectedEntries;
      }
      ++index;
    }
  }

  for (JsonPairConst pair : root) {
    const String key = pair.key().c_str();
    if (key == "updated" || key == "stock" || key == "firmwares") continue;

    JsonObjectConst object = pair.value().as<JsonObjectConst>();
    if (object.isNull()) continue;

    if (out.firmwares.size() >= MAX_FIRMWARE_ENTRIES) {
      error = "Catalogue contains more than 2048 firmware entries; refusing partial index.";
      out.clear();
      return false;
    }

    FirmwareEntry entry;
    if (readEntry(key, object, entry)) {
      out.firmwares.push_back(entry);
    } else {
      ++out.rejectedEntries;
    }
  }

  std::sort(out.firmwares.begin(), out.firmwares.end(),
            [](const FirmwareEntry& a, const FirmwareEntry& b) {
              if (a.name.equalsIgnoreCase(b.name)) {
                return a.version.compareTo(b.version) < 0;
              }
              return a.name.compareTo(b.name) < 0;
            });

  if (out.firmwares.empty()) {
    error = "Catalogue parsed, but no entries passed package metadata validation.";
    return false;
  }
  return true;
}

}  // namespace hub
}  // namespace nexus
