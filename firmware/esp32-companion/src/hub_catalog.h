#pragma once

#include <Arduino.h>
#include <vector>

namespace nexus {
namespace hub {

struct FirmwareEntry {
  String key;
  String name;
  String author;
  String version;
  String date;
  String description;
  String packageUrl;
  String fileName;
  String product;
  String sha256;
  String kind;
  uint32_t size = 0;
  bool beta = false;
  bool stock = false;
  bool keyboard = false;
  bool mouse = false;
};

struct Catalogue {
  String updated;
  std::vector<FirmwareEntry> firmwares;
  uint16_t rejectedEntries = 0;
  void clear();
};

// Parses mutant.cloud's catalogue.json into a bounded, validated NEXUS data model.
// This only indexes package metadata; it does not download or install firmware.
bool parseCatalogueJson(const String& json, Catalogue& out, String& error);
using FirmwareEntrySink = bool (*)(const FirmwareEntry& entry, void* context);
bool parseCatalogueFile(const char* path, Catalogue& out, String& error);
bool parseCatalogueFileToSink(const char* path, String& updated, uint16_t& count,
                              String& error, FirmwareEntrySink sink, void* context);

}  // namespace hub
}  // namespace nexus
