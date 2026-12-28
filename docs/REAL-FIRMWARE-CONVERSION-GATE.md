# Real Firmware Conversion — Compatibility Gate

Status: analysis and safety gate  
Date: 2026-12-28

## Purpose

NEXUS-1 must distinguish an authentic converted synth from a simplified resident demonstration engine. A package is not considered successfully converted merely because NEXUS can display its name or produce a similar sound.

The authentic result must preserve, as far as the FM1 hardware permits:

- the original sound engine;
- the original presets and patch data;
- the original parameter ranges and controls;
- the original screen layout and interaction model;
- the original firmware behaviour;
- safe selection and rollback through NEXUS OS.

## Current known packages

| Package | Source | Current status |
|---|---|---|
| FMINI-1 | SD card / `fmini-2.6.0.fwsc` | Stored; authentic execution not proven |
| GURU-600 | SD card / `guru600-1.9.0+0d002b61.fwsc` | Stored; compatibility not proven |
| SHRUB | SD card / `SHRUB-V2.70.fwsc` | Stored; compatibility not proven |

The current FMINI-1 resident module is a simplified test implementation. It must be labelled **DEMO / COMPATIBILITY TEST**, not authentic FMINI-1.

## Required package-analysis pipeline

Before enabling any install or instant-swap action, NEXUS must:

1. Preserve the original file and calculate its size and SHA-256.
2. Parse and record the package header without modifying the payload.
3. Identify the package type:
   - complete FM1 firmware image;
   - fm1-dock-compatible relocatable module;
   - converted NEXUS module;
   - unsupported/unknown package.
4. Record target product, version, declared memory requirements and integrity status.
5. Compare requirements with the FM1 host ABI and available memory.
6. Refuse execution when the package is only a firmware image and no verified conversion path exists.
7. Keep the working NEXUS OS and rollback path intact.

## Authenticity acceptance test

A package may be marked **AUTHENTIC / EXECUTABLE** only when all of these pass:

- the package launches through the verified loader;
- the original UI is present, not a recreated approximation;
- original presets load and produce the expected output;
- core parameters respond correctly;
- the FM1 remains recoverable after power cycling;
- switching back to NEXUS OS succeeds;
- the package survives repeated swap cycles;
- package integrity is rechecked after transfer;
- failure leaves the previous working module selected.

If any item is unverified, the UI must display **ANALYSIS ONLY**, **DEMO**, or **INCOMPATIBLE**, as appropriate.

## Implementation order

1. Add the package classifier and SHA-256 verification.
2. Add explicit package-state labels to the Firmware Hub and SWAP screens.
3. Add a read-only FM1 capability/ABI query.
4. Compare each package against the reported capability and memory limits.
5. Implement a verified conversion toolchain only after the package format and runtime ABI are known.
6. Add authentic module execution and rollback.
7. Perform hardware testing with FMINI-1 first, then GURU-600 and SHRUB.

## Non-goals

This stage does not:

- replace the original package;
- flash arbitrary firmware;
- claim that a similar-sounding engine is the original;
- overwrite NEXUS OS;
- enable unsupported installs.

## Release rule

No build may advertise “instant authentic firmware swapping” until the authenticity acceptance test passes on real FM1 hardware.
