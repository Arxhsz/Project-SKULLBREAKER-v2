#pragma once

#include <Arduino.h>

namespace skull {

constexpr uint8_t kSubGhzSpectrumBinCount = 108;
constexpr uint8_t kSubGhzScopeSampleCount = 216;
constexpr uint8_t kSubGhzBandCount = 4;
constexpr uint8_t kSubGhzPeakCount = 5;
constexpr uint16_t kSubGhzRawMaximumDurations = 384;
constexpr uint8_t kSubGhzModulationCount = 8;

enum class SubGhzToolId : uint8_t {
  FrequencyAnalyzer = 0,
  SignalHunter,
  PulseScope,
  BandSurvey,
  OokMonitor,
};

enum class SubGhzCommand : uint8_t {
  Probe = 0,
  Start,
  Stop,
  Snapshot,
  NextBand,
  PreviousBand,
  Reset,
  ArmCapture,
  NextModulation,
  PreviousModulation,
};

struct SubGhzSnapshot {
  SubGhzToolId tool = SubGhzToolId::FrequencyAnalyzer;
  bool initialized = false;
  bool radio1Present = false;
  bool radio2Present = false;
  bool running = false;
  bool signalDetected = false;
  bool ookArmed = false;
  bool ookCapturing = false;
  bool ookCaptureComplete = false;
  bool ookCaptureOverflow = false;
  bool rawPulseStartHigh = true;
  uint8_t bandIndex = 1;
  uint8_t modulationIndex = 1;
  uint8_t modulationCount = kSubGhzModulationCount;
  uint8_t pageCount = kSubGhzBandCount;
  uint32_t stateVersion = 0;
  uint32_t sweepSequence = 0;
  uint32_t scopeSequence = 0;
  uint32_t sweepCount = 0;
  uint32_t detectedEvents = 0;
  uint32_t startKhz = 387000;
  uint32_t stopKhz = 464000;
  uint32_t centerKhz = 433920;
  uint32_t peakKhz = 433920;
  int16_t peakDbm = -110;
  int16_t noiseDbm = -112;
  int16_t thresholdDbm = -96;
  uint16_t sweepsPerSecondX10 = 0;
  uint16_t lastPulseUs = 0;
  uint16_t rawPulseCount = 0;
  uint16_t captureDurationMs = 0;
  uint8_t dutyPercent = 0;
  uint8_t peakBins[kSubGhzPeakCount]{};
  uint8_t spectrum[kSubGhzSpectrumBinCount]{};
  uint8_t rssiRow[kSubGhzSpectrumBinCount]{};
  uint8_t waterfallRow[kSubGhzSpectrumBinCount]{};
  uint8_t scope[kSubGhzScopeSampleCount]{};
  uint16_t rawPulseDurationsUs[kSubGhzRawMaximumDurations]{};
  uint8_t bandOccupancy[kSubGhzBandCount]{};
  int16_t bandPeakDbm[kSubGhzBandCount] = {-110, -110, -110, -110};
  char status[48] = "NOT PROBED";
};

using SubGhzProvider = bool (*)(SubGhzCommand command,
                                SubGhzToolId tool,
                                SubGhzSnapshot& snapshot);
using SubGhzAudioHandler = void (*)(bool active, uint8_t volumePercent);

void beginSubGhzTools();
bool handleSubGhzCommand(SubGhzCommand command,
                         SubGhzToolId tool,
                         SubGhzSnapshot& snapshot);
bool subGhzRadio1Present();
bool subGhzRadio2Present();
bool subGhzToolsRunning();
void setSubGhzAudioHandler(SubGhzAudioHandler handler);
void setSubGhzAudioVolume(uint8_t volumePercent);
const char* subGhzToolName(SubGhzToolId tool);
const char* subGhzToolSubtitle(SubGhzToolId tool);
const char* subGhzBandName(uint8_t bandIndex);
const char* subGhzModulationName(uint8_t modulationIndex);

}  // namespace skull
