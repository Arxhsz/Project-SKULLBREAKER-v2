#include "SubGhzTools.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "driver/gpio.h"

#include "BoardConfig.h"
#include "Nrf24Bus.h"
#include "SharedSpiBus.h"
#include "StatusLed.h"

namespace skull {

// Defined in main.cpp and shared by TFT, SD, nRF-A, and both CC1101s.
extern SemaphoreHandle_t sharedSpiMutex;

namespace {

using BusId = nrf24bus::RadioId;

constexpr uint8_t kReadSingle = 0x80U;
constexpr uint8_t kReadBurst = 0xC0U;
constexpr uint8_t kWriteBurst = 0x40U;
constexpr uint8_t kRegPartnum = 0x30U;
constexpr uint8_t kRegVersion = 0x31U;
constexpr uint8_t kRegRssi = 0x34U;
constexpr uint8_t kRegIocfg1 = 0x01U;
constexpr uint8_t kRegIocfg0 = 0x02U;
constexpr uint8_t kRegMdmcfg4 = 0x10U;
constexpr uint8_t kRegMcsm0 = 0x18U;
constexpr uint8_t kRegFscal3 = 0x23U;
constexpr uint8_t kGdoHighImpedance = 0x2EU;
constexpr uint8_t kGdoSerialData = 0x0DU;
constexpr uint8_t kRxBandwidthNarrow = 0xFAU;  // ~58 kHz at 26 MHz.
constexpr uint8_t kRxBandwidthAm650 = 0x1AU;   // ~650 kHz at 26 MHz.
constexpr uint8_t kNoAutomaticCalibration = 0x08U;
constexpr uint8_t kStrobeSres = 0x30U;
constexpr uint8_t kStrobeScal = 0x33U;
constexpr uint8_t kStrobeSrx = 0x34U;
constexpr uint8_t kStrobeSidle = 0x36U;
constexpr uint8_t kStrobeSpwd = 0x39U;
constexpr uint32_t kCrystalHz = 26000000UL;
constexpr uint32_t kOokMaximumCaptureUs = 2500000UL;
constexpr uint32_t kOokEndSilenceUs = 220000UL;
constexpr uint32_t kOokMinimumCaptureUs = 2000UL;
constexpr uint16_t kOokMinimumPulseUs = 35U;
constexpr int16_t kOokThresholdMarginDb = 14;

struct Band {
  uint32_t startKhz;
  uint32_t stopKhz;
  uint32_t centerKhz;
  const char* name;
};

struct ModulationPreset {
  const char* name;
  uint8_t fifoThreshold;
  uint8_t mdmcfg4;
  uint8_t mdmcfg3;
  uint8_t mdmcfg2;
  uint8_t deviation;
  uint8_t foccfg;
  uint8_t agc2;
  uint8_t agc1;
  uint8_t agc0;
  uint8_t frend1;
};

constexpr Band kBands[kSubGhzBandCount] = {
    {300000UL, 348000UL, 315000UL, "315"},
    {387000UL, 464000UL, 433920UL, "433"},
    {779000UL, 881000UL, 868350UL, "868"},
    {902000UL, 928000UL, 915000UL, "915"},
};

// The first five receive profiles mirror Flipper's CC1101 asynchronous raw
// presets. GFSK, 4-FSK and MSK use the same asynchronous GDO0 path with
// CC1101-supported modem settings so their recovered baseband can also be
// viewed and heard.
constexpr ModulationPreset kModulationPresets[kSubGhzModulationCount] = {
    {"AM270", 0x47, 0x67, 0x32, 0x30, 0x00, 0x18, 0x03, 0x00, 0x40, 0xB6},
    {"AM650", 0x07, 0x17, 0x32, 0x30, 0x00, 0x18, 0x07, 0x00, 0x91, 0xB6},
    {"FM238", 0x47, 0x67, 0x83, 0x04, 0x04, 0x16, 0x07, 0x00, 0x91, 0x56},
    {"FM12K", 0x47, 0x67, 0x83, 0x04, 0x30, 0x16, 0x07, 0x00, 0x91, 0x56},
    {"FM476", 0x47, 0x67, 0x83, 0x04, 0x47, 0x16, 0x07, 0x00, 0x91, 0x56},
    {"GFSK10", 0x47, 0xC8, 0x93, 0x14, 0x34, 0x16, 0x43, 0x40, 0x91, 0x56},
    {"4FSK10", 0x47, 0xC8, 0x93, 0x44, 0x34, 0x16, 0x43, 0x40, 0x91, 0x56},
    {"MSK100", 0x07, 0x5B, 0xF8, 0x74, 0x47, 0x16, 0xC7, 0x00, 0xB2, 0x56},
};

struct Radio {
  BusId bus;
  uint8_t cs;
  uint8_t gdo0;
  char label;
  bool present;
};

struct FastHopCalibration {
  uint8_t fscal3 = 0U;
  uint8_t fscal2 = 0U;
  uint8_t fscal1 = 0U;
  bool valid = false;
};

Radio gRadios[2] = {
    {BusId::RadioA, CC1101_RADIO1_CS, CC1101_RADIO1_GDO0, 'A', false},
    {BusId::RadioA, CC1101_RADIO2_CS, CC1101_RADIO2_GDO0, 'B', false},
};

bool gBootCcADiagnostics = false;

void logBootCsState(const char* name, uint8_t pin) {
  Serial.printf("[SPI-DIAG] %s=%s\n", name,
                digitalRead(pin) == HIGH ? "HIGH" : "LOW");
}

struct Runtime {
  bool initialized = false;
  bool running = false;
  SubGhzToolId tool = SubGhzToolId::FrequencyAnalyzer;
  uint8_t bandIndex = 1;
  uint8_t modulationIndex = 1;
  uint32_t stateVersion = 1;
  uint32_t sweepSequence = 0;
  uint32_t scopeSequence = 0;
  uint32_t sweepCount = 0;
  uint32_t detectedEvents = 0;
  uint32_t startedAt = 0;
  uint32_t lastRateAt = 0;
  uint32_t rateSweepBase = 0;
  uint32_t startKhz = kBands[1].startKhz;
  uint32_t stopKhz = kBands[1].stopKhz;
  uint32_t centerKhz = kBands[1].centerKhz;
  uint32_t peakKhz = kBands[1].centerKhz;
  int16_t peakDbm = -110;
  int16_t noiseDbm = -112;
  int16_t thresholdDbm = -96;
  bool signalDetected = false;
  uint8_t detectionConfidence = 0;
  uint32_t candidatePeakKhz = 0;
  uint8_t consecutiveUnqualified = 0;  // For signal persistence hysteresis
  // Lock-on state machine
  bool locked = false;
  uint32_t lockedCenterKhz = 0;
  uint32_t lockedLastSeenAtMs = 0;
  uint8_t consecutiveUnlocked = 0;  // For unlock hysteresis
  uint8_t hunterBandIndex = 0;
  uint8_t hunterBandDwell = 0;
  uint8_t surveyBandIndex = 0;
  uint16_t sweepsPerSecondX10 = 0;
  uint16_t lastPulseUs = 0;
  uint8_t dutyPercent = 0;
  uint8_t peakBins[kSubGhzPeakCount]{};
  uint8_t spectrum[kSubGhzSpectrumBinCount]{};
  uint8_t rawSpectrum[kSubGhzSpectrumBinCount]{};
  uint8_t waterfallSpectrum[kSubGhzSpectrumBinCount]{};
  FastHopCalibration analyzerCalibration[kSubGhzSpectrumBinCount]{};
  uint32_t analyzerCalibrationStartKhz = 0;
  uint32_t analyzerCalibrationStopKhz = 0;
  int8_t analyzerScannerIndex = -1;
  int8_t analyzerListenerIndex = -1;
  uint32_t analyzerListenerKhz = 0;
  int16_t analyzerAudioNoiseDbm = -106;
  int16_t analyzerAudioDbm = -112;
  int16_t analyzerAudioThresholdDbm = -96;
  bool analyzerAudioGate = false;
  uint32_t analyzerAudioGateHoldUntilMs = 0;
  volatile int8_t liveAudioRadioIndex = -1;
  volatile bool liveAudioGate = false;
  int8_t fixedReceiverIndex = -1;
  uint32_t fixedReceiverKhz = 0U;
  uint8_t fixedReceiverModulation = 0xFFU;
  uint8_t scope[kSubGhzScopeSampleCount]{};
  uint8_t bandOccupancy[kSubGhzBandCount]{};
  int16_t bandPeakDbm[kSubGhzBandCount] = {-110, -110, -110, -110};
  bool ookArmed = false;
  bool ookCapturing = false;
  bool ookCaptureComplete = false;
  bool ookCaptureOverflow = false;
  bool rawPulseStartHigh = true;
  uint16_t rawPulseCount = 0;
  uint16_t captureDurationMs = 0;
  uint16_t rawPulseDurationsUs[kSubGhzRawMaximumDurations]{};
  bool ownerHeld = false;
  char status[48] = "NOT PROBED";
};

Runtime gRuntime;
SubGhzAudioHandler gAudioHandler = nullptr;
uint8_t gAudioVolumePercent = 0;
volatile bool gAudioActive = false;
int8_t gAudioMirrorRadioIndex = -1;
volatile uint8_t gAudioMirrorInputPin = 0U;

void setReceiveAudio(bool active) {
  const bool requested = active && gAudioVolumePercent > 0U;
  if (requested == gAudioActive) return;
  gAudioActive = requested;
  if (gAudioHandler != nullptr) {
    gAudioHandler(gAudioActive, gAudioVolumePercent);
  }
}

void IRAM_ATTR rawAudioEdgeIsr(void*) {
  const bool enabled = gRuntime.running && gRuntime.liveAudioGate &&
      gAudioVolumePercent > 0U;
  gpio_set_level(
      static_cast<gpio_num_t>(BUZZER_PIN),
      enabled
          ? gpio_get_level(static_cast<gpio_num_t>(gAudioMirrorInputPin))
          : 0);
}

void syncRawAudioMirror() {
  int8_t desiredRadio = gRuntime.liveAudioRadioIndex;
  if (!gRuntime.running || gAudioVolumePercent == 0U ||
      desiredRadio < 0 || desiredRadio >= 2 ||
      !gRadios[desiredRadio].present || gAudioHandler == nullptr) {
    desiredRadio = -1;
  }

  if (desiredRadio != gAudioMirrorRadioIndex) {
    if (gAudioMirrorRadioIndex >= 0) {
      detachInterrupt(digitalPinToInterrupt(
          gRadios[gAudioMirrorRadioIndex].gdo0));
    }
    gpio_set_level(static_cast<gpio_num_t>(BUZZER_PIN), 0);
    gAudioMirrorRadioIndex = -1;
    gAudioActive = false;

    if (desiredRadio >= 0) {
      // Switch the buzzer into direct GPIO mode outside interrupt context.
      // GDO0 edges then mirror recovered data without starving either CPU.
      gAudioHandler(false, gAudioVolumePercent);
      gAudioMirrorInputPin = gRadios[desiredRadio].gdo0;
      attachInterruptArg(
          digitalPinToInterrupt(gAudioMirrorInputPin), rawAudioEdgeIsr,
          nullptr, CHANGE);
      gAudioMirrorRadioIndex = desiredRadio;
    }
  }

  if (gAudioMirrorRadioIndex >= 0) {
    gpio_set_level(
        static_cast<gpio_num_t>(BUZZER_PIN),
        gRuntime.liveAudioGate
            ? gpio_get_level(static_cast<gpio_num_t>(gAudioMirrorInputPin))
            : 0);
  }
}

bool transfer(const Radio& radio,
              const uint8_t* outgoing,
              uint8_t* incoming,
              size_t length,
              uint32_t clockHz = CC1101_SPI_HZ,
              uint16_t readyTimeoutUs = 1200U) {
  return nrf24bus::transferPeripheral(
      radio.bus, radio.cs, outgoing, incoming, length, clockHz,
      pdMS_TO_TICKS(80), readyTimeoutUs,
      gBootCcADiagnostics && radio.cs == CC1101_RADIO1_CS);
}

bool strobe(const Radio& radio, uint8_t command,
            uint32_t clockHz = CC1101_SPI_HZ) {
  const uint8_t outgoing[1] = {command};
  uint8_t incoming[1]{};
  return transfer(radio, outgoing, incoming, sizeof(outgoing), clockHz);
}

bool writeRegister(const Radio& radio, uint8_t address, uint8_t value,
                   uint32_t clockHz = CC1101_SPI_HZ) {
  const uint8_t outgoing[2] = {
      static_cast<uint8_t>(address & 0x3FU), value};
  return transfer(radio, outgoing, nullptr, sizeof(outgoing), clockHz);
}

bool writeBurst(const Radio& radio,
                uint8_t address,
                const uint8_t* values,
                size_t count) {
  if (values == nullptr || count == 0U || count > 16U) return false;
  uint8_t outgoing[17]{};
  outgoing[0] = static_cast<uint8_t>((address & 0x3FU) | kWriteBurst);
  std::memcpy(outgoing + 1, values, count);
  return transfer(radio, outgoing, nullptr, count + 1U);
}

bool readRegister(const Radio& radio,
                  uint8_t address,
                  uint8_t& value,
                  bool statusRegister = false,
                  uint32_t clockHz = CC1101_SPI_HZ) {
  const uint8_t outgoing[2] = {
      static_cast<uint8_t>((address & 0x3FU) |
                           (statusRegister ? kReadBurst : kReadSingle)),
      0xFFU};
  uint8_t incoming[2]{};
  if (!transfer(radio, outgoing, incoming, sizeof(outgoing), clockHz)) {
    return false;
  }
  value = incoming[1];
  return true;
}

bool resetRadio(Radio& radio) {
  if (sharedSpiMutex == nullptr ||
      xSemaphoreTake(sharedSpiMutex, pdMS_TO_TICKS(80)) != pdTRUE) {
    return false;
  }
  pinMode(radio.cs, OUTPUT);
  sharedspi::deselectAll();
  delayMicroseconds(50);
  if (gBootCcADiagnostics && radio.cs == CC1101_RADIO1_CS) {
    Serial.printf("[SPI-DIAG] CS GPIO%u -> LOW\n",
                  static_cast<unsigned>(radio.cs));
  }
  sharedspi::selectOnly(radio.cs);
  delayMicroseconds(15);
  sharedspi::release(radio.cs);
  if (gBootCcADiagnostics && radio.cs == CC1101_RADIO1_CS) {
    Serial.printf("[SPI-DIAG] CS GPIO%u -> HIGH\n",
                  static_cast<unsigned>(radio.cs));
  }
  delayMicroseconds(50);
  xSemaphoreGive(sharedSpiMutex);
  return strobe(radio, kStrobeSres, CC1101_PROBE_SPI_HZ);
}

void useGdoInputs() {
  for (const Radio& radio : gRadios) {
    pinMode(radio.gdo0, INPUT_PULLDOWN);
  }
}

void restoreNrfCeOutputs() {
  // Only reclaim these shared lines after every detected CC1101 has placed
  // GDO0 in high impedance.
  nrf24bus::setCe(nrf24bus::RadioId::RadioA, false);
  nrf24bus::setCe(nrf24bus::RadioId::RadioB, false);
}

bool parkGdo(const Radio& radio) {
  return writeRegister(radio, kRegIocfg0, kGdoHighImpedance);
}

bool probeRadio(Radio& radio) {
  radio.present = false;
  if (!resetRadio(radio)) return false;
  delay(2);

  uint8_t part = 0xFFU;
  uint8_t version = 0xFFU;
  const bool partOk =
      readRegister(radio, kRegPartnum, part, true, CC1101_PROBE_SPI_HZ);
  const bool versionOk =
      readRegister(radio, kRegVersion, version, true, CC1101_PROBE_SPI_HZ);
  const bool misoParkWritten = writeRegister(
      radio, kRegIocfg1, 0x2EU, CC1101_PROBE_SPI_HZ);
  uint8_t iocfg1 = 0xFFU;
  const bool misoParkVerified = readRegister(
      radio, kRegIocfg1, iocfg1, false, CC1101_PROBE_SPI_HZ);
  radio.present =
      partOk && versionOk && part == 0x00U &&
      version != 0x00U && version != 0xFFU && misoParkWritten &&
      misoParkVerified && iocfg1 == 0x2EU;
  const bool parked = parkGdo(radio);
  if (!parked) radio.present = false;

  Serial.printf("[SUB-GHZ] CC-%c probe // PART=0x%02X VER=0x%02X "
                "IOCFG1=0x%02X // %s\n",
                radio.label,
                static_cast<unsigned>(part),
                static_cast<unsigned>(version),
                static_cast<unsigned>(iocfg1),
                radio.present ? "READY" : "MISSING");
  return radio.present;
}

bool probeRadioWithRetries(Radio& radio) {
  for (uint8_t attempt = 0; attempt < 3U; ++attempt) {
    if (probeRadio(radio)) return true;
    if (attempt + 1U < 3U) delay(4U);
  }
  return false;
}

bool configureRadio(Radio& radio) {
  if (!radio.present) return false;
  pinMode(radio.cs, OUTPUT);
  digitalWrite(radio.cs, HIGH);

  struct RegisterValue {
    uint8_t address;
    uint8_t value;
  };

  // Receive-only asynchronous configuration derived from the CC1101
  // datasheet's 26 MHz SmartRF baseline. No TX FIFO or transmit strobe is used.
  static constexpr RegisterValue kReceiveConfig[] = {
      {0x00, 0x2E}, {0x02, 0x2E}, {0x03, 0x47},
      {0x04, 0xD3}, {0x05, 0x91}, {0x06, 0xFF},
      {0x07, 0x04}, {0x08, 0x32}, {0x0B, 0x06},
      {0x10, 0xCA}, {0x11, 0x83}, {0x12, 0x30},
      {0x13, 0x22}, {0x14, 0xF8}, {0x15, 0x15},
      {0x16, 0x07}, {0x17, 0x30}, {0x18, kNoAutomaticCalibration},
      {0x19, 0x16}, {0x1A, 0x6C}, {0x1B, 0x43},
      {0x1C, 0x40}, {0x1D, 0x91}, {0x21, 0x56},
      {0x22, 0x10}, {0x23, 0xE9}, {0x24, 0x2A},
      {0x25, 0x00}, {0x26, 0x1F}, {0x2C, 0x81},
      {0x2D, 0x35}, {0x2E, 0x09},
  };

  if (!strobe(radio, kStrobeSidle)) return false;
  for (const RegisterValue& item : kReceiveConfig) {
    if (!writeRegister(radio, item.address, item.value)) return false;
  }
  return true;
}

bool writeFrequency(const Radio& radio, uint32_t frequencyKhz) {
  if (!radio.present) return false;
  const uint32_t frequencyWord = static_cast<uint32_t>(
      (static_cast<uint64_t>(frequencyKhz) * 1000ULL * 65536ULL +
       kCrystalHz / 2U) /
      kCrystalHz);
  const uint8_t bytes[3] = {
      static_cast<uint8_t>((frequencyWord >> 16U) & 0xFFU),
      static_cast<uint8_t>((frequencyWord >> 8U) & 0xFFU),
      static_cast<uint8_t>(frequencyWord & 0xFFU),
  };

  return writeBurst(radio, 0x0DU, bytes, sizeof(bytes));
}

bool prepareTune(const Radio& radio, uint32_t frequencyKhz) {
  return radio.present &&
         strobe(radio, kStrobeSidle) &&
         writeFrequency(radio, frequencyKhz) &&
         strobe(radio, kStrobeScal);
}

bool finishTune(const Radio& radio) {
  if (!radio.present) return false;
  return strobe(radio, kStrobeSrx);
}

bool tuneRadio(const Radio& radio, uint32_t frequencyKhz) {
  if (!prepareTune(radio, frequencyKhz)) return false;
  delayMicroseconds(760);
  if (!finishTune(radio)) return false;
  delayMicroseconds(300);
  return true;
}

int16_t rawRssiToDbm(uint8_t raw) {
  const int16_t signedRaw =
      raw >= 128U ? static_cast<int16_t>(raw) - 256
                  : static_cast<int16_t>(raw);
  return static_cast<int16_t>(signedRaw / 2 - 74);
}

uint8_t dbmToIntensity(int16_t dbm) {
  const int16_t bounded = std::max<int16_t>(-112, std::min<int16_t>(-30, dbm));
  return static_cast<uint8_t>(
      static_cast<int32_t>(bounded + 112) * 255 / 82);
}

bool readCurrentRssi(const Radio& radio, int16_t& dbm) {
  uint8_t raw = 0U;
  if (!readRegister(radio, kRegRssi, raw, true)) return false;
  dbm = rawRssiToDbm(raw);
  return true;
}

bool setReceiveBandwidth(const Radio& radio, uint8_t mdmcfg4) {
  return radio.present && writeRegister(radio, kRegMdmcfg4, mdmcfg4);
}

void setReceiveBandwidth(uint8_t mdmcfg4) {
  for (const Radio& radio : gRadios) {
    if (radio.present) setReceiveBandwidth(radio, mdmcfg4);
  }
}

bool applyModulationPreset(const Radio& radio) {
  if (!radio.present) return false;
  const ModulationPreset& preset =
      kModulationPresets[gRuntime.modulationIndex %
                         kSubGhzModulationCount];
  return strobe(radio, kStrobeSidle) &&
         writeRegister(radio, 0x03U, preset.fifoThreshold) &&
         writeRegister(radio, 0x08U, 0x32U) &&
         writeRegister(radio, 0x10U, preset.mdmcfg4) &&
         writeRegister(radio, 0x11U, preset.mdmcfg3) &&
         writeRegister(radio, 0x12U, preset.mdmcfg2) &&
         writeRegister(radio, 0x15U, preset.deviation) &&
         writeRegister(radio, 0x19U, preset.foccfg) &&
         writeRegister(radio, 0x1BU, preset.agc2) &&
         writeRegister(radio, 0x1CU, preset.agc1) &&
         writeRegister(radio, 0x1DU, preset.agc0) &&
         writeRegister(radio, 0x21U, preset.frend1) &&
         writeRegister(radio, kRegMcsm0, kNoAutomaticCalibration) &&
         writeRegister(radio, kRegIocfg0, kGdoSerialData);
}

void pumpRawOokAudio(const Radio* listener,
                     bool squelchOpen,
                     uint32_t durationUs) {
  const uint32_t startedAt = micros();
  if (listener == nullptr || !listener->present || !squelchOpen) {
    setReceiveAudio(false);
    delayMicroseconds(durationUs);
    return;
  }

  // The CC1101 asynchronous serial output is sampled fast enough to preserve
  // common Sub-GHz symbol widths. The piezo remains a fixed audio carrier,
  // while the selected modem's recovered baseband gates it like Flipper's
  // asynchronous raw receiver sound.
  do {
    setReceiveAudio(digitalRead(listener->gdo0) == HIGH);
    delayMicroseconds(12);
  } while (static_cast<uint32_t>(micros() - startedAt) < durationUs);
}

bool sampleRssi(const Radio& radio, uint32_t frequencyKhz, int16_t& dbm) {
  if (!tuneRadio(radio, frequencyKhz)) return false;
  return readCurrentRssi(radio, dbm);
}

bool sampleDualRssi(uint32_t frequency1Khz,
                    uint32_t frequency2Khz,
                    int16_t& dbm1,
                    int16_t& dbm2) {
  dbm1 = -112;
  dbm2 = -112;
  if (!gRadios[0].present || !gRadios[1].present) return false;

  // Both receivers share SPI2, but each synthesizer runs independently after
  // its short, mutex-protected command. Start both calibrations, share the
  // settling delay, then place both in RX and share the RSSI-valid delay.
  const bool prepared1 = prepareTune(gRadios[0], frequency1Khz);
  const bool prepared2 = prepareTune(gRadios[1], frequency2Khz);
  if (!prepared1 || !prepared2) return false;
  delayMicroseconds(760);
  const bool rx1 = finishTune(gRadios[0]);
  const bool rx2 = finishTune(gRadios[1]);
  if (!rx1 || !rx2) return false;
  delayMicroseconds(300);

  uint8_t raw1 = 0U;
  uint8_t raw2 = 0U;
  const bool read1 = readRegister(gRadios[0], kRegRssi, raw1, true);
  const bool read2 = readRegister(gRadios[1], kRegRssi, raw2, true);
  if (read1) dbm1 = rawRssiToDbm(raw1);
  if (read2) dbm2 = rawRssiToDbm(raw2);
  return read1 || read2;
}

uint32_t binFrequency(uint32_t startKhz,
                      uint32_t stopKhz,
                      uint8_t bin,
                      uint8_t count = kSubGhzSpectrumBinCount) {
  if (count <= 1U) return startKhz;
  return startKhz +
      static_cast<uint32_t>(
          (static_cast<uint64_t>(stopKhz - startKhz) * bin) /
          (count - 1U));
}

void invalidateAnalyzerCalibration() {
  for (FastHopCalibration& calibration : gRuntime.analyzerCalibration) {
    calibration = FastHopCalibration{};
  }
  gRuntime.analyzerCalibrationStartKhz = 0U;
  gRuntime.analyzerCalibrationStopKhz = 0U;
  gRuntime.analyzerScannerIndex = -1;
}

bool readFastHopCalibration(const Radio& radio,
                            FastHopCalibration& calibration) {
  return readRegister(radio, kRegFscal3, calibration.fscal3) &&
         readRegister(radio, kRegFscal3 + 1U, calibration.fscal2) &&
         readRegister(radio, kRegFscal3 + 2U, calibration.fscal1);
}

void refreshAnalyzerAudioGate(const Radio& listener) {
  int16_t dbm = -112;
  if (!readCurrentRssi(listener, dbm)) {
    gRuntime.analyzerAudioGate = false;
    return;
  }
  gRuntime.analyzerAudioDbm = dbm;
  if (dbm < gRuntime.analyzerAudioThresholdDbm - 2) {
    gRuntime.analyzerAudioNoiseDbm = static_cast<int16_t>(
        (static_cast<int32_t>(gRuntime.analyzerAudioNoiseDbm) * 15 + dbm) /
        16);
    gRuntime.analyzerAudioThresholdDbm =
        static_cast<int16_t>(std::max<int16_t>(
            -95, std::min<int16_t>(
                     -45, gRuntime.analyzerAudioNoiseDbm + 11)));
  }
  const uint32_t peakSeparationKhz =
      gRuntime.peakKhz > gRuntime.analyzerListenerKhz
          ? gRuntime.peakKhz - gRuntime.analyzerListenerKhz
          : gRuntime.analyzerListenerKhz - gRuntime.peakKhz;
  const bool confirmedAtListener =
      gRuntime.signalDetected && peakSeparationKhz <= 450U;
  const bool open = confirmedAtListener &&
      dbm >= gRuntime.analyzerAudioThresholdDbm;
  if (open) {
    gRuntime.analyzerAudioGateHoldUntilMs = millis() + 1200U;
  }
  gRuntime.analyzerAudioGate = open ||
      static_cast<int32_t>(gRuntime.analyzerAudioGateHoldUntilMs - millis()) > 0;
  gRuntime.liveAudioGate = gRuntime.analyzerAudioGate;
}

bool prepareAnalyzerRadios(uint32_t startKhz,
                           uint32_t stopKhz,
                           uint32_t listenerKhz,
                           uint8_t scannerBandwidth,
                           bool enableListener = true) {
  const int8_t scannerIndex = gRadios[0].present ? 0 : 1;
  const int8_t listenerIndex = enableListener &&
          gRadios[0].present && gRadios[1].present
      ? 1 : -1;
  if (scannerIndex < 0) return false;

  Radio& scanner = gRadios[scannerIndex];
  if (gRuntime.analyzerScannerIndex != scannerIndex ||
      gRuntime.analyzerCalibrationStartKhz != startKhz ||
      gRuntime.analyzerCalibrationStopKhz != stopKhz) {
    invalidateAnalyzerCalibration();
    gRuntime.analyzerScannerIndex = scannerIndex;
    gRuntime.analyzerCalibrationStartKhz = startKhz;
    gRuntime.analyzerCalibrationStopKhz = stopKhz;
  }
  setReceiveBandwidth(scanner, scannerBandwidth);
  writeRegister(scanner, kRegMcsm0, kNoAutomaticCalibration);
  parkGdo(scanner);

  if (listenerIndex < 0) {
    gRuntime.analyzerListenerIndex = -1;
    gRuntime.analyzerAudioGate = false;
    gRuntime.liveAudioRadioIndex = -1;
    gRuntime.liveAudioGate = false;
    return true;
  }

  Radio& listener = gRadios[listenerIndex];
  if (gRuntime.analyzerListenerIndex != listenerIndex ||
      gRuntime.analyzerListenerKhz != listenerKhz) {
    setReceiveAudio(false);
    if (!applyModulationPreset(listener) ||
        !tuneRadio(listener, listenerKhz)) {
      gRuntime.analyzerListenerIndex = -1;
      gRuntime.analyzerAudioGate = false;
      return true;
    }

    int16_t floorSamples[20]{};
    uint8_t validSamples = 0U;
    for (uint8_t sample = 0; sample < 20U; ++sample) {
      int16_t dbm = -112;
      if (readCurrentRssi(listener, dbm)) {
        floorSamples[validSamples++] = dbm;
      }
      delayMicroseconds(450);
    }
    if (validSamples > 0U) {
      std::sort(floorSamples, floorSamples + validSamples);
      gRuntime.analyzerAudioNoiseDbm =
          floorSamples[validSamples / 2U];
    }
    gRuntime.analyzerAudioThresholdDbm =
        static_cast<int16_t>(std::max<int16_t>(
            -95, std::min<int16_t>(
                     -45, gRuntime.analyzerAudioNoiseDbm + 11)));
    gRuntime.analyzerListenerIndex = listenerIndex;
    gRuntime.analyzerListenerKhz = listenerKhz;
  }
  gRuntime.liveAudioRadioIndex = listenerIndex;
  return true;
}

bool sampleAnalyzerBin(Radio& scanner,
                       const Radio* listener,
                       uint8_t bin,
                       uint32_t frequencyKhz,
                       int16_t& dbm) {
  FastHopCalibration& calibration =
      gRuntime.analyzerCalibration[bin];
  bool tuned = false;
  if (!calibration.valid) {
    tuned = prepareTune(scanner, frequencyKhz);
    if (tuned) {
      delayMicroseconds(760U);
      calibration.valid =
          readFastHopCalibration(scanner, calibration);
      tuned = calibration.valid && finishTune(scanner);
      if (tuned) {
        delayMicroseconds(300U);
      }
    }
  } else {
    const uint8_t savedCalibration[3] = {
        calibration.fscal3, calibration.fscal2, calibration.fscal1};
    tuned = strobe(scanner, kStrobeSidle) &&
            writeFrequency(scanner, frequencyKhz) &&
            writeBurst(scanner, kRegFscal3, savedCalibration,
                       sizeof(savedCalibration)) &&
            finishTune(scanner);
    if (tuned) {
      // TI specifies approximately 75 us PLL turn-on after cached FSCAL is
      // restored. The longer interval below also lets the RSSI filter settle.
      delayMicroseconds(260U);
    }
  }
  if (!tuned) {
    dbm = -112;
    return false;
  }

  int32_t sum = 0;
  uint8_t valid = 0U;
  for (uint8_t sample = 0; sample < 3U; ++sample) {
    int16_t measured = -112;
    if (readCurrentRssi(scanner, measured)) {
      sum += measured;
      ++valid;
    }
    if (sample + 1U < 3U) {
      delayMicroseconds(42U);
    }
  }
  dbm = valid > 0U ? static_cast<int16_t>(sum / valid) : -112;
  return valid > 0U;
}

void findSpectrumStats() {
  int16_t levels[kSubGhzSpectrumBinCount]{};
  for (uint8_t index = 0; index < kSubGhzSpectrumBinCount; ++index) {
    levels[index] = static_cast<int16_t>(
        -112 + static_cast<int32_t>(gRuntime.rawSpectrum[index]) * 82 / 255);
  }
  std::sort(levels, levels + kSubGhzSpectrumBinCount);
  // Use the middle third of the sweep as the noise estimate. The previous
  // lower-quartile estimate sat well below the real floor and promoted normal
  // receiver variation into a false carrier.
  int32_t floorSum = 0;
  constexpr uint8_t kFloorStart = kSubGhzSpectrumBinCount / 3U;
  constexpr uint8_t kFloorStop = kSubGhzSpectrumBinCount * 2U / 3U;
  constexpr uint8_t kFloorSamples = kFloorStop - kFloorStart;
  for (uint8_t index = kFloorStart; index < kFloorStop; ++index) {
    floorSum += levels[index];
  }
  gRuntime.noiseDbm =
      static_cast<int16_t>(floorSum / static_cast<int32_t>(kFloorSamples));
  gRuntime.thresholdDbm = static_cast<int16_t>(
      std::max<int16_t>(
          -100, std::min<int16_t>(-40, gRuntime.noiseDbm + 11)));

  uint8_t candidates[kSubGhzSpectrumBinCount]{};
  for (uint8_t index = 0; index < kSubGhzSpectrumBinCount; ++index) {
    candidates[index] = index;
  }
  std::sort(candidates, candidates + kSubGhzSpectrumBinCount,
            [](uint8_t left, uint8_t right) {
              return gRuntime.rawSpectrum[left] >
                     gRuntime.rawSpectrum[right];
            });

  uint8_t written = 0;
  for (uint8_t candidateIndex = 0;
       candidateIndex < kSubGhzSpectrumBinCount &&
       written < kSubGhzPeakCount;
       ++candidateIndex) {
    const uint8_t candidate = candidates[candidateIndex];
    bool separated = true;
    for (uint8_t existing = 0; existing < written; ++existing) {
      if (std::abs(static_cast<int16_t>(candidate) -
                   static_cast<int16_t>(gRuntime.peakBins[existing])) < 5) {
        separated = false;
        break;
      }
    }
    if (separated) gRuntime.peakBins[written++] = candidate;
  }
  while (written < kSubGhzPeakCount) {
    gRuntime.peakBins[written++] = candidates[0];
  }

  const uint8_t peakBin = gRuntime.peakBins[0];
  gRuntime.peakDbm = static_cast<int16_t>(
      -112 + static_cast<int32_t>(gRuntime.rawSpectrum[peakBin]) * 82 / 255);
  gRuntime.peakKhz =
      binFrequency(gRuntime.startKhz, gRuntime.stopKhz, peakBin);

  uint8_t supportingBins = 0U;
  const uint8_t firstSupportBin =
      peakBin > 4U ? static_cast<uint8_t>(peakBin - 4U) : 0U;
  const uint8_t lastSupportBin = std::min<uint8_t>(
      kSubGhzSpectrumBinCount - 1U,
      static_cast<uint8_t>(peakBin + 4U));
  for (uint8_t bin = firstSupportBin; bin <= lastSupportBin; ++bin) {
    const int16_t dbm = static_cast<int16_t>(
        -112 + static_cast<int32_t>(gRuntime.rawSpectrum[bin]) * 82 / 255);
    if (dbm >= gRuntime.thresholdDbm &&
        dbm >= gRuntime.peakDbm - 8) {
      ++supportingBins;
    }
  }

  const int16_t peakProminenceDb =
      static_cast<int16_t>(gRuntime.peakDbm - gRuntime.noiseDbm);
  // A clean CW or narrow-band carrier can legitimately occupy one raw FFT-like
  // sweep bin. Requiring two bins made a steady carrier qualify only when a
  // tuning edge happened to smear it into its neighbor, producing blips.
  const bool qualified =
      gRuntime.peakDbm >= gRuntime.thresholdDbm &&
      ((supportingBins >= 2U && peakProminenceDb >= 10) ||
       (supportingBins >= 1U && peakProminenceDb >= 14));
  const uint32_t binWidthKhz =
      std::max<uint32_t>(
          1U, (gRuntime.stopKhz - gRuntime.startKhz) /
                  (kSubGhzSpectrumBinCount - 1U));
  const bool wasDetected = gRuntime.signalDetected;
  if (qualified) {
    const uint32_t separation =
        gRuntime.candidatePeakKhz > gRuntime.peakKhz
            ? gRuntime.candidatePeakKhz - gRuntime.peakKhz
            : gRuntime.peakKhz - gRuntime.candidatePeakKhz;
    gRuntime.detectionConfidence =
        gRuntime.candidatePeakKhz != 0U &&
                separation <= binWidthKhz * 3U
            ? std::min<uint8_t>(
                  5U,
                  static_cast<uint8_t>(
                      gRuntime.detectionConfidence + 1U))
            : 1U;
    gRuntime.candidatePeakKhz = gRuntime.peakKhz;
    gRuntime.consecutiveUnqualified = 0;
  } else {
    // Decay confidence instead of hard reset
    if (gRuntime.detectionConfidence > 0) {
      gRuntime.detectionConfidence--;
    }
    // Preserve candidatePeakKhz to allow re-qualification
    gRuntime.consecutiveUnqualified++;
  }
  const bool confirmedNow =
      qualified &&
      (gRuntime.detectionConfidence >= 2U ||
       gRuntime.peakDbm >= -65);
  // Hold a confirmed signal through up to three missed sweeps. The previous
  // expression still required `qualified` on every row, so its intended
  // hysteresis never actually took effect.
  gRuntime.signalDetected = confirmedNow ||
      (wasDetected && gRuntime.consecutiveUnqualified < 4U);
}

void normalizeSpectrumForDisplay(bool smooth) {
  const int16_t peakDeltaDb =
      std::max<int16_t>(0, gRuntime.peakDbm - gRuntime.noiseDbm);
  const int16_t usefulSpanDb = std::max<int16_t>(1, peakDeltaDb - 2);
  // Render real per-bin energy independently of the two-sweep UI confidence
  // flag. This keeps a constant narrow carrier visible from its first sweep
  // while low-prominence receiver noise remains a dim SDR floor.
  const bool spectralEnergyPresent = peakDeltaDb >= 7;
  uint8_t instantaneous[kSubGhzSpectrumBinCount]{};
  for (uint8_t bin = 0; bin < kSubGhzSpectrumBinCount; ++bin) {
    const int16_t dbm = static_cast<int16_t>(
        -112 + static_cast<int32_t>(gRuntime.rawSpectrum[bin]) * 82 / 255);
    const int16_t deltaDb = std::max<int16_t>(0, dbm - gRuntime.noiseDbm);
    uint8_t visual = 0U;
    if (spectralEnergyPresent) {
      visual = deltaDb <= 2
          ? 0U
          : static_cast<uint8_t>(std::min<int32_t>(
                255, static_cast<int32_t>(deltaDb - 2) * 255 /
                         usefulSpanDb));
    } else {
      // Quiet rows retain a faint SDR noise texture without turning the
      // complete waterfall blue.
      visual = static_cast<uint8_t>(
          std::min<int16_t>(24, deltaDb * 4));
    }
    instantaneous[bin] = visual;
  }

  // Five-tap frequency-domain filtering removes one-pixel comb artifacts
  // while preserving the center and shoulders of a real narrow-band peak.
  uint8_t filtered[kSubGhzSpectrumBinCount]{};
  uint8_t filteredPeak = 0U;
  for (uint8_t bin = 0; bin < kSubGhzSpectrumBinCount; ++bin) {
    const uint8_t b0 = bin > 1U ? static_cast<uint8_t>(bin - 2U) : 0U;
    const uint8_t b1 = bin > 0U ? static_cast<uint8_t>(bin - 1U) : 0U;
    const uint8_t b3 = std::min<uint8_t>(
        kSubGhzSpectrumBinCount - 1U, static_cast<uint8_t>(bin + 1U));
    const uint8_t b4 = std::min<uint8_t>(
        kSubGhzSpectrumBinCount - 1U, static_cast<uint8_t>(bin + 2U));
    filtered[bin] = static_cast<uint8_t>(
        (static_cast<uint16_t>(instantaneous[b0]) +
         static_cast<uint16_t>(instantaneous[b1]) * 2U +
         static_cast<uint16_t>(instantaneous[bin]) * 3U +
         static_cast<uint16_t>(instantaneous[b3]) * 2U +
         static_cast<uint16_t>(instantaneous[b4]) + 4U) /
        9U);
    filteredPeak = std::max<uint8_t>(filteredPeak, filtered[bin]);
  }

  uint8_t scaled[kSubGhzSpectrumBinCount]{};
  for (uint8_t bin = 0; bin < kSubGhzSpectrumBinCount; ++bin) {
    scaled[bin] = filtered[bin];
    if (spectralEnergyPresent && filteredPeak > 0U) {
      scaled[bin] = static_cast<uint8_t>(
          std::min<uint16_t>(
              255U,
              static_cast<uint16_t>(filtered[bin]) * 255U /
                  filteredPeak));
    }
  }

  for (uint8_t bin = 0; bin < kSubGhzSpectrumBinCount; ++bin) {
    uint8_t target = scaled[bin];
    if (spectralEnergyPresent) {
      // Real SDR displays spread a narrow carrier across the resolution
      // filter. Preserve a white core with hot red shoulders instead of a
      // single isolated white pixel.
      if (bin > 0U) {
        target = std::max<uint8_t>(
            target,
            static_cast<uint8_t>(
                static_cast<uint16_t>(scaled[bin - 1U]) * 220U / 255U));
      }
      if (bin + 1U < kSubGhzSpectrumBinCount) {
        target = std::max<uint8_t>(
            target,
            static_cast<uint8_t>(
                static_cast<uint16_t>(scaled[bin + 1U]) * 220U / 255U));
      }
      if (bin > 1U) {
        target = std::max<uint8_t>(
            target,
            static_cast<uint8_t>(
                static_cast<uint16_t>(scaled[bin - 2U]) * 138U / 255U));
      }
      if (bin + 2U < kSubGhzSpectrumBinCount) {
        target = std::max<uint8_t>(
            target,
            static_cast<uint8_t>(
                static_cast<uint16_t>(scaled[bin + 2U]) * 138U / 255U));
      }
    }

    if (!smooth) {
      gRuntime.waterfallSpectrum[bin] = target;
      gRuntime.spectrum[bin] = target;
      continue;
    }

    // A short release tail makes a burst occupy several waterfall rows
    // instead of alternating between a bright line and a completely empty
    // row. Attack remains immediate, so the peak location does not lag.
    const uint8_t previousWaterfall = gRuntime.waterfallSpectrum[bin];
    const uint8_t releasedWaterfall =
        previousWaterfall > 30U
            ? static_cast<uint8_t>(previousWaterfall - 30U)
            : 0U;
    gRuntime.waterfallSpectrum[bin] =
        std::max<uint8_t>(target, releasedWaterfall);

    const uint8_t previousTrace = gRuntime.spectrum[bin];
    if (target >= previousTrace) {
      gRuntime.spectrum[bin] = static_cast<uint8_t>(
          (static_cast<uint16_t>(previousTrace) +
           static_cast<uint16_t>(target) * 3U + 2U) /
          4U);
    } else {
      const uint8_t release = static_cast<uint8_t>(
          std::max<uint16_t>(
              1U, static_cast<uint16_t>(previousTrace - target) / 7U));
      gRuntime.spectrum[bin] =
          previousTrace > release
              ? static_cast<uint8_t>(previousTrace - release)
              : 0U;
    }
  }
}

void sweepRange(uint32_t startKhz, uint32_t stopKhz, bool smooth) {
  gRuntime.startKhz = startKhz;
  gRuntime.stopKhz = stopKhz;
  const bool dual = gRadios[0].present && gRadios[1].present;
  const uint8_t firstPresent = gRadios[0].present ? 0U : 1U;

  for (uint8_t bin = 0; bin < kSubGhzSpectrumBinCount;
       bin = static_cast<uint8_t>(bin + (dual ? 2U : 1U))) {
    int16_t measured[2] = {-112, -112};
    if (dual && bin + 1U < kSubGhzSpectrumBinCount) {
      sampleDualRssi(
          binFrequency(startKhz, stopKhz, bin),
          binFrequency(startKhz, stopKhz, static_cast<uint8_t>(bin + 1U)),
          measured[0], measured[1]);
    } else {
      const uint8_t radioIndex = dual ? 0U : firstPresent;
      sampleRssi(gRadios[radioIndex],
                 binFrequency(startKhz, stopKhz, bin),
                 measured[0]);
    }

    const uint8_t valuesThisPass =
        dual && bin + 1U < kSubGhzSpectrumBinCount ? 2U : 1U;
    for (uint8_t offset = 0; offset < valuesThisPass; ++offset) {
      const uint8_t targetBin = static_cast<uint8_t>(bin + offset);
      const uint8_t intensity = dbmToIntensity(measured[offset]);
      gRuntime.rawSpectrum[targetBin] = intensity;
    }
  }

  findSpectrumStats();
  normalizeSpectrumForDisplay(smooth);
  ++gRuntime.sweepSequence;
  ++gRuntime.sweepCount;
}

void sweepAnalyzerRange(uint32_t startKhz,
                        uint32_t stopKhz,
                        uint32_t listenerKhz,
                        uint8_t scannerBandwidth,
                        bool enableListener = true) {
  gRuntime.startKhz = startKhz;
  gRuntime.stopKhz = stopKhz;
  if (!prepareAnalyzerRadios(
          startKhz, stopKhz, listenerKhz, scannerBandwidth,
          enableListener)) {
    return;
  }

  Radio& scanner = gRadios[gRuntime.analyzerScannerIndex];
  const Radio* listener = gRuntime.analyzerListenerIndex >= 0
      ? &gRadios[gRuntime.analyzerListenerIndex]
      : nullptr;
  const uint32_t binWidthKhz = std::max<uint32_t>(
      1U, (stopKhz - startKhz) / (kSubGhzSpectrumBinCount - 1U));
  for (uint8_t bin = 0; bin < kSubGhzSpectrumBinCount; ++bin) {
    const uint32_t frequencyKhz =
        binFrequency(startKhz, stopKhz, bin);
    const uint32_t listenerSeparationKhz =
        frequencyKhz > listenerKhz
            ? frequencyKhz - listenerKhz
            : listenerKhz - frequencyKhz;
    const bool insideListenerLeakWindow =
        listener != nullptr && listenerSeparationKhz <= 350U;
    int16_t dbm = -112;
    if (insideListenerLeakWindow) {
      // Do not stop the listener: that was the audible cut at every sweep.
      // The nearby scanner sees the other CC1101's local oscillator, so use
      // the listener's own RSSI only for the center resolution bin and fill
      // the rest of the leak window with its learned floor.
      if (listenerSeparationKhz <= binWidthKhz / 2U) {
        // The listener was sampled while the scanner was parked at the far
        // edge. Reuse that clean reading here; reading it while both PLLs are
        // near one another measures receiver-to-receiver leakage.
        if (gRuntime.analyzerAudioDbm >=
            gRuntime.analyzerAudioThresholdDbm) {
          dbm = gRuntime.analyzerAudioDbm;
        } else {
          // A parked listener always has a center-bin receiver baseline. Only
          // a squelch-qualified reading is a real spectrum signal.
          dbm = std::min<int16_t>(gRuntime.analyzerAudioNoiseDbm,
                                  gRuntime.noiseDbm);
        }
      } else {
        dbm = std::min<int16_t>(
            -100, std::min<int16_t>(gRuntime.analyzerAudioNoiseDbm,
                                    gRuntime.noiseDbm));
      }
      delayMicroseconds(120U);
    } else {
      sampleAnalyzerBin(scanner, listener, bin, frequencyKhz, dbm);
    }
    gRuntime.rawSpectrum[bin] = dbmToIntensity(dbm);
  }

  findSpectrumStats();
  normalizeSpectrumForDisplay(true);
  if (listener != nullptr) refreshAnalyzerAudioGate(*listener);
  ++gRuntime.sweepSequence;
  ++gRuntime.sweepCount;
}

void updateRate() {
  const uint32_t now = millis();
  const uint32_t elapsed = now - gRuntime.lastRateAt;
  if (elapsed < 750U) return;
  const uint32_t sweeps = gRuntime.sweepCount - gRuntime.rateSweepBase;
  gRuntime.sweepsPerSecondX10 = elapsed > 0U
      ? static_cast<uint16_t>(
            std::min<uint32_t>(999U, sweeps * 10000UL / elapsed))
      : 0U;
  gRuntime.lastRateAt = now;
  gRuntime.rateSweepBase = gRuntime.sweepCount;
}

void updateSweepReceiveAudio() {
  setReceiveAudio(gRuntime.signalDetected);
}

void runSpectrum() {
  const Band& band = kBands[gRuntime.bandIndex];
  gRuntime.centerKhz = band.centerKhz;
  const uint32_t halfSpanKhz = gRuntime.bandIndex < 2U ? 1200UL : 3000UL;
  const uint32_t startKhz = std::max<uint32_t>(
      band.startKhz, band.centerKhz - halfSpanKhz);
  const uint32_t stopKhz = std::min<uint32_t>(
      band.stopKhz, band.centerKhz + halfSpanKhz);
  sweepAnalyzerRange(
      startKhz, stopKhz, band.centerKhz, kRxBandwidthNarrow);
  std::snprintf(gRuntime.status, sizeof(gRuntime.status),
                gRuntime.analyzerListenerIndex >= 0
                    ? "%s // %s AUDIO CC-B"
                    : "%s // %s SINGLE RADIO",
                band.name,
                kModulationPresets[gRuntime.modulationIndex].name);
}

void runSignalHunter() {
  if (gRuntime.locked) {
    const Band& band = kBands[gRuntime.bandIndex];
    // Locked mode: narrow ±200 kHz window with high dwell time
    const uint32_t halfSpanKhz = 300UL;
    const uint32_t start = std::max<uint32_t>(
        band.startKhz, gRuntime.lockedCenterKhz - halfSpanKhz);
    const uint32_t stop = std::min<uint32_t>(
        band.stopKhz, gRuntime.lockedCenterKhz + halfSpanKhz);
    sweepAnalyzerRange(
        start, stop, gRuntime.lockedCenterKhz, kRxBandwidthNarrow);
    const uint32_t separation = gRuntime.peakKhz > gRuntime.lockedCenterKhz
        ? gRuntime.peakKhz - gRuntime.lockedCenterKhz
        : gRuntime.lockedCenterKhz - gRuntime.peakKhz;
    if (gRuntime.signalDetected && separation <= 350U) {
      gRuntime.consecutiveUnlocked = 0U;
      gRuntime.lockedLastSeenAtMs = millis();
      gRuntime.lockedCenterKhz = static_cast<uint32_t>(
          (static_cast<uint64_t>(gRuntime.lockedCenterKhz) * 3U +
           gRuntime.peakKhz) / 4U);
    } else {
      ++gRuntime.consecutiveUnlocked;
    }
    if (!gRuntime.signalDetected &&
        millis() - gRuntime.lockedLastSeenAtMs >= 4000U) {
      gRuntime.locked = false;
      gRuntime.lockedCenterKhz = 0U;
      gRuntime.consecutiveUnlocked = 0U;
      gRuntime.hunterBandDwell = 0U;
      gRuntime.detectionConfidence = 0U;
      gRuntime.candidatePeakKhz = 0U;
      invalidateAnalyzerCalibration();
    }
    gRuntime.centerKhz = gRuntime.lockedCenterKhz;

    std::snprintf(gRuntime.status, sizeof(gRuntime.status),
                  "LOCK %lu.%03lu MHZ",
                  static_cast<unsigned long>(gRuntime.lockedCenterKhz / 1000UL),
                  static_cast<unsigned long>(gRuntime.lockedCenterKhz % 1000UL));
  } else {
    // Scanning mode: full ±1.2/3 MHz sweep
    const Band& band = kBands[gRuntime.bandIndex];
    gRuntime.hunterBandIndex = gRuntime.bandIndex;
    sweepAnalyzerRange(
        band.startKhz, band.stopKhz, band.centerKhz,
        kRxBandwidthAm650, false);
    gRuntime.centerKhz = gRuntime.peakKhz;
    if (gRuntime.signalDetected) {
      gRuntime.locked = true;
      gRuntime.lockedCenterKhz = gRuntime.peakKhz;
      gRuntime.lockedLastSeenAtMs = millis();
      gRuntime.consecutiveUnlocked = 0U;
      gRuntime.hunterBandDwell = 0U;
      invalidateAnalyzerCalibration();
      std::snprintf(gRuntime.status, sizeof(gRuntime.status),
                    "FOUND %lu.%03lu MHZ",
                    static_cast<unsigned long>(gRuntime.peakKhz / 1000UL),
                    static_cast<unsigned long>(gRuntime.peakKhz % 1000UL));
    } else {
      std::snprintf(gRuntime.status, sizeof(gRuntime.status),
                    "COARSE SCAN %s // PASS %u/2", band.name,
                    static_cast<unsigned>(gRuntime.hunterBandDwell + 1U));
      if (++gRuntime.hunterBandDwell >= 2U) {
        gRuntime.hunterBandDwell = 0U;
        gRuntime.detectionConfidence = 0U;
        gRuntime.candidatePeakKhz = 0U;
        gRuntime.consecutiveUnqualified = 0U;
      }
    }
  }
}

void captureEnvelope(bool countEvents) {
  const Band& band = kBands[gRuntime.bandIndex];
  gRuntime.startKhz = band.centerKhz;
  gRuntime.stopKhz = band.centerKhz;
  gRuntime.centerKhz = band.centerKhz;
  const uint8_t activeRadio = gRadios[0].present ? 0U : 1U;
  const bool receiverChanged =
      gRuntime.fixedReceiverIndex != static_cast<int8_t>(activeRadio) ||
      gRuntime.fixedReceiverKhz != band.centerKhz ||
      gRuntime.fixedReceiverModulation != gRuntime.modulationIndex;
  if (receiverChanged) {
    if (!applyModulationPreset(gRadios[activeRadio]) ||
        !tuneRadio(gRadios[activeRadio], band.centerKhz)) {
      return;
    }
    gRuntime.fixedReceiverIndex = static_cast<int8_t>(activeRadio);
    gRuntime.fixedReceiverKhz = band.centerKhz;
    gRuntime.fixedReceiverModulation = gRuntime.modulationIndex;

    int16_t floorSamples[24]{};
    uint8_t floorSampleCount = 0U;
    for (uint8_t sample = 0; sample < 24U; ++sample) {
      int16_t dbm = -112;
      if (readCurrentRssi(gRadios[activeRadio], dbm)) {
        floorSamples[floorSampleCount++] = dbm;
      }
      delayMicroseconds(350U);
    }
    if (floorSampleCount > 0U) {
      std::sort(floorSamples, floorSamples + floorSampleCount);
      gRuntime.noiseDbm = floorSamples[floorSampleCount / 2U];
    } else {
      gRuntime.noiseDbm = -112;
    }
    gRuntime.thresholdDbm = static_cast<int16_t>(
        std::max<int16_t>(
            -100, std::min<int16_t>(
                      -40, gRuntime.noiseDbm + 12)));
  }
  // Keep this receiver in RX continuously. Reapplying the preset and
  // recalibrating on every UI frame created the audible periodic dropout.
  gRuntime.liveAudioRadioIndex = activeRadio;

  int16_t peakDbm = -112;
  uint16_t activeSamples = 0;
  uint16_t longestRun = 0;
  uint16_t currentRun = 0;
  bool previousHigh = false;
  int16_t rssiSamples[kSubGhzScopeSampleCount]{};
  uint16_t validRssiSamples = 0U;

  for (uint16_t sample = 0; sample < kSubGhzScopeSampleCount; ++sample) {
    uint8_t raw = 0U;
    int16_t dbm = -112;
    if (readRegister(gRadios[activeRadio], kRegRssi, raw, true)) {
      dbm = rawRssiToDbm(raw);
      rssiSamples[validRssiSamples++] = dbm;
    }
    const uint8_t intensity = dbmToIntensity(dbm);
    const bool high = digitalRead(gRadios[activeRadio].gdo0) == HIGH;
    gRuntime.scope[sample] = countEvents
        ? static_cast<uint8_t>(high ? 255U : 0U)
        : intensity;
    peakDbm = std::max<int16_t>(peakDbm, dbm);
    if (high) {
      ++activeSamples;
      ++currentRun;
      longestRun = std::max<uint16_t>(longestRun, currentRun);
      if (countEvents && !previousHigh) ++gRuntime.detectedEvents;
    } else {
      currentRun = 0;
    }
    previousHigh = high;
    if (dbm >= gRuntime.thresholdDbm) {
      gRuntime.analyzerAudioGateHoldUntilMs = millis() + 900U;
    }
    gRuntime.liveAudioGate =
        static_cast<int32_t>(
            gRuntime.analyzerAudioGateHoldUntilMs - millis()) > 0;
    delayMicroseconds(260);
  }

  if (validRssiSamples > 0U) {
    std::sort(rssiSamples, rssiSamples + validRssiSamples);
    const int16_t observedFloor =
        rssiSamples[validRssiSamples / 4U];
    if (observedFloor < gRuntime.thresholdDbm - 3) {
      gRuntime.noiseDbm = static_cast<int16_t>(
          (static_cast<int32_t>(gRuntime.noiseDbm) * 7 +
           observedFloor) / 8);
    }
  }
  gRuntime.thresholdDbm = static_cast<int16_t>(
      std::max<int16_t>(
          -100,
          std::min<int16_t>(
              -40, gRuntime.noiseDbm + (countEvents ? 10 : 12))));
  gRuntime.peakDbm = peakDbm;
  gRuntime.peakKhz = band.centerKhz;
  gRuntime.signalDetected =
      peakDbm >= gRuntime.thresholdDbm &&
      peakDbm - gRuntime.noiseDbm >= 10;
  if (gRuntime.signalDetected) {
    gRuntime.analyzerAudioGateHoldUntilMs = millis() + 900U;
    gRuntime.liveAudioGate = true;
  }
  gRuntime.dutyPercent = static_cast<uint8_t>(
      activeSamples * 100U / kSubGhzScopeSampleCount);
  gRuntime.lastPulseUs = static_cast<uint16_t>(
      std::min<uint32_t>(65535U, static_cast<uint32_t>(longestRun) * 260U));
  ++gRuntime.scopeSequence;
  ++gRuntime.sweepCount;
}

void runPulseScope() {
  captureEnvelope(false);
  std::snprintf(gRuntime.status, sizeof(gRuntime.status),
                "TIME DOMAIN // %s.%03u",
                kBands[gRuntime.bandIndex].name,
                static_cast<unsigned>(
                    kBands[gRuntime.bandIndex].centerKhz % 1000UL));
}

void runBandSurvey() {
  gRuntime.liveAudioRadioIndex = -1;
  gRuntime.liveAudioGate = false;
  setReceiveBandwidth(kRxBandwidthAm650);
  const uint8_t firstPresent = gRadios[0].present ? 0U : 1U;
  const uint8_t bandIndex = gRuntime.surveyBandIndex;
  const Band& band = kBands[bandIndex];
  // 160 samples keep the spacing within the 650 kHz receive bandwidth even
  // across the widest survey band. The former 16-bin pass had large holes.
  constexpr uint8_t kSurveyBins = 160U;
  int16_t bandLevels[kSurveyBins]{};
  int16_t peakDbm = -112;
  for (uint8_t bin = 0; bin < kSurveyBins; ++bin) {
    const uint32_t frequencyKhz =
        binFrequency(band.startKhz, band.stopKhz, bin, kSurveyBins);
    int16_t dbm = -112;
    if (!sampleRssi(gRadios[firstPresent], frequencyKhz, dbm)) dbm = -112;
    bandLevels[bin] = dbm;
    peakDbm = std::max<int16_t>(peakDbm, dbm);
  }
  int16_t sortedLevels[kSurveyBins]{};
  std::memcpy(sortedLevels, bandLevels, sizeof(bandLevels));
  std::sort(sortedLevels, sortedLevels + kSurveyBins);
  const int16_t bandFloor = sortedLevels[kSurveyBins / 2U];
  const int16_t bandThreshold = static_cast<int16_t>(
      std::max<int16_t>(-96, std::min<int16_t>(-40, bandFloor + 14)));
  uint16_t occupiedBins = 0U;
  for (const int16_t dbm : bandLevels) {
    if (dbm >= bandThreshold) ++occupiedBins;
  }
  // A real narrow carrier may occupy only one of 160 bins. Integer truncation
  // previously displayed that as 0%, so combine rounded-up coverage with its
  // strength above the learned floor.
  const uint8_t coveragePercent = occupiedBins == 0U
      ? 0U
      : static_cast<uint8_t>((occupiedBins * 100U + kSurveyBins - 1U) /
                             kSurveyBins);
  const uint8_t measuredOccupancy = coveragePercent;
  const uint8_t releasedOccupancy =
      gRuntime.bandOccupancy[bandIndex] > 2U
          ? static_cast<uint8_t>(gRuntime.bandOccupancy[bandIndex] - 2U)
          : 0U;
  gRuntime.bandOccupancy[bandIndex] =
      std::max<uint8_t>(measuredOccupancy, releasedOccupancy);
  gRuntime.bandPeakDbm[bandIndex] = peakDbm;
  gRuntime.noiseDbm = bandFloor;
  gRuntime.peakDbm = peakDbm;
  gRuntime.thresholdDbm = static_cast<int16_t>(
      std::max<int16_t>(
          -100, std::min<int16_t>(-40, gRuntime.noiseDbm + 11)));
  gRuntime.signalDetected = occupiedBins > 0U && peakDbm >= bandThreshold;
  gRuntime.surveyBandIndex = static_cast<uint8_t>(
      (gRuntime.surveyBandIndex + 1U) % kSubGhzBandCount);
  ++gRuntime.sweepSequence;
  ++gRuntime.sweepCount;
  std::snprintf(gRuntime.status, sizeof(gRuntime.status),
                "SURVEYED %s // %u%% OCC", band.name,
                static_cast<unsigned>(measuredOccupancy));
}

void clearOokCaptureFields() {
  setReceiveAudio(false);
  gRuntime.ookArmed = false;
  gRuntime.ookCapturing = false;
  gRuntime.ookCaptureComplete = false;
  gRuntime.ookCaptureOverflow = false;
  gRuntime.rawPulseStartHigh = true;
  gRuntime.rawPulseCount = 0;
  gRuntime.captureDurationMs = 0;
  std::memset(gRuntime.rawPulseDurationsUs, 0,
              sizeof(gRuntime.rawPulseDurationsUs));
}

bool appendOokDuration(uint32_t durationUs) {
  if (durationUs < kOokMinimumPulseUs) return true;
  if (gRuntime.rawPulseCount >= kSubGhzRawMaximumDurations) {
    gRuntime.ookCaptureOverflow = true;
    return false;
  }
  gRuntime.rawPulseDurationsUs[gRuntime.rawPulseCount++] =
      static_cast<uint16_t>(std::min<uint32_t>(UINT16_MAX, durationUs));
  return true;
}

bool armOokCapture() {
  if (!gRuntime.running || gRuntime.tool != SubGhzToolId::OokMonitor) {
    return false;
  }
  const uint8_t activeRadio = gRadios[0].present ? 0U : 1U;
  Radio& radio = gRadios[activeRadio];
  clearOokCaptureFields();
  if (!applyModulationPreset(radio) ||
      !tuneRadio(radio, kBands[gRuntime.bandIndex].centerKhz)) {
    std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s",
                  "RAW DEMOD ARM FAILED");
    return false;
  }

