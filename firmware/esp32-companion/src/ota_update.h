#pragma once
#include <Arduino.h>

namespace nexus {
namespace ota {

enum class State : uint8_t { Idle, Checking, Available, UpToDate, Installing, Failed };

class OtaUpdate {
 public:
  bool check();
  bool install(void (*progress)(size_t, size_t) = nullptr);
  State state() const { return state_; }
  bool available() const { return state_ == State::Available; }
  uint32_t latestBuild() const { return latestBuild_; }
  uint32_t currentBuild() const;
  size_t imageSize() const { return imageSize_; }
  uint8_t progressPercent() const { return progressPercent_; }
  String version() const { return version_; }
  String notes() const { return notes_; }
  String status() const { return status_; }

 private:
  State state_ = State::Idle;
  uint32_t latestBuild_ = 0;
  size_t imageSize_ = 0;
  uint8_t progressPercent_ = 0;
  String version_;
  String notes_;
  String imageUrl_;
  String sha256_;
  String status_ = "Connect to Wi-Fi, then check for updates.";
};

}  // namespace ota
}  // namespace nexus
