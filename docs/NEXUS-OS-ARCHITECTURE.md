# NEXUS OS — Resident FM1 Platform

## Product definition

**NEXUS OS** is the resident firmware platform on the M-VAVE FM-1. It is installed once and runs a compatible collection of synth modules from the FM-1's own flash. NEXUS-1 is the ESP32-S3 touchscreen controller and module library manager.

The first hardware target is the FM-1. SMK-37 support is a later, separate board build with its own flash map, controls, and compatibility checks; an FM-1 image must never be treated as an SMK-37 image.

## Two ways to switch; one module manager

Both interfaces control the same resident NEXUS OS module manager:

1. **On the FM-1:** press/hold HOME to open the resident module picker. Use the FM-1 controls to browse and load an installed module.
2. **On NEXUS-1:** open the NEXUS OS page, browse the modules reported by the connected FM-1, tap a module, and send a remote SELECT request. The FM-1 launches it and NEXUS-1 refreshes the active-module state from the device.

The ESP32 is a remote controller, not a second synth runtime. If USB is disconnected, the FM-1's own HOME picker continues to work. A remote selection must never require a firmware reflash.

## Platform foundation

The upstream `joakimeriksson/fm1-dock` project already implements the core resident-host model:
- one host firmware with synths stored as independent `.dock` modules;
- HOME opens the module picker on the instrument;
- modules are checked for header, ABI, CRC, and size before execution;
- module switching runs through the host's lifecycle;
- modules can be deployed and removed independently of the resident host;
- FM-1 and SMK-37 have distinct board builds.

NEXUS OS will begin from a reproducible, source-built upstream baseline. New NEXUS changes will be clearly marked and attributed. The upstream project identifies its platform/host as GPL-3.0-only and documents third-party components with their own licence terms. Preserve all notices and component licences; publish corresponding source and build/install scripts for distributed covered firmware. Do not assume every bundled synth module has the same licence.

Upstream references:
- https://github.com/joakimeriksson/fm1-dock
- https://joakimeriksson.github.io/fm1-dock/
- https://joakimeriksson.github.io/fm1-dock/develop.html

## NEXUS-1 communication

The existing NEXUS-1 project has an FM1 Dock SysEx frame codec and an ESP32 USB-MIDI session foundation. The current session code performs HELLO and INFO exchanges. It does **not** yet implement the complete remote module browser, LIST parsing, remote SELECT UI, or module deployment workflow.

The upstream transport is USB-MIDI SysEx, not USB serial. The frame envelope is:

```
F0 7D 48 42 CMD SEQ PACK7(PAYLOAD + CRC32_LE) F7
```

The relevant upstream command families include:
- HELLO / INFO: handshake and device/build identity;
- LIST: installed module inventory and state;
- SELECT (0x22): select an installed module by its 24-byte name field;
- BEGIN / DATA / COMMIT / ABORT: module deployment;
- DELETE: remove an installed module;
- LOG and SAFE: diagnostics and safe-mode operations.

NEXUS-1 must correlate replies by command and sequence, validate CRC/status, handle timeouts and retries, and refresh state after a successful selection. LIST and SELECT payload/response parsing must be verified against the exact upstream source revision before enabling those controls.

## Library and package separation

Keep these content types distinct:

- **Full firmware packages** (`.fwsc` and related vendor packages): replace the resident firmware image. They belong in the existing FM1 and SMK-37 full-firmware libraries.
- **NEXUS OS modules** (`.dock`): compatible synth engines/add-ons deployed into the resident host's module area.
- **Presets/banks and user data:** managed separately from module binaries.

A full firmware package is not made into a module by renaming it. Only a module built for the NEXUS OS-compatible ABI and validated for the connected board may be offered for module installation.

## Intended NEXUS OS experience

- A clean HOME picker on the FM-1.
- A matching module browser on the NEXUS-1 touchscreen.
- Active module and module inventory stay synchronised between both screens.
- Install, remove, backup/export, and module selection are distinct actions.
- Module detail shows version, ABI compatibility, package integrity, storage requirements, and install state before any write.
- Presets and banks remain attached to their module and are not silently overwritten when switching.
- Diagnostics include host version/build, board identity, module inventory, free module space, and clear error/recovery states.

## Development sequence

### Phase 1 — Reproducible resident baseline
1. Pin an upstream fm1-dock source revision and record its commit.
2. Audit build prerequisites, SDK/toolchain versions, board targets, flash maps, and every bundled component licence.
3. Build the unmodified FM-1 firmware and its test/emulator targets from source.
4. Compare the resulting package identity, size, and build metadata with upstream release evidence.
5. Do not flash the working FM-1 during this phase.

### Phase 2 — NEXUS OS identity and host integration
1. Create a clearly attributed NEXUS OS fork/integration layer.
2. Preserve the upstream HOME picker, module lifecycle, safety checks, updater, and rescue behavior.
3. Add NEXUS OS identity/version information without changing the module ABI unnecessarily.
4. Keep FM-1 and SMK-37 builds separate.

### Phase 3 — ESP32 read-only module browser
1. Confirm the physical USB host path and FM1 USB-MIDI interface.
2. Extend the existing HELLO/INFO session with LIST and robust response parsing.
3. Show installed modules, active module, version/state, and available space.
4. Keep the UI read-only until real-device replies are validated.

### Phase 4 — Remote switching
1. Implement SELECT using the verified upstream name/payload format.
2. Require a confirmed compatible NEXUS OS session and a module known to be installed.
3. Send the request, display pending state, handle the reply, and re-read LIST/INFO.
4. Test that HOME switching and touchscreen switching always converge on the same active module.

### Phase 5 — Module library management
1. Build and test a known-good small module in the upstream emulator.
2. Validate module header, ABI, size, CRC, relocation data, and free-space requirements.
3. Add deployment with acknowledged chunks, retry, verification, and explicit cancellation.
4. Add removal only after deployment and inventory tests pass.
5. Keep full-firmware installation and recovery workflows separate.

### Phase 6 — Hardware validation and release
1. Establish a known-good original firmware backup and a verified restore route.
2. Test on a spare or recoverable FM-1 before the user's working unit.
3. Test power loss, cable loss, corrupt module, module crash, and full-storage cases.
4. Release corresponding source, build instructions, notices, and licence texts with every distributed firmware build.

## Safety gates

- No firmware flashing or module deployment is enabled merely because a device name matches.
- No destructive operation until device identity, host version, board type, package compatibility, backup, and recovery are verified.
- A successful package CRC check is not proof of board compatibility or installability.
- Never use an FM-1 image or flash map on an SMK-37.
- If the resident host is absent or incompatible, NEXUS-1 must report that state rather than offering remote module controls.