  // Use the lower quartile of a quiet RSSI sample set as the local floor.
  // A nearby transmission while SELECT is pressed therefore cannot raise the
  // trigger so far that the same remote becomes invisible.
  int16_t floorSamples[32]{};
  uint8_t validSamples = 0;
  for (uint8_t sample = 0; sample < 32U; ++sample) {
    int16_t dbm = -112;
    if (readCurrentRssi(radio, dbm)) {
      floorSamples[validSamples++] = dbm;
    }
    delayMicroseconds(700);
  }
  if (validSamples == 0U) {
    std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s",
                  "RSSI CALIBRATION FAILED");
    return false;
  }
  std::sort(floorSamples, floorSamples + validSamples);
  gRuntime.noiseDbm = floorSamples[validSamples / 4U];
  gRuntime.thresholdDbm = static_cast<int16_t>(std::max<int16_t>(
      -95, std::min<int16_t>(-45,
          gRuntime.noiseDbm + kOokThresholdMarginDb)));
  gRuntime.startKhz = kBands[gRuntime.bandIndex].centerKhz;
  gRuntime.stopKhz = gRuntime.startKhz;
  gRuntime.centerKhz = gRuntime.startKhz;
  gRuntime.peakKhz = gRuntime.startKhz;
  gRuntime.ookArmed = true;
  std::snprintf(gRuntime.status, sizeof(gRuntime.status),
                "%s ARMED // TRIG %d dBm",
                kModulationPresets[gRuntime.modulationIndex].name,
                static_cast<int>(gRuntime.thresholdDbm));
  setStatusLedContext(StatusLedContext::SignalMonitor);
  triggerStatusLedEvent(StatusLedEvent::Resume);
  return true;
}

