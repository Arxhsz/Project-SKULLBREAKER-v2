#pragma once

#include <Arduino.h>
#include "SubGhzPreset.h"

namespace skull {
namespace cc1101jammer {

enum class JammerCommand : uint8_t {
  Snapshot = 0,
  Start,
  Stop,
  SetFrequency,
  SetModulation,
  SetPower,
  NextFreqPreset,
  PreviousFreqPreset,
  NextModulation,
  PreviousModulation,
  Shutdown,
};

enum class JammerModulation : uint8_t {
  OOK = 0,
  TwoFSK,
  Count
};

struct JammerSnapshot {
  bool cc1101Present = false;
  bool running = false;
  uint32_t frequencyHz = 433920000;
  JammerModulation modulation = JammerModulation::OOK;
  subghzpreset::Preset preset = subghzpreset::Preset::Ook650Async;
  subghzpreset::FreqPreset freqPreset = subghzpreset::FreqPreset::Freq43392;
  uint8_t powerLevel = 0;     // PATABLE index (0-7, where 0xC0 = max)
  uint32_t stateVersion = 0;
  char status[48] = "IDLE";
  uint32_t startTime = 0;     // millis when started
  uint32_t elapsedMs = 0;
};

// Provider function type
using JammerProvider = bool (*)(JammerCommand, JammerSnapshot&);

// Public interface
void beginJammer();
void serviceJammer();
bool handleJammerCommand(JammerCommand command, JammerSnapshot& snapshot);

const char* modulationName(JammerModulation mod);
const char* powerLevelName(uint8_t powerLevel);

}  // namespace cc1101jammer
}  // namespace skull
