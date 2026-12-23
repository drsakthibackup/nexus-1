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
#include "fm1dock_session.h"
#include "fm1_os_update.h"
#include "fm1_stock_install.h"

#ifndef BOARD_TUH_RHPORT
#define BOARD_TUH_RHPORT 0
#endif
#ifndef CFG_TUH_MIDI
#define CFG_TUH_MIDI 4
#endif

namespace nexus::usb {
namespace {
constexpr uint32_t HOST_START_DELAY_MS = 1800;
static volatile bool hostRequested = false;
static volatile State currentState = State::Waiting;
static volatile bool hostStarted = false;
static volatile bool midiPresent[CFG_TUH_MIDI] = {};
static volatile bool fm1Present[CFG_TUH_MIDI] = {};
static bool updateLoader[CFG_TUH_MIDI]{};
static_assert(CFG_TUH_MIDI==4,"Keep updater endpoint tracking aligned with TinyUSB");
static volatile bool massStoragePresent = false;
static volatile bool fm1RomPresent = false;
static volatile bool romInquiryVerified = false;
static volatile uint8_t romDeviceAddress = 0;
static char currentName[48] = "";
static volatile uint16_t currentVid = 0;
static volatile uint16_t currentPid = 0;
static volatile uint32_t midiRxEvents = 0;
static char midiLast[16] = "—";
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
  return strstr(lower, "fm-1") || strstr(lower, "fm1") || strstr(lower, "m-vave") ||
         strstr(lower, "felucca") || strstr(lower, "harbor");
}

void updateMidiState() {
  bool anyMidi = false, anyFm1 = false;
  for (int i = 0; i < CFG_TUH_MIDI; ++i) {
    anyMidi = anyMidi || midiPresent[i];
    anyFm1 = anyFm1 || fm1Present[i];
  }
  if (fm1RomPresent) setState(State::Fm1RomFound, "FM1 ROM BOOTLOADER");
  else if (anyFm1) setState(State::Fm1Found);
  else if (anyMidi) setState(State::MidiFound);
  else if (massStoragePresent) setState(State::MassStorageFound, "USB MASS STORAGE");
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
  // The stock updater endpoint (1209:0002) is authoritative even when its
  // optional USB product string is absent or arrives late. Never clear the
  // candidate bit that onMidiMount assigned from this known loader identity.
  fm1Present[index] = updateLoader[index] || containsFm1(name);
  nexus::fm1install::candidate(index,fm1Present[index]);
  setState(fm1Present[index] ? State::Fm1Found : State::MidiFound, name);
  if (fm1Present[index] && !updateLoader[index]) {
    // Start the read-only fm1-dock HELLO/INFO handshake only after the
    // product descriptor matches. This does not authorize any write command.
    // The FM1 skips its splash on incoming traffic. Only the initial
    // unsolicited probe waits. Manual refresh and synth selection stay fast.
    nexus::dock::begin(index,2200);
  }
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
  for (;;) { tuh_task_ext(1, false); }
}
} // namespace

void begin() {
  hostRequested = true;
  hostStarted = false;
  setState(State::Waiting);
}

bool requestHost() {
  if (hostStarted || currentState == State::Starting || currentState == State::Error) return false;
  hostRequested = true;
  return true;
}

void poll() {
  // The resident-host session is independent of USB-host startup; it is idle
  // until productStringDone identifies a compatible FM1 MIDI device.
  if (!nexus::fm1os::ownsMidi() && !nexus::fm1install::ownsMidi()) nexus::dock::poll();
  nexus::fm1install::poll();
  nexus::fm1os::poll();
  if (!hostRequested || hostStarted || currentState == State::Error ||
      millis() < HOST_START_DELAY_MS) return;
  setState(State::Starting);
  // USB CDC remains available for browser flashing until the user explicitly starts host mode.
  Serial.end();
  esp_register_shutdown_handler(restoreUsbPhy);
  if (xTaskCreatePinnedToCore(hostTask, "nexus-usb-host", 8192, nullptr, 5, nullptr, 1) != pdPASS)
    setState(State::Error, "USB host task failed");
}

State state() { return currentState; }
const char* deviceName() { return currentName; }
uint16_t vendorId() { return currentVid; }
uint16_t productId() { return currentPid; }
bool fm1Connected() { return currentState == State::Fm1Found; }
bool fm1Detected() { return currentState == State::Fm1Found || currentState == State::Fm1RomFound; }
bool fm1RomInquiryOk() { return fm1RomPresent && romInquiryVerified; }