void buildOokScope() {
  std::memset(gRuntime.scope, 0, sizeof(gRuntime.scope));
  if (gRuntime.rawPulseCount == 0U) return;
  uint32_t totalUs = 0;
  for (uint16_t pulse = 0; pulse < gRuntime.rawPulseCount; ++pulse) {
    totalUs += gRuntime.rawPulseDurationsUs[pulse];
  }
  if (totalUs == 0U) return;

  uint16_t pulseIndex = 0;
  uint32_t pulseEndUs = gRuntime.rawPulseDurationsUs[0];
  bool high = gRuntime.rawPulseStartHigh;
  for (uint16_t sample = 0; sample < kSubGhzScopeSampleCount; ++sample) {
    const uint32_t targetUs = static_cast<uint32_t>(
        static_cast<uint64_t>(totalUs) * sample /
        (kSubGhzScopeSampleCount - 1U));
    while (pulseIndex + 1U < gRuntime.rawPulseCount &&
           targetUs >= pulseEndUs) {
      ++pulseIndex;
      pulseEndUs += gRuntime.rawPulseDurationsUs[pulseIndex];
      high = !high;
    }
    gRuntime.scope[sample] = high ? 255U : 0U;
  }
}

void captureOokFrame(Radio& radio, int16_t triggerDbm) {
  gRuntime.ookArmed = false;
  gRuntime.ookCapturing = true;
  gRuntime.ookCaptureComplete = false;
  gRuntime.rawPulseCount = 0;
  gRuntime.ookCaptureOverflow = false;
  gRuntime.peakDbm = triggerDbm;
  gRuntime.signalDetected = true;
  std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s",
                "CAPTURING RAW BASEBAND");
  ++gRuntime.stateVersion;
  triggerStatusLedEvent(StatusLedEvent::Action);

  const uint32_t captureStartedAt = micros();
  uint32_t lastRssiAt = captureStartedAt;
  uint32_t lastAboveFloorAt = captureStartedAt;
  uint32_t acceptedEdgeAt = captureStartedAt;
  uint32_t candidateChangedAt = captureStartedAt;
  int16_t currentRssi = triggerDbm;
  bool stableHigh = false;
  bool candidateHigh = false;
  bool started = false;

  while (static_cast<uint32_t>(micros() - captureStartedAt) <
         kOokMaximumCaptureUs) {
    uint32_t now = micros();
    if (static_cast<uint32_t>(now - lastRssiAt) >= 1500U) {
      int16_t measured = -112;
      if (readCurrentRssi(radio, measured)) {
        currentRssi = measured;
        gRuntime.peakDbm = std::max<int16_t>(gRuntime.peakDbm, measured);
        if (measured >= gRuntime.thresholdDbm) lastAboveFloorAt = micros();
      }
      lastRssiAt = micros();
      now = lastRssiAt;
    }

    // RSSI gating raises the digital floor: demodulator chatter below the
    // adaptive threshold is forced LOW before edge timing and speaker audio.
    const bool sampledHigh =
        currentRssi >= gRuntime.thresholdDbm &&
        digitalRead(radio.gdo0) == HIGH;
    if (sampledHigh != candidateHigh) {
      candidateHigh = sampledHigh;
      candidateChangedAt = now;
    }
    if (candidateHigh != stableHigh &&
        static_cast<uint32_t>(now - candidateChangedAt) >=
            kOokMinimumPulseUs) {
      if (!started) {
        if (candidateHigh) {
          started = true;
          stableHigh = true;
          acceptedEdgeAt = now;
          gRuntime.rawPulseStartHigh = true;
          setReceiveAudio(true);
        }
      } else {
        const uint32_t durationUs = now - acceptedEdgeAt;
        if (!appendOokDuration(durationUs)) break;
        stableHigh = candidateHigh;
        acceptedEdgeAt = now;
        setReceiveAudio(stableHigh);
      }
    }

    if (started &&
        static_cast<uint32_t>(now - lastAboveFloorAt) >=
            kOokEndSilenceUs) {
      break;
    }
    if (!started &&
        static_cast<uint32_t>(now - captureStartedAt) >= 300000UL) {
      break;
    }
    delayMicroseconds(4);
  }

  const uint32_t endedAt = micros();
  if (started && stableHigh) appendOokDuration(endedAt - acceptedEdgeAt);
  setReceiveAudio(false);

  uint32_t totalUs = 0;
  uint32_t highUs = 0;
  uint16_t longestPulseUs = 0;
  uint32_t highSegments = 0;
  bool high = gRuntime.rawPulseStartHigh;
  for (uint16_t pulse = 0; pulse < gRuntime.rawPulseCount; ++pulse) {
    const uint16_t duration = gRuntime.rawPulseDurationsUs[pulse];
    totalUs += duration;
    longestPulseUs = std::max<uint16_t>(longestPulseUs, duration);
    if (high) {
      highUs += duration;
      ++highSegments;
    }
    high = !high;
  }

  const bool useful =
      gRuntime.rawPulseCount >= 8U && totalUs >= kOokMinimumCaptureUs;
  gRuntime.ookCapturing = false;
  if (!useful) {
    gRuntime.rawPulseCount = 0;
    gRuntime.ookArmed = true;
    gRuntime.signalDetected = false;
    std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s",
                  "GLITCH REJECTED // ARMED");
    triggerStatusLedEvent(StatusLedEvent::Pause);
    return;
  }

  gRuntime.captureDurationMs = static_cast<uint16_t>(
      std::min<uint32_t>(UINT16_MAX, (totalUs + 500U) / 1000U));
  gRuntime.lastPulseUs = longestPulseUs;
  gRuntime.dutyPercent = totalUs > 0U
      ? static_cast<uint8_t>(std::min<uint32_t>(
            100U, (highUs * 100UL + totalUs / 2U) / totalUs))
      : 0U;
  gRuntime.detectedEvents += highSegments;
  gRuntime.signalDetected = true;
  gRuntime.ookCaptureComplete = true;
  buildOokScope();
  ++gRuntime.scopeSequence;
  ++gRuntime.sweepCount;
  std::snprintf(gRuntime.status, sizeof(gRuntime.status),
                gRuntime.ookCaptureOverflow
                    ? "CAPTURED %u PULSES // FULL"
                    : "CAPTURED %u PULSES",
                static_cast<unsigned>(gRuntime.rawPulseCount));
  triggerStatusLedEvent(StatusLedEvent::Success);
}

