#pragma once
/*
 * NEXUS-1 fm1-dock-compatible SysEx framing.
 *
 * This implements only the outer frame/CRC layer. Command payload layouts and
 * device state transitions remain governed by the matching fm1-dock version.
 *
 * Upstream protocol reference: joakimeriksson/fm1-dock tools/hbdeploy.py
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include <stddef.h>
#include <stdint.h>

namespace nexus1::fm1dock {

constexpr uint8_t kSysexStart = 0xF0;
constexpr uint8_t kSysexEnd = 0xF7;
constexpr uint8_t kManufacturer[3] = {0x7D, 0x48, 0x42};
// SysEx frames are deliberately bounded; larger firmware images are chunked.
constexpr size_t kMaxPayload = 1024u;
constexpr size_t kMaxPacked = ((kMaxPayload + 4u) * 8u + 6u) / 7u;

struct Message {
  uint8_t command;
  uint8_t sequence;
  const uint8_t* payload;
  size_t payload_size;
};

enum class DecodeResult : uint8_t {
  Ok,
  TooShort,
  BadBoundary,
  WrongManufacturer,
  InvalidSevenBitData,
  PayloadTooLarge,
  BadCrc,
  OutputTooSmall
};

inline uint32_t crc32(const uint8_t* data, size_t size) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < size; ++i) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
  }
  return crc ^ 0xFFFFFFFFu;
}

inline size_t packedSize(size_t bytes) {
  return (bytes * 8u + 6u) / 7u;
}

// Pack 8-bit bytes into MIDI-safe 7-bit bytes, least-significant bits first.
inline size_t pack7(const uint8_t* input, size_t input_size,
                    uint8_t* output, size_t output_capacity) {
  const size_t required = packedSize(input_size);
  if (required > output_capacity) return 0;
  uint32_t accumulator = 0;
  uint8_t bits = 0;
  size_t written = 0;
  for (size_t i = 0; i < input_size; ++i) {
    accumulator |= static_cast<uint32_t>(input[i]) << bits;
    bits = static_cast<uint8_t>(bits + 8u);
    while (bits >= 7u) {
      output[written++] = static_cast<uint8_t>(accumulator & 0x7Fu);
      accumulator >>= 7u;
      bits = static_cast<uint8_t>(bits - 7u);
    }
  }
  if (bits) output[written++] = static_cast<uint8_t>(accumulator & 0x7Fu);
  return written;
}

inline size_t unpack7(const uint8_t* input, size_t input_size,
                      uint8_t* output, size_t output_capacity) {
  const size_t required = (input_size * 7u) / 8u;
  if (required > output_capacity) return 0;
  uint32_t accumulator = 0;
  uint8_t bits = 0;
  size_t written = 0;
  for (size_t i = 0; i < input_size; ++i) {
    if (input[i] & 0x80u) return 0;
    accumulator |= static_cast<uint32_t>(input[i]) << bits;
    bits = static_cast<uint8_t>(bits + 7u);
    if (bits >= 8u) {
      output[written++] = static_cast<uint8_t>(accumulator & 0xFFu);
      accumulator >>= 8u;
      bits = static_cast<uint8_t>(bits - 8u);
    }
  }
  return written;
}

inline size_t encode(uint8_t command, uint8_t sequence,
                     const uint8_t* payload, size_t payload_size,
                     uint8_t* output, size_t output_capacity) {
  if (payload_size > kMaxPayload) return 0;
  const size_t raw_size = payload_size + 4u;
  const size_t packed_size = packedSize(raw_size);
  const size_t total_size = 6u + packed_size + 1u;
  if (total_size > output_capacity) return 0;

  // Stream payload and CRC through a bounded temporary raw buffer.
  // The caller's payload is not modified.
  // Maximum temporary is bounded by the documented receive limit plus CRC.
  static uint8_t raw[kMaxPayload + 4u];
  for (size_t i = 0; i < payload_size; ++i) raw[i] = payload[i];
  const uint32_t crc = crc32(payload, payload_size);
  raw[payload_size + 0] = static_cast<uint8_t>(crc);
  raw[payload_size + 1] = static_cast<uint8_t>(crc >> 8);
  raw[payload_size + 2] = static_cast<uint8_t>(crc >> 16);
  raw[payload_size + 3] = static_cast<uint8_t>(crc >> 24);

  output[0] = kSysexStart;
  output[1] = kManufacturer[0];
  output[2] = kManufacturer[1];
  output[3] = kManufacturer[2];
  output[4] = command;
  output[5] = sequence & 0x7Fu;
  const size_t packed = pack7(raw, raw_size, output + 6, output_capacity - 7u);
  if (packed != packed_size) return 0;
  output[6u + packed] = kSysexEnd;
  return total_size;
}

inline DecodeResult decode(const uint8_t* frame, size_t frame_size,
                           uint8_t* payload_out, size_t payload_capacity,
                           Message& message) {
  if (frame_size < 11u) return DecodeResult::TooShort;
  if (frame[0] != kSysexStart || frame[frame_size - 1u] != kSysexEnd)
    return DecodeResult::BadBoundary;
  for (size_t i = 0; i < 3u; ++i)
    if (frame[1u + i] != kManufacturer[i]) return DecodeResult::WrongManufacturer;
  if ((frame[5] & 0x80u) || (frame[4] & 0x80u))
    return DecodeResult::InvalidSevenBitData;

  const size_t packed_len = frame_size - 7u;
  const size_t raw_capacity = (packed_len * 7u) / 8u;
  if (raw_capacity < 4u) return DecodeResult::TooShort;
  if (raw_capacity - 4u > kMaxPayload) return DecodeResult::PayloadTooLarge;
  if (raw_capacity - 4u > payload_capacity) return DecodeResult::OutputTooSmall;

  // Decode into bounded temporary storage so CRC is checked before exposing data.
  static uint8_t raw[kMaxPayload + 4u];
  const size_t raw_len = unpack7(frame + 6u, packed_len, raw, sizeof(raw));
  if (raw_len < 4u) return DecodeResult::TooShort;
  const size_t payload_len = raw_len - 4u;
  const uint32_t expected = static_cast<uint32_t>(raw[payload_len]) |
      (static_cast<uint32_t>(raw[payload_len + 1u]) << 8) |
      (static_cast<uint32_t>(raw[payload_len + 2u]) << 16) |
      (static_cast<uint32_t>(raw[payload_len + 3u]) << 24);
  if (crc32(raw, payload_len) != expected) return DecodeResult::BadCrc;

  for (size_t i = 0; i < payload_len; ++i) payload_out[i] = raw[i];
  message.command = frame[4] & 0x3Fu;
  message.sequence = frame[5];
  message.payload = payload_out;
  message.payload_size = payload_len;
  return DecodeResult::Ok;
}

}  // namespace nexus1::fm1dock
