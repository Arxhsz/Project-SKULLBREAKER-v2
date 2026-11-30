#include "Ghz24Tools.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "BoardConfig.h"
#include "Nrf24Bus.h"
#include "radio/RadioManager.h"

namespace skull {
namespace {

// Passive energy survey timing. Each observation is an independent RX pulse:
// CE LOW -> set channel -> CE HIGH -> settle -> read RPD once -> CE LOW.
constexpr uint16_t kIndependentRpdWindowUs = 150U;
constexpr uint16_t kBetweenPulseUs = 12U;
constexpr uint8_t kPassesPerPublishedFrame = 24U;
constexpr uint8_t kDisplayPeakDecayPerFrame = 9U;
constexpr uint8_t kOccupancyAttackWeight = 3U;
constexpr uint8_t kOccupancyHistoryWeight = 7U;
constexpr uint32_t kAlertHoldMs = 5000U;
constexpr uint8_t kAlertConfirmFrames = 3U;
constexpr uint8_t kRpdThresholdPercent = 35U;

// Registers used for post-configuration verification.
constexpr uint8_t kRegConfig = 0x00U;
constexpr uint8_t kRegRfChannel = 0x05U;

struct DirectRadio {
  nrf24bus::RadioId id = nrf24bus::RadioId::RadioA;
  bool present = false;
};

DirectRadio direct1{nrf24bus::RadioId::RadioA, false};
DirectRadio direct2{nrf24bus::RadioId::RadioB, false};

struct Runtime {
  bool initialized = false;
  bool radio1Present = false;
  bool radio2Present = false;
  bool running = false;
  bool onboardRadiosParked = false;
  Ghz24ToolId tool = Ghz24ToolId::SpectrumAnalyzer;
  uint8_t page = 0;
  uint8_t pageCount = 2;
  uint8_t currentChannel1 = 0;
  uint8_t currentChannel2 = 0;
  uint8_t batchPasses = 0;
  uint16_t hits[kGhz24SpectrumChannelCount]{};
  uint16_t samples[kGhz24SpectrumChannelCount]{};
  uint8_t raw[kGhz24SpectrumChannelCount]{};
  uint8_t spectrum[kGhz24SpectrumChannelCount]{};
  uint8_t occupancy[kGhz24SpectrumChannelCount]{};
  uint8_t spectrumBurst[kGhz24SpectrumChannelCount]{};
  uint8_t previousRaw[kGhz24SpectrumChannelCount]{};
  uint8_t wifiNoise[kGhz24WifiChannelCount]{};
  uint8_t wifiPeak[kGhz24WifiChannelCount]{};
  uint8_t wifiBurst[kGhz24WifiChannelCount]{};
  uint8_t quietChannels[kGhz24QuietChannelCount]{};
  uint8_t widebandOccupancy = 0;
  uint8_t activeBandPercent = 0;
  uint8_t baselineOccupancy = 0;
  uint8_t interferenceScore = 0;
  uint8_t topNrfChannel = 0;
  uint8_t quietNrfChannel = 0;
  uint8_t quietWifiChannel = 1;
  uint8_t alertConfirmCount = 0;
  bool possibleWidebandInterference = false;
  uint16_t burstCount = 0;
  uint16_t completedSweeps = 0;
  uint32_t totalSweeps = 0;
  uint32_t sampleWindows = 0;
  uint32_t spectrumSequence = 0;
  uint32_t stateVersion = 0;
  uint32_t rateStartedAt = 0;
  uint32_t rateSweepBaseline = 0;
  uint16_t sweepsPerSecondX10 = 0;
  uint32_t lastUpdateMs = 0;
  uint32_t lastWidebandConditionAt = 0;
  char status[48] = "NOT PROBED";
};

Runtime runtime;

uint8_t pageCountForTool(Ghz24ToolId tool) {
  return tool == Ghz24ToolId::SpectrumAnalyzer ? 2U : 1U;
}

void copySnapshot(Ghz24Snapshot& snapshot) {
  snapshot = Ghz24Snapshot{};
  snapshot.tool = runtime.tool;
  snapshot.initialized = runtime.initialized;
  snapshot.radio1Present = runtime.radio1Present;
  snapshot.radio2Present = runtime.radio2Present;
  snapshot.running = runtime.running;
  snapshot.scanning = runtime.running && (runtime.radio1Present || runtime.radio2Present);
  snapshot.possibleWidebandInterference = runtime.possibleWidebandInterference;
  snapshot.page = runtime.page;
  snapshot.pageCount = runtime.pageCount;
  snapshot.currentChannel1 = runtime.currentChannel1;
  snapshot.currentChannel2 = runtime.currentChannel2;
  snapshot.widebandOccupancy = runtime.widebandOccupancy;
  snapshot.activeBandPercent = runtime.activeBandPercent;
  snapshot.baselineOccupancy = runtime.baselineOccupancy;
  snapshot.interferenceScore = runtime.interferenceScore;
  snapshot.topNrfChannel = runtime.topNrfChannel;
  snapshot.quietNrfChannel = runtime.quietNrfChannel;
  snapshot.quietWifiChannel = runtime.quietWifiChannel;
  snapshot.burstCount = runtime.burstCount;
  snapshot.completedSweeps = runtime.completedSweeps;
  snapshot.sweepsPerSecondX10 = runtime.sweepsPerSecondX10;
  snapshot.batchPasses = runtime.batchPasses;
  snapshot.passesPerFrame = kPassesPerPublishedFrame;
  snapshot.onboardRadiosParked = runtime.onboardRadiosParked;
  snapshot.sampleWindows = runtime.sampleWindows;
  snapshot.spectrumSequence = runtime.spectrumSequence;
  snapshot.stateVersion = runtime.stateVersion;
  snapshot.lastUpdateMs = runtime.lastUpdateMs;
  std::memcpy(snapshot.spectrum, runtime.spectrum, sizeof(snapshot.spectrum));
  std::memcpy(snapshot.spectrumBurst, runtime.spectrumBurst, sizeof(snapshot.spectrumBurst));
  std::memcpy(snapshot.wifiNoise, runtime.wifiNoise, sizeof(snapshot.wifiNoise));
  std::memcpy(snapshot.wifiPeak, runtime.wifiPeak, sizeof(snapshot.wifiPeak));
  std::memcpy(snapshot.wifiBurst, runtime.wifiBurst, sizeof(snapshot.wifiBurst));
  std::memcpy(snapshot.quietChannels, runtime.quietChannels, sizeof(snapshot.quietChannels));
  std::snprintf(snapshot.status, sizeof(snapshot.status), "%s", runtime.status);
}

bool probeDirectRadio(DirectRadio& direct) {
  direct.present = nrf24bus::probe(direct.id);
  return direct.present;
}

bool configureRadio(DirectRadio& direct) {
  if (!probeDirectRadio(direct)) return false;
  if (!nrf24bus::configurePassiveRx(direct.id)) {
    direct.present = false;
    return false;
  }

  uint8_t config = 0xFFU;
  uint8_t channel = 0xFFU;
  const bool configOk = nrf24bus::readRegister(direct.id, kRegConfig, config);
  const bool channelOk = nrf24bus::readRegister(direct.id, kRegRfChannel, channel);
  direct.present = configOk && channelOk && config != 0xFFU && channel <= 125U;
  return direct.present;
}

void setStatusFromHealth() {
  if (runtime.radio1Present && runtime.radio2Present) {
    std::snprintf(runtime.status, sizeof(runtime.status), "DUAL RADIO READY");
  } else if (runtime.radio1Present || runtime.radio2Present) {
    std::snprintf(runtime.status, sizeof(runtime.status), "SINGLE RADIO FALLBACK");
  } else {
    std::snprintf(runtime.status, sizeof(runtime.status), "NO NRF24 RADIOS FOUND");
  }
}

void resetMeasurements(bool preserveBaseline = false) {
  std::memset(runtime.hits, 0, sizeof(runtime.hits));
  std::memset(runtime.samples, 0, sizeof(runtime.samples));
  std::memset(runtime.raw, 0, sizeof(runtime.raw));
  std::memset(runtime.spectrum, 0, sizeof(runtime.spectrum));
  std::memset(runtime.occupancy, 0, sizeof(runtime.occupancy));
  std::memset(runtime.spectrumBurst, 0, sizeof(runtime.spectrumBurst));
  std::memset(runtime.previousRaw, 0, sizeof(runtime.previousRaw));
  std::memset(runtime.wifiNoise, 0, sizeof(runtime.wifiNoise));
  std::memset(runtime.wifiPeak, 0, sizeof(runtime.wifiPeak));
  std::memset(runtime.wifiBurst, 0, sizeof(runtime.wifiBurst));
  std::memset(runtime.quietChannels, 0, sizeof(runtime.quietChannels));
  runtime.widebandOccupancy = 0;
  runtime.activeBandPercent = 0;
  if (!preserveBaseline) runtime.baselineOccupancy = 0;
  runtime.interferenceScore = 0;
  runtime.topNrfChannel = 0;
  runtime.quietNrfChannel = 0;
  runtime.quietWifiChannel = 1;
  runtime.alertConfirmCount = 0;
  runtime.possibleWidebandInterference = false;
  runtime.burstCount = 0;
  runtime.completedSweeps = 0;
  runtime.totalSweeps = 0;
  runtime.sampleWindows = 0;
  runtime.spectrumSequence = 0;
  runtime.batchPasses = 0;
  runtime.currentChannel1 = 0;
  runtime.currentChannel2 = 0;
  runtime.rateStartedAt = millis();
  runtime.rateSweepBaseline = 0;
  runtime.sweepsPerSecondX10 = 0;
  runtime.lastUpdateMs = runtime.rateStartedAt;
  runtime.lastWidebandConditionAt = 0;
  ++runtime.stateVersion;
}

void recordIndependentSample(uint8_t channel, bool detected) {
  if (channel >= kGhz24SpectrumChannelCount) return;
  if (runtime.samples[channel] < UINT16_MAX) ++runtime.samples[channel];
  if (detected && runtime.hits[channel] < UINT16_MAX) ++runtime.hits[channel];
}

void setPairChannels(uint8_t first, uint8_t second) {
  if (direct1.present) nrf24bus::setChannel(direct1.id, first);
  if (direct2.present) nrf24bus::setChannel(direct2.id, second);
}

void pulseAndReadPair(uint8_t first, uint8_t second) {
  runtime.currentChannel1 = first;
  runtime.currentChannel2 = second;

  nrf24bus::setCe(direct1.id, false);
  nrf24bus::setCe(direct2.id, false);
  setPairChannels(first, second);

  // Both radios observe their assigned channels during the same RX window,
  // even though their register traffic uses separate SPI controllers.
  nrf24bus::setCe(direct1.id, true);
  nrf24bus::setCe(direct2.id, true);
  delayMicroseconds(kIndependentRpdWindowUs);
  nrf24bus::setCe(direct1.id, false);
  nrf24bus::setCe(direct2.id, false);

  bool firstDetected = false;
  bool secondDetected = false;
  nrf24bus::readRpd(direct1.id, firstDetected);
  nrf24bus::readRpd(direct2.id, secondDetected);

  recordIndependentSample(first, firstDetected);
  recordIndependentSample(second, secondDetected);
  delayMicroseconds(kBetweenPulseUs);
}

void pulseAndReadSingle(const DirectRadio& radio, uint8_t channel) {
  runtime.currentChannel1 = runtime.radio1Present ? channel : 0U;
  runtime.currentChannel2 = runtime.radio2Present ? channel : 0U;

  nrf24bus::setCe(radio.id, false);
  nrf24bus::setChannel(radio.id, channel);

  nrf24bus::setCe(radio.id, true);
  delayMicroseconds(kIndependentRpdWindowUs);
  nrf24bus::setCe(radio.id, false);

  bool detected = false;
  nrf24bus::readRpd(radio.id, detected);
  recordIndependentSample(channel, detected);
  delayMicroseconds(kBetweenPulseUs);
}

void scanOneFullPass() {
  if (runtime.radio1Present && runtime.radio2Present) {
    for (uint8_t pair = 0; pair < 63U; ++pair) {
      const uint8_t first = static_cast<uint8_t>(pair * 2U);
      pulseAndReadPair(first, static_cast<uint8_t>(first + 1U));
    }
  } else {
    const DirectRadio& active = runtime.radio1Present ? direct1 : direct2;
    for (uint8_t channel = 0; channel < kGhz24SpectrumChannelCount; ++channel) {
      pulseAndReadSingle(active, channel);
    }
  }

  ++runtime.totalSweeps;
  if (runtime.completedSweeps < UINT16_MAX) ++runtime.completedSweeps;
  if (runtime.batchPasses < UINT8_MAX) ++runtime.batchPasses;
}

uint8_t averageRange(const uint8_t* values, int16_t first, int16_t last) {
  first = std::max<int16_t>(0, first);
  last = std::min<int16_t>(kGhz24SpectrumChannelCount - 1, last);
  if (last < first) return 0;
  uint32_t total = 0;
  uint16_t count = 0;
  for (int16_t channel = first; channel <= last; ++channel) {
    total += values[channel];
    ++count;
  }
  return count == 0U ? 0U : static_cast<uint8_t>(total / count);
}

uint8_t maximumRange(const uint8_t* values, int16_t first, int16_t last) {
  first = std::max<int16_t>(0, first);
  last = std::min<int16_t>(kGhz24SpectrumChannelCount - 1, last);
  uint8_t maximum = 0;
  for (int16_t channel = first; channel <= last; ++channel) {
    maximum = std::max<uint8_t>(maximum, values[channel]);
  }
  return maximum;
}

void calculateWifiBins() {
  for (uint8_t wifiChannel = 1; wifiChannel <= kGhz24WifiChannelCount; ++wifiChannel) {
    const int16_t centerMHz = static_cast<int16_t>(2412 + (wifiChannel - 1U) * 5U);
    const int16_t centerNrf = static_cast<int16_t>(centerMHz - 2400);
    const int16_t first = static_cast<int16_t>(centerNrf - 10);
    const int16_t last = static_cast<int16_t>(centerNrf + 10);
    const uint8_t index = static_cast<uint8_t>(wifiChannel - 1U);
    runtime.wifiNoise[index] = averageRange(runtime.occupancy, first, last);
    runtime.wifiPeak[index] = maximumRange(runtime.spectrum, first, last);
    runtime.wifiBurst[index] = maximumRange(runtime.spectrumBurst, first, last);
  }
}

void calculateQuietChannels() {
  uint8_t indices[kGhz24SpectrumChannelCount];
  for (uint8_t channel = 0; channel < kGhz24SpectrumChannelCount; ++channel) {
    indices[channel] = channel;
  }
  std::sort(std::begin(indices), std::end(indices), [](uint8_t left, uint8_t right) {
    if (runtime.occupancy[left] != runtime.occupancy[right]) {
      return runtime.occupancy[left] < runtime.occupancy[right];
    }
    return left < right;
  });

  uint8_t accepted = 0;
  for (uint8_t cursor = 0;
       cursor < kGhz24SpectrumChannelCount && accepted < kGhz24QuietChannelCount;
       ++cursor) {
    const uint8_t candidate = indices[cursor];
    bool separated = true;
    for (uint8_t previous = 0; previous < accepted; ++previous) {
      const int16_t delta = static_cast<int16_t>(candidate) - runtime.quietChannels[previous];
      if (std::abs(delta) < 3) {
        separated = false;
        break;
      }
    }
    if (separated) runtime.quietChannels[accepted++] = candidate;
  }
  runtime.quietNrfChannel = runtime.quietChannels[0];

  uint8_t quietWifi = 0;
  for (uint8_t index = 1; index < kGhz24WifiChannelCount; ++index) {
    if (runtime.wifiNoise[index] < runtime.wifiNoise[quietWifi]) quietWifi = index;
  }
  runtime.quietWifiChannel = static_cast<uint8_t>(quietWifi + 1U);
}

void calculateInterferenceState(uint32_t now) {
  uint32_t total = 0;
  uint16_t active = 0;
  uint8_t topValue = 0;
  uint8_t topChannel = 0;
  for (uint8_t channel = 0; channel < kGhz24SpectrumChannelCount; ++channel) {
    total += runtime.occupancy[channel];
    if (runtime.occupancy[channel] >= kRpdThresholdPercent) ++active;
    if (runtime.occupancy[channel] > topValue) {
      topValue = runtime.occupancy[channel];
      topChannel = channel;
    }
  }
  runtime.widebandOccupancy = static_cast<uint8_t>(total / kGhz24SpectrumChannelCount);
  runtime.activeBandPercent = static_cast<uint8_t>(
      static_cast<uint32_t>(active) * 100U / kGhz24SpectrumChannelCount);
  runtime.topNrfChannel = topChannel;

  if (runtime.sampleWindows < 4U) {
    runtime.baselineOccupancy = runtime.widebandOccupancy;
  } else if (!runtime.possibleWidebandInterference && runtime.widebandOccupancy < 55U) {
    runtime.baselineOccupancy = static_cast<uint8_t>(
        (static_cast<uint16_t>(runtime.baselineOccupancy) * 15U +
         runtime.widebandOccupancy) / 16U);
  }

  const int16_t rise = std::max<int16_t>(
      0, static_cast<int16_t>(runtime.widebandOccupancy) -
             static_cast<int16_t>(runtime.baselineOccupancy));
  runtime.interferenceScore = static_cast<uint8_t>(std::min<int16_t>(
      100, rise * 2 + runtime.activeBandPercent / 2));

  const bool widebandCondition =
      runtime.activeBandPercent >= 50U &&
      runtime.widebandOccupancy >= 30U &&
      rise >= 10;
  if (widebandCondition) {
    runtime.lastWidebandConditionAt = now;
    if (runtime.alertConfirmCount < UINT8_MAX) ++runtime.alertConfirmCount;
  } else if (runtime.alertConfirmCount > 0U) {
    --runtime.alertConfirmCount;
  }

  if (runtime.alertConfirmCount >= kAlertConfirmFrames) {
    runtime.possibleWidebandInterference = true;
  } else if (runtime.possibleWidebandInterference &&
             now - runtime.lastWidebandConditionAt >= kAlertHoldMs) {
    runtime.possibleWidebandInterference = false;
  }

  if (runtime.possibleWidebandInterference) {
    std::snprintf(runtime.status, sizeof(runtime.status), "POSSIBLE WIDEBAND INTERFERENCE");
  } else if (runtime.activeBandPercent >= 30U || runtime.widebandOccupancy >= 20U) {
    std::snprintf(runtime.status, sizeof(runtime.status), "ELEVATED 2.4GHZ ACTIVITY");
  } else {
    std::snprintf(runtime.status, sizeof(runtime.status), "BAND ACTIVITY NORMAL");
  }
}

void finalizeBatch(uint32_t now) {
  uint16_t burstsThisFrame = 0;
  for (uint8_t channel = 0; channel < kGhz24SpectrumChannelCount; ++channel) {
    uint8_t raw = 0;
    if (runtime.samples[channel] > 0U) {
      raw = static_cast<uint8_t>(std::min<uint32_t>(
          100U, static_cast<uint32_t>(runtime.hits[channel]) * 100U /
                    runtime.samples[channel]));
    }
    runtime.raw[channel] = raw;

    if (runtime.sampleWindows == 0U) {
      runtime.occupancy[channel] = raw;
    } else {
      runtime.occupancy[channel] = static_cast<uint8_t>(
          (static_cast<uint16_t>(runtime.occupancy[channel]) *
               kOccupancyHistoryWeight +
           static_cast<uint16_t>(raw) * kOccupancyAttackWeight) /
          (kOccupancyHistoryWeight + kOccupancyAttackWeight));
    }

    // Any real hit receives a small visible floor on the live display while
    // analysis arrays keep the true percentage.
    const uint8_t visibleRaw = raw == 0U ? 0U : std::max<uint8_t>(raw, 12U);
    if (visibleRaw >= runtime.spectrum[channel]) {
      runtime.spectrum[channel] = visibleRaw;
    } else {
      const uint8_t decayed = runtime.spectrum[channel] > kDisplayPeakDecayPerFrame
          ? static_cast<uint8_t>(runtime.spectrum[channel] - kDisplayPeakDecayPerFrame)
          : 0U;
      runtime.spectrum[channel] = std::max<uint8_t>(visibleRaw, decayed);
    }

    const uint8_t previous = runtime.previousRaw[channel];
    const uint8_t rise = raw > previous ? static_cast<uint8_t>(raw - previous) : 0U;
    const bool burst = raw >= 8U && rise >= 8U;
    if (burst) ++burstsThisFrame;
    const uint8_t burstNow = burst
        ? static_cast<uint8_t>(std::min<uint16_t>(
              100U, static_cast<uint16_t>(raw) + rise))
        : 0U;
    if (burstNow >= runtime.spectrumBurst[channel]) {
      runtime.spectrumBurst[channel] = burstNow;
    } else {
      runtime.spectrumBurst[channel] = runtime.spectrumBurst[channel] > 12U
          ? static_cast<uint8_t>(runtime.spectrumBurst[channel] - 12U)
          : 0U;
    }
  }

  runtime.burstCount = static_cast<uint16_t>(std::min<uint32_t>(
      UINT16_MAX, static_cast<uint32_t>(runtime.burstCount) + burstsThisFrame));
  calculateWifiBins();
  calculateQuietChannels();
  calculateInterferenceState(now);

  std::memcpy(runtime.previousRaw, runtime.raw, sizeof(runtime.previousRaw));
  std::memset(runtime.hits, 0, sizeof(runtime.hits));
  std::memset(runtime.samples, 0, sizeof(runtime.samples));
  runtime.batchPasses = 0;
  ++runtime.sampleWindows;
  ++runtime.spectrumSequence;
  ++runtime.stateVersion;
  runtime.lastUpdateMs = now;
}

void updateSweepRate(uint32_t now) {
  const uint32_t elapsed = now - runtime.rateStartedAt;
  if (elapsed < 1000U) return;
  const uint32_t completed = runtime.totalSweeps - runtime.rateSweepBaseline;
  runtime.sweepsPerSecondX10 = static_cast<uint16_t>(std::min<uint32_t>(
      UINT16_MAX, completed * 10000U / std::max<uint32_t>(1U, elapsed)));
  runtime.rateSweepBaseline = runtime.totalSweeps;
  runtime.rateStartedAt = now;
}

void powerUpAvailableRadios() {
  if (direct1.present) nrf24bus::powerUpRx(direct1.id);
  if (direct2.present) nrf24bus::powerUpRx(direct2.id);
}

void powerDownAvailableRadios() {
  if (direct1.present) nrf24bus::powerDown(direct1.id);
  if (direct2.present) nrf24bus::powerDown(direct2.id);
}

void releaseQuietModeIfHeld() {
  if (!runtime.onboardRadiosParked) return;
  runtime.onboardRadiosParked = false;
  radio::releaseOnboardRadiosAfterExternalScan();
}

}  // namespace

void beginGhz24Tools() {
  nrf24bus::begin();
  delay(10);

  direct1.present = false;
  direct2.present = false;
  runtime.radio1Present = configureRadio(direct1);
  runtime.radio2Present = configureRadio(direct2);
  if (!runtime.radio1Present || !runtime.radio2Present) {
    delay(30);
    if (!runtime.radio1Present) runtime.radio1Present = configureRadio(direct1);
    if (!runtime.radio2Present) runtime.radio2Present = configureRadio(direct2);
  }
  direct1.present = runtime.radio1Present;
  direct2.present = runtime.radio2Present;
  runtime.initialized = true;
  runtime.page = 0;
  runtime.pageCount = pageCountForTool(runtime.tool);
  resetMeasurements();
  setStatusFromHealth();
  Serial.printf(
      "[2.4GHZ] NRF-A=%s CE=%u CSN=%u // NRF-B=%s CE=%u CSN=%u // "
      "independent RPD=%uus x %u passes // nRF SPI=%uHz probe=%uHz // A=SPI2 %u/%u/%u // B=SPI3 %u/%u/%u\n",
      runtime.radio1Present ? "READY" : "MISSING",
      static_cast<unsigned>(NRF24_RADIO1_CE),
      static_cast<unsigned>(NRF24_RADIO1_CSN),
      runtime.radio2Present ? "READY" : "MISSING",
      static_cast<unsigned>(NRF24_RADIO2_CE),
      static_cast<unsigned>(NRF24_RADIO2_CSN),
      static_cast<unsigned>(kIndependentRpdWindowUs),
      static_cast<unsigned>(kPassesPerPublishedFrame),
      static_cast<unsigned>(NRF24_SPI_HZ),
      static_cast<unsigned>(NRF24_PROBE_SPI_HZ),
      static_cast<unsigned>(NRF24_RADIO1_SCK),
      static_cast<unsigned>(NRF24_RADIO1_MISO),
      static_cast<unsigned>(NRF24_RADIO1_MOSI),
      static_cast<unsigned>(NRF24_RADIO2_SCK),
      static_cast<unsigned>(NRF24_RADIO2_MISO),
      static_cast<unsigned>(NRF24_RADIO2_MOSI));
}

void serviceGhz24Tools() {
  if (!runtime.running || (!runtime.radio1Present && !runtime.radio2Present)) return;

  // One complete 0-125 pass per main-loop service call keeps the controls and
  // display responsive while still accumulating an uninterrupted 24-pass
  // measurement batch before publishing the next spectrum row.
  scanOneFullPass();

  const uint32_t now = millis();
  updateSweepRate(now);
  if (runtime.batchPasses >= kPassesPerPublishedFrame) {
    finalizeBatch(now);
  }
}

bool handleGhz24Command(Ghz24Command command,
                        Ghz24ToolId tool,
                        Ghz24Snapshot& snapshot) {
  if (!runtime.initialized) beginGhz24Tools();

  switch (command) {
    case Ghz24Command::Probe:
      if (runtime.running) powerDownAvailableRadios();
      direct1.present = false;
      direct2.present = false;
      runtime.radio1Present = configureRadio(direct1);
      runtime.radio2Present = configureRadio(direct2);
      direct1.present = runtime.radio1Present;
      direct2.present = runtime.radio2Present;
      if (runtime.running && (runtime.radio1Present || runtime.radio2Present)) {
        powerUpAvailableRadios();
      }
      setStatusFromHealth();
      ++runtime.stateVersion;
      break;

    case Ghz24Command::Start:
      runtime.tool = tool;
      runtime.page = 0;
      runtime.pageCount = pageCountForTool(tool);
      if (!runtime.radio1Present && !runtime.radio2Present) {
        resetMeasurements();
        setStatusFromHealth();
        copySnapshot(snapshot);
        return false;
      }
      if (!nrf24bus::acquire(nrf24bus::Owner::PassiveSurvey)) {
        std::snprintf(runtime.status, sizeof(runtime.status), "RADIO BUS OWNED BY %s",
                      nrf24bus::ownerName(nrf24bus::owner()));
        ++runtime.stateVersion;
        copySnapshot(snapshot);
        return false;
      }
      runtime.onboardRadiosParked = radio::parkOnboardRadiosForExternalScan();
      powerUpAvailableRadios();
      resetMeasurements();
      runtime.running = true;
      std::snprintf(runtime.status, sizeof(runtime.status),
                    runtime.onboardRadiosParked
                        ? "24-PASS INDEPENDENT RPD SCAN"
                        : "SCAN ACTIVE // LOCAL RADIO NOT PARKED");
      ++runtime.stateVersion;
      break;

    case Ghz24Command::Stop:
      runtime.running = false;
      powerDownAvailableRadios();
      releaseQuietModeIfHeld();
      nrf24bus::release(nrf24bus::Owner::PassiveSurvey);
      setStatusFromHealth();
      ++runtime.stateVersion;
      break;

    case Ghz24Command::NextPage:
      runtime.tool = tool;
      runtime.pageCount = pageCountForTool(tool);
      runtime.page = static_cast<uint8_t>((runtime.page + 1U) % runtime.pageCount);
      ++runtime.stateVersion;
      break;

    case Ghz24Command::PreviousPage:
      runtime.tool = tool;
      runtime.pageCount = pageCountForTool(tool);
      runtime.page = runtime.page == 0U
          ? static_cast<uint8_t>(runtime.pageCount - 1U)
          : static_cast<uint8_t>(runtime.page - 1U);
      ++runtime.stateVersion;
      break;

    case Ghz24Command::Reset:
      resetMeasurements(true);
      std::snprintf(runtime.status, sizeof(runtime.status), "MEASUREMENTS RESET");
      break;

    case Ghz24Command::Snapshot:
    default:
      break;
  }

  copySnapshot(snapshot);
  return runtime.radio1Present || runtime.radio2Present;
}

bool ghz24Radio1Present() { return runtime.radio1Present; }
bool ghz24Radio2Present() { return runtime.radio2Present; }
bool ghz24ToolsRunning() { return runtime.running; }

const char* ghz24ToolName(Ghz24ToolId tool) {
  switch (tool) {
    case Ghz24ToolId::SpectrumAnalyzer: return "2.4GHZ ANALYZER";
    case Ghz24ToolId::InterferenceDetector: return "INTERFERENCE ALERT";
    case Ghz24ToolId::ChannelOccupancy: return "CHANNEL OCCUPANCY";
    case Ghz24ToolId::BurstMonitor: return "BURST MONITOR";
    case Ghz24ToolId::QuietChannels: return "QUIET CHANNELS";
    default: return "2.4GHZ TOOL";
  }
}

const char* ghz24ToolSubtitle(Ghz24ToolId tool) {
  switch (tool) {
    case Ghz24ToolId::SpectrumAnalyzer: return "24-PASS 126 BIN WATERFALL";
    case Ghz24ToolId::InterferenceDetector: return "WIDEBAND ENERGY CHANGE ALERT";
    case Ghz24ToolId::ChannelOccupancy: return "INDEPENDENT RPD OCCUPANCY";
    case Ghz24ToolId::BurstMonitor: return "126 CHANNEL PULSE ACTIVITY";
    case Ghz24ToolId::QuietChannels: return "LOWEST MEASURED OCCUPANCY";
    default: return "PASSIVE RECEIVE-ONLY TOOL";
  }
}

}  // namespace skull
