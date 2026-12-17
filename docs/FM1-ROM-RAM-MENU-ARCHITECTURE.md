# FM1 ROM / RAM Menu Architecture Investigation

Status: source-audited design proposal; not yet implemented or hardware-validated by NEXUS-1.

## Executive decision

NEXUS-1 should pursue a temporary FM1-side menu loaded into RAM, rather than requiring a permanent NEXUS operating firmware on the FM1.

The closest working reference is https://github.com/konsumer/lilfm1buddy. Its documented architecture uses the FM1's JieLi WL82 mask-ROM bootloader to load a small menu image into RAM and jump to it. The menu then appears on the FM1's own display and communicates with an ESP32-S3 companion over USB-MIDI SysEx. No FM1 flash contents are changed merely by entering this menu; switching the FM1 off and on returns to the installed operating firmware.

The separate flash loader is used only when a user explicitly chooses an install or backup operation. It is also run from RAM, but is a distinct program from the menu.

This document is an architecture audit, not an implementation claim.

## 1. Three distinct execution environments

Keep these concepts separate:

1. **Installed FM1 operating firmware** — the user's normal synth firmware in flash.
2. **Temporary RAM menu** — a small UI image transferred through the ROM bootloader and executed from RAM. It provides the on-device picker and talks to NEXUS.
3. **Temporary flash loader** — a separate RAM-resident program that performs flash reads/writes after the user explicitly requests backup, restore or firmware installation.

The ROM bootloader is part of the FM1 chip. It is not installed by NEXUS and is not replaced by the RAM menu.

## 2. Observed lilfm1buddy flow

Based on its public README and source (esp32/main.cpp, esp32/rom.cpp, picker/picker.c, picker/menu.c):

1. The ESP32-S3 detects the FM1 and identifies the target device.
2. It requests entry to the FM1 ROM bootloader. The reference documents a SysEx request for supported firmware, with a separate power-on key path for cases where the running firmware does not accept the request.
3. The FM1 appears to the ESP32 as a USB mass-storage-style boot-ROM device (documented VID:PID 4C4A:8057).
4. The ESP32 writes a device-specific menu image into RAM and asks the ROM to jump to it.
5. The menu starts the FM1 display, input controls and USB-MIDI interface. It communicates with the ESP32 using line-oriented SysEx messages.
6. The ESP32 supplies firmware and backup listings and responds to menu requests.
7. If the user chooses an install or backup, the menu asks the ESP32 to initiate that operation. The ESP32 returns the FM1 to ROM mode, starts a separate RAM flash loader, and performs the selected operation.
8. The FM1 restarts into the resulting installed firmware.

The menu is therefore temporary. It is not a second permanent firmware bank and does not run concurrently with the installed synth firmware.

## 3. Transport boundaries

There are two different communication stages:

### A. ROM bootloader transport

The reference ESP32 implementation communicates with the FM1 ROM using USB storage commands. Its source identifies ROM operations for writing RAM and jumping to an address. The ROM device is distinct from the later USB-MIDI interface.

NEXUS must treat ROM enumeration as a separate USB device state from FM1 USB-MIDI enumeration. Do not assume the same endpoints, descriptors or host driver work for both.

### B. RAM menu transport

Once running, the reference menu enumerates as a USB-MIDI device and exchanges SysEx messages with the ESP32. The lilfm1buddy menu's documented command vocabulary includes:

- info — companion and device information
- ls — list available files
- about NAME — package metadata
- read — read a bounded file segment
- install NAME — request an install
- backup — request a backup
- run NAME — request another RAM program
- rm NAME — remove a stored file

These are lilfm1buddy's command semantics, not a NEXUS protocol commitment. NEXUS should define a versioned protocol with explicit capabilities and structured responses rather than blindly adopting a text protocol.

## 4. Flash-loader boundary

The RAM menu is not the flash writer. The reference source explains that the menu's flash driver expects the normal firmware startup environment, while the ROM bootloader environment does not provide that state. A dedicated loader is therefore started for flash operations.

The loader:
- runs from RAM;
- exposes the FM1 update/flash interface;
- reads or writes the relevant flash image;
- displays progress on the FM1 screen;
- returns the device to a reset/start state when complete.

The reference documents that the FM1 flash head/boot region is not written during its normal firmware image install path. NEXUS must independently validate the target's flash map and compatibility before adopting any such policy.

## 5. Relationship to FM1 Buddy and fm1-dock

These are different designs and must not be conflated:

- **FM1 Buddy / lilfm1buddy:** companion-managed firmware packages and backups, with a temporary RAM menu and a temporary flash loader.
- **fm1-dock:** a permanent FM1 host firmware that manages separately deployed synth modules, with its own module deployment protocol and module storage model.
- **NEXUS Dock prototype:** NEXUS's current experimental SysEx protocol in shared/protocol/fm1dock_sysex.h. It requires a compatible FM1-side implementation and is not the ROM protocol, lilfm1buddy menu protocol, M-UPGRADE protocol, or fm1-dock module protocol.

For the firmware hub goal, the temporary menu/loader architecture is the better starting point. The fm1-dock module architecture may remain a future optional direction if NEXUS later wants hot-swappable synth modules under a permanent FM1 host.

