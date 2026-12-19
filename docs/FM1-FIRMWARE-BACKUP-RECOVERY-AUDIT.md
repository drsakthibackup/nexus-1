# FM1 Firmware Management, Backup and Recovery — Technical Audit

Date: 2026-12-19
Target branch: `feature/firmware-hub-build61`

## Scope

This audit covers the complete NEXUS-1 FM1 firmware lifecycle:

1. Direct installation from Firmware Hub.
2. Download-to-SD for later use.
3. Local SD firmware library and FM1 Swap.
4. Full-device backup and restore.
5. Unbrick / ROM-bootloader recovery.
6. Safety gates, compatibility, progress, history and verification.

A UI control is not considered implemented until the underlying protocol and hardware operation are verified.

## Current NEXUS implementation findings

### Firmware Hub

- Online firmware detail currently exposes `DOWNLOAD TO SD` only.
- Downloaded packages are stored on SD and the user has physically confirmed that Hub downloads now appear in the SD library.
- SD package detail currently reports the parsed package identity, but compatibility is shown as `NOT CHECKED`.
- SD detail still displays `INSTALL: NOT AVAILABLE YET`.
- The current package-header reader extracts the FM1 product identity from the interleaved package header. This is not a complete integrity or compatibility check.
- Hub catalogue metadata includes product, package URL, declared size and SHA-256. The install path must verify the downloaded bytes against these fields before any write is allowed.

### USB and FM1 protocol

- `usb_host.cpp` currently identifies a likely FM1 from its USB product string. This is discovery, not a complete device identity handshake.
- Its MIDI receive callback currently drains incoming USB-MIDI packets; it does not forward them to the FM1 Dock session.
- `fm1dock_session.cpp` only attempts Dock HELLO and INFO requests. It has no verified full-firmware install, flash backup, restore or recovery transaction.
- The current Dock SysEx envelope is specific to compatible FM1 Dock firmware. It must not be treated as the generic FM1 firmware-update protocol.
- The ROM bootloader appears as a different USB mass-storage-style device (VID:PID 4C4A:8057). The present NEXUS USB code detects this identity but does not implement the required storage-command transport, RAM loader, flash reader/writer or ROM recovery state machine.

### Consequence

NEXUS currently has a working download-to-SD path and early device discovery, but does not yet have a proven FM1 flash, backup, restore or unbrick path. Do not expose active write buttons until the relevant protocol and rollback/recovery behavior are implemented and tested.

## Required product behavior

### 1. Firmware Hub detail: two separate actions

Every compatible online firmware entry should offer:

- **FLASH FM1** — direct installation to a connected and positively identified FM1.
- **SAVE TO SD** — download and retain the package without changing the FM1.

The detail page should show firmware name, author, version/date, target product, file size, SHA-256 verification, package integrity, device identity and compatibility result.

Direct Flash must be disabled unless:
- A supported FM1 is positively identified.
- The exact target model/product matches.
- The package is fully downloaded and verified (or safely streamed with equivalent integrity guarantees).
- A valid backup exists, or the user completes the backup gate.
- Power/USB connection and storage conditions are acceptable.
- The selected installation protocol is supported by that device/firmware state.

The UI must show a confirmation summary before writing, then phase-by-phase progress and a final read-back/boot verification result.

### 2. FM1 Swap: local library and switching

FM1 Swap should use the same indexed SD package catalogue as Firmware Hub. It should list every recognised local package with:
- Name and version.
- Target product/model.
- Size and integrity state.
- Compatibility state against the connected FM1.
- Whether a backup exists for the currently installed firmware.

Selecting a local package should offer the same safe install path as direct Hub flashing. It must not implement a separate, weaker writer.

**Fast swap is a separate capability.** A full firmware image rewrite is not instantaneous. A genuinely fast switch is possible only where the FM1 runs a compatible resident Dock/manager firmware that can select already-deployed modules or images. NEXUS must detect that capability and label the operation accurately:
- `QUICK SWITCH` only for a validated resident manager/module architecture.
- `INSTALL FIRMWARE` for a full flash operation.

Never simulate an instant swap with a progress animation or imply that ordinary full firmware flashing is instantaneous.

### 3. Full FM1 backup

Backup must capture the complete readable FM1 flash image, not just a firmware package or user presets. The FM1 Buddy reference implementation documents a read-only full-flash backup through the FM1 ROM bootloader and stores a binary image on SD.

NEXUS backup requirements:
- Read-only operation; no FM1 flash changes.
- Confirm device identity and flash geometry before reading.
- Store a uniquely named raw image plus metadata (model, flash ID/size, firmware identity if known, timestamp, image size and checksum).
- Verify the saved file size and checksum after writing.
- Keep previous backups; never overwrite the only known-good backup.
- Display backup history and validity.
- Make the newest verified backup easy to select for restore/recovery.

