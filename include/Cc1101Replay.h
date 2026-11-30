#pragma once

#include <Arduino.h>
#include "SubGhzPreset.h"
#include "SubGhzFile.h"

namespace skull {
namespace cc1101replay {

constexpr uint16_t kReplayWaveformTimingCount = 216U;

enum class ReplayState : uint8_t {
  Idle = 0,
  Listening,
  Capturing,
  Decoded,
  RawCaptured,
  Replaying,
  Count
};

enum class ReplayCommand : uint8_t {
  Snapshot = 0,
  StartListening,
  StopListening,
  Replay,
  Save,
  SetFrequency,
  SetModulation,
  Shutdown,
};

struct ReplaySnapshot {
  bool cc1101Present = false;
  ReplayState state = ReplayState::Idle;
  uint32_t frequencyHz = 433920000;
  subghzpreset::Preset preset = subghzpreset::Preset::Ook650Async;
  char protocolName[32] = "";    // e.g. "Princeton", "RAW"
  uint8_t keyData[subghzfile::MAX_KEY_DATA] = {};
  uint8_t keyLength = 0;
  uint8_t bitLength = 0;
  uint16_t teUs = 0;
  uint16_t rawTimingCount = 0;  // Display only - actual data in Runtime
  uint16_t waveformTimingCount = 0;
  int32_t waveformTimings[kReplayWaveformTimingCount] = {};
  uint32_t stateVersion = 0;
  char status[48] = "IDLE";
  char savedFilePath[64] = "";
  uint32_t captureStartTime = 0;
  uint32_t captureDurationMs = 0;
};

// Provider function type
using ReplayProvider = bool (*)(ReplayCommand, ReplaySnapshot&);

// Public interface
void beginReplay();
void serviceReplay();
bool handleReplayCommand(ReplayCommand command, ReplaySnapshot& snapshot);

const char* stateName(ReplayState state);

}  // namespace cc1101replay
}  // namespace skull