void runOokMonitor() {
  if (gRuntime.ookCaptureComplete || gRuntime.ookCapturing) {
    setReceiveAudio(false);
    return;
  }
  if (!gRuntime.ookArmed) {
    setReceiveAudio(false);
    std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s",
                  "SELECT TO ARM RAW CAPTURE");
    return;
  }

  const uint8_t activeRadio = gRadios[0].present ? 0U : 1U;
  Radio& radio = gRadios[activeRadio];
  uint8_t consecutiveHits = 0;
  for (uint8_t sample = 0; sample < 52U; ++sample) {
    int16_t dbm = -112;
    bool squelchOpen = false;
    if (readCurrentRssi(radio, dbm)) {
      gRuntime.peakDbm = std::max<int16_t>(gRuntime.peakDbm, dbm);
      if (dbm >= gRuntime.thresholdDbm) {
        squelchOpen = true;
        if (++consecutiveHits >= 2U) {
          captureOokFrame(radio, dbm);
          return;
        }
      } else {
        consecutiveHits = 0;
        // Slowly follow a changing noise floor, but never learn from a
        // candidate signal above the trigger threshold.
        gRuntime.noiseDbm = static_cast<int16_t>(
            (static_cast<int32_t>(gRuntime.noiseDbm) * 15 + dbm) / 16);
        gRuntime.thresholdDbm = static_cast<int16_t>(std::max<int16_t>(
            -95, std::min<int16_t>(-45,
                gRuntime.noiseDbm + kOokThresholdMarginDb)));
      }
    }
    // Monitor audio is live while ARMED, not only after the capture trigger.
    // GDO0 carries the selected modem's recovered asynchronous baseband.
    pumpRawOokAudio(&radio, squelchOpen, 850U);
  }
  setReceiveAudio(false);
  ++gRuntime.sweepCount;
  std::snprintf(gRuntime.status, sizeof(gRuntime.status),
                "%s ARMED // TRIG %d dBm",
                kModulationPresets[gRuntime.modulationIndex].name,
                static_cast<int>(gRuntime.thresholdDbm));
}

