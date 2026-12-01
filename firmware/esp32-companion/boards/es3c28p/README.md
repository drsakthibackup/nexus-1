# ES3C28P Trial Board Profile

Status: hardware profile documented; not yet compiled or flashed.

## Purpose

Use the DIYMORE / LCDWIKI ES3C28P 2.8-inch capacitive-touch ESP32-S3 board as the first NEXUS-1 companion development target. The 7-inch Waveshare ESP32-S3 Touch LCD remains the primary production display target.

## Identified hardware

Based on the LCDWIKI ES3C28P/ES3N28P user manual and the supplied product image:

- Board variant: ES3C28P (capacitive touchscreen)
- MCU: ESP32-S3, dual-core Xtensa LX7, up to 240 MHz
- Display: 2.8-inch IPS TFT, 240 x 320, ILI9341V, 4-wire SPI
- Touch: FT6336G capacitive controller, I2C
- Flash: 16 MB external QSPI
- PSRAM: 8 MB OPI (manual specification)
- USB-C: power, programming and serial communication through an onboard USB-to-serial circuit
- Other board features: microSD, audio codec/amplifier, microphone, speaker connector, battery charging and RGB LED are documented for this board family. Verify the exact revision and fitted components before enabling peripherals.

## Published pin allocation

Treat this mapping as a starting reference only. Confirm against the exact board revision/schematic and test each peripheral before use.

| Function | GPIO |
|---|---:|
| LCD CS | 10 |
| LCD DC | 46 |
| LCD SCLK | 12 |
| LCD MOSI | 11 |
| LCD MISO | 13 |
| LCD reset | CHIP_PU / reset |
| LCD backlight | 45 |
| Touch SDA | 16 |
| Touch SCL | 15 |
| Touch reset | 18 |
| Touch interrupt | 17 |
| microSD CLK | 38 |
| microSD CMD | 40 |
| microSD D0 | 39 |
| microSD D1 | 41 |
| microSD D2 | 48 |
| microSD D3 | 47 |
| RGB LED | 42 |
| BOOT button | 0 |
| Battery sense | 9 |

## USB and FM1 connection caveat

The manufacturer's schematic/manual describes the USB-C connector as connecting through an onboard USB-to-serial circuit. Therefore, do not assume that plugging the FM1 into this USB-C port will provide ESP32-S3 USB-host / USB-MIDI capability.

The ESP32-S3 has native USB capability, but the native USB data pins and a suitable host connector/power path must be confirmed on the actual board schematic and PCB before selecting a physical FM1 connection. If native USB host is not conveniently accessible, use a separately validated interface rather than treating the USB-UART port as USB host.

## NEXUS-1 software profile

- Use the shared NEXUS-1 application and responsive layout system.
- Add a dedicated ES3C28P board-support layer for display, touch and storage.
- Start with a display/touch diagnostic build; do not assume the current FM1 Buddy board configuration is reusable without checking its source and pin map.
- Keep the 240 x 320 screen profile independent of the 800 x 480 Waveshare profile.
- Keep USB-MIDI host support disabled until native USB routing, host power and device enumeration are validated on this exact board.

## Safe bring-up sequence

1. Record the board markings/revision and current firmware version.
2. Confirm a recovery/reflash route and save any available user configuration.
3. Build and flash a minimal NEXUS-1 diagnostic image.
4. Verify boot, display orientation, backlight and touch coordinates.
5. Verify SD-card detection and read-only file access.
6. Inspect the schematic/PCB for native USB routing and validate the intended USB role separately.
7. Only then enable MIDI communication and application features.

## References

- LCDWIKI, *2.8inch IPS ESP32-S3 ES3C28P & ES3N28P User Manual*, https://www.lcdwiki.com/res/ES3C28P/2.8inch_IPS_ESP32-S3_ES3C28P_ES3N28P_User_Manual.pdf
- LCDWIKI product/manual landing page, https://lcdwiki.com/2.8inch_ESP32-S3_Display

## Validation status

No NEXUS-1 firmware has been built, flashed or tested on this board yet. Pin mappings, optional peripherals and USB host suitability remain subject to physical verification.