## 6. Proposed NEXUS architecture

### ESP32-S3 companion

Owns:
- touchscreen UI and orientation-aware layouts;
- SD-card package and backup library;
- package catalogue and optional online downloads;
- device identity, compatibility and integrity checks;
- USB host state machine for ROM and USB-MIDI modes;
- progress, cancellation and error reporting;
- recovery guidance and operation logs.

### Temporary FM1 RAM menu

Owns:
- on-device firmware and backup picker;
- minimal status and device information;
- user confirmation for destructive operations;
- structured requests to the ESP32;
- return-to-ROM request when an install/backup is explicitly confirmed.

It should be deliberately small. It should not contain the firmware catalogue, networking, SD-card management or the full NEXUS UI.

### Temporary flash loader

Owns only the validated flash operation. It should not be conflated with the menu or with the installed synth firmware.

## 7. Proposed development milestones

### M0 — source and hardware compatibility audit
- Record the exact FM1 hardware/firmware identity.
- Confirm the ROM boot device descriptors and USB command behavior from the reference implementation.
- Confirm which installed FM1 firmware versions accept the software request to enter ROM.
- Determine the supported fallback entry path and its limitations.
- Audit the reference projects' licences before any code reuse.

### M1 — non-destructive ROM detection
- Add an explicit USB state machine: disconnected, normal FM1 MIDI, generic mass-storage device, recognized FM1 ROM boot device, RAM menu MIDI, flash loader, rebooting, error.
- Enable TinyUSB Mass Storage host class and recognize the documented FM1 ROM VID:PID 4C4A:8057 at the class-mount callback.
- Expose a distinct FM1-detected UI state so the home screen distinguishes normal FM1 MIDI from ROM bootloader detection.
- Detect ROM enumeration only. No SCSI commands are issued.
- Do not write RAM, jump, erase or program flash in this milestone.
- CI validates compilation and packaging; physical enumeration through the user's powered USB hub remains required.

### M2 — RAM menu proof of concept
- Build a minimal NEXUS-branded menu image for the exact FM1 target.
- Transfer it to RAM and launch it only after M1 is proven and a recovery path is documented.
- Verify menu display, controls and a read-only HELLO/INFO exchange.
- Confirm that power cycling returns to the previously installed firmware.

### M3 — SD library and read-only catalogue
- Connect menu requests to the NEXUS SD firmware library.
- Show package name, product identity, version/date where available, size and compatibility.
- Keep all operations read-only.

### M4 — backup and restore validation
- Establish a verified backup workflow and file integrity checks.
- Test restore/recovery with a known-good target and documented procedure before exposing normal install actions.

### M5 — firmware installation
- Integrate the temporary flash loader.
- Validate package format, target identity, image bounds and checksums before starting.
- Add confirmation, progress, failure reporting and post-reboot verification.
- Do not call a build flash-ready until the matching physical hardware test succeeds.

## 8. Key risks and open questions

1. **FM1 firmware entry support:** not every installed firmware necessarily accepts the same software request to enter ROM. The reference project documents different handling for stock V15/Felucca-based firmware and other firmware families.
2. **USB mode transitions:** ROM mass-storage, RAM-menu USB-MIDI and loader USB-MIDI are separate enumerations. The ESP32 host stack must close/reopen interfaces correctly.
3. **USB topology:** the existing NEXUS board and powered-hub setup must be checked against the reference's direct-port and hub limitations. The reference notes that one fallback key path requires a direct connection.
4. **FM1 model identity:** FM1 and SMK-37 use related silicon but have different calibration/flash protection concerns. NEXUS's first implementation should target the confirmed FM1 only.
5. **Firmware package compatibility:** .fwsc parsing and image bounds must be checked against the exact package and target, not inferred from filename.
6. **Recovery:** ROM access is a strong recovery foundation, but NEXUS must not claim an operation is unbrickable until its own implementation and hardware tests establish that.
7. **Licensing:** lilfm1buddy menu code is MPL-2.0; fm1-dock and some loader components are GPL-3.0-only; third-party components carry their own terms. Reuse requires preserving notices and meeting each licence's conditions. A clean-room implementation of documented behavior is an option, but does not remove the need to review dependencies.

## 9. NEXUS implementation decision

Proceed with the temporary RAM menu architecture as the target design. Do not make a permanent FM1-NEXUS operating firmware a prerequisite for firmware management.

Do not yet replace the existing NEXUS Dock protocol or enable any write/deploy command. First implement and test the USB mode state machine and non-destructive ROM detection. The existing experimental NEXUS Dock handshake should remain isolated until a real FM1-side endpoint exists.

## Sources inspected

- https://github.com/konsumer/lilfm1buddy
- https://github.com/konsumer/lilfm1buddy/blob/main/esp32/rom.cpp
- https://github.com/konsumer/lilfm1buddy/blob/main/esp32/main.cpp
- https://github.com/konsumer/lilfm1buddy/blob/main/picker/picker.c
- https://github.com/konsumer/lilfm1buddy/blob/main/picker/menu.c
- https://github.com/joakimeriksson/fm1-dock
- https://github.com/konsumer/fm1buddy

No NEXUS firmware has been flashed to the FM1, and no destructive ROM/flash command has been run as part of this source audit.