void serviceTool() {
  if (!gRuntime.running) return;
  switch (gRuntime.tool) {
    case SubGhzToolId::FrequencyAnalyzer: runSpectrum(); break;
    case SubGhzToolId::SignalHunter: runSignalHunter(); break;
    case SubGhzToolId::PulseScope: runPulseScope(); break;
    case SubGhzToolId::BandSurvey: runBandSurvey(); break;
    case SubGhzToolId::OokMonitor: runOokMonitor(); break;
  }
  syncRawAudioMirror();
  updateRate();
  ++gRuntime.stateVersion;
}

void resetMeasurements() {
  clearOokCaptureFields();
  invalidateAnalyzerCalibration();
  gRuntime.analyzerListenerIndex = -1;
  gRuntime.analyzerListenerKhz = 0U;
  gRuntime.analyzerAudioNoiseDbm = -106;
  gRuntime.analyzerAudioDbm = -112;
  gRuntime.analyzerAudioThresholdDbm = -96;
  gRuntime.analyzerAudioGate = false;
  gRuntime.analyzerAudioGateHoldUntilMs = 0U;
  gRuntime.liveAudioRadioIndex = -1;
  gRuntime.liveAudioGate = false;
  syncRawAudioMirror();
  gRuntime.locked = false;
  gRuntime.lockedCenterKhz = 0U;
  gRuntime.lockedLastSeenAtMs = 0U;
  gRuntime.consecutiveUnlocked = 0U;
  gRuntime.hunterBandIndex = gRuntime.bandIndex;
  gRuntime.hunterBandDwell = 0U;
  gRuntime.surveyBandIndex = 0U;
  gRuntime.fixedReceiverIndex = -1;
  gRuntime.fixedReceiverKhz = 0U;
  gRuntime.fixedReceiverModulation = 0xFFU;
  std::memset(gRuntime.spectrum, 0, sizeof(gRuntime.spectrum));
  std::memset(gRuntime.rawSpectrum, 0, sizeof(gRuntime.rawSpectrum));
  std::memset(gRuntime.waterfallSpectrum, 0,
              sizeof(gRuntime.waterfallSpectrum));
  std::memset(gRuntime.scope, 0, sizeof(gRuntime.scope));
  std::memset(gRuntime.bandOccupancy, 0, sizeof(gRuntime.bandOccupancy));
  std::fill(gRuntime.bandPeakDbm,
            gRuntime.bandPeakDbm + kSubGhzBandCount,
            static_cast<int16_t>(-110));
  std::memset(gRuntime.peakBins, 0, sizeof(gRuntime.peakBins));
  gRuntime.sweepSequence = 0;
  gRuntime.scopeSequence = 0;
  gRuntime.sweepCount = 0;
  gRuntime.detectedEvents = 0;
  gRuntime.peakDbm = -110;
  gRuntime.noiseDbm = -112;
  gRuntime.thresholdDbm = -96;
  gRuntime.signalDetected = false;
  gRuntime.detectionConfidence = 0U;
  gRuntime.candidatePeakKhz = 0U;
  gRuntime.lastPulseUs = 0;
  gRuntime.dutyPercent = 0;
  gRuntime.startedAt = millis();
  gRuntime.lastRateAt = gRuntime.startedAt;
  gRuntime.rateSweepBase = 0;
  gRuntime.sweepsPerSecondX10 = 0;
}

