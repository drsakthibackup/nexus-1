# NXS v1 — Loader ABI evidence and conversion decision

Status: source-audit findings, **not hardware validation**.

## Repository reality
At the time of this audit, `firmware/fm1-host/` contains only README.md. The running NEXUS OS image/source and its exact loader ABI are **not** present in this repository directory. Do not assume fm1-dock compatibility simply because FMINI-1 works on the user's FM1.

## Upstream fm1-dock evidence
Source: https://github.com/joakimeriksson/fm1-dock/blob/main/tools/hbmod.py and https://github.com/joakimeriksson/fm1-dock/blob/main/firmware/src/dock.c

- `hbmod.py` builds modules from C/C++ source with `module.cfg` and a custom linker script.
- Module file header is 80 bytes, little-endian, magic `0x52425248`, ABI `2`, and contains code/data/BSS/RAM-text sizes, relocation count and CRC.
- Builder links at two base addresses and compares the images to discover supported relocation words; unexpected base-dependent instruction differences fail the build.
- The loader verifies module header, ABI, CRC, sizes and relocations before execution.
- The host switches synths at an audio block boundary, releases the prior module, copies .data, clears .bss, then calls init.
- Standard module receive buffer is 272 KiB in the audited source, and module install is into dedicated flash slots. SD storage on ESP32 does not expand FM1 executable RAM/flash.

## Decision
**First target is source-to-module rebuild**, not generic `.fwsc` byte conversion. For GURU-600 1.9.0 and SHRUB V2.70, the first requirement is confirming available source, licenses, original package structure and hardware dependencies. Unknown `.fwsc` files remain non-executable in NXS intake.

## Integration prerequisite
Recover or locate the *exact* running NEXUS OS FM1 source/build identity and the working FMINI-1 module format. Compare its module header, ABI, memory map and runtime calls to upstream. Do not write any conversion output or publish OTA until this comparison is complete.

## Read-only test matrix
| Input | Expected result |
| --- | --- |
| Arbitrary `.fwsc` | SHA-256 and metadata; ANALYZED_UNKNOWN, install/swap blocked |
| Empty/truncated input | rejected |
| Known verified compatible module | may become VALIDATED_MODULE **only after** full ABI/CRC/memory verification (not yet implemented) |
| GURU-600 1.9.0 | analysis pending, no conversion claim |
| SHRUB V2.70 | analysis pending, no conversion claim |
| FMINI-1 working module | positive control; preserve installed copy |

## Next implementation
Implement a read-only `.dock` parser/validator with bounds checks and CRC test vectors; do not automatically equate a valid .dock file with NEXUS OS compatibility. Add CI tests. Only then consider UI states or an on-device converter.
