// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace nexus::fm1os {
// This updater handles the fixed FM1 resident layout only. USB product names
// are shared across multiple OS releases, so read INFO for the version.
constexpr uint32_t kFlashStart = 1024, kFlashBytes = 0x93000;
constexpr uint32_t kLoaderStart = kFlashStart + kFlashBytes;
constexpr uint32_t kLoaderBytes = 7962, kImageBytes = kLoaderStart + kLoaderBytes;
constexpr uint32_t kPackageBytes = kImageBytes + 20;
constexpr char kProduct[] = "FM-1_921";
constexpr char kLoader[] = "ota-FM-1_900";
constexpr char kLoaderSha[] = "d021b4ee321a3aec745d179264ef06c784f872595e1672a370e63e1132af6161";
constexpr char kFirstSha[] = "0abe7478d2753fe98dfefedd04f6e42f3c90690d13ea32385374e2f786cd5c89";

struct Release {
  unsigned minor = 0, build = 0;
  char digest[65]{};
  char version[16]{}, id[12]{};
  bool configure(unsigned v, unsigned b, const char* hash) {
    if (v < 2 || v > 99 || !b || b > 99999 || !hash || strlen(hash) != 64 ||
        strspn(hash, "0123456789abcdef") != 64) return false;
    // The initial production pair additionally has a compiled-in digest.
    if (v == 2 && (b != 4 || strcmp(hash, kFirstSha))) return false;
    minor = v; build = b;
    memcpy(digest, hash, 65);
    snprintf(version, sizeof(version), "NEXUS OS 0.%u", v);
    snprintf(id, sizeof(id), "NX%02u-P%u", v, b);
    return true;
  }
};

// Called only on private, fully downloaded bytes. The input is consumed.
// No SD files or Firmware Hub entries are ever accepted as an update source.
bool unpackResident(uint8_t* bytes, size_t size);
} // namespace nexus::fm1os
