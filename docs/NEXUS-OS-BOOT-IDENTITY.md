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

## Next FM1-only preview (prepared after preview #2)

The pinned, published preview #2 retains its original short splash. This unpublished follow-up keeps the exact same logo and palette. On normal boot it targets a two-second logo presentation measured from the end of the logo draw. It completes the ordinary initialization while the logo is visible and holds only the remainder of the time, if any. It abandons the hold on local note/button input, pending USB MIDI/SysEx, or an updater request; OCT- keeps its rescue priority. The watchdog is fed during the bounded wait, and safe boot / failed-boot paths bypass the logo. Recovery paths, ABI, module selection logic and package identity are unchanged.

Do not install the follow-up until the existing FM1 preview and newer ESP32 OTA are verified together. The new FM1 preview is an Actions artifact only, not a change to the published FM1 installer. Hardware display duration and USB behavior remain untested.
