# FM-1 .fwsc Package Validation Specification

Status: read-only validator implemented; synthetic CI fixtures active; genuine-device package validation pending.
Scope: read-only validation of firmware packages in Firmware Hub and FM1 Swap.
This document is an independent implementation specification. It is not copied source code.

## Validation layers

A package must not be called installable merely because its filename ends in `.fwsc` or its identity header parses.

1. **File safety**
   - Open read-only.
   - Require a bounded, non-zero file size (FM1 Buddy's accepted upper bound is 16 MiB).
   - Reject short reads, read errors and changing content across validation passes.
   - Never modify the source package during validation.

2. **Package identity**
   - The package begins with interleaved identity blocks.
   - Each block is 0x30 (48) bytes; the final byte at offset 0x2F (47) is an identity/continuation marker.
   - There are at least 20 identity blocks. Extended identities may use additional blocks; unused continuation markers are 0x7D.
   - Identity characters are decoded from the marker byte using the block index. The result is a product string such as `FM-1_015`.
   - Identity parsing is only a structural/header check. It does not establish image integrity or device compatibility.

3. **Logical image reconstruction**
   - Remove the marker byte from each interleaved identity block.
   - Concatenate the remaining block bytes with the un-interleaved tail.
   - The number of identity/continuation blocks is ambiguous when a 0x7D marker occurs by chance. Validate the reconstructed image's internal structure and CRCs for the extended-block interpretation; if that fails, retry the standard 20-block interpretation. Accept only one unambiguous interpretation whose full image checks pass. If both reconstructions pass, reject the package as ambiguous rather than guessing.

4. **Internal image integrity**
   - The logical image has a 64-byte encrypted header.
   - The image uses a bytewise XOR stream with a 16-bit key initialised to 0xFFFF and polynomial 0x1021; each metadata record is decoded independently from the initial key.
   - The decoded header contains a file count at byte offset 8. Accept counts from 1 through 8.
   - Header CRC is CRC-16/XMODEM over decoded header bytes 2 through 63; it is stored little-endian in bytes 0–1.
   - The CRC of the file-entry table (0x50 / 80 bytes per entry) is stored little-endian at header bytes 2–3. Validate table bounds before reading entries.
   - Each decoded 80-byte entry contains a type, payload CRC, offset and length. Validate every offset/length against the logical image bounds.
   - For entry types 0 and 100, calculate CRC-16/XMODEM over the referenced payload and compare it with the entry CRC. Other entry types still require valid bounds.
   - The package is internally intact only when all applicable structural, bounds and CRC checks pass.

5. **External catalogue integrity**
   - For a Hub package, independently compare exact file size and SHA-256 with the catalogue metadata.
   - A matching Hub SHA-256 is a separate check from the package's internal CRC validation.
   - For manually copied SD packages without trusted catalogue metadata, report the external SHA-256 as unknown; do not invent a trusted hash.

6. **Hardware compatibility**
   - Parse the connected device's full identity, including model and firmware version.
   - Compare the model portion of the package product with the connected device model. Ignore an `ota-` prefix only when identifying the update loader.
   - Do not treat FM-1 and SMK-37 family devices as interchangeable. The SMK-37, MKE-P37 and Starrykey 37 family has a documented shared-hardware relationship; encode this only after device identity parsing is reliable.
   - Compatibility is distinct from package integrity.

## NEXUS UI status vocabulary

Use explicit independent statuses:

- `NOT CHECKED`: no validation attempted.
- `HEADER IDENTIFIED`: package identity parsed; no integrity claim.
- `INTEGRITY VERIFIED`: logical image structure, bounds and internal CRCs passed.
- `CATALOGUE HASH MATCH`: file size and trusted catalogue SHA-256 passed.
- `DEVICE COMPATIBLE`: parsed connected device identity matches package product.
- `READY FOR INSTALL`: all required checks passed and the install/recovery prerequisites are available.

Never show `READY FOR INSTALL` while the install transport or recovery path is still unverified. A validated package alone is not permission to write to an FM-1.

## Implementation and safety sequence

1. Implement a read-only validator with bounded buffers and streaming file access.
2. Add test fixtures for valid packages, truncated files, invalid markers, corrupt header/table CRCs, out-of-bounds entries, corrupt payload CRCs and ambiguous continuation markers. Synthetic fixtures currently cover these cases in CI; they do not replace tests against genuine FM1 `.fwsc` packages.
3. Validate catalogue SHA-256 separately for Hub downloads and matching local files. Hub downloads currently check the catalogue size and SHA-256 before internal package validation; manually copied SD packages have no trusted external hash unless a matching catalogue record is available.
4. Add parsed device-model compatibility as a separate status. This is not implemented yet; a parsed package product string alone does not identify the connected FM1 model.
5. Only after backup/recovery and the generic FM-1 install transport are independently verified may the UI unlock installation.

## Reference and licensing note

The format behavior was audited against the public FM1 Buddy implementation at:
https://github.com/konsumer/fm1buddy/tree/7fb32081fbb3e943c888458b24712609c0b6f9f9/lib/fm1core

FM1 Buddy is GPL-3.0-only. This specification records format behavior, not a code port. Do not copy or adapt its implementation into NEXUS without an explicit licensing decision. NEXUS should use an independently authored implementation and retain appropriate attribution for the format reference.
