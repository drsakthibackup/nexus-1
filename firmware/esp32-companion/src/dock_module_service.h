#pragma once

#include <Arduino.h>

namespace nexus::modules {

enum class State : uint8_t { Missing, Downloading, Ready, Failed };

// First genuine Dock catalogue package used to prove the generalized path.
// Later catalogue pagination can reuse the same verified SD-file contract.
constexpr const char* kFminiName = "FMINI-1";
constexpr const char* kFminiPath = "/nexus/modules/fmini.dock";
constexpr uint32_t kFminiBytes = 62728;
constexpr uint32_t kFminiCrc = 0x66f86753u;

class Service {
 public:
  void begin(bool sdReady);
  bool downloadFmini();
  bool available() const;
  bool busy() const;
  State state() const;
  String status() const;

 private:
  static void taskEntry(void* arg);
  void downloadTask();
  void publish(State state, const String& status);

  mutable SemaphoreHandle_t mutex_ = nullptr;
  State state_ = State::Missing;
  String status_ = "FMINI MODULE NOT ON SD";
  bool taskRunning_ = false;
  bool sdReady_ = false;
};

}  // namespace nexus::modules