bool requestFm1Bootloader() {
  if (fm1RomPresent) return true;
  if (nexus::fm1os::ownsMidi()) return false;

  int target = -1;
  uint8_t matches = 0;
  for (uint8_t i = 0; i < CFG_TUH_MIDI; ++i) {
    if (midiPresent[i] && fm1Present[i] && tuh_midi_mounted(i)) {
      target = i;
      ++matches;
    }
  }
  // Never broadcast a destructive-mode transition when the target is
  // ambiguous. The actual flash writer will require this same single-FM1 rule.
  if (matches != 1 || target < 0) return false;

  // FM1's documented loader-entry key used by the stock updater. Sending it
  // only causes USB re-enumeration into ROM VID:PID 4C4A:8057.
  static constexpr uint8_t kBootloaderKey[] = {
    0xF0, 0x22, 0x24, 0x35, 0x7D, 0xF7
  };

  // Stop resident-module traffic before asking the device to leave MIDI mode.
  nexus::dock::end(static_cast<uint8_t>(target));
  const uint32_t queued = tuh_midi_stream_write(
      static_cast<uint8_t>(target), 0, kBootloaderKey, sizeof(kBootloaderKey));
  tuh_midi_write_flush(static_cast<uint8_t>(target));
  if (queued != sizeof(kBootloaderKey)) {
    nexus::dock::begin(static_cast<uint8_t>(target), 100);
    return false;
  }

  setState(State::Fm1Found, "ENTERING FM1 ROM");
  return true;
}

bool midiConnected() { return currentState == State::MidiFound || currentState == State::Fm1Found; }
uint32_t midiRxEventCount() { return midiRxEvents; }
void midiLastMessage(char* out, uint8_t capacity) { if (!out || !capacity) return; portENTER_CRITICAL(&stateMux); strlcpy(out, midiLast, capacity); portEXIT_CRITICAL(&stateMux); }
void recordMidiMessage(const char* value) { portENTER_CRITICAL(&stateMux); strlcpy(midiLast, value, sizeof(midiLast)); midiRxEvents++; portEXIT_CRITICAL(&stateMux); }

const char* statusText() {
  switch (currentState) {
    case State::Waiting: return "USB HOST WAITING";
    case State::Starting: return "STARTING USB HOST";
    case State::HostReady: return "USB HOST READY";
    case State::DeviceFound: return "USB DEVICE FOUND";
    case State::MidiFound: return "MIDI DEVICE FOUND";
    case State::MassStorageFound: return "MASS STORAGE DEVICE";
    case State::Fm1RomFound: return "FM1 ROM DETECTED";
    case State::Fm1Found: return "FM1 CONNECTED";
    case State::Error: return "USB HOST ERROR";
  }
  return "USB STATUS UNKNOWN";
}

void onUsbDeviceMount() {
  if (currentState == State::HostReady) setState(State::DeviceFound);
}

void onMidiMount(uint8_t index, uint8_t deviceAddress) {
  if (index >= CFG_TUH_MIDI) return;
  midiPresent[index] = true;
  fm1Present[index] = false;
  uint16_t vid = 0, pid = 0;
  if (tuh_vid_pid_get(deviceAddress, &vid, &pid)) {
    currentVid = vid;
    currentPid = pid;
  } else {
    currentVid = 0;
    currentPid = 0;
  }
  tuh_bus_info_t bus{};
  const bool routed=tuh_bus_info_get(deviceAddress,&bus);
  updateLoader[index]=currentVid==0x1209 && currentPid==2;
  nexus::fm1os::attach(index,routed?currentVid:0,routed?currentPid:0,
                      {bus.rhport,bus.hub_addr,bus.hub_port});
  nexus::fm1install::attach(index,routed?currentVid:0,routed?currentPid:0,
                           {bus.rhport,bus.hub_addr,bus.hub_port});
  // Loader re-enumeration is time-critical. Register the known stock updater
  // immediately instead of waiting for an asynchronous product descriptor.
  if(updateLoader[index]){
    fm1Present[index]=true;
    nexus::fm1install::candidate(index,true);
    setState(State::Fm1Found,"FM1 UPDATE LOADER");
  }else setState(State::MidiFound, "USB MIDI");
  memset(productStrings[index], 0, sizeof(productStrings[index]));
  if (!tuh_descriptor_get_product_string(deviceAddress, 0x0409, productStrings[index],
      sizeof(productStrings[index]), productStringDone, index))
    setState(State::MidiFound, "USB MIDI");
}

