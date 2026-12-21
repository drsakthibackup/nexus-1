#pragma once

#include <Arduino.h>

namespace nexus {
namespace midi {

constexpr uint8_t kTrackCount = 8;
constexpr uint8_t kMaxPatternSteps = 64;
constexpr uint8_t kMaxStepNotes = 4;

struct MidiEvent { uint8_t port; uint8_t status; uint8_t data1; uint8_t data2; };
using MidiOutput = void (*)(const MidiEvent& event, void* context);

struct TrackConfig {
  uint8_t port = 0;
  uint8_t channel = 1;
  uint8_t length = 16;
  uint8_t velocity = 100;
  bool muted = false;
  bool solo = false;
};

struct StepData {
  uint8_t count = 0;
  uint8_t notes[kMaxStepNotes] = {};
  uint8_t velocities[kMaxStepNotes] = {};
  uint8_t gatePercent = 80;
};

class Sequencer {
 public:
  void begin(MidiOutput output, void* context = nullptr);
  bool configureTrack(uint8_t track, const TrackConfig& config);
  bool trackConfig(uint8_t track, TrackConfig& config) const;
  bool setStep(uint8_t track, uint8_t step, const StepData& data);
  bool getStep(uint8_t track, uint8_t step, StepData& data) const;
  void clearTrack(uint8_t track);
  void clearAll();
  void setTempo(uint16_t bpm);
  uint16_t tempo() const;
  void setSwing(uint8_t percent);
  uint8_t swing() const;
  void start();
  void stop();
  void continuePlayback();
  bool playing() const;
  uint8_t currentStep() const;
  void poll(uint32_t nowMicros);

 private:
  struct ActiveNote { bool active = false; uint8_t track = 0; uint8_t port = 0; uint8_t channel = 1; uint8_t note = 0; uint32_t offAt = 0; };
  void emit(uint8_t port, uint8_t status, uint8_t data1, uint8_t data2);
  void allNotesOff();
  void processStep(uint32_t atMicros);
  void processNoteOffs(uint32_t nowMicros);
  uint32_t stepDurationMicros(uint8_t step) const;
  static bool timeReached(uint32_t now, uint32_t target);
  TrackConfig tracks_[kTrackCount];
  StepData patterns_[kTrackCount][kMaxPatternSteps];
  ActiveNote activeNotes_[kTrackCount][kMaxStepNotes];
  MidiOutput output_ = nullptr;
  void* outputContext_ = nullptr;
  uint16_t bpm_ = 120;
  uint8_t swing_ = 0;
  uint8_t step_ = 0;
  bool playing_ = false;
  uint32_t nextStepAt_ = 0;
};

}  // namespace midi
}  // namespace nexus
