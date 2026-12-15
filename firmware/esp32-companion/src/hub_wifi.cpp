#include "hub_wifi.h"

#include <WiFi.h>
#include <Preferences.h>

namespace nexus {
namespace hub {
namespace {
constexpr char NVS_NAMESPACE[] = "nexus_wifi";
constexpr char SSID_KEY[] = "ssid";
constexpr char PASSWORD_KEY[] = "password";
constexpr uint32_t STATE_POLL_MS = 250;
volatile uint16_t lastDisconnectReason = 0;

void onWiFiEvent(arduino_event_id_t event, arduino_event_info_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    lastDisconnectReason = info.wifi_sta_disconnected.reason;
  }
}

String describeDisconnect(uint16_t reason) {
  switch (reason) {
    case 2: return "AUTH EXPIRED";
    case 8: return "DISCONNECTED (LOCAL/AP)";
    case 15: return "HANDSHAKE TIMEOUT";
    case 201: return "AP NOT FOUND";
    case 202: return "WRONG PASSWORD / AUTH";
    case 203: return "ASSOCIATION FAILED";
    case 204: return "HANDSHAKE FAILED";
    default: return reason ? "WIFI ERROR " + String(reason) : "NO WIFI EVENT";
  }
}
}

void WifiService::begin() {
  if (started_) return;
  started_ = true;

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.onEvent(onWiFiEvent);

  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, true)) {
    state_ = WifiState::Disabled;
    return;
  }

  const String savedSsid = prefs.getString(SSID_KEY, "");
  const String savedPassword = prefs.getString(PASSWORD_KEY, "");
  prefs.end();

  if (savedSsid.isEmpty()) {
    state_ = WifiState::Disabled;
    return;
  }

  ssid_ = savedSsid;
  connectStartedAt_ = millis();
  WiFi.begin(savedSsid.c_str(), savedPassword.c_str());
  state_ = WifiState::Connecting;
}

bool WifiService::connect(const String& ssid, const String& password) {
  if (ssid.isEmpty() || ssid.length() > 32 || password.length() > 63) {
    return false;
  }

  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, false)) return false;
  const bool saved = prefs.putString(SSID_KEY, ssid) > 0;
  // An empty password is valid for an open Wi-Fi network; Preferences returns
  // zero bytes written for an empty string, so do not treat that as failure.
  prefs.putString(PASSWORD_KEY, password);
  prefs.end();
  if (!saved) return false;

  ssid_ = ssid;
  disconnectReason_ = 0;
  lastDisconnectReason = 0;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  // Do not issue a disconnect immediately before connecting: ESP32 reports
  // that deliberate teardown as reason 8 (ASSOC_LEAVE), which can mask the
  // actual result of the new association attempt.
  WiFi.begin(ssid.c_str(), password.c_str());
  state_ = WifiState::Connecting;
  lastStateCheck_ = millis();
  connectStartedAt_ = lastStateCheck_;
  return true;
}

void WifiService::disconnect(bool eraseCredentials) {
  WiFi.disconnect(true, false);
  state_ = WifiState::Disabled;

  if (eraseCredentials) {
    Preferences prefs;
    if (prefs.begin(NVS_NAMESPACE, false)) {
      prefs.remove(SSID_KEY);
      prefs.remove(PASSWORD_KEY);
      prefs.end();
    }
    ssid_ = "";
  }
}

void WifiService::poll() {
  if (!started_) return;
  const uint32_t now = millis();
  if (now - lastStateCheck_ < STATE_POLL_MS) return;
  lastStateCheck_ = now;

  const wl_status_t status = WiFi.status();
  if (status == WL_CONNECTED) {
    state_ = WifiState::Connected;
    ssid_ = WiFi.SSID();
  } else if (status == WL_CONNECT_FAILED || status == WL_NO_SSID_AVAIL) {
    disconnectReason_ = lastDisconnectReason;
    state_ = WifiState::Failed;
  } else if (state_ == WifiState::Connecting && now - connectStartedAt_ >= 20000) {
    // Some ESP32 core/router combinations remain at WL_DISCONNECTED after
    // an unsuccessful association. Bound the attempt so the UI cannot spin forever.
    // Preserve the reason captured from the connection attempt. Calling
    // WiFi.disconnect() here can generate reason 8 and overwrite the useful
    // diagnostic with our own timeout cleanup.
    disconnectReason_ = lastDisconnectReason;
    state_ = WifiState::Failed;
  } else if (state_ != WifiState::Disabled) {
    state_ = WifiState::Connecting;
  }
}

WifiState WifiService::state() const { return state_; }
bool WifiService::connected() const { return WiFi.status() == WL_CONNECTED; }
String WifiService::ssid() const { return ssid_; }
String WifiService::ipAddress() const {
  return connected() ? WiFi.localIP().toString() : String("");
}
String WifiService::failureReason() const {
  return state_ == WifiState::Failed ? describeDisconnect(disconnectReason_) : String("");
}
int8_t WifiService::rssi() const {
  return connected() ? static_cast<int8_t>(WiFi.RSSI()) : 0;
}

}  // namespace hub
}  // namespace nexus
