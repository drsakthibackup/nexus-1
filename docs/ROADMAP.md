# NEXUS-1 Roadmap

## Phase 0 — Repository and source audit
- [x] Create private project repository.
- [x] Establish initial documentation structure.
- [ ] Inspect FM1 Buddy source, license, build system, and supported features.
- [ ] Inspect fm1-dock source, module ABI, install flow, and license.
- [ ] Record FM1 hardware/runtime constraints and known recovery path.

## Phase 1 — Hardware and protocol validation
- [ ] Confirm exact Waveshare board revision and display/touch/SD configuration on arrival.
- [ ] Confirm FM1 USB descriptors and host/device roles.
- [ ] Select a transport supported by both devices.
- [ ] Define and test protocol version negotiation and status exchange.
- [ ] Document firmware backup and recovery procedures.

## Phase 2 — Minimal end-to-end prototype
- [ ] Build a basic ESP32-S3 UI with device connection/status.
- [ ] Implement a protocol test harness.
- [ ] Exchange a harmless status request/response.
- [ ] Add transfer simulation and integrity verification before real deployment.

## Phase 3 — Engine and library management
- [ ] Specify compatible engine package format and ABI.
- [ ] Implement package browser and compatibility checks.
- [ ] Implement safe install, selection, rollback, and removal.
- [ ] Add preset and backup management.

### Firmware Hub hardware slice
- [x] Add a dedicated Firmware Hub screen.
- [x] Scan SD-card root and `/firmware` for local `.fwsc`/`.bin` packages.
- [x] Display package names and sizes with a bounded list.
- [ ] Verify package size/SHA-256/product before enabling any install action.
- [ ] Implement FM1 backup, staged transfer, rollback and deployment.

## Phase 4 — Performance tools
- [ ] MIDI routing and monitor.
- [ ] XY controller profiles and MIDI Learn.
- [ ] Chord player and progression tools.
- [ ] Sequencer and performance utilities.
- [ ] Reggae/dub performance profile.
- [ ] Investigate audio I/O hardware before attempting audio DSP effects.

## Phase 5 — UI and release hardening
- [ ] Responsive layouts for supported screen sizes.
- [ ] Automated protocol and package tests.
- [ ] Hardware-in-the-loop testing.
- [ ] Documentation, licensing notices, and release packaging.

## Release rule

Do not mark a feature complete until it has been built and tested on the intended hardware or a clearly documented simulator/test harness.
