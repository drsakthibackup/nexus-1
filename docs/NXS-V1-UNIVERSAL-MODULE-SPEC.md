# NXS v1 — Universal Synth Module feasibility and safety contract

Status: **design / experimental**. This document does not claim arbitrary .fwsc binaries can be converted or executed. Production NEXUS OS and working FMINI-1 must remain unchanged.

## Goal
NEXUS-1 downloads original FM1 firmware packages into an SD-card library. A compatibility analyzer identifies packages that can be **ported from source** or safely transformed into a compatible resident module. Only validated modules are eligible for execution under NEXUS OS. SD is storage, not executable memory; actual loading must respect FM1 RAM, flash, and real-time audio constraints.

## Package states (never conflate them)
- `STORED_ORIGINAL`: original package present on SD; **not executable**.
- `ANALYZED_UNSUPPORTED`: known incompatibility or missing prerequisites.
- `ANALYZED_UNKNOWN`: insufficient evidence; conversion disabled.
- `CONVERSION_READY`: source/build pipeline and compatible ABI confirmed.
- `CONVERTED_UNVERIFIED`: output exists on SD but must not be deployed.
- `VALIDATED_MODULE`: package integrity, ABI, relocation, resource, and loader checks pass.
- `INSTALLED`: module is installed in FM1 executable storage and confirmed by runtime enumeration.
- `RUNNING`: FM1 host confirms module active.

## NXS v1 manifest (proposal; no final ABI)
JSON sidecar fields: `schema_version`, `module_id`, `display_name`, `source_package_name`, `source_sha256`, `source_license`, `conversion_method`, `target_hardware`, `host_abi`, `entrypoint_contract`, `code_bytes`, `data_bytes`, `bss_bytes`, `ram_required_bytes`, `flash_required_bytes`, `payload_sha256`, `validation_status`, `validation_report`. Unknown values must be null, not guessed. Manifest does not imply a new executable format; initially wrap a verified compatible module artifact rather than inventing an ABI.

## Conversion pipeline
1. Download into immutable `/firmware/original/` on SD; hash and catalog.
2. Parse firmware package headers read-only; capture architecture, image layout, sizes, dependencies, and source availability.
3. Compare against the actual NEXUS OS module loader, linker script, RAM/flash map, and ABI. Inspect upstream fm1-dock module format for reuse where legally and technically appropriate.
4. If source exists and license permits, rebuild against verified module API; otherwise mark `ANALYZED_UNKNOWN` or `ANALYZED_UNSUPPORTED` until a binary transformation is proven.
5. Write output to `/firmware/nxs/staging/`, verify hashes, relocation and memory constraints; atomically publish to `/firmware/nxs/validated/` only after validation.
6. Never treat file existence or header parsing as proof of executability.
7. On device, expose `SWAP` only for confirmed installed compatible modules. Distinguish `Convert`, `Install`, and `SWAP` operations and report progress/errors separately.

## Initial targets
- FMINI-1: preserve the existing simplified resident module and SWAP behavior **only as a loader/switching control**. It is NOT the authentic FMINI-1 SD-card firmware, and must never be represented as a successful full conversion. The original SD-card firmware is the fidelity target.
- GURU-600 1.9.0: analyze source availability, firmware package, linker/runtime assumptions, and module conversion feasibility; **not yet validated**.
- SHRUB V2.70: same checks; do not conflate with SHRUB V1.38; **not yet validated**.

## Hard safety gates
- Do not modify production NEXUS OS, bootloader, recovery, or FMINI-1.
- No experimental RAM transfer or DUO integration.
- Do not deploy an unknown .fwsc image as a module.
- Before any FM1 write: read-only identity handshake, ABI match, capacity check, complete package hash/CRC, safe rollback/recovery plan, and explicit user confirmation.
- Do not publish an OTA image solely because a documentation/spec build passes.
- Check third-party licenses and attribution before distributing converted modules.

## Acceptance tests for phase 1
- Original package catalog retains byte-identical file and SHA-256.
- Unknown/unsupported binaries are blocked from Convert/Install/SWAP.
- Malformed/truncated metadata is rejected without touching installed modules.
- Staging failures do not alter the validated library.
- Existing simplified FMINI-1 remains selectable and functional as a temporary switching test module, without being labeled an authentic conversion.
- A candidate must match the original firmware's screen layout, graphics, visual design, menu hierarchy, control mappings, synthesis engine, factory presets, MIDI behavior, and supported features before receiving an `AUTHENTIC_VERIFIED` fidelity result. Any untested dimension is `UNKNOWN`, never a pass.
- Module ABI/CRC validation and authentic-fidelity validation are independent gates: a valid resident module is not necessarily the original synth.
- Collect original firmware reference captures and parameter/preset behavior on real FM1 hardware. Compare against candidate module with documented evidence and regression tests.
- UI accurately distinguishes SD-stored, converted, installed, and running.
- Compilation and CI are required before any device OTA publication.

## Open technical questions
- Exact NEXUS OS host ABI and memory regions on the current FM1.
- Whether fm1-dock's module builder/runtime is compatible with current NEXUS OS.
- Available source and licensing for GURU-600 and SHRUB.
- Whether a module can be copied into RAM for execution or must be installed to a flash slot.
- Measured audio latency, glitch-free switching, and resource ceilings on hardware.

## Authentic firmware fidelity gate (added)
A successful technical conversion must retain the original synthesizer's complete visual and functional identity. Generic NEXUS UI replacements, approximated oscillators, reduced preset banks, or remapped controls do **not** qualify. Evaluate separately:

| Dimension | Evidence required | Default |
| --- | --- | --- |
| Screen/layout/design | Original and converted FM1 screen captures at matching pages/states | UNKNOWN |
| Navigation/controls | Menu graph, knob assignments, parameter ranges, interactions | UNKNOWN |
| Sound engine/effects | Source/runtime equivalence or repeatable A/B audio and behavior tests | UNKNOWN |
| Presets/state | Original bank count, patch names, saved parameters, recall behavior | UNKNOWN |
| MIDI/sequencer/features | Feature-by-feature tests on FM1 hardware | UNKNOWN |
| Loader compatibility | Verified NEXUS OS ABI, memory limits, real-time switching | UNKNOWN |

`AUTHENTIC_VERIFIED` is a **separate fidelity verdict**, not a replacement for module state. Only when all dimensions are evidenced and passing can the UI label a module as an authentic conversion. Unknown or failing dimensions block that label and production release. Do not assume bit-perfect audio equivalence when it has not been measured.