void copySnapshot(SubGhzSnapshot& snapshot) {
  snapshot = SubGhzSnapshot{};
  snapshot.tool = gRuntime.tool;
  snapshot.initialized = gRuntime.initialized;
  snapshot.radio1Present = gRadios[0].present;
  snapshot.radio2Present = gRadios[1].present;
  snapshot.running = gRuntime.running;
  snapshot.signalDetected = gRuntime.signalDetected;
  snapshot.ookArmed = gRuntime.ookArmed;
  snapshot.ookCapturing = gRuntime.ookCapturing;
  snapshot.ookCaptureComplete = gRuntime.ookCaptureComplete;
  snapshot.ookCaptureOverflow = gRuntime.ookCaptureOverflow;
  snapshot.rawPulseStartHigh = gRuntime.rawPulseStartHigh;
  snapshot.bandIndex = gRuntime.bandIndex;
  snapshot.modulationIndex = gRuntime.modulationIndex;
  snapshot.modulationCount = kSubGhzModulationCount;
  snapshot.pageCount = gRuntime.tool == SubGhzToolId::BandSurvey
      ? 1U : kSubGhzBandCount;
  snapshot.stateVersion = gRuntime.stateVersion;
  snapshot.sweepSequence = gRuntime.sweepSequence;
  snapshot.scopeSequence = gRuntime.scopeSequence;
  snapshot.sweepCount = gRuntime.sweepCount;
  snapshot.detectedEvents = gRuntime.detectedEvents;
  snapshot.startKhz = gRuntime.startKhz;
  snapshot.stopKhz = gRuntime.stopKhz;
  snapshot.centerKhz = gRuntime.centerKhz;
  snapshot.peakKhz = gRuntime.peakKhz;
  snapshot.peakDbm = gRuntime.peakDbm;
  snapshot.noiseDbm = gRuntime.noiseDbm;
  snapshot.thresholdDbm = gRuntime.thresholdDbm;
  snapshot.sweepsPerSecondX10 = gRuntime.sweepsPerSecondX10;
  snapshot.lastPulseUs = gRuntime.lastPulseUs;
  snapshot.rawPulseCount = gRuntime.rawPulseCount;
  snapshot.captureDurationMs = gRuntime.captureDurationMs;
  snapshot.dutyPercent = gRuntime.dutyPercent;
  std::memcpy(snapshot.peakBins, gRuntime.peakBins,
              sizeof(snapshot.peakBins));
  std::memcpy(snapshot.spectrum, gRuntime.spectrum,
              sizeof(snapshot.spectrum));
  std::memcpy(snapshot.rssiRow, gRuntime.rawSpectrum,
              sizeof(snapshot.rssiRow));
  std::memcpy(snapshot.waterfallRow, gRuntime.waterfallSpectrum,
              sizeof(snapshot.waterfallRow));
  std::memcpy(snapshot.scope, gRuntime.scope, sizeof(snapshot.scope));
  std::memcpy(snapshot.rawPulseDurationsUs, gRuntime.rawPulseDurationsUs,
              sizeof(snapshot.rawPulseDurationsUs));
  std::memcpy(snapshot.bandOccupancy, gRuntime.bandOccupancy,
              sizeof(snapshot.bandOccupancy));
  std::memcpy(snapshot.bandPeakDbm, gRuntime.bandPeakDbm,
              sizeof(snapshot.bandPeakDbm));
  std::snprintf(snapshot.status, sizeof(snapshot.status), "%s",
                gRuntime.status);
}

