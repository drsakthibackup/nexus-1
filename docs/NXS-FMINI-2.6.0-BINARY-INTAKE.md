# Original FMINI-1 2.6.0 — read-only binary intake

**Source:** User-supplied `fmini-2.6.0.fwsc`, analyzed 2026-12-24. This report does not contain or redistribute the proprietary firmware bytes.

## Exact identity
- Filename: `fmini-2.6.0.fwsc`
- Length: **610,220 bytes**
- SHA-256: `625f315af1dcc78ee4251c1626a31b967667c4f396f1bcca454c570930979cf4`
- First 16 bytes: `29 db 74 a8 87 71 75 f8 f2 c1 a7 67 ce bf 5b 97`
- Last update identifier `ota-FM-1_900`: offset **610189**, ASCII.
- `FMini-1 Update`: offset **610139**, UTF-16LE.
- `usb_update_mode`: offset **15468**, ASCII.
- `SYS_CLK`: offset **15077**, ASCII.
- `SDRAM_SIZE`: offset **15178**, ASCII.

## Read-only structural observations
- First ~32 KiB has repeated patterns and readable hardware configuration strings.
- Middle region (~32 KiB to ~589 KiB) has comparatively high byte entropy and few zero/0xFF bytes. **This alone does not prove compression, encryption, architecture, or executable layout.**
- End of package contains additional structured-looking bytes, UTF-16LE update label and ASCII update identifiers.
- No ELF, ZIP local header, RIFF, or PNG signature was found by simple byte search. Incidental compressed-stream-looking bytes are not proof of an embedded compressed archive.
- The first 32 bytes are **not** the SHA-256 of the remaining bytes; do not assume they are a raw digest header.

## Findings and blockers
- The exact original SD firmware is now identified and can serve as a **binary provenance reference**.
- No validated section table, CPU instruction architecture, firmware container format, decompressor, UI assets, preset map, or sound-engine implementation has yet been identified.
- The running NEXUS OS FM1 host source/ABI remains absent from `firmware/fm1-host/`.
- No evidence currently supports direct conversion of this `.fwsc` file to a resident `.dock` module.
- The existing simplified FMINI-1 resident module is only a loader/swap control, **not** proof of sound/UI fidelity.

## Next engineering checks
1. Identify the original `.fwsc` update container format using trusted firmware updater source/documentation or independently validated format analysis.
2. Recover the running NEXUS OS FM1 host source, linker map, ABI and working simplified FMINI module build artifacts.
3. Confirm original synth source availability/licensing. If source is available, evaluate porting original renderer, synthesis and presets into a verified host module ABI.
4. Compare original FMINI firmware running on FM1 with a candidate using screen captures, controls, factory presets and controlled audio tests.
5. Keep conversion, installation and OTA **blocked** until the loader, memory and fidelity requirements are met.

**Safety:** No firmware installation, binary modification or FM1 flash write was performed during this intake.
