# Deployment Protocol Audit — fm1-dock

Source basis: public source files tools/hbdeploy.py, tools/hbmod.py, and firmware/src/dock.c in https://github.com/joakimeriksson/fm1-dock. This is a source audit, not a NEXUS-1 protocol specification.

## 1. Confirmed transport

fm1-dock deployment uses MIDI System Exclusive (SysEx) messages. Its computer-side tool opens a MIDI input/output port using python-rtmidi; source comments identify USB-MIDI device names including “Felucca”, “FM1-DOCK”, “HARBOR”, and “FM-1”.

Frame shape:

    F0 7D 48 42 CMD SEQ PACK7(PAYLOAD + CRC32_LE) F7

- F0 / F7: SysEx start/end.
- 7D 48 42: manufacturer/non-commercial ID followed by “HB”.
- CMD: command byte.
- SEQ: 7-bit sequence number.
- Payload and little-endian CRC-32 are packed into 7-bit-safe MIDI bytes using the project's pack7 algorithm.
- On USB, the host responds with command CMD | 0x40, the same sequence number, and a status byte at the start of the reply payload.
- On the DIN MIDI path there are no replies; the sender must pace the transfer.

This is not a raw USB-serial protocol. The transport exposed to the computer is USB-MIDI SysEx.

## 2. Confirmed command families

| Command | Value | Purpose |
|---|---:|---|
| HELLO | 0x01 | Handshake |
| LIST | 0x02 | List available modules |
| INFO | 0x03 | Device/build information |
| BEGIN | 0x10 | Begin module deployment |
| DATA | 0x11 | Send a module chunk |
| COMMIT | 0x12 | Finish deployment |
| ABORT | 0x13 | Abort a deployment |
| DELETE | 0x14 | Delete a deployed module |
| LOG | 0x20 | Retrieve host log |
| SAFE | 0x21 | Safe-mode operation |
| SELECT | 0x22 | Select a module |
| MODULE | 0x23 | Send data to the currently running module |
| BANKS / BANK_READ / BANK_WRITE / BANK_ERASE | 0x24–0x27 | Manage module preset/data banks |
| RUN / RESULT | 0x30–0x31 | Run a probe from RAM and retrieve its result |

Status values include success, bad CRC, bad header, too large, no space, flash error, verify failed, missing data, not started, not found, bad message, and refused.

## 3. Confirmed module-transfer behavior

The computer-side deployer:
1. Parses the .dock package header and obtains the module name.
2. Sends BEGIN with total file size, whole-file CRC-32 and a 24-byte name field.
3. Sends DATA frames in 256-byte chunks. Each DATA payload carries the byte offset followed by chunk bytes.
4. Sends COMMIT.

USB sends are acknowledged. The sender retries a request if no matching reply arrives. The source also supports a blind/paced DIN mode, which cannot receive acknowledgements.

The FM1 host source documents that it receives the whole package into module RAM, validates the file CRC, header and relocations, and only then changes flash. It writes the module, reads it back through XIP and verifies it, then updates a module table. The table is double-buffered and its header is written last; the source describes this as preserving the old or new valid table if power is interrupted during an update.

The source also documents a maximum receive buffer tied to HB_MOD_RAM_SIZE (272 KiB). Actual package limits and available flash depend on the board's flash map and existing installed image/add-ons; NEXUS must check capacity rather than assume all devices have the same free space.

## 4. Module package builder findings

tools/hbmod.py builds a module directory containing C/C++ sources and a module.cfg into a .dock package. It records a module descriptor, ABI, flags, name, version, code/data/BSS/RAM-text sizes, timing metadata, base address, relocation offsets and CRC.

The builder links the module at two candidate base addresses and compares the resulting images to discover valid relocation words. It rejects layouts that differ in ways it cannot represent as relocations. The package is therefore a purpose-built relocatable module format, not an arbitrary ELF, BIN or firmware image.

The source declares ABI version 2 and fixed module memory regions. This audit does not yet establish every runtime rule; the module header, linker scripts, runtime checks and build tool must be considered together.

## 5. Implications for NEXUS-1

### Recommended first integration path

- Treat the existing fm1-dock SysEx-over-USB-MIDI deployment protocol as the baseline for an FM1 host running fm1-dock-compatible firmware.
- Implement an ESP32-side USB-host MIDI client only after verifying the Waveshare board's USB host port/pin routing and TinyUSB host support.
- Reuse the existing package format and command semantics where licensing and compatibility permit; do not invent a second module format before proving a need.
- Keep package files on the ESP32 SD card and deploy them to FM1 flash through the established module commands.
- Use HELLO / INFO / LIST to identify the connected host and installed modules before showing install/select actions.
- Use acknowledgements, sequence matching, retries, CRC verification and explicit progress/error states.
- Keep presets/banks distinct from engine packages: the protocol has separate bank commands and a MODULE data path for a running module.

### Critical unresolved checks

1. Confirm exact FM1 USB-MIDI descriptors and endpoint behavior on real hardware.
2. Confirm the Waveshare ESP32-S3 board's USB connector wiring and whether it exposes a usable USB host port without conflicting with other peripherals.
3. Inspect the complete FM1 Buddy USB MIDI host path and determine how it enumerates and selects the FM1 MIDI interface.
4. Test handshake and read-only commands first; do not deploy, delete, select or write banks until protocol interoperability is demonstrated.
5. Confirm fm1-dock version/build compatibility and free flash space on the target FM1.
6. Audit GPL-3.0-only obligations and all third-party module licences before copying code or distributing binaries.

## 6. Suggested safe test sequence

1. Build a host-side parser/encoder test using the upstream frame format and known test vectors.
2. Add a desktop simulator or captured-message test for HELLO/INFO/LIST replies.
3. On hardware, connect and enumerate only; record descriptors and MIDI port identity.
4. Send HELLO, then INFO and LIST; verify reply sequence, command and CRC.
5. Add read-only inspection only after command semantics are confirmed.
6. Only then plan a test deployment using a known-good backup, a small verified test module and a recovery procedure.

No firmware has been flashed or any module deployed as part of this audit.