bool startTool(SubGhzToolId tool) {
  if (!nrf24bus::acquire(nrf24bus::Owner::SubGhzSurvey,
                         pdMS_TO_TICKS(1000))) {
    gRuntime.running = false;
    std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s",
                  "RADIO BUS BUSY");
    ++gRuntime.stateVersion;
    return false;
  }
  gRuntime.ownerHeld = true;

  // Park both nRF24s before relinquishing their CE outputs. Once the pins are
  // inputs, CC1101 GDO0 may safely drive the same physical nets.
  nrf24bus::powerDown(nrf24bus::RadioId::RadioA);
  nrf24bus::powerDown(nrf24bus::RadioId::RadioB);
  useGdoInputs();

  // Reprobe each missing receiver independently on launch. A cold CC1101 can
  // occasionally answer 0x00 during early POST while its sibling is ready.
  if (!gRadios[0].present) probeRadioWithRetries(gRadios[0]);
  if (!gRadios[1].present) probeRadioWithRetries(gRadios[1]);
  if (!gRadios[0].present && !gRadios[1].present) {
    restoreNrfCeOutputs();
    nrf24bus::release(nrf24bus::Owner::SubGhzSurvey);
    gRuntime.ownerHeld = false;
    gRuntime.running = false;
    std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s",
                  "NO CC1101 RADIOS");
    ++gRuntime.stateVersion;
    return false;
  }

  bool configured = false;
  for (Radio& radio : gRadios) {
    if (radio.present) configured = configureRadio(radio) || configured;
  }
  if (!configured) {
    for (const Radio& radio : gRadios) {
      if (radio.present) parkGdo(radio);
    }
    restoreNrfCeOutputs();
    nrf24bus::release(nrf24bus::Owner::SubGhzSurvey);
    gRuntime.ownerHeld = false;
    gRuntime.running = false;
    std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s",
                  "CC1101 CONFIG FAILED");
    ++gRuntime.stateVersion;
    return false;
  }

  gRuntime.tool = tool;
  resetMeasurements();
  gRuntime.running = true;
  std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s", "STARTING");
  ++gRuntime.stateVersion;
  return true;
}

