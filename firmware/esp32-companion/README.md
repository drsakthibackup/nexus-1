# ESP32-S3 Companion Firmware

## Trial target: DIYMORE ES3C28P

The first executable NEXUS-1 target is the DIYMORE ES3C28P 2.8-inch capacitive-touch ESP32-S3 board. The user has confirmed that this board is already running FM1 Buddy and that the touchscreen and FM1 Buddy setup have been tested.

### Build

Install PlatformIO, then from this directory:

```sh
pio run -e es3c28p
pio run -e es3c28p -t upload
pio device monitor -b 115200
```

The environment uses the 2.8-inch CYD-S3-class TFT_eSPI pin map and FT6336 touch wiring. The user-confirmed working FM1 Buddy installation is strong evidence for the display/touch hardware, but the exact board revision and pin map should still be checked against its schematic.

### Trial v0.1 scope

- NEXUS-1 home screen and five-page navigation
- FT6336 capacitive touch input
- Engine library placeholder
- MIDI monitor placeholder
- Local XY touch-pad interaction
- Board/build information page

The FM1 USB-MIDI host transport, real engine enumeration, MIDI event capture/transmit, SD library and module deployment are not yet wired into this first UI build. Existing FM1 Buddy USB-host code is the reference for the next integration stage; the USB-UART programming port must not be mistaken for the native USB-host path.

### Board configuration

See [ES3C28P board profile](boards/es3c28p/README.md).

### Status

Initial source files are committed. The build has not yet been compiled by CI or verified on the physical board. Do not treat the source commit as a tested firmware binary.
