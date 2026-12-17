#include "fm1dock_session.h"
#include <Arduino.h>
#include <string.h>
#include <tusb.h>
#include "../../../shared/protocol/fm1dock_sysex.h"

namespace nexus::dock {
namespace {
enum class Phase : uint8_t { Idle, Waiting, Ready, Timeout, Rejected, Error };
Phase phase = Phase::Idle;
uint8_t targetIndex = 0xFF;
uint8_t sequence = 1;
uint32_t requestedAt = 0;
bool requestSent = false;
uint8_t rx[160];
size_t rxSize = 0;
uint8_t decoded[96];
uint8_t proto = 0, abi = 0, modules = 0;

void consumeByte(uint8_t b) {
  if (b == 0xF0) { rxSize = 0; rx[rxSize++] = b; return; }
  if (!rxSize) return;
  if (rxSize < sizeof(rx)) rx[rxSize++] = b;
  else { rxSize = 0; phase = Phase::Error; return; }
  if (b != 0xF7) return;

  // Only accept the matching fm1-dock HELLO reply (command 0x41).
  if (rxSize < 8 || rx[1] != 0x7D || rx[2] != 0x48 || rx[3] != 0x42 ||
      rx[4] != 0x41 || rx[5] != sequence) { rxSize = 0; return; }

  nexus1::fm1dock::Message message{};
  const auto result = nexus1::fm1dock::decode(rx, rxSize, decoded, sizeof(decoded), message);
  if (result != nexus1::fm1dock::DecodeResult::Ok || message.command != 0x01 ||
      message.sequence != sequence || message.payload_size < 68) {
    phase = Phase::Rejected;
    rxSize = 0;
    return;
  }
  if (message.payload[0] != 0) {
    phase = Phase::Rejected;
  } else {
    proto = message.payload[1];
    abi = message.payload[2];
    modules = message.payload[3];
    phase = Phase::Ready;
  }
  rxSize = 0;
}
}

void begin(uint8_t midiIndex) {
  targetIndex = midiIndex;
  phase = Phase::Idle;
  requestSent = false;
  rxSize = 0;
  requestedAt = millis();
  proto = abi = modules = 0;
}

void end(uint8_t midiIndex) {
  if (targetIndex != midiIndex) return;
  targetIndex = 0xFF;
  phase = Phase::Idle;
  requestSent = false;
  rxSize = 0;
}

void poll() {
  if (targetIndex == 0xFF || phase == Phase::Ready || phase == Phase::Rejected ||
      phase == Phase::Error || phase == Phase::Timeout) return;
  if (!requestSent) {
    if (millis() - requestedAt < 500) return;
    uint8_t frame[16];
    const size_t n = nexus1::fm1dock::encode(0x01, sequence, nullptr, 0, frame, sizeof(frame));
    if (!n || !tuh_midi_mounted(targetIndex)) { phase = Phase::Error; return; }
    const uint32_t queued = tuh_midi_stream_write(targetIndex, 0, frame, n);
    tuh_midi_write_flush(targetIndex);
    if (queued != n) { phase = Phase::Error; return; }
    requestSent = true;
    requestedAt = millis();
    phase = Phase::Waiting;
    return;
  }
  if (phase == Phase::Waiting && millis() - requestedAt > 1800) phase = Phase::Timeout;
}

void onMidiPackets(uint8_t midiIndex, const uint8_t* packets, uint32_t byteCount) {
  if (midiIndex != targetIndex || !packets) return;
  for (uint32_t i = 0; i + 4 <= byteCount; i += 4) {
    const uint8_t cin = packets[i] & 0x0F;
    const uint8_t* p = packets + i + 1;
    if (cin == 0x04) { consumeByte(p[0]); consumeByte(p[1]); consumeByte(p[2]); }
    else if (cin == 0x05) consumeByte(p[0]);
    else if (cin == 0x06) { consumeByte(p[0]); consumeByte(p[1]); }
    else if (cin == 0x07) { consumeByte(p[0]); consumeByte(p[1]); consumeByte(p[2]); }
  }
}

const char* statusText() {
  switch (phase) {
    case Phase::Idle: return "DOCK: WAITING";
    case Phase::Waiting: return "DOCK: HELLO SENT";
    case Phase::Ready: return "DOCK: READ-ONLY LINK OK";
    case Phase::Timeout: return "DOCK: NO HELLO REPLY";
    case Phase::Rejected: return "DOCK: REPLY INVALID";
    case Phase::Error: return "DOCK: MIDI SEND ERROR";
  }
  return "DOCK: UNKNOWN";
}
bool helloValid() { return phase == Phase::Ready; }
uint8_t protocolVersion() { return proto; }
uint8_t abiVersion() { return abi; }
uint8_t moduleCount() { return modules; }
}
