#include "usb_host.h"
#include <Arduino.h>
#include <esp_private/periph_ctrl.h>
#include <esp_private/usb_phy.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <soc/rtc_cntl_reg.h>
#include <tusb.h>
#include <ctype.h>
#include <string.h>

#ifndef BOARD_TUH_RHPORT
#define BOARD_TUH_RHPORT 0
#endif
#ifndef CFG_TUH_MIDI
#define CFG_TUH_MIDI 4
#endif

namespace nexus::usb {
namespace {
constexpr uint32_t HOST_START_DELAY_MS = 1800;
static volatile State currentState = State::Waiting;
static volatile bool hostStarted = false;
static volatile uint8_t bootloaderAddress = 0;
static volatile bool bootloaderMscInterface = false;
static volatile uint8_t bootloaderBulkIn = 0;
static volatile uint8_t bootloaderBulkOut = 0;
static uint8_t bootloaderConfig[256] __attribute__((aligned(4))) = {};

void bootloaderConfigDone(tuh_xfer_t* transfer) {
  if (!transfer || transfer->result != XFER_RESULT_SUCCESS || transfer->daddr != bootloaderAddress) return;
  const uint16_t total = (uint16_t)bootloaderConfig[2] | ((uint16_t)bootloaderConfig[3] << 8);
  const uint16_t limit = total < sizeof(bootloaderConfig) ? total : sizeof(bootloaderConfig);
  // Descriptor-only inspection: identify MSC and both bulk endpoint addresses.
  // Do not claim endpoints or send any SCSI commands in this stage.
  bool inMsc = false;
  uint8_t inEp = 0, outEp = 0;
  for (uint16_t i=0; i+2<=limit;) {
    const uint8_t len=bootloaderConfig[i];
    if (len<2 || i+len>limit) break;
    const uint8_t type=bootloaderConfig[i+1];
    if (type==TUSB_DESC_INTERFACE && len>=9) {
      inMsc = bootloaderConfig[i+5]==TUSB_CLASS_MSC;
      if (inMsc) bootloaderMscInterface=true;
    } else if (type==TUSB_DESC_ENDPOINT && len>=7 && inMsc &&
               (bootloaderConfig[i+3] & 0x03)==TUSB_XFER_BULK) {
      const uint8_t ep=bootloaderConfig[i+2];
      if (ep & 0x80) inEp=ep;
      else outEp=ep;
    }
    i+=len;
  }
  bootloaderBulkIn=inEp;
  bootloaderBulkOut=outEp;
}

constexpr uint16_t FM1_BOOT_VID = 0x4C4A;
constexpr uint16_t FM1_BOOT_PID = 0x8057;
static volatile bool midiPresent[CFG_TUH_MIDI] = {};
static volatile bool fm1Present[CFG_TUH_MIDI] = {};
static char currentName[48] = "";
static portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;
alignas(4) static uint16_t productStrings[CFG_TUH_MIDI][32] = {};

void setState(State next, const char* name = nullptr) {
  portENTER_CRITICAL(&stateMux);
  currentState = next;
  if (name) strlcpy(currentName, name, sizeof(currentName));
  else if (next == State::Waiting || next == State::Starting || next == State::HostReady) currentName[0] = 0;
  portEXIT_CRITICAL(&stateMux);
}

bool containsFm1(const char* value) {
  char lower[48];
  strlcpy(lower, value ? value : "", sizeof(lower));
  for (char* p = lower; *p; ++p) *p = (char)tolower((unsigned char)*p);
  return strstr(lower, "fm-1") || strstr(lower, "fm1") || strstr(lower, "m-vave");
}

void updateMidiState() {
  if (bootloaderAddress) { setState(State::BootloaderFound, "FM1 BOOTLOADER"); return; }
  bool anyMidi = false, anyFm1 = false;
  for (int i = 0; i < CFG_TUH_MIDI; ++i) {
    anyMidi = anyMidi || midiPresent[i];
    anyFm1 = anyFm1 || fm1Present[i];
  }
  if (anyFm1) setState(State::Fm1Found);
  else if (anyMidi) setState(State::MidiFound);
  else if (hostStarted) setState(State::HostReady);
}

void productStringDone(tuh_xfer_t* transfer) {
  const uint8_t index = (uint8_t)transfer->user_data;
  if (index >= CFG_TUH_MIDI || !midiPresent[index]) return;
  char name[48] = "USB MIDI";
  if (transfer->result == XFER_RESULT_SUCCESS) {
    int chars = (int)(productStrings[index][0] / 2) - 1;
    if (chars > 31) chars = 31;
    int out = 0;
    for (int i = 1; i <= chars && out < (int)sizeof(name) - 1; ++i) {
      uint16_t ch = productStrings[index][i];
      name[out++] = (ch >= 0x20 && ch < 0x7F) ? (char)ch : '?';
    }
    name[out] = 0;
    if (!out) strlcpy(name, "USB MIDI", sizeof(name));
  }
  fm1Present[index] = containsFm1(name);
  // A late MIDI product-string callback must never hide a detected FM1 bootloader.
  if (bootloaderAddress) setState(State::BootloaderFound, "FM1 BOOTLOADER");
  else setState(fm1Present[index] ? State::Fm1Found : State::MidiFound, name);
}

void restoreUsbPhy() {
  CLEAR_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG,
                      RTC_CNTL_SW_HW_USB_PHY_SEL_M | RTC_CNTL_SW_USB_PHY_SEL_M);
}

void hostTask(void*) {
  periph_module_reset(PERIPH_USB_MODULE);
  periph_module_enable(PERIPH_USB_MODULE);
  usb_phy_config_t config = {};
  config.controller = USB_PHY_CTRL_OTG;
  config.target = USB_PHY_TARGET_INT;
  config.otg_mode = USB_OTG_MODE_HOST;
  config.otg_speed = USB_PHY_SPEED_UNDEFINED;
  usb_phy_handle_t phy = nullptr;
  esp_err_t e = usb_new_phy(&config, &phy);
  if (e != ESP_OK) {
    setState(State::Error, esp_err_to_name(e));
    vTaskDelete(nullptr);
    return;
  }
  if (!tuh_init(BOARD_TUH_RHPORT)) {
    setState(State::Error, "TinyUSB init failed");
    vTaskDelete(nullptr);
    return;
  }
  hostStarted = true;
  setState(State::HostReady);
  for (;;) tuh_task_ext(1, false);
}
} // namespace

