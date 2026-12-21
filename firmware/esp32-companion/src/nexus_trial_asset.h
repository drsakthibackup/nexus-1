#pragma once
// ENSEMBLE is the pinned GPL-3.0-only FM1 resident module from fm1-dock.
// See assets/nexus-os/modules/NOTICE.md for source and licence.
#include <stddef.h>
#include <stdint.h>
namespace nexus::trial {
constexpr size_t kSize=11532;
constexpr uint32_t kCrc=0x10902397u;
constexpr uint32_t kFlashNeed=12288;
constexpr uint32_t kVersion=1;
constexpr uint32_t kCodeDataSize=11020;
constexpr const char* kName="ENSEMBLE";
constexpr const char* kPath="/nexus/modules/ensemble.dock";
extern const uint8_t bytes[kSize];
}
