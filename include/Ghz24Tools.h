#pragma once

#include <Arduino.h>

namespace skull {

constexpr uint8_t kGhz24SpectrumChannelCount = 126;
constexpr uint8_t kGhz24WifiChannelCount = 13;
constexpr uint8_t kGhz24QuietChannelCount = 5;

enum class Ghz24ToolId : uint8_t {
  SpectrumAnalyzer = 0,
  InterferenceDetector,
  ChannelOccupancy,
  BurstMonitor,
  QuietChannels,
};

enum class Ghz24Command : uint8_t {
  Probe = 0,
  Start,
  Stop,
  Snapshot,
  NextPage,
  PreviousPage,
  Reset,
};

struct Ghz24Snapshot {
  Ghz24ToolId tool = Ghz24ToolId::SpectrumAnalyzer;
  bool initialized = false;
  bool radio1Present = false;
  bool radio2Present = false;
  bool running = false;
  bool scanning = false;
  bool possibleWidebandInterference = false;
  uint8_t page = 0;
  uint8_t pageCount = 1;
  uint8_t currentChannel1 = 0;
  uint8_t currentChannel2 = 0;
  uint8_t widebandOccupancy = 0;
  uint8_t activeBandPercent = 0;
  uint8_t baselineOccupancy = 0;
  uint8_t interferenceScore = 0;
  uint8_t topNrfChannel = 0;
  uint8_t quietNrfChannel = 0;
  uint8_t quietWifiChannel = 1;
  uint16_t burstCount = 0;
  uint16_t completedSweeps = 0;
  uint16_t sweepsPerSecondX10 = 0;
  uint8_t batchPasses = 0;
  uint8_t passesPerFrame = 0;
  bool onboardRadiosParked = false;
  uint32_t sampleWindows = 0;
  uint32_t spectrumSequence = 0;
  uint32_t stateVersion = 0;
  uint32_t lastUpdateMs = 0;
  uint8_t spectrum[kGhz24SpectrumChannelCount]{};
  uint8_t spectrumBurst[kGhz24SpectrumChannelCount]{};
  uint8_t wifiNoise[kGhz24WifiChannelCount]{};
  uint8_t wifiPeak[kGhz24WifiChannelCount]{};
  uint8_t wifiBurst[kGhz24WifiChannelCount]{};
  uint8_t quietChannels[kGhz24QuietChannelCount]{};
  char status[48] = "NOT PROBED";
};

using Ghz24Provider = bool (*)(Ghz24Command command,
                               Ghz24ToolId tool,
                               Ghz24Snapshot& snapshot);

void beginGhz24Tools();
void serviceGhz24Tools();
bool handleGhz24Command(Ghz24Command command,
                        Ghz24ToolId tool,
                        Ghz24Snapshot& snapshot);

bool ghz24Radio1Present();
bool ghz24Radio2Present();
bool ghz24ToolsRunning();
const char* ghz24ToolName(Ghz24ToolId tool);
const char* ghz24ToolSubtitle(Ghz24ToolId tool);

}  // namespace skull