void begin() { setState(State::Waiting); }

void poll() {
  if (hostStarted || currentState == State::Error || millis() < HOST_START_DELAY_MS) return;
  setState(State::Starting);
  // The S3 USB controller is shared with native USB CDC. FM1 Buddy releases CDC before host mode.
  Serial.end();
  esp_register_shutdown_handler(restoreUsbPhy);
  if (xTaskCreatePinnedToCore(hostTask, "nexus-usb-host", 8192, nullptr, 5, nullptr, 1) != pdPASS)
    setState(State::Error, "USB host task failed");
}

State state() { return currentState; }
const char* deviceName() { return currentName; }
bool fm1Connected() { return currentState == State::Fm1Found; }
bool bootloaderConnected() { return bootloaderAddress != 0; }
bool bootloaderStorageInterfaceFound() { return bootloaderAddress != 0 && bootloaderMscInterface; }
bool bootloaderBulkEndpointsFound() { return bootloaderAddress != 0 && bootloaderMscInterface && bootloaderBulkIn && bootloaderBulkOut; }
bool midiConnected() { return currentState == State::MidiFound || currentState == State::Fm1Found; }

const char* statusText() {
  switch (currentState) {
    case State::Waiting: return "USB HOST WAITING";
    case State::Starting: return "STARTING USB HOST";
    case State::HostReady: return "USB HOST READY";
    case State::DeviceFound: return "USB DEVICE FOUND";
    case State::MidiFound: return "MIDI DEVICE FOUND";
    case State::Fm1Found: return "FM1 CONNECTED";
    case State::BootloaderFound: return "FM1 BOOTLOADER FOUND";
    case State::Error: return "USB HOST ERROR";
  }
  return "USB STATUS UNKNOWN";
}

void onUsbDeviceMount(uint8_t deviceAddress) {
  uint16_t vid=0, pid=0;
  tuh_vid_pid_get(deviceAddress, &vid, &pid);
  if (vid==FM1_BOOT_VID && pid==FM1_BOOT_PID) {
    bootloaderAddress=deviceAddress;
    bootloaderMscInterface=false;
    bootloaderBulkIn=bootloaderBulkOut=0;
    memset(bootloaderConfig, 0, sizeof(bootloaderConfig));
    // Request only the USB configuration descriptor to identify MSC class.
    tuh_descriptor_get_configuration(deviceAddress, 0, bootloaderConfig, sizeof(bootloaderConfig), bootloaderConfigDone, 0);
    setState(State::BootloaderFound, "FM1 BOOTLOADER");
    return;
  }
  if (currentState == State::HostReady) setState(State::DeviceFound);
}
void onUsbDeviceUnmount(uint8_t deviceAddress) {
  if (bootloaderAddress==deviceAddress) { bootloaderAddress=0; bootloaderMscInterface=false; bootloaderBulkIn=bootloaderBulkOut=0; updateMidiState(); }
}

void onMidiMount(uint8_t index, uint8_t deviceAddress) {
  if (index >= CFG_TUH_MIDI) return;
  midiPresent[index] = true;
  fm1Present[index] = false;
  updateMidiState();
  memset(productStrings[index], 0, sizeof(productStrings[index]));
  if (!tuh_descriptor_get_product_string(deviceAddress, 0x0409, productStrings[index],
      sizeof(productStrings[index]), productStringDone, index))
    updateMidiState();
}

void onMidiUnmount(uint8_t index) {
  if (index >= CFG_TUH_MIDI) return;
  midiPresent[index] = false;
  fm1Present[index] = false;
  updateMidiState();
}
} // namespace nexus::usb

extern "C" {
void tuh_mount_cb(uint8_t deviceAddress) {
  nexus::usb::onUsbDeviceMount(deviceAddress);
}
void tuh_umount_cb(uint8_t deviceAddress) { nexus::usb::onUsbDeviceUnmount(deviceAddress); }
void tuh_midi_descriptor_cb(uint8_t, const tuh_midi_descriptor_cb_t*) {}
void tuh_midi_mount_cb(uint8_t index, const tuh_midi_mount_cb_t* mount) {
  if (mount) nexus::usb::onMidiMount(index, mount->daddr);
}
void tuh_midi_umount_cb(uint8_t index) { nexus::usb::onMidiUnmount(index); }
void tuh_midi_rx_cb(uint8_t index, uint32_t) {
  if (index >= CFG_TUH_MIDI) return;
  uint8_t packets[64];
  while (tuh_midi_packet_read_n(index, packets, sizeof(packets))) {
    // Detection-only build: drain input without sending MIDI or SysEx commands.
  }
}
}
