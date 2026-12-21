# Stock FM1 .fwsc installation: upstream protocol investigation

Reviewed upstream source: https://github.com/konsumer/fm1buddy (main), particularly `src/app/page_firmware.cpp`, `src/app/flashmap.cpp`, and `lib/fm1s3/src/usb_s3.cpp`.

## Confirmed architecture

- The stock FM1 firmware flow is **not** interchangeable with the fm1-dock SysEx module deployment protocol.
- FM1 Buddy identifies the FM-1 bootloader as USB VID `0x4C4A`, PID `0x8057`.
- In bootloader mode the FM-1 presents a USB Mass Storage Class interface; FM1 Buddy explicitly opens bulk endpoints and implements SCSI Bulk-Only Transport rather than relying on the TinyUSB MSC host class.
- The source implements CBW/data/CSW transaction handling, validates the 13-byte CSW signature/tag, handles timeouts and endpoint resets.
- Its UI differentiates firmware packages on SD from Hub listings and selects a target FM-1 device.

## NEXUS current implementation gap

NEXUS `usb_host.cpp` only enumerates USB-MIDI devices and drains incoming packets. It has **no MSC bootloader interface, SCSI transport, firmware backup, flash write, or post-write verification**.

NEXUS `fm1_install_staging.h` currently calculates CRC32 over the SD file and rejects changed or unreadable files. CRC32 is a read-integrity check, **not** authentication of a vendor package, firmware compatibility, or proof that the FM1 can accept it.

## Implementation order before enabling INSTALL

1. Audit FM1 Buddy's firmware job and bootloader modules, including the exact device-entry sequence, package format and flash layout.
2. Add read-only bootloader enumeration and SCSI inquiry with bounded timeouts; keep all write paths disabled.
3. Implement backup and recovery capability and verify hardware detection.
4. Implement format/product compatibility checks, readback verification and explicit user confirmation.
5. Only after protocol and recovery tests pass, enable installation on supported FM1 firmware packages.

**Safety boundary:** This branch must not transmit any erase/program commands or replace the known-good Build 538 OTA installer. No physical FM1 installation has been performed.