void stopTool() {
  setReceiveAudio(false);
  gRuntime.liveAudioRadioIndex = -1;
  gRuntime.liveAudioGate = false;
  syncRawAudioMirror();
  invalidateAnalyzerCalibration();
  gRuntime.analyzerListenerIndex = -1;
  gRuntime.analyzerListenerKhz = 0U;
  gRuntime.analyzerAudioGate = false;
  for (const Radio& radio : gRadios) {
    if (!radio.present) continue;
    parkGdo(radio);
    strobe(radio, kStrobeSidle);
    strobe(radio, kStrobeSpwd);
  }
  restoreNrfCeOutputs();
  if (gRuntime.ownerHeld) {
    nrf24bus::release(nrf24bus::Owner::SubGhzSurvey);
    gRuntime.ownerHeld = false;
  }
  gRuntime.running = false;
  std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s", "STOPPED");
  ++gRuntime.stateVersion;
}

}  // namespace

void beginSubGhzTools() {
  if (gRuntime.initialized) return;
  nrf24bus::begin();
  pinMode(CC1101_RADIO1_CS, OUTPUT);
  pinMode(CC1101_RADIO2_CS, OUTPUT);
  digitalWrite(CC1101_RADIO1_CS, HIGH);
  digitalWrite(CC1101_RADIO2_CS, HIGH);
  useGdoInputs();
  sharedspi::deselectAll();
  logBootCsState("TFT_CS", TFT_CS);
  logBootCsState("SD_CS", SD_CS);
  logBootCsState("NRF_A_CSN", NRF24_RADIO1_CSN);
  logBootCsState("CC_A_CS", CC1101_RADIO1_CS);
  logBootCsState("CC_B_CS", CC1101_RADIO2_CS);
  Serial.printf("[SPI-DIAG] PROBING CC-A @ %lukHz\n",
                static_cast<unsigned long>(CC1101_PROBE_SPI_HZ / 1000UL));
  gBootCcADiagnostics = true;
  probeRadioWithRetries(gRadios[0]);
  gBootCcADiagnostics = false;
  probeRadioWithRetries(gRadios[1]);
  restoreNrfCeOutputs();
  gRuntime.initialized = true;
  std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s",
                gRadios[0].present || gRadios[1].present
                    ? "CC1101 READY" : "NO CC1101 RADIOS");
  ++gRuntime.stateVersion;
}

bool handleSubGhzCommand(SubGhzCommand command,
                         SubGhzToolId tool,
                         SubGhzSnapshot& snapshot) {
  beginSubGhzTools();
  bool result = true;
  switch (command) {
    case SubGhzCommand::Probe:
      if (gRuntime.running) {
        result = gRadios[0].present || gRadios[1].present;
      } else if (nrf24bus::acquire(nrf24bus::Owner::SubGhzSurvey,
                                   pdMS_TO_TICKS(1000))) {
        nrf24bus::powerDown(nrf24bus::RadioId::RadioA);
        nrf24bus::powerDown(nrf24bus::RadioId::RadioB);
        useGdoInputs();
        probeRadioWithRetries(gRadios[0]);
        probeRadioWithRetries(gRadios[1]);
        restoreNrfCeOutputs();
        nrf24bus::release(nrf24bus::Owner::SubGhzSurvey);
        result = gRadios[0].present || gRadios[1].present;
      } else {
        std::snprintf(gRuntime.status, sizeof(gRuntime.status), "%s",
                      "RADIO BUS BUSY");
        result = false;
      }
      ++gRuntime.stateVersion;
      break;
    case SubGhzCommand::Start:
      result = startTool(tool);
      break;
    case SubGhzCommand::Stop:
      stopTool();
      break;
    case SubGhzCommand::Snapshot:
      serviceTool();
      break;
    case SubGhzCommand::NextBand:
      if (gRuntime.tool != SubGhzToolId::BandSurvey) {
        gRuntime.bandIndex =
            static_cast<uint8_t>((gRuntime.bandIndex + 1U) % kSubGhzBandCount);
        resetMeasurements();
        ++gRuntime.stateVersion;
      }
      break;
    case SubGhzCommand::PreviousBand:
      if (gRuntime.tool != SubGhzToolId::BandSurvey) {
        gRuntime.bandIndex = gRuntime.bandIndex == 0U
            ? kSubGhzBandCount - 1U
            : static_cast<uint8_t>(gRuntime.bandIndex - 1U);
        resetMeasurements();
        ++gRuntime.stateVersion;
      }
      break;
    case SubGhzCommand::Reset:
      resetMeasurements();
      ++gRuntime.stateVersion;
      break;
    case SubGhzCommand::ArmCapture:
      result = armOokCapture();
      ++gRuntime.stateVersion;
      break;
    case SubGhzCommand::NextModulation:
    case SubGhzCommand::PreviousModulation: {
      const bool next = command == SubGhzCommand::NextModulation;
      gRuntime.modulationIndex = next
          ? static_cast<uint8_t>(
                (gRuntime.modulationIndex + 1U) %
                kSubGhzModulationCount)
          : (gRuntime.modulationIndex == 0U
                 ? kSubGhzModulationCount - 1U
                 : static_cast<uint8_t>(
                       gRuntime.modulationIndex - 1U));
      resetMeasurements();
      if (gRuntime.running &&
          gRuntime.tool == SubGhzToolId::OokMonitor) {
        result = armOokCapture();
      }
      ++gRuntime.stateVersion;
      break;
    }
  }
  copySnapshot(snapshot);
  return result;
}

bool subGhzRadio1Present() { return gRadios[0].present; }
bool subGhzRadio2Present() { return gRadios[1].present; }
bool subGhzToolsRunning() { return gRuntime.running; }

void setSubGhzAudioHandler(SubGhzAudioHandler handler) {
  if (gAudioMirrorRadioIndex >= 0) {
    detachInterrupt(digitalPinToInterrupt(
        gRadios[gAudioMirrorRadioIndex].gdo0));
    gAudioMirrorRadioIndex = -1;
    gpio_set_level(static_cast<gpio_num_t>(BUZZER_PIN), 0);
  }
  if (gAudioHandler != nullptr && gAudioActive) {
    gAudioHandler(false, gAudioVolumePercent);
  }
  gAudioHandler = handler;
  gAudioActive = false;
  syncRawAudioMirror();
}

void setSubGhzAudioVolume(uint8_t volumePercent) {
  const uint8_t bounded = std::min<uint8_t>(100U, volumePercent);
  if (bounded == gAudioVolumePercent) return;
  gAudioVolumePercent = bounded;
  syncRawAudioMirror();
  if (gAudioHandler != nullptr && gAudioActive) {
    if (bounded == 0U) {
      gAudioHandler(false, 0U);
      gAudioActive = false;
    } else {
      gAudioHandler(true, bounded);
    }
  }
}

const char* subGhzToolName(SubGhzToolId tool) {
  switch (tool) {
    case SubGhzToolId::FrequencyAnalyzer: return "FREQ ANALYZER";
    case SubGhzToolId::SignalHunter: return "SIGNAL HUNTER";
    case SubGhzToolId::PulseScope: return "PULSE SCOPE";
    case SubGhzToolId::BandSurvey: return "BAND SURVEY";
    case SubGhzToolId::OokMonitor: return "RAW MONITOR";
  }
  return "SUB-GHZ TOOL";
}

const char* subGhzToolSubtitle(SubGhzToolId tool) {
  switch (tool) {
    case SubGhzToolId::FrequencyAnalyzer:
      return "TUNED SPECTRUM + WATERFALL";
    case SubGhzToolId::SignalHunter:
      return "PEAK LOCK + NARROW TRACK";
    case SubGhzToolId::PulseScope:
      return "LIVE RSSI TIME DOMAIN";
    case SubGhzToolId::BandSurvey:
      return "315 / 433 / 868 / 915";
    case SubGhzToolId::OokMonitor:
      return "MULTI-MOD RAW BASEBAND";
  }
  return "RECEIVE ONLY";
}

const char* subGhzBandName(uint8_t bandIndex) {
  return kBands[bandIndex % kSubGhzBandCount].name;
}

const char* subGhzModulationName(uint8_t modulationIndex) {
  return kModulationPresets[
      modulationIndex % kSubGhzModulationCount].name;
}

}  // namespace skull
