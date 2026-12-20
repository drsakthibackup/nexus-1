# NEXUS OS — FM1 resident baseline

This build gate reproduces an unmodified upstream FM1 resident-host baseline from a pinned source revision. It is deliberately separate from the NEXUS-1 ESP32 companion firmware and from the existing full-firmware catalogue.

## Pinned source and build

- Upstream: https://github.com/joakimeriksson/fm1-dock
- Revision: `2358f4f54eb515f7dc9096b0ee8c732c1b96ac8e`
- Platform licence: GPL-3.0-only. Third-party components retain their own licences.
- Target: M-VAVE FM-1 only.
- First build: `./build.sh --board fm1 --modules none` (resident host with built-in sine fallback; no third-party synth modules bundled).

The workflow installs the upstream JieLi Linux toolchain and the AC79 SDK pinned to `AC79NN_SDK_V1.2.1_2023-12-13`, checks out the pinned upstream source, runs the build, and uploads the source archive alongside the generated files and SHA-256 manifest.

## Outputs

- `fm1-dock.fwsc` — packaged FM1 resident firmware.
- `fm1-dock.bin` — resident host image.
- `fm1-dock_xip.bin` — XIP image used by the emulator.
- `fm1-dock-source-2358f4f.tar.gz` — exact corresponding upstream source at the pinned commit.
- `SHA256SUMS` and `BUILD-INFO.txt` — artifact integrity and provenance notes.

This is a baseline build, not yet a NEXUS-modified firmware release.

## Safety boundary

A successful CI build confirms only that the source builds in the CI environment. It does not establish compatibility with the user's particular physical FM1 and does not authorize installation.

Before any physical installation, require a verified original-firmware backup, a tested restore/recovery route, confirmation of board identity and firmware compatibility, and a separate reviewed install procedure. No workflow step in this phase writes to a physical device.

SMK-37 remains a separate board build and is intentionally excluded from this FM1 baseline.
