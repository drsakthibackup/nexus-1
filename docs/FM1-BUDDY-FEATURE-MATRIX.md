# FM1 Buddy Feature Audit and NEXUS-1 Integration Plan

Audit basis: FM1 Buddy public README, source-tree layout, selected core interfaces and implementation files inspected on 2026-12-15. This is a feature and architecture audit, not a claim that these features are implemented in NEXUS-1.

Upstream reference: https://github.com/konsumer/fm1buddy
Upstream license: GPL-3.0-only; see its LICENSE and LICENSING.md before copying or adapting code.

## Product direction

NEXUS-1 should retain the useful FM1 Buddy workflows while presenting them as one coherent, faster, more capable synth companion. The 2.8-inch ES3C28P prototype is a diagnostic target. The planned 7-inch 800x480 device is the primary product UI target, with responsive layouts for other verified board profiles.

Do not copy the FM1 Buddy implementation wholesale. Reuse compatible ideas and protocols, and selectively adapt code only after file-level license and attribution review. Prefer a clean NEXUS architecture with explicit services, capability checks, and asynchronous jobs.

## Feature matrix

| FM1 Buddy capability | NEXUS-1 target | Compatibility / engineering notes |
|---|---|---|
| Firmware Hub catalogue from mutant.cloud | Full online firmware library, refresh/cache, search, filters and sorting | Preserve source metadata, product identity, version/date, firmware kind, beta/stock flags and package size. |
| Local SD firmware library | Full local package browser | Scan without loading every package into RAM; show local/Hub duplicates and versions. |
| Wi-Fi firmware download | Full download manager | Queue, progress, cancellation, storage checks and error recovery; verify package identity, size and SHA-256 before making it installable. |
| Firmware install to FM-1 | Full install workflow | Must use verified FM-1 update protocol and exact device compatibility. Do not install a package for another product. |
| Firmware details / descriptions | Full details page | Include author, version, date, purpose, supported capabilities, package source and integrity status. |
| Pre-install backup warning | Mandatory safety gate | Offer backup before first install and show backup age/status. |
| Full FM-1 flash backup | Full backup manager | Verify backup integrity and retain metadata; test restore path before release. |
| FM-1 recovery / unbrick | Recovery workflow | Separate recovery mode, clear progress, interruption handling and documented recovery procedure. Hardware-in-the-loop testing required. |
| USB host and hub discovery | Full USB device manager | Enumerate FM-1 and attached controllers; handle disconnect/reconnect and multiple devices without blocking UI. Validate power and USB role on each board. |
| USB MIDI controller support | Full | Device list, activity indicators, routing and MIDI monitor. |
| Bluetooth MIDI | Full | Pair/connect/manage devices; coordinate radio memory and Wi-Fi coexistence. FM1 Buddy disables Bluetooth while Wi-Fi is active due to memory constraints; NEXUS must measure and improve safely. |
| MIDI routing | Full routing matrix | USB/Bluetooth endpoints, channels, filtering and loop prevention. |
| MIDI map rules | Full editor and MIDI Learn | Import/export compatible mapping files; support transpose, split zones, channel mapping and velocity scaling where the upstream behavior supports them. |
| MIDI clock | Full | Send/follow clock, start/stop, tap tempo and beat indicator. Validate timing jitter under display/network load. |
| Arpeggiator | Full | Up/down/up-down/random/as-played patterns, divisions, octave range and hold; preserve note-off correctness and channel isolation. |
| Chord memory/player | Full, then expanded progression tools | Chord capture/recall and external-controller operation; progression sequencer is a NEXUS enhancement. |
| Touch X/Y controller | Full, improved | Multi-touch where hardware supports it; per-finger CC mapping, smoothing, rate-limited output, configurable ranges/curves and optional scale-note mode. Keep drawing fast and separate from MIDI transmission. |
| 16 velocity pads | Full where touch hardware supports adequate sampling | Pressure/velocity behavior must be measured; otherwise provide reliable touch-triggered pads and label limitations honestly. |
| SysEx send/record | Full | Store, browse and send .syx files; validate complete messages and avoid blocking the UI. |
| DX7 voice/bank recognition | Full | Retain file descriptions and validation; broader SysEx formats can be added through format handlers. |
| SLOOP backup/restore | Full for supported SLOOP versions | Back up before restore; support full restore and project-level restore only where protocol/version permits. |
| SLOOP sample loading | Full for supported versions | Load WAV folders into sample slots; validate file format, key-zone naming and size limits. |
| Sample-bank management | Full where engine supports it | Firmware-specific adapters; do not expose unsupported operations as active. |
| Audio recording to WAV | Target feature | Requires USB Audio Class support from the connected FM-1 firmware or compatible audio interface. Show meters/clipping and clearly state when unsupported. |
| Fomajam kits / setups | Full where compatible | Import/export and validate supported setup formats. |
| Song save/load and MIDI/WAV export | Firmware-specific | Available in selected engines such as fomajam; expose only after capability detection. |
| USB disk mode for SD management | Target feature | Safe mount/eject state machine; prevent simultaneous filesystem access. |
| Big Screen / FM-1 display mirroring | Conditional | Only firmware implementing the matching Big Screen SysEx protocol. Detect capability and explain unavailable state. |
| Settings: themes, orientation, brightness, touch calibration, startup page | Full | Persist per device/profile; responsive layout and calibration per display/touch board. |
| Computer USB-MIDI mode | Target feature | Companion can act as a class-compliant USB MIDI device only if its USB controller/firmware role supports it; validate board routing and mode transitions. |
| Logs, diagnostics and automation | Improved | Structured event log, exportable diagnostics, protocol test mode and scripted hardware tests. |

