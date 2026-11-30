#pragma once

#include <Arduino.h>

namespace skull {

enum class IrCommand : uint8_t {
  Snapshot = 0,
  StartReceiver,
  StopReceiver,
  ToggleReceiver,
  SendTest,
  ClearCapture,
  ToggleLedFeedback,
  StartGenerator,
  StopGenerator,
  GeneratorFrequencyUp,
  GeneratorFrequencyDown,
  StartNoiseGenerator,
  StopNoiseGenerator,
  NoiseFrequencyUp,
  NoiseFrequencyDown,
  Shutdown,
};

constexpr size_t kIrRawMaximumDurations = 1024;
constexpr size_t kIrFileMaximumDurations = 1024;
constexpr size_t kIrRemoteMaximumEntries = 64;

struct IrSnapshot {
  bool initialized = false;
  bool transmitterReady = false;
  bool receiverReady = false;
  bool receiverRunning = false;
  bool receiverInputHigh = true;
  bool ledFeedbackEnabled = true;
  bool lastSignalValid = false;
  bool captureOverflow = false;
  bool parsedSaveRecommended = false;
  bool bitTextHeuristic = false;
  bool lastTransmitOk = false;
  bool generatorRunning = false;
  bool generatorCarrierActive = false;
  bool noiseGeneratorRunning = false;
  bool noiseCarrierActive = false;
  uint8_t generatorDutyPercent = 33;
  uint8_t noiseDutyPercent = 33;
  uint8_t txPin = 0;
  uint8_t rxPin = 0;
  uint32_t carrierHz = 38000;
  uint32_t detectedCarrierHz = 0;
  uint32_t generatorFrequencyHz = 38000;
  uint32_t generatorBurstCount = 0;
  uint32_t noiseFrequencyHz = 38000;
  uint32_t noiseBurstCount = 0;
  uint32_t noiseBurstDurationUs = 0;
  uint32_t noiseGapDurationUs = 0;
  uint32_t noiseElapsedMs = 0;
  uint32_t signalCount = 0;
  uint32_t edgeCount = 0;
  uint32_t overflowCount = 0;
  uint32_t rejectedFrameCount = 0;
  uint32_t txTestCount = 0;
  uint32_t transmitCount = 0;
  uint32_t lastSignalAgeMs = UINT32_MAX;
  uint32_t lastSignalTotalUs = 0;
  uint64_t decodedRawData = 0;
  uint32_t address32 = 0;
  uint32_t command32 = 0;
  uint16_t address = 0;
  uint16_t command = 0;
  uint16_t bitCount = 0;
  uint8_t protocol = 0;
  uint8_t flags = 0;
  uint16_t lastItemCount = 0;
  uint16_t rawDurationCount = 0;
  uint16_t markCount = 0;
  uint16_t spaceCount = 0;
  uint16_t minimumDurationUs = 0;
  uint16_t maximumDurationUs = 0;
  uint32_t averageDurationUs = 0;
  uint16_t rawDurationsUs[kIrRawMaximumDurations]{};
  uint8_t rawLevels[kIrRawMaximumDurations]{};
  uint32_t stateVersion = 0;
  char protocolName[20] = {0};
  char flipperProtocol[20] = {0};
  char familyHint[28] = {0};
  char vendorHint[32] = {0};
  char bitText[129] = {0};
  char lastTransmitName[33] = {0};
  char status[48] = {0};
};

struct IrSignal {
  char name[33] = {0};
  bool parsed = false;
  bool supported = false;
  char protocol[20] = {0};
  uint32_t address = 0;
  uint32_t command = 0;
  uint16_t bitCount = 0;
  uint32_t frequencyHz = 38000;
  float dutyCycle = 0.33f;
  uint16_t rawCount = 0;
  uint16_t rawDurationsUs[kIrFileMaximumDurations]{};
};

struct IrRemoteEntry {
  char name[33] = {0};
  bool parsed = false;
  bool supported = false;
  char protocol[20] = {0};
  uint32_t address = 0;
  uint32_t command = 0;
  uint32_t frequencyHz = 0;
  uint16_t rawCount = 0;
  uint16_t blockOffset = 0;
  uint16_t blockLength = 0;
};

struct IrRemoteIndex {
  bool valid = false;
  bool truncated = false;
  uint8_t entryCount = 0;
  IrRemoteEntry entries[kIrRemoteMaximumEntries]{};
};

using IrProvider = bool (*)(IrCommand command, IrSnapshot& snapshot);

void beginIrTools();
void serviceIrTools();
bool handleIrCommand(IrCommand command, IrSnapshot& snapshot);

// Flipper Zero compatible IR file helpers.
bool parseIrRemoteIndex(const char* text, IrRemoteIndex& index);
bool parseIrRemoteSignal(const char* text, const IrRemoteIndex& index,
                         uint8_t entryIndex, IrSignal& signal);
bool buildFlipperSignalBlock(const IrSnapshot& snapshot, const char* signalName,
                             String& output);
String buildIrCaptureText(const IrSnapshot& snapshot);
String buildIrRawText(const IrSnapshot& snapshot);
String buildIrVcd(const IrSnapshot& snapshot);
String buildIrVcdMetadataJson(const IrSnapshot& snapshot);

// Protocol-derived vendor/family identification. Brand-specific protocols map
// directly; shared protocols such as NEC, NECext, RC5 and RC6 are deliberately
// labeled as multi-vendor families. Address and command values are not used to
// invent a vendor.
void describeIrVendor(const char* protocol, uint32_t address, uint32_t command,
                      char* output, size_t outputSize);

// Transmit a parsed or raw signal. The receiver is paused around transmission
// and restored immediately afterward.
bool transmitIrSignal(const IrSignal& signal, IrSnapshot& snapshot);

}  // namespace skull
