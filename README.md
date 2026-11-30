# NEXUS-1
**The Universal Synth Platform**

NEXUS-1 is a two-device firmware project pairing an M-WAVE FM1 synthesizer host with an ESP32-S3 touchscreen companion.

## Project structure

- `firmware/fm1-host/` — FM1-side host firmware and synth-engine integration.
- `firmware/esp32-companion/` — ESP32-S3 touchscreen application.
- `shared/protocol/` — versioned messages and shared protocol definitions.
- `docs/` — architecture, protocol decisions, and project roadmap.
- `tests/` — protocol and host-side tests.
- `assets/` — project artwork and UI references.

## Design goals

1. Keep a stable FM1 host and support compatible, swappable synth engines where the FM1 hardware and runtime permit.
2. Use the ESP32-S3 as the library, control, preset, and deployment companion.
3. Build a responsive touchscreen interface, targeting the ordered 7-inch 800×480 display first while keeping layouts adaptable.
4. Preserve useful FM1 Buddy and fm1-dock capabilities while respecting their licenses and attribution requirements.
5. Validate USB roles, transport, memory limits, module ABI, and recovery procedures before flashing or deploying firmware to hardware.

## Hardware status

- ESP32-S3 touchscreen board: Waveshare 7-inch model ordered; exact board revision and peripheral pin mapping still need verification on arrival.
- M-WAVE FM1: target device; firmware and USB behavior must be inspected before implementation.

## Important engineering rule

A synth engine is not assumed to be a loadable module merely because it is a firmware binary. NEXUS-1 will define and validate a compatible module format/ABI and deployment path before attempting engine switching.

## Current status

Repository foundation and architecture planning. No firmware has been built or flashed by this repository yet.

See [Architecture](docs/ARCHITECTURE.md), [USB protocol plan](docs/USB-PROTOCOL.md), and [Roadmap](docs/ROADMAP.md).
