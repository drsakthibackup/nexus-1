# FM1 USB-MIDI Firmware Update Protocol — NEXUS Integration Audit

Date: 2026-12-19
Target: NEXUS-1 ESP32-S3 / FM1 USB host
Status: protocol researched; NEXUS implementation not yet enabled

## Executive finding

There are three distinct FM1 transport families and NEXUS must keep them separate:

1. **Normal FM1 firmware update over USB-MIDI SysEx** — a running FM1 firmware requests package-image ranges; the host answers with the requested bytes. The running firmware starts an update loader, which then requests the package data and performs the installation.
2. **FM1 Dock module deployment** — a separate resident-manager protocol for deploying/selecting modules. This is only valid when compatible Dock firmware is installed.
3. **FM1 ROM bootloader / temporary loader** — a separate recovery and full-flash access path used for complete backup, restore and unbrick.

The NEXUS Dock HELLO/INFO implementation is not the normal firmware updater. A USB product-name match is not enough to authorise any firmware write.

## Public implementation references reviewed

- M-VAVE FM1 Open: `sdk/WebUpdate.js` (GPL-3.0-only with GPL-3.0 linking exception).
- Felucca BSP: `tools/fm1_install.py` (MPL-2.0).
- FM1 Buddy: `lib/fm1core/src/fm1.cpp` and `lib/fm1core/src/jobs.cpp` (FM1 Buddy project GPL-3.0-only; package parser origins and notices must be reviewed).
- FM1 Buddy licensing notes identify package parser origins and separate bootloader protocol sources.

NEXUS should use the independently licensed protocol documentation / MPL-2.0 reference where appropriate and complete a file-by-file attribution and compatibility review before copying code. Do not copy GPL-only implementation into NEXUS without an explicit licensing decision.

## Normal update protocol facts

### Identity and handshake

- The update transport uses USB-MIDI SysEx.
- The identity handshake uses manufacturer/product bytes `00 59`, command `0x11`.
- The device responds with a product identity such as `FM-1_015` or a firmware-specific identity.
- Identity text is not equivalent to a capability negotiation. A target that is not explicitly recognised must not be flashed.

### Frame format

The public reference updater uses a 7-bit-packed SysEx frame. Its decoded body contains:
- Manufacturer bytes `00 59`.
- Command byte.
- Payload length (little-endian).
- Payload.
- Additive checksum byte.

The request and response directions are different from NEXUS's FM1 Dock frame format. They must have separate parsers, sequence state and transaction handling.

### Package format

A `.fwsc` package is not just a binary image with a short identity header:
- The package begins with 20 interleaved identity blocks. Each block carries 47 bytes and a marker byte.
- The logical image is reconstructed by removing the marker bytes.
- The logical image has an encrypted/checksummed header and an entry table.
- The entry table describes image components and their offsets, lengths and checksums.
- Main flash image and update-loader entries must be present and pass bounds and CRC checks.
- Package identity must match the target hardware identity.

The current NEXUS `readSdPackageHeader()` only extracts the product identity. It does not establish full package integrity, package compatibility, or safe installability.

### Request-driven transfer

The normal updater is host-response driven:
- The FM1 sends a SysEx request naming a logical package-image address and length.
- The host must parse the request, check all bounds, read the corresponding logical image bytes from the package, and send the correctly framed response.
- The first stage hands control to an update loader.
- The loader then requests package ranges and performs the flash update.
- The device restarts and its resulting firmware identity must be checked.

The package must stay available and readable throughout the transaction. A bounded SD read/cache is preferable to loading a large package into internal RAM.

### Fast-chunk optimization

Some update loaders advertise an optional fast-chunk capability. Where the loader supports it, the host can provide a table of sector checksums and the loader can request only sectors that differ. The reference describes resume behavior for interrupted transfers where already-written sectors can be skipped.

This optimization is a loader capability, not a generic guarantee. NEXUS must probe and validate the capability before using it. The ordinary fallback remains the normal request-driven transfer.

### Critical safety caveat

The public updater documentation explicitly notes that a successful transfer does not guarantee data preservation or recovery from interrupted power. Therefore:
- A normal firmware update must not be described as non-destructive.
- NEXUS must complete and verify a full FM1 backup first where backup is supported.
- The UI must clearly state when a backup has not yet been verified.
- A failed or interrupted update must not automatically be reported as recoverable.
- The post-restart identity check is mandatory.

## NEXUS-specific gaps

1. `usb_host.cpp` currently drains USB-MIDI receive packets instead of delivering updater SysEx frames to a dedicated firmware-update session.
2. `fm1dock_session.cpp` parses the Dock-specific envelope and HELLO/INFO replies. It is not the `00 59` updater protocol.
3. There is no complete NEXUS package logical-image reader, CRC validation, request parser, response framer or update state machine.
4. There is no proven way yet to identify the currently installed normal firmware's updater support.
5. There is no hardware-tested backup gate or post-update identity verification.

## Required implementation architecture

Create separate modules, not one combined Dock/recovery source file:

- `fm1_identity`: USB-MIDI device identity and capability discovery.
- `fm1_package`: SD-backed `.fwsc` reader, identity reconstruction, logical-image mapping, bounds checks, CRC validation and SHA-256 validation.
- `fm1_update_protocol`: `00 59` SysEx framing, request parsing and response generation.
- `fm1_update_session`: serialized update transaction, stage transitions, timeout/retry policy, disconnect handling and final identity check.
- `fm1_dock_session`: keep the Dock manager/module protocol separate.
- `fm1_rom_recovery`: ROM bootloader transport, full-flash backup/restore and unbrick, developed independently.

All USB-MIDI receive data must be routed to the appropriate session by protocol state and validated frame signature. Never send unknown packets into an active writer.

## Firmware Hub / FM1 Swap UI behavior

For each online Firmware Hub entry:
- `SAVE TO SD` remains available as a non-destructive download.
- `FLASH FM1` is displayed separately but remains disabled until the complete normal update session is implemented and validated.
- Once supported, Flash must first verify the package, target model and backup state, then show a confirmation summary and staged progress.

For each local SD package:
- Show product identity, file size, SHA-256, complete package integrity, and compatibility status.
- Do not equate a readable identity header with a verified package.
- Use the same update session as direct Hub flashing; the only difference is package source.

## Release gates

- [ ] Independent tests for identity block reconstruction and logical offsets.
- [ ] Positive and negative package fixtures (valid, truncated, wrong identity, corrupt header, corrupt entry, out-of-range offsets).
- [ ] Unit tests for SysEx frame pack/unpack and request validation.
- [ ] SD-backed range reader tested at block boundaries and end-of-file.
- [ ] USB receive routing tested with packet fragmentation and unrelated MIDI traffic.
- [ ] Capability detection tested on supported and unsupported FM1 firmware.
- [ ] Backup verified before first destructive update.
- [ ] Hardware-in-the-loop update on a recoverable test device.
- [ ] Disconnect / timeout / interrupted-transfer tests.
- [ ] Post-restart firmware identity verification.
- [ ] Only then enable the `FLASH FM1` action.

## Current release decision

NEXUS can continue to download and index firmware packages on SD. The UI may show the two distinct actions, but `FLASH FM1` must remain visibly locked / unavailable until the update protocol and safety gates above are implemented and hardware-tested. Do not use the Dock protocol as a substitute.