## NEXUS improvements over the reference

1. **Responsive UI:** one layout system for 2.8-inch diagnostics, 7-inch primary UI and additional verified screen profiles.
2. **Non-blocking interaction:** separate UI, USB, network, storage and MIDI work queues. No network request, SD scan or firmware transfer may stall touch rendering.
3. **Performance-first XY pad:** use dirty-region redraw or a dedicated fast rendering path; throttle visual updates independently from MIDI event rate; avoid full-screen redraw during a gesture.
4. **Capability-aware UI:** query the connected FM-1 firmware and show supported/unsupported features before enabling actions.
5. **Safer firmware library:** integrity checks, product/version compatibility, backup gate, install history and recovery guidance.
6. **Unified library:** firmware, presets, SysEx, SLOOP projects, samples, kits, backups and recordings with metadata and search.
7. **Profiles and performance sets:** save controller mappings, MIDI routes, XY assignments, chord setups and per-engine settings as reusable NEXUS performance profiles.
8. **Clear diagnostics:** device identity, firmware version, USB topology, SD state, Wi-Fi/Bluetooth state, memory, transfer progress and actionable error messages.

## Architecture to build

- **UI layer:** responsive pages, theme/layout system, non-blocking gestures.
- **Device service:** USB host enumeration, FM-1 identity, reconnect and capability negotiation.
- **Firmware catalogue service:** Hub API/cache, local SD index, search/filter/sort and package metadata.
- **Transfer/update service:** package verification, backup, install, recovery, progress and transaction log.
- **MIDI engine:** endpoint graph, routing rules, MIDI Learn, clock, arp, chords and monitor.
- **Touch instrument service:** XY, pads, scale-note mode and MIDI mapping.
- **Sound/data service:** SysEx, presets, SLOOP, samples, kits, songs and recording adapters.
- **Storage service:** SD library, indexing, safe USB-disk handoff and backup retention.
- **Capability adapters:** per-firmware feature declarations; no assumption that every firmware supports every feature.

## Required technical validation before implementation

- Read and document the exact FM1 Buddy catalogue, package verification, update, backup and recovery flows.
- Inspect the FM1 Buddy USB host, MIDI, Bluetooth, SD and audio paths; determine which components can be reused under their licences.
- Verify the FM-1's USB descriptors, update protocol and supported MIDI/SysEx operations.
- Confirm the exact Waveshare 7-inch board revision, USB data/host routing, display controller, touch controller, SD interface, flash and PSRAM.
- Validate each subsystem on a simulator first, then on hardware. Do not treat a successful ESP32 display test as proof of FM-1 communication.
- Keep a tested known-good firmware and recovery route before any firmware deployment tests.

## Delivery order

### A. Foundation
- [ ] Confirm board profiles and hardware abstraction.
- [ ] Build a clean responsive UI shell and non-blocking event loop.
- [ ] Add USB device discovery and FM-1 identity/capability query.
- [ ] Add SD library and persistent structured logs.

### B. Firmware manager
- [ ] Implement Hub catalogue refresh/cache and local firmware scan.
- [ ] Add search, filters, details and package integrity verification.
- [ ] Add backup, install, progress, history and recovery flows.
- [ ] Test with simulator and hardware-in-the-loop before release.

### C. MIDI and performance
- [ ] USB MIDI, Bluetooth MIDI and routing.
- [ ] MIDI map editor and MIDI Learn.
- [ ] Clock, arpeggiator and chord tools.
- [ ] Responsive XY controller and pads; performance profiling and latency tests.

### D. Content and advanced tools
- [ ] SysEx library and transfer.
- [ ] SLOOP projects, sample slots, WAV import and supported engine adapters.
- [ ] Kits, songs and export tools for compatible firmware.
- [ ] USB disk mode and supported audio recording.

### E. Release quality
- [ ] Automated tests for parsing, transfers, checksums, MIDI routing and file formats.
- [ ] Recovery and interrupted-transfer tests.
- [ ] Feature-by-feature compatibility matrix across supported FM-1 firmwares.
- [ ] Licence notices, source attribution, documentation and release packages.

## Release rule

A feature is not complete because a page exists. It is complete only when the underlying operation works, its compatibility conditions are detected, errors are handled, and it has passed simulator plus intended-hardware testing.
