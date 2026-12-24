# NEXUS OS — authentic firmware recovery checklist

Status: **BLOCKED ON SOURCE EVIDENCE**. This is a read-only acquisition plan, not a conversion success claim.

## Verified repository inventory (feature/nxs-v1-spec)
- `firmware/fm1-host/` contains only `README.md`. There is no checked-in NEXUS OS FM1 executable source, linker map, or resident loader implementation here.
- `firmware/esp32-companion/` contains an ESP32 PlatformIO project. This is **not** proof of the FM1-side host source.
- Existing `tools/nxs_intake.py`, `tools/nxs_dock_inspect.py`, `tools/nxs_firmware_compare.py`, and `tools/nxs_fidelity_gate.py` are read-only inspectors/evidence gates, not firmware converters.

## Evidence required for first authentic FMINI-1 port
1. **Original FMINI-1**: exact original `.fwsc` or `.fusc` package copied from the SD card, filename, byte length, SHA-256, and known original firmware version.
2. **Running NEXUS OS host**: exact source repository/commit, FM1 firmware binary version, build configuration, linker script, memory map, module loader, entrypoint/API headers, and boot/recovery plan.
3. **Existing simplified FMINI-1 module**: source or exact compiled module artifact, loader ABI and manifest. This is a *switching-only* control, **not** an authentic sound/UI reference.
4. **Original interface**: photographs/video of every main screen, menu, preset browser, settings page, knob interactions, and parameter behavior on FM1 running the **original** firmware.
5. **Original synthesis**: preset bank export where available, MIDI mapping, signal chain/effects, audio reference recordings with known settings, and documented parameter ranges.
6. **Licensing/source**: original synthesizer source code availability and license. Without source, a generic binary-to-resident-module conversion cannot be promised.

## Safe intake workflow
- Copy originals to a read-only backup before analysis; do not modify the FM1 or its bootloader.
- Use `python -m tools.nxs_intake original.fwsc` to fingerprint an original package.
- Use `python -m tools.nxs_firmware_compare original.fwsc candidate.dock` only when a candidate exists; hash comparison **does not** prove UI/sound fidelity or loader compatibility.
- Never load a `.fwsc` directly as a resident module. Do not publish OTA based solely on passing Python tests.
- Keep production NEXUS OS and the simplified FMINI-1 module intact until an authentic port has passed ABI, memory, UI, audio, control, and rollback verification.

## Conversion decision
- **Source + compatible loader available:** attempt source-level module port, preserve original rendering, synthesis and control implementations, then compare against original hardware.
- **Source unavailable or ABI incompatible:** remain `ANALYZED_UNKNOWN` or `ANALYZED_UNSUPPORTED`; investigate lawful source access or alternative host architectures. No fabricated conversion.
- **Original binary available but host source missing:** inspect package read-only; do not attempt FM1 writes or claim executable compatibility.

## Acceptance criterion
The original FMINI-1 sound engine, presets, display design, navigation, controls, and supported functionality must be faithfully reproduced on FM1 with stable instant switching. The simplified existing module is not sufficient evidence.
