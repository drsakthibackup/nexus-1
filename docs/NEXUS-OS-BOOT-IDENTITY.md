# NEXUS OS — FM1 boot identity

## Approved visual direction

The approved NEXUS OS startup identity is the blue/purple version generated on 2026-12-21:

- black background
- cyan-to-violet orbital N emblem
- metallic silver NEXUS lettering
- cyan/violet OS lettering and equalizer accents
- FOR FM1 subtitle
- matching cyan-to-magenta progress bar
- tagline: ONE PLATFORM • MULTIPLE SYNTHS • INSTANT SWITCH

This is the chosen visual direction for the FM1 resident host. Do not substitute the earlier green/yellow/red version.

## Integration requirements

The generated reference artwork is 1671 × 941 RGB PNG. It is a design master, not a firmware-ready bitmap.

Before embedding it in the resident host:

1. Confirm the FM1 panel's exact pixel dimensions, pixel format, orientation and display transfer path from the pinned FM1 board source.
2. Produce a native-resolution splash asset with a black background and a compact colour palette appropriate to the panel.
3. Keep the boot screen memory and flash footprint small; avoid full-frame animation unless the panel refresh and host budget support it.
4. Draw the progress indicator from actual startup stages rather than a hard-coded percentage.
5. Keep the boot screen short and non-blocking; HOME must remain responsive and the host must continue to reach its safe/rescue path if module startup fails.
6. Include an attribution/reference note for the generated design master in the project artwork directory when the binary asset is added.

## Current status

- Visual direction: approved.
- Firmware integration: not yet implemented.
- Panel geometry and pixel format: must be confirmed from source before raster conversion.
- Physical display validation: not performed.

The artwork must not delay resident host stability, module discovery, HOME picker operation, or the NEXUS-1 remote SELECT path.
