# NEXUS OS — FM1 host control protocol

Status: protocol contract transcribed from the pinned upstream source. This document is the implementation reference for NEXUS-1's read-only discovery and remote synth selection work.

## Source of truth

- Upstream: https://github.com/joakimeriksson/fm1-dock
- Pinned revision: `2358f4f54eb515f7dc9096b0ee8c732c1b96ac8e`
- Host implementation: `firmware/src/dock.c` (deploy frame handling)
- Computer-side reference: `tools/hbdeploy.py`
- Licence: GPL-3.0-only; preserve upstream notices and review all third-party components separately.

Do not implement against a moving upstream branch. Re-check this contract whenever the pinned revision changes.

## Transport envelope

A complete SysEx request is:

```text
F0 7D 48 42 CMD SEQ PACK7(PAYLOAD || CRC32_LE(PAYLOAD)) F7
```

- `F0` / `F7`: SysEx delimiters.
- `7D 48 42`: non-commercial manufacturer marker and the ASCII `HB` protocol identifier.
- `CMD`: command byte.
- `SEQ`: 7-bit sequence number; increment modulo 128.
- `PACK7`: upstream 8-to-7-bit packing, least-significant bits first.
- CRC: standard zlib-compatible CRC-32 over the un-packed payload, appended as four little-endian bytes before PACK7.

USB replies use `CMD | 0x40`, echo the same sequence number, and carry a status byte as the first decoded payload byte. A malformed request may be answered with command `0x3F`. Match both command and sequence; ignore unrelated MIDI and stale replies.

The pinned implementation sends replies over USB. Do not assume the 3.5 mm DIN path returns acknowledgements.

## Read-only discovery commands

### HELLO — `0x01`

One reply reports protocol/ABI, module count, current module index, receive-in-progress state, effect ABI and host resource/health values. The first payload byte is status; the following fields are defined by `hello()` in `tools/hbdeploy.py` and `D_HELLO` in `firmware/src/dock.c`.

NEXUS-1 should use HELLO as a capability/health handshake, not as proof of board identity or permission to write.

### LIST — `0x02`

The host emits one reply per entry, then an explicit end marker. Each entry is exactly 40 decoded bytes:

| Offset | Size | Meaning |
| --- | ---: | --- |
| 0 | 1 | Status (0 = OK) |
| 1 | 1 | Slot/index; `0xFF` marks end of list |
| 2 | 1 | Module state |
| 3 | 1 | Kind (0 built-in, 1 image, 2 deployed, 3 boot; other values are effects/packs/host add-ons) |
| 4 | 4 | Version, little-endian |
| 8 | 4 | Size, little-endian |
| 12 | 4 | Host address field; informational only, never dereference on ESP32 |
| 16 | 24 | NUL-terminated module name |

A valid end marker has status 0 and byte 1 equal to `0xFF`. Build the displayed synth list from synth entries; do not treat effects, data packs or host add-ons as selectable synths.

### INFO — `0x03`

Returns the host ABOUT/device information record. Parse only fields defined by the pinned `info_fill()` and upstream Python `info()` implementation. Treat reported model/build/flash facts as descriptive, not as a safe-write authorization.

## Remote synth selection

### SELECT — `0x22`

Payload: exactly 24 bytes containing the module name in Latin-1, NUL-terminated and zero-padded. The upstream helper encodes at most 23 name bytes.

The host refuses selection while a module deployment is in progress. For a synth, it finds the installed module by its name key, starts it (falling back to the built-in sine if start fails), persists the selected module key, and replies with:

- byte 0: status (0 = OK)
- byte 1: active module index

A missing name returns `NOT FOUND`. An effect name can select an effect without changing the active synth, so NEXUS-1 must only issue SELECT for entries classified as synth modules.

After a successful SELECT, NEXUS-1 must issue a fresh HELLO and LIST and reconcile the actual active module from the device. Do not optimistically mark a module active before the acknowledgement and read-back succeed.

### Status values

| Value | Meaning |
| ---: | --- |
| 0 | Done |
| 1 | Bad CRC |
| 2 | Bad header |
| 3 | Too big |
| 4 | No space |
| 5 | Flash error |
| 6 | Verify failed |
| 7 | Data missing |
| 8 | Not started / busy |
| 9 | Not found |
| 10 | Bad message |
| 11 | Refused |

## NEXUS-1 implementation rules

1. Start with HELLO, INFO and LIST only. Keep all package deployment, deletion, bank writes and firmware update commands disabled.
2. Validate the full SysEx envelope, 7-bit packing, CRC-32, reply command and sequence before parsing payloads.
3. LIST is a multi-reply transaction terminated only by the explicit `0xFF` entry. Add a timeout and show an incomplete-list error rather than silently accepting a partial list.
4. Treat the module name as the stable selection key. The list index is a current display slot, not a persistent identifier.
5. Only expose remote selection for installed synth entries in a healthy state. Disable the action during discovery, switching, USB disconnect or a host receive operation.
6. After SELECT, refresh HELLO and LIST. Both the FM1 HOME picker and NEXUS-1 must reflect the device-reported active synth.
7. Keep the FM1 HOME picker usable with NEXUS-1 disconnected; it is the independent local control path.
8. Do not send BEGIN, DATA, COMMIT, ABORT, DELETE, BANK_WRITE, BANK_ERASE or firmware-updater commands in this phase.
9. Never interpret a USB VID/PID match, a parsed HELLO response, or a successful CI build as proof that an arbitrary attached device is safe to write.

## Required host-side tests before enabling the UI

- PACK7/UNPACK7 round-trip for empty, boundary-length and binary payloads.
- CRC known-answer test and rejection of a one-bit-corrupted frame.
- Reply parser rejects wrong manufacturer, command, sequence, delimiters and truncated payloads.
- LIST parser accepts multiple records and the explicit terminator; rejects missing terminator, duplicate slots, malformed names and timeout.
- SELECT payload is exactly 24 bytes and refuses a name longer than the supported 23-byte encoding rather than silently selecting a truncated name.
- SELECT success is followed by HELLO/LIST read-back; timeout, NOT FOUND and BUSY leave the UI state unchanged and report an error.

## Safety boundary

This protocol document is for resident-host discovery and synth selection. It does not authorize module installation, deletion, bank modification or full-firmware flashing. Those require separate compatibility, backup, recovery and write-path reviews.
