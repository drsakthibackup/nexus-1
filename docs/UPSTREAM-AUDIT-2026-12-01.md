# Upstream Source Audit — 2026-12-01

This document records facts confirmed from the public source trees inspected for the initial NEXUS-1 audit. It is an engineering note, not a claim that NEXUS-1 firmware is already implemented.

## 1. FM1 Buddy findings

Repository: https://github.com/konsumer/fm1buddy

### Existing capabilities relevant to NEXUS-1
The README describes FM1 Buddy as an ESP32-S3 touchscreen companion with:
- FM-1 firmware switching from SD or Wi-Fi, plus backup/recovery workflows.
- USB-host support for USB MIDI devices and hubs, Bluetooth MIDI, MIDI routing, clock, arpeggiator and chord memory.
- Touchscreen X/Y controller and velocity pads.
- Big Screen mode, but only when the connected FM-1 firmware implements the matching Big Screen feature.
- SD-card file management, firmware backup, sound/SysEx management and audio recording on supported firmware.
- A desktop simulator and automated tests for MIDI mapping, install, and recovery behavior.

### Architecture observed in source tree
- `lib/fm1core/`: screen-independent core logic, including FM-1 update protocol, MIDI, sounds, backups and jobs.
- `lib/fm1s3/`: ESP32-S3 hardware abstraction; source comments identify TinyUSB host, NimBLE Bluetooth MIDI, Wi-Fi and logging.
- `src/app/`: LVGL 9 application pages.
- `src/s3/`: board-specific display, touch and port implementation.
- `src/sim/`: desktop simulator.
- `loader/`: flash loader used by FM-1 backup and recovery workflows.

### Important screen-mirror detail
`lib/fm1core/src/mirror.cpp` sends a Big Screen hello request over MIDI SysEx and assembles incoming screen updates. It recognises screen SysEx beginning with manufacturer ID `0x7D` and the `FS` / `BS` message markers. The source explicitly says the feature only works with FM-1 firmware that implements Big Screen; it is not a generic way to mirror every FM-1 screen.

### Important hardware-portability detail
FM1 Buddy's checked PlatformIO configuration targets specific Freenove ESP32-S3 boards and assigns board-specific display, touch and SD pins. The NEXUS-1 Waveshare 7-inch board is not one of those configured targets. We must create and validate a separate board profile; do not reuse those pin assignments blindly.

The checked configuration uses LVGL 9.2.2 and Arduino framework, with TinyUSB and NimBLE dependencies. This is evidence for one possible software baseline, not yet a decision for NEXUS-1.

### Licence
The repository's `LICENSE` is GNU GPL version 3. Any code copied or adapted from it must be handled under the applicable GPL-3 obligations, including preserving notices and providing corresponding source when distributing covered binaries. Recheck the complete licence and file-level notices before code reuse.

## 2. fm1-dock findings

Repository: https://github.com/joakimeriksson/fm1-dock

### Host/module model
The README describes one installed host firmware with synths installed as modules in FM-1 flash. Users select another module from the FM-1 picker without reinstalling the host.

### Module ABI confirmed in `firmware/dock/hb_module.h`
The inspected header defines:
- `HB_ABI 2u`.
- A descriptor at the beginning of each module image.
- A host function table passed to module `init()`.
- One shared fixed module RAM region: `HB_MOD_RAM_SIZE = 0x44000` (272 KiB).
- A separate 16 KiB RAM-text region.
- Modules execute in place from flash; the host copies module `.data`, clears `.bss`, calls `init()`, and calls `release()` when switching away.
- `render()` runs in the audio interrupt; other module functions run in the main loop.
- The host checks ABI compatibility before calling module functions.

This is a real, explicit module ABI, not arbitrary firmware hot-loading. NEXUS-1 should first reuse/extend this model only if its source and hardware constraints support it.

### USB role finding
The inspected FM1-dock USB HAL header identifies the FM-1's USB0 controller as a **full-speed USB device controller**. FM1 Buddy's ESP32-S3 source comments identify its USB-C port as the **USB host** for connected MIDI devices and USB storage. This makes the intended physical topology plausible: ESP32-S3 host ↔ FM-1 device, subject to checking the exact FM1-Buddy storage/update protocol and the Waveshare board's USB wiring/role support.

### Module deployment and data
The fm1-dock README says modules are added/removed over USB, and its licensing notes identify `tools/dock.py`, `hbmod.py`, and `hbdeploy.py` as module/deployment tooling. Detailed frame-level behavior still needs inspection of those tools and the host's USB implementation before NEXUS-1 defines its own transport.

### Licence and third-party code
fm1-dock is GPL-3.0-only. Its `LICENSING.md` attributes the host platform, module interface, tools and numerous bundled modules to different authors and licences. Some included modules incorporate separately licensed engines and assets. Do not copy an entire module catalog into NEXUS-1 without a per-module provenance and licence review.

## 3. NEXUS-1 engineering decisions / open questions

1. Treat fm1-dock's module ABI as the leading technical reference; verify its current source, linker scripts, loader, module builder and deployer end-to-end.
2. Treat FM1 Buddy as the leading companion reference for ESP32-S3 USB-host, SD, MIDI, Bluetooth and UI features.
3. Do not assume FM1 Buddy's firmware can run unchanged on the Waveshare 7-inch board. First inspect the Waveshare board's exact revision, display/touch controller, SD interface, USB connector routing, flash and PSRAM.
4. Do not promise a generic screen mirror. Implement Big Screen compatibility only where the connected FM1 firmware supports its SysEx protocol; otherwise offer a separate NEXUS remote UI where a control protocol exists.
5. Verify whether the FM1 host USB storage/update mode and fm1-dock's deployment protocol can coexist or be bridged cleanly. Avoid inventing a new protocol before understanding these existing paths.
6. Confirm the precise licences and notices for every upstream file selected for reuse.

## 4. Next source files to inspect

- fm1-dock: `tools/hbmod.py`, `tools/hbdeploy.py`, `tools/dock.py`, `firmware/src/dock.c`, `firmware/src/usb.c`, `modules/module.ld`, `build.sh`.
- FM1 Buddy: `lib/fm1core/src/fm1.cpp`, `lib/fm1core/src/uboot.cpp`, `lib/fm1s3/src/usb_s3.cpp`, `lib/fm1s3/src/disk_s3.cpp`, `src/app/page_mirror.cpp`, `src/app/page_firmware.cpp`.
