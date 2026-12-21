// NEXUS-1 TinyUSB configuration for the ESP32-S3 host bring-up.
// Keep the Arduino framework defaults unless a host-specific override is required.
#pragma once

#include "tusb_config.h"

// ESP32-S3 has one native USB controller. TinyUSB host uses root port 0.
#undef BOARD_TUH_RHPORT
#define BOARD_TUH_RHPORT 0

#undef CFG_TUH_MAX_SPEED
#define CFG_TUH_MAX_SPEED OPT_MODE_FULL_SPEED

// Initial host scope: enumerate a small USB hub and MIDI peripherals.
#undef CFG_TUH_ENUMERATION_BUFSIZE
#define CFG_TUH_ENUMERATION_BUFSIZE 512

#undef CFG_TUH_DEVICE_MAX
#define CFG_TUH_DEVICE_MAX 8

#undef CFG_TUH_MIDI
#define CFG_TUH_MIDI 4

// FM1 ROM bootloader enumerates as USB Mass Storage. M1 only detects it;
// no SCSI read/write commands are issued in this milestone.
#undef CFG_TUH_MSC
#define CFG_TUH_MSC 1
#undef CFG_TUH_MSC_MAXLUN
#define CFG_TUH_MSC_MAXLUN 1

#undef CFG_TUH_MIDI_STREAM_API
#define CFG_TUH_MIDI_STREAM_API 1

// A 256-byte resident DATA message requires about 416 USB-MIDI FIFO bytes.
#undef CFG_TUH_MIDI_TX_BUFSIZE
#define CFG_TUH_MIDI_TX_BUFSIZE 1024

// Reserve endpoint capacity for hub + MIDI class endpoints.
#undef CFG_TUH_DWC2_ENDPOINT_MAX
#define CFG_TUH_DWC2_ENDPOINT_MAX 24

// Host transfers use aligned internal-RAM buffers in the NEXUS USB service.
#undef CFG_TUH_DWC2_DMA_ENABLE
#define CFG_TUH_DWC2_DMA_ENABLE 1

// Host-only bring-up: keep unused device-side classes disabled to reduce RAM.
#undef CFG_TUD_AUDIO
#define CFG_TUD_AUDIO 0
#undef CFG_TUD_NCM
#define CFG_TUD_NCM 0
#undef CFG_TUD_VIDEO
#define CFG_TUD_VIDEO 0
#undef CFG_TUD_VENDOR
#define CFG_TUD_VENDOR 0
#undef CFG_TUD_DFU
#define CFG_TUD_DFU 0
#undef CFG_TUD_DFU_RUNTIME
#define CFG_TUD_DFU_RUNTIME 0
#undef CFG_TUD_HID
#define CFG_TUD_HID 0