### 4. Restore

Restore is a separate, explicit operation from backup and normal installation:
- Select a verified backup.
- Confirm that its model and flash geometry match the connected FM1.
- Explain that restore replaces the complete flash contents.
- Require a valid recovery path and explicit confirmation.
- Verify the written image by read-back/checksum where supported.
- Record success/failure and retain the source backup unchanged.

A backup is not considered restorable until the restore path has been tested on supported hardware.

### 5. Unbrick FM1 (Settings)

Add a dedicated **FM1 Backup & Recovery** section in Settings, with:
- Back Up FM1
- Restore Backup
- Unbrick FM1
- Backup Library / History
- Recovery diagnostics and instructions

The FM1 Buddy reference recovery flow is not simply a normal USB-MIDI install. It uses the FM1's chip ROM bootloader, a special entry path, and a separate USB mass-storage command transport. Its recovery documentation notes that the device must be directly connected rather than behind a hub for the bootloader entry sequence. This must be reflected in NEXUS's recovery UX and hardware checks.

Recovery must distinguish:
- FM1 running normally (normal update path).
- FM1 in ROM bootloader.
- FM1 in temporary RAM loader.
- Unsupported or unidentified device.
- Recovery interrupted / failed.

Do not claim recovery support merely because the ROM USB VID/PID is detected. NEXUS needs the full tested transport, loader, flash-map validation, safe write bounds, read-back verification and a known-good image.

### 6. Transaction safety and failure handling

All firmware-changing operations must run through one serialized Firmware Transaction Manager. It should:
- Prevent overlapping download, backup, install, restore and recovery jobs.
- Keep the UI responsive and show phase/progress.
- Refuse incompatible or corrupt packages.
- Re-check device identity immediately before writing.
- Handle disconnects, timeouts, retries and SD errors explicitly.
- Never delete or overwrite the only known-good backup.
- Keep a persistent operation log.
- Verify the final state after the operation.
- Clearly report when an operation is unsupported rather than presenting a nonfunctional button.

## Reference implementation and licensing

FM1 Buddy's firmware, backup and recovery implementation is GPL-3.0-only. Its licensing notes also identify third-party origins for parts of the FM1 flash/package code and bootloader support. NEXUS must complete a file-level license/attribution review before copying or porting any implementation. Prefer a separately designed adapter around documented protocol behavior unless the project intentionally accepts the applicable license obligations.

Useful reference files for further review:
- `src/app/page_firmware.cpp`
- `src/app/page_backup.cpp`
- `src/app/page_recover.cpp`
- `lib/fm1core/src/jobs.cpp`
- `lib/fm1core/src/fm1.cpp`
- `lib/fm1core/src/catalog.cpp`
- `lib/fm1core/src/uboot.cpp`
- `LICENSING.md`

## Implementation sequence and release gates

### Phase A — Package library and UI
- [ ] One shared SD package index for Hub and Swap.
- [ ] Full package metadata, SHA-256 and image integrity validation.
- [ ] Product/model compatibility check.
- [ ] Hub detail shows both Flash FM1 and Save to SD (Flash disabled until Phase C passes).
- [ ] Swap detail shows Install and, only when supported, Quick Switch.

### Phase B — Read-only device and backup foundation
- [ ] Complete USB-MIDI packet routing and FM1 identity/capability handling.
- [ ] Implement and test ROM bootloader transport.
- [ ] Read flash geometry and map safely.
- [ ] Full read-only backup to SD.
- [ ] Checksum and metadata verification.
- [ ] Backup history UI.

### Phase C — Normal firmware installation
- [ ] Validate package format, product, size, checksums and image integrity.
- [ ] Implement the supported full-flash writer.
- [ ] Mandatory backup gate.
- [ ] Progress, interruption handling and post-write verification.
- [ ] Hardware test with a recoverable known-good image before enabling Flash FM1.

### Phase D — Restore and Unbrick
- [ ] Restore verified backups.
- [ ] ROM-mode recovery state machine.
- [ ] Recovery image selection and compatibility checks.
- [ ] Safe erase/write boundaries and read-back verification.
- [ ] Test failed/blank firmware recovery on a controlled test unit.
- [ ] Add Settings recovery UX only when its backend is functional.

### Phase E — Genuine quick switching
- [ ] Confirm resident Dock/module manager firmware and supported deployment format.
- [ ] Implement capability negotiation and module catalogue.
- [ ] Deploy and validate modules without replacing the resident manager.
- [ ] Implement selection/activation and rollback.
- [ ] Advertise Quick Switch only on verified compatible firmware.

## Release rule

No destructive FM1 write operation is release-ready until the complete flow has passed automated package tests and hardware-in-the-loop tests, including backup, install, restore, interrupted transfer and recovery. The current NEXUS build must remain download-and-read-only for FM1 firmware until then.
