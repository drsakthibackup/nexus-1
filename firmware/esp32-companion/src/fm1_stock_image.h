// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <FS.h>
#include <stdint.h>
#include <stddef.h>

// FM-1 .fwsc wire image: 20 product-marker bytes are excluded from the
// image requested by the stock MIDI update loader. The source stays on SD.
namespace nexus::fm1stock {
constexpr uint32_t kMarkerBlocks = 20;
constexpr uint32_t kBlockBytes = 48;
constexpr uint32_t kDataBytes = 47;
constexpr uint32_t kMarkerRegion = kMarkerBlocks * kDataBytes;

// Read an arbitrary logical-image range without copying the entire package
// into RAM. Call only after the existing package validator has succeeded.
// Returns false on truncation, seek/read error or out-of-range request.
inline bool readLogical(File& package, uint32_t address, uint8_t* output, size_t count) {
  if (!output || !count || !package || package.size() < kMarkerBlocks*kBlockBytes)
    return false;
  const uint64_t logicalSize = uint64_t(package.size()) - kMarkerBlocks;
  if (uint64_t(address) + count > logicalSize) return false;
  size_t done = 0;
  while (done < count) {
    const uint32_t logical = address + uint32_t(done);
    uint32_t physical;
    size_t chunk = count - done;
    if (logical < kMarkerRegion) {
      const uint32_t block = logical / kDataBytes;
      const uint32_t within = logical % kDataBytes;
      physical = block*kBlockBytes + within;
      const size_t remaining = kDataBytes-within;
      if (chunk > remaining) chunk = remaining;
    } else {
      physical = logical + kMarkerBlocks;
    }
    if (!package.seek(physical) || package.read(output+done, chunk) != int(chunk))
      return false;
    done += chunk;
  }
  return true;
}
} // namespace nexus::fm1stock
