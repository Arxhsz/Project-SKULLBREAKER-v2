#pragma once

#include <Arduino.h>
#include "SubGhzPreset.h"
#include "SubGhzFile.h"

namespace skull {
namespace cc1101transmit {

enum class TransmitCommand : uint8_t {
  Snapshot = 0,
  LoadFile,
  Transmit,
  SetFrequency,
  SetModulation,
  SetRepeats,
  Shutdown,
};

struct TransmitSnapshot {
  bool cc1101Present = false;
  bool fileLoaded = false;
  char filePath[128] = "";
  uint32_t frequencyHz = 433920000;
  subghzpreset::Preset preset = subghzpreset::Preset::Ook650Async;
  char protocol[32] = "";
  uint8_t keyData[subghzfile::MAX_KEY_DATA] = {};
  uint8_t keyLength = 0;
  uint8_t bitLength = 0;
  uint16_t teUs = 0;
  uint16_t rawTimingCount = 0;  // Display only - actual data in Runtime
  uint8_t repeats = 3;
  uint32_t stateVersion = 0;
  char status[48] = "IDLE";
  bool isRaw = false;
};

// Provider function type
using TransmitProvider = bool (*)(TransmitCommand, TransmitSnapshot&);

// Public interface
void beginTransmit();
void serviceTransmit();
bool handleTransmitCommand(TransmitCommand command, TransmitSnapshot& snapshot);

}  // namespace cc1101transmit
}  // namespace skull
