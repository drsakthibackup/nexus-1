# NEXUS OS FM1 development preview

This is a separate, FM1-only resident-host preview based on the pinned GPL-3.0-only upstream fm1-dock tree. The baseline workflow remains unchanged. This preview is for build and emulator verification, not a public release or hardware installation.

- Original NEXUS OS splash design, blue/violet: converted from the approved 1671x941 artwork to a 224x84 indexed PNG, cropped to remove the baked-in progress bar. The on-device bar is rendered from actual startup milestones. The native PNG is the input to the reproducible asset encoder.
- Startup skips artwork during safe boot and failed-boot recovery, and preserves rescue checks. No intentional splash delay.
- Home synth selector uses NEXUS SYNTHS branding and updated accent colours; the original local HOME selection and remote LIST/SELECT remain on the same resident manager.
- Resident SINE and KEYS modules provide two real selectable synths for testing. KEYS retains upstream attribution and licence. No existing full firmware packages are converted or modified.
- The upstream update package product identity and ABI remain unchanged for this preview, so it is not uniquely identifiable as NEXUS OS via the existing protocol. Do not invent a product ID. A later build should add an explicit OS capability/version identity without breaking the compatible protocol.
- Build tooling bundles the modified source, original upstream notices, the native asset and build recipe, plus SHA-256 hashes.

## Validation gates
1. Compile with upstream flash/RAM/region checks, and pass upstream host tests.
2. Confirm in emulator that the splash is legible; normal, safe and rescue boot must continue to work.
3. Verify local HOME selection between SINE and KEYS, then USB LIST/SELECT from ESP32, including timeout and reconnect. Test module state reconciliation after a local selection.
4. Before hardware installation, confirm actual board/flash compatibility, a known recovery route and backup of the present firmware/settings as applicable. Do not install preview builds on SMK-37.

Artwork conversion: crop the top 1671x630 of the approved blue/violet master, preserve aspect ratio to 224x84, quantize to 16 colours without dithering. The asset encoder verifies palette bounds, RLE round trip and compressed size. The source is independently branded; no claim of affiliation with M-VAVE.
