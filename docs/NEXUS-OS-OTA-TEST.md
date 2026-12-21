# NEXUS OS companion OTA hardware test

This channel promotes the resident session implementation from tested companion preview #521. It leaves the FM1 preview #2 and its firmware installer unchanged; do not install a new FM1 image to run this test.

- Update NEXUS-1 from build 522 via Settings > Firmware Update. Keep a stable power supply.
- With FM1 running NEXUS OS preview #2, connect via the existing powered USB host hub.
- Open SWAP > NEXUS OS, verify HELLO/INFO/LIST and the active SINE/KEYS entry.
- Tap an inactive installed synth, verify the selection on both units and the confirmed status.
- On FM1 hold HOME, select the other installed synth, and verify NEXUS-1 reconciles the selection.
- Reconnect and verify rediscovery. Existing FM1 and SMK-37 SD firmware libraries remain separate and read-only for swapping; no full package swapping is implemented.

Startup uses the approved FM1 splash artwork (same 224 × 84 RGB565 indexed RLE data). NEXUS-1 draws it using a single scanline buffer in portrait or landscape, starts normal services while it is visible, and enters the saved startup page automatically after three seconds or with a fresh tap. Settings > Startup & Navigation > Boot Logo switches between auto mode and tap-only mode. OTA first-boot confirmation runs without waiting for a tap. FM1 splash duration remains unchanged in the pinned preview #2; a future FM1 firmware build will extend it separately after connectivity validation.

CI validates the protocol, session state machine, package guards, and builds the ESP32 image. Physical USB, display, OTA and synth-selection behavior still require hardware tests.
