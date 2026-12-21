#pragma once

#include <Arduino.h>

namespace nexus {
namespace hub {

enum class WifiState : uint8_t {
  Disabled,
  Connecting,
  Connected,
  Failed
};

// Non-blocking station connection manager. Credentials are stored in ESP32 NVS
// and are never printed to Serial. Network catalogue requests are a separate
// service so the UI loop is not blocked by Wi-Fi association.
class WifiService {
 public:
  void begin();
  bool connect(const String& ssid, const String& password, int32_t channel = 0, const uint8_t* bssid = nullptr);
  void disconnect(bool eraseCredentials = false);
  void poll();

  WifiState state() const;
  bool connected() const;
  String ssid() const;
  String ipAddress() const;
  String failureReason() const;
  int8_t rssi() const;

 private:
  WifiState state_ = WifiState::Disabled;
  String ssid_;
  String pendingPassword_;
  uint32_t lastStateCheck_ = 0;
  uint32_t connectStartedAt_ = 0;
  uint32_t retryAt_ = 0;
  uint32_t retryDelayMs_ = 3000;
  bool started_ = false;
  uint16_t disconnectReason_ = 0;
  uint16_t failureStationEvent_ = 0;
  int failureStatus_ = 0;
};

}  // namespace hub
}  // namespace nexus