void onMidiUnmount(uint8_t index) {
  if (index >= CFG_TUH_MIDI) return;
  nexus::fm1os::detach(index);
  nexus::fm1install::detach(index);
  nexus::dock::end(index);
  midiPresent[index] = false;
  fm1Present[index] = false;
  updateMidiState();
}

// First non-destructive ROM transport probe. TinyUSB owns the BOT endpoints.
alignas(64) static scsi_inquiry_resp_t romInquiry{};
static bool romInquiryDone(uint8_t addr,const tuh_msc_complete_data_t* result) {
  uint16_t vid=0,pid=0;
  if(!fm1RomPresent || addr!=romDeviceAddress ||
     !tuh_vid_pid_get(addr,&vid,&pid)||vid!=0x4C4A||pid!=0x8057)return true;
  romInquiryVerified = result && result->csw && result->csw->status==0 && result->csw->data_residue==0;
  if(romInquiryVerified)
    setState(State::Fm1RomFound,"FM1 ROM INQUIRY OK");
  else
    setState(State::Fm1RomFound,"FM1 ROM INQUIRY FAILED");
  return true;
}

void onMscMount(uint8_t deviceAddress) {
  uint16_t vid = 0, pid = 0;
  massStoragePresent = true;
  const bool idRead = tuh_vid_pid_get(deviceAddress, &vid, &pid);
  currentVid = idRead ? vid : 0;
  currentPid = idRead ? pid : 0;
  romInquiryVerified = false;
  romDeviceAddress = 0;
  fm1RomPresent = idRead &&
                  vid == 0x4C4A && pid == 0x8057;
  if(fm1RomPresent) romDeviceAddress = deviceAddress;
  nexus::fm1install::romBootloader(fm1RomPresent);
  setState(fm1RomPresent ? State::Fm1RomFound : State::MassStorageFound,
           fm1RomPresent ? "FM1 ROM BOOTLOADER" : "USB MASS STORAGE");
  if(fm1RomPresent){
    memset(&romInquiry,0,sizeof(romInquiry));
    if(!tuh_msc_inquiry(deviceAddress,0,&romInquiry,romInquiryDone,0))
      setState(State::Fm1RomFound,"FM1 ROM INQUIRY BUSY");
  }
}

void onMscUnmount(uint8_t deviceAddress) {
  if(romDeviceAddress && deviceAddress!=romDeviceAddress)return;
  romDeviceAddress = 0;
  massStoragePresent = false;
  fm1RomPresent = false;
  nexus::fm1install::romBootloader(false);
  romInquiryVerified = false;
  updateMidiState();
}
} // namespace nexus::usb

extern "C" {
void tuh_mount_cb(uint8_t deviceAddress) {
  (void)deviceAddress;
  nexus::usb::onUsbDeviceMount();
}
void tuh_umount_cb(uint8_t deviceAddress) { (void)deviceAddress; }
void tuh_midi_descriptor_cb(uint8_t, const tuh_midi_descriptor_cb_t*) {}
void tuh_midi_mount_cb(uint8_t index, const tuh_midi_mount_cb_t* mount) {
  if (mount) nexus::usb::onMidiMount(index, mount->daddr);
}
void tuh_midi_umount_cb(uint8_t index) { nexus::usb::onMidiUnmount(index); }
void tuh_msc_mount_cb(uint8_t deviceAddress) { nexus::usb::onMscMount(deviceAddress); }
void tuh_msc_umount_cb(uint8_t deviceAddress) { nexus::usb::onMscUnmount(deviceAddress); }
void tuh_midi_rx_cb(uint8_t index, uint32_t) {
  if (index >= CFG_TUH_MIDI) return;
  uint8_t packets[64];
  while (uint32_t n = tuh_midi_packet_read_n(index, packets, sizeof(packets))) {
    if (!nexus::fm1os::receive(index, packets, n) &&
        !nexus::fm1install::receive(index, packets, n))
      nexus::dock::onMidiPackets(index, packets, n);
    for (uint32_t i = 0; i + 3 < n; i += 4) {
      const uint8_t cin = packets[i] & 0x0F;
      if ((cin >= 0x08 && cin <= 0x0E) || (cin >= 0x02 && cin <= 0x07)) {
        char message[16];
        snprintf(message, sizeof(message), "%02X %02X %02X", packets[i+1], packets[i+2], packets[i+3]);
        nexus::usb::recordMidiMessage(message);
      }
    }
  }
}
}
