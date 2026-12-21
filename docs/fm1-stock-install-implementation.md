# FM1 stock .fwsc installation: implementation contract

Status: protocol research only; NOT a working firmware writer. Preserve Build 538 and do not enable destructive commands until transport, hardware identity, backup, and readback are tested.

Source: https://github.com/konsumer/fm1buddy/blob/main/lib/fm1core/src/uboot.cpp (review upstream license before copying implementation).

## Required USB flow

1. User selects a local SD .fwsc package in SWAP. Online Hub entries must first download to SD.
2. Validate complete package and FM-1 product identity, then request explicit confirmation.
3. FM1 enters bootloader via MIDI key. The stock bootloader enumerates as USB MSC VID 0x4C4A, PID 0x8057. Only proceed with the correct connected target.
4. Implement USB host MSC Bulk-Only Transport (CBW, optional data stage, CSW), proper endpoint discovery, tag/status checking, timeouts and retries. Standard SCSI INQUIRY (CDB 0x12) must succeed before any write.
5. FM1 Buddy first uploads a helper loader into FM1 RAM using ROM WRITE_MEMORY (0xFB06) with 512-byte ciphered blocks and CRC16/XMODEM, then jumps via 0xFB08. The loader must respond to READ_KEY (0xFC09). The ROM does not directly expose the complete firmware write API.
6. Loader flash commands include READ_FLASH (0xFD05), WRITE_FLASH (0xFB04), ERASE_SECTOR (0xFB01). Adapt the upstream flash map, package conversion, chip-key handling, and loader binary correctly; do not assume raw .fwsc bytes are directly flashable.
7. Before any destructive operation, require backup/recovery readiness and a stable power connection. After write, read back and verify. Report failure rather than marking the package installed.

## NEXUS-1 UI behavior

SD library is the canonical firmware list; an installed/active indicator is separate metadata. Multiple standalone .fwsc packages remain on SD; the FM1 runs the currently flashed one. Retire SINE/KEYS/ENSEMBLE test entries from the final user-facing SWAP view only after stock firmware flashing works.

## Immediate blockers

- Working ESP32-S3 USB-host MSC BOT driver compatible with this board and current USB/MIDI service.
- Verified bootloader detection and helper loader startup on physical FM1.
- Full .fwsc decoding, flash layout, backup, and readback implementation.
- Physical-device test before enabling INSTALL.
