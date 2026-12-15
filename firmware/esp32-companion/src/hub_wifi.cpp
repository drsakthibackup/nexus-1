#include "hub_wifi.h"

#include <WiFi.h>
#include <Preferences.h>

namespace nexus {
namespace hub {
namespace {
constexpr char NVS_NAMESPACE[] = "nexus_wifi";
constexpr char SSID_KEY[] = "ssid";
constexpr char PASSWORD_KEY[] = "password";
constexpr uint32_t STATE_POLL_MS = 100;
constexpr uint32_t CONNECT_TIMEOUT_MS = 15000;
volatile uint16_t lastDisconnectReason = 0;
volatile uint16_t lastWifiEvent = 0;
volatile int lastWifiStatus = static_cast<int>(WL_IDLE_STATUS);

void onWiFiEvent(arduino_event_id_t event, arduino_event_info_t info) {
  lastWifiEvent = static_cast<uint16_t>(event);
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    lastDisconnectReason = info.wifi_sta_disconnected.reason;
    Serial.printf("[NEXUS][WiFi][EVENT] id=%u DISCONNECTED reason=%u\\n",
                  static_cast<unsigned>(event),
                  static_cast<unsigned>(lastDisconnectReason));
  } else {
    Serial.printf("[NEXUS][WiFi][EVENT] id=%u\\n",
                  static_cast<unsigned>(event));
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

bool saveCredentials(const String& ssid, const String& password) {
  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, false)) return false;
  const size_t ssidBytes = prefs.putString(SSID_KEY, ssid);
  prefs.putString(PASSWORD_KEY, password);
  prefs.end();
  return ssidBytes > 0;
}
}  // namespace

void WifiService::begin() {
  if (started_) return;
  started_ = true;
  WiFi.onEvent(onWiFiEvent);
  WiFi.setAutoReconnect(false);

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
    WiFi.mode(WIFI_OFF);
    return;
  }

  ssid_ = savedSsid;
  pendingPassword_ = savedPassword;
  lastDisconnectReason = 0;
  disconnectReason_ = 0;
  WiFi.mode(WIFI_STA);
  WiFi.begin(savedSsid.c_str(), savedPassword.c_str());
  state_ = WifiState::Connecting;
  lastStateCheck_ = millis();
  connectStartedAt_ = lastStateCheck_;
  Serial.printf("[NEXUS][WiFi] startup join requested for '%s'\n", savedSsid.c_str());
}

bool WifiService::connect(const String& ssid, const String& password, int32_t channel, const uint8_t* bssid) {
  (void)channel;
  (void)bssid;
  if (ssid.isEmpty() || ssid.length() > 32 || password.length() > 63 ||
      state_ == WifiState::Connecting) {
    return false;
  }

  // Finish any previous asynchronous scan before starting station association.
  WiFi.scanDelete();
  ssid_ = ssid;
  pendingPassword_ = password;
  disconnectReason_ = 0;
  lastDisconnectReason = 0;

  // Keep the UI loop running while the ESP32 Wi-Fi driver associates.
  // poll() owns success, timeout, and failure transitions.
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  connectStartedAt_ = millis();
  lastStateCheck_ = connectStartedAt_;
  state_ = WifiState::Connecting;
  const wl_status_t beginStatus = WiFi.begin(ssid.c_str(), password.c_str());
  Serial.printf("[NEXUS][WiFi] async join requested for '%s' (begin=%d, password length=%u)\\n",
                ssid.c_str(), static_cast<int>(beginStatus),
                static_cast<unsigned>(password.length()));
  return true;
}

void WifiService::disconnect(bool eraseCredentials) {
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);
  state_ = WifiState::Disabled;
  pendingPassword_ = "";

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
  if (static_cast<int>(status) != lastWifiStatus) {
    lastWifiStatus = static_cast<int>(status);
    Serial.printf("[NEXUS][WiFi][STATUS] status=%d elapsed=%lu ms event=%u reason=%u\\n",
                  static_cast<int>(status),
                  static_cast<unsigned long>(now - connectStartedAt_),
                  static_cast<unsigned>(lastWifiEvent),
                  static_cast<unsigned>(lastDisconnectReason));
  }
  if (status == WL_CONNECTED) {
    if (state_ != WifiState::Connected) {
      state_ = WifiState::Connected;
      ssid_ = WiFi.SSID();
      if (!saveCredentials(ssid_, pendingPassword_)) {
        Serial.println("[NEXUS][WiFi] connected, but saving credentials failed");
      } else {
        Serial.println("[NEXUS][WiFi] connected; credentials saved");
      }
      pendingPassword_ = "";
      Serial.printf("[NEXUS][WiFi] IP=%s RSSI=%d\n",
                    WiFi.localIP().toString().c_str(), WiFi.RSSI());
    }
    return;
  }

  if (state_ != WifiState::Connecting) return;

  if (status == WL_CONNECT_FAILED || status == WL_NO_SSID_AVAIL ||
      now - connectStartedAt_ >= CONNECT_TIMEOUT_MS) {
    // Snapshot the radio's reason before cleanup can emit a local disconnect event.
    disconnectReason_ = lastDisconnectReason;
    Serial.printf("[NEXUS][WiFi] join failed: status=%d reason=%u (%s)\n",
                  static_cast<int>(status), disconnectReason_,
                  describeDisconnect(disconnectReason_).c_str());
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
    pendingPassword_ = "";
    state_ = WifiState::Failed;
  }
}

WifiState WifiService::state() const { return state_; }
bool WifiService::connected() const { return WiFi.status() == WL_CONNECTED; }
String WifiService::ssid() const { return ssid_; }
String WifiService::ipAddress() const {
  return connected() ? WiFi.localIP().toString() : String("");
}
String WifiService::failureReason() const {
  if (state_ != WifiState::Failed) return "";
  return describeDisconnect(disconnectReason_) +
         " (reason=" + String(disconnectReason_) +
         ", event=" + String(lastWifiEvent) +
         ", status=" + String(WiFi.status()) + ")";
}
int8_t WifiService::rssi() const {
  return connected() ? static_cast<int8_t>(WiFi.RSSI()) : 0;
}

}  // namespace hub
}  // namespace nexus
