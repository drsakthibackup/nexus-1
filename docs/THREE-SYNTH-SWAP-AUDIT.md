# Three-synth SWAP audit — GURU-600 / SHRUB / FMINI-1

## Scope
Remove experimental DUO functionality while preserving the known-working NEXUS OS and FMINI-1 SWAP behavior. No unverified firmware install or RAM transfer is authorized.

## Uploaded binary evidence (2026-12-24)
| Package | Bytes | SHA-256 | Identifiers found | Resident compatibility |
|---|---:|---|---|---|
| guru600-1.9.0+0d002b61.fwsc | 695828 | 0d002b618d0fc19c88e2d3e121ed1b1171907d49b1b3c0a49c6c0583dcbac217 | FM-1 | UNKNOWN |
| SHRUB-V2.70.fwsc.txt | 695704 | 456d478d9194ea04d5f07b7480b6906fdc23d4f8825f6f65159f0365fe582d33 | FM-1, SHRUB | UNKNOWN |

Files have similar opening sequences but differ at the beginning. This does not prove a resident-module ABI. SHRUB V2.70 and GURU-600 V1.9.0 are newer than packages previously pictured on SD; SD matching must use exact identity/version rather than assuming the uploaded versions are on device.

## Implementation acceptance criteria
- DUO-specific UI and RAM-discard test code removed from active execution paths; keep existing working dock SWAP.
- FMINI-1 stays installed and selectable; no overwrite of FM1 host.
- SD packages indexed and reported as **SD ONLY** until an installed executable module is independently confirmed.
- GURU-600 and SHRUB entries are **NOT INSTALLED / COMPATIBILITY UNKNOWN** until module ABI, memory layout, and loader handshake are proven.
- Unsupported installs are disabled, not silently routed to FM1 firmware flashing.
- Three-synth selection enabled only for installed and verified modules.
- Compile ESP32 target and FM1 target where supported; test all transitions, verify recovery, then release OTA.
- OTA publication requires passing CI and explicit device-side confirmation; do not mark complete based on source changes alone.

## Open blocker
Need actual loader/module source or documented ABI and test hardware results. A full .fwsc image is not automatically a resident module. No promise of instant switching for these two packages until ported and tested.
