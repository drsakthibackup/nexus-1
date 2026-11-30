# NEXUS-1 Architecture

## System overview

NEXUS-1 is planned as two cooperating firmware targets:

### 1. FM1 host firmware

Responsibilities under investigation:
- Stable FM1 runtime and synth-engine lifecycle.
- Compatible engine/module discovery and selection.
- Host-side validation of module metadata, version, and integrity.
- MIDI and control integration exposed by the FM1 platform.
- Recovery-safe update and deployment behavior.

The design will be based on source inspection of fm1-dock and the FM1's actual hardware/runtime constraints. No module ABI is considered final until verified against source and hardware.

### 2. ESP32-S3 companion

Responsibilities:
- Touchscreen UI and responsive display layouts.
- SD-card library for compatible engine packages, presets, backups, and user data.
- Engine and preset browser.
- Remote parameter controls, XY controller profiles, chord tools, and performance utilities.
- Transfer orchestration and status reporting to the FM1 host.

The initial UI target is the ordered 7-inch 800×480 board. Exact display, touch, SD, flash, and PSRAM configuration must be confirmed against the delivered board revision.

## Communication boundary

The ESP32 and FM1 need a documented transport and message protocol. USB host/device roles, enumeration, endpoints, throughput, and supported transfer modes must be measured or confirmed from existing implementation before choosing the final design.

The shared protocol should include:
- Protocol version and capability negotiation.
- Device identity and firmware version.
- Request/response correlation.
- Transfer start, chunking, checksum, completion, and error reporting.
- Cancellation and recovery behavior.
- Explicit compatibility checks before module deployment.

## Engine/module model

Do not assume arbitrary binaries can be loaded as modules. Before implementing a module manager, establish:
- CPU architecture and executable format.
- Memory and storage limits.
- Runtime entry points and lifecycle.
- Stable ABI and version compatibility.
- Relocation/linking model, if any.
- Signature or integrity validation.
- Safe install, rollback, and removal behavior.

## Source projects and attribution

Reference projects:
- FM1 Buddy: https://github.com/konsumer/fm1buddy
- fm1-dock: https://github.com/joakimeriksson/fm1-dock

Review their licenses and preserve required notices before copying or adapting code. Keep NEXUS-1 implementation and documentation distinguishable from upstream projects.

## Safety and recovery principles

- Preserve a known-good firmware backup before device flashing.
- Do not deploy an unverified binary to working hardware.
- Prefer staged transfers and integrity checks.
- Keep the companion usable for diagnostics if the FM1 is disconnected.
