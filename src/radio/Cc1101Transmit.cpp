#include "Cc1101Transmit.h"
#include "Cc1101Bus.h"
#include "Nrf24Bus.h"
#include "SubGhzPreset.h"
#include "SubGhzFile.h"
#include <algorithm>
#include <climits>
#include <cstring>
#include <esp_heap_caps.h>

namespace skull {
namespace cc1101transmit {
namespace {

struct TransmitRuntime {
  bool initialized = false;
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
  int32_t rawTimings[subghzfile::MAX_RAW_TIMINGS] = {};
  uint16_t rawTimingCount = 0;
  uint8_t repeats = 3;
  uint32_t stateVersion = 0;
  char status[48] = "IDLE";
  bool isRaw = false;
  uint8_t radioId = 0;
  bool nrfOwnerHeld = false;
  uint32_t lastPresenceProbeAt = 0U;
};

static TransmitRuntime* runtime = nullptr;

void refreshPresenceIfIdle() {
  if (runtime == nullptr ||
      cc1101bus::owner() != cc1101bus::Owner::None) return;
  const uint32_t now = millis();
  if (now - runtime->lastPresenceProbeAt < 3000U) return;
  runtime->lastPresenceProbeAt = now;
  if (!nrf24bus::acquire(nrf24bus::Owner::SubGhzSurvey,
                         pdMS_TO_TICKS(300))) return;
  nrf24bus::powerDown(nrf24bus::RadioId::RadioA);
  nrf24bus::powerDown(nrf24bus::RadioId::RadioB);
  const bool radioB = cc1101bus::probe(cc1101bus::RadioId::Radio2);
  const bool radioA = radioB ? false
                            : cc1101bus::probe(cc1101bus::RadioId::Radio1);
  nrf24bus::release(nrf24bus::Owner::SubGhzSurvey);
  const bool present = radioA || radioB;
  const uint8_t radioId = radioB ? 1U : 0U;
  if (present == runtime->cc1101Present &&
      (!present || radioId == runtime->radioId)) return;
  runtime->cc1101Present = present;
  runtime->radioId = radioId;
  std::snprintf(runtime->status, sizeof(runtime->status), "%s",
                present ? (runtime->fileLoaded ? "FILE READY" : "IDLE")
                        : "NO CC1101");
  ++runtime->stateVersion;
}

void applyTransmitTxPower(cc1101bus::RadioId radio) {
  uint8_t paTable[8]{};
  if (runtime->preset == subghzpreset::Preset::Ook270Async ||
      runtime->preset == subghzpreset::Preset::Ook650Async) {
    paTable[0] = 0x00U;
    paTable[1] = 0xC0U;
    cc1101bus::writeRegister(radio, cc1101bus::CC1101_FREND0, 0x11U);
  } else {
    paTable[0] = 0xC0U;
    cc1101bus::writeRegister(radio, cc1101bus::CC1101_FREND0, 0x10U);
  }
  cc1101bus::writePATable(radio, paTable);
}

bool acquireRadioFabric() {
  if (!nrf24bus::acquire(nrf24bus::Owner::SubGhzSurvey,
                         pdMS_TO_TICKS(1000))) {
    snprintf(runtime->status, sizeof(runtime->status), "2.4G RADIO BUSY");
    return false;
  }
  runtime->nrfOwnerHeld = true;
  nrf24bus::powerDown(nrf24bus::RadioId::RadioA);
  nrf24bus::powerDown(nrf24bus::RadioId::RadioB);
  if (!cc1101bus::acquire(cc1101bus::Owner::Transmit,
                          pdMS_TO_TICKS(1000))) {
    nrf24bus::release(nrf24bus::Owner::SubGhzSurvey);
    runtime->nrfOwnerHeld = false;
    snprintf(runtime->status, sizeof(runtime->status), "SUB-GHZ RADIO BUSY");
    return false;
  }
  return true;
}

void releaseRadioFabric() {
  cc1101bus::release(cc1101bus::Owner::Transmit);
  if (runtime != nullptr && runtime->nrfOwnerHeld) {
    nrf24bus::release(nrf24bus::Owner::SubGhzSurvey);
    runtime->nrfOwnerHeld = false;
  }
}

void delayRawDuration(uint32_t durationUs) {
  if (durationUs <= 5000U) {
    delayMicroseconds(durationUs);
    return;
  }
  const uint32_t wholeMs = durationUs / 1000U;
  if (wholeMs > 1U) delay(wholeMs - 1U);
  delayMicroseconds(durationUs - (wholeMs - 1U) * 1000U);
}

bool waitForTxState(cc1101bus::RadioId radio,
                    uint32_t timeoutMs,
                    uint8_t& lastState) {
  return cc1101bus::waitForMarcState(
      radio, 0x13U, timeoutMs, &lastState);
}

bool enterRawTx(cc1101bus::RadioId radio, uint8_t& lastState) {
  for (uint8_t attempt = 0; attempt < 2U; ++attempt) {
    if (!cc1101bus::enterIdle(radio, 40U, &lastState)) continue;
    if (attempt > 0U) {
      cc1101bus::strobe(radio, cc1101bus::CC1101_SCAL);
      if (!cc1101bus::waitForMarcState(
              radio, 0x01U, 40U, &lastState)) continue;
    }
    cc1101bus::strobe(radio, cc1101bus::CC1101_STX);
    if (waitForTxState(radio, 50U, lastState)) return true;
  }
  return false;
}

bool sendRawWaveform(const int32_t* timings, uint16_t count) {
  if (runtime == nullptr || timings == nullptr || count == 0U) return false;
  const auto radio = static_cast<cc1101bus::RadioId>(runtime->radioId);
  cc1101bus::writeRegister(radio, cc1101bus::CC1101_PKTCTRL0, 0x30U);
  cc1101bus::setGDO0Mode(radio, false);
  cc1101bus::setGDO0(radio, false);
  uint8_t marcState = 0U;
  if (!enterRawTx(radio, marcState)) {
    cc1101bus::setGDO0(radio, false);
    cc1101bus::strobe(radio, cc1101bus::CC1101_SIDLE);
    return false;
  }

  for (uint16_t index = 0; index < count; ++index) {
    const int64_t signedDuration = timings[index];
    const uint32_t durationUs = static_cast<uint32_t>(std::min<int64_t>(
        UINT32_MAX, signedDuration < 0 ? -signedDuration : signedDuration));
    if (durationUs == 0U) continue;
    cc1101bus::setGDO0(radio, signedDuration > 0);
    delayRawDuration(durationUs);
  }
  cc1101bus::setGDO0(radio, false);
  cc1101bus::enterIdle(radio, 40U);
  return true;
}

bool loadFile(const char* path) {
  if (runtime == nullptr) return false;
  // SubGhzFileData includes the full RAW timing buffer. Allocating it on the
  // UI task stack can overflow that stack while opening a saved capture.
  auto* data = static_cast<subghzfile::SubGhzFileData*>(heap_caps_calloc(
      1U, sizeof(subghzfile::SubGhzFileData),
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (data == nullptr) {
    snprintf(runtime->status, sizeof(runtime->status), "LOAD RAM FAILED");
    return false;
  }
  if (!subghzfile::parseSubFile(path, *data)) {
    heap_caps_free(data);
    snprintf(runtime->status, sizeof(runtime->status), "LOAD FAILED");
    return false;
  }
  if ((data->isRaw && data->rawTimingCount < 2U) ||
      (!data->isRaw && data->keyLength == 0U)) {
    heap_caps_free(data);
    snprintf(runtime->status, sizeof(runtime->status), "INVALID SUB FILE");
    return false;
  }

  // Copy data to runtime
  snprintf(runtime->filePath, sizeof(runtime->filePath), "%s", path);
  runtime->frequencyHz = data->frequencyHz;
  strcpy(runtime->protocol, data->protocol);
  runtime->isRaw = data->isRaw;
  runtime->keyLength = 0U;
  runtime->bitLength = 0U;
  runtime->teUs = 0U;
  runtime->rawTimingCount = 0U;

  if (!data->isRaw) {
    memcpy(runtime->keyData, data->keyData, data->keyLength);
    runtime->keyLength = data->keyLength;
    runtime->bitLength = data->bitLength;
    runtime->teUs = data->teUs;
  } else {
    memcpy(runtime->rawTimings, data->rawTimings,
           sizeof(int32_t) * data->rawTimingCount);
    runtime->rawTimingCount = data->rawTimingCount;
  }

  // Map preset from string (simplified)
  if (strstr(data->preset, "OOK650") != nullptr) {
    runtime->preset = subghzpreset::Preset::Ook650Async;
  } else if (strstr(data->preset, "OOK270") != nullptr) {
    runtime->preset = subghzpreset::Preset::Ook270Async;
  } else if (strstr(data->preset, "2FSKDev238") != nullptr) {
    runtime->preset = subghzpreset::Preset::TwoFSKDev238Async;
  } else if (strstr(data->preset, "2FSKDev12K") != nullptr) {
    runtime->preset = subghzpreset::Preset::TwoFSKDev12KAsync;
  } else if (strstr(data->preset, "2FSKDev476") != nullptr ||
             strstr(data->preset, "2FSK") != nullptr) {
    runtime->preset = subghzpreset::Preset::TwoFSKDev476Async;
  } else {
    runtime->preset = subghzpreset::Preset::Ook650Async;
  }

  heap_caps_free(data);

  runtime->fileLoaded = true;
  snprintf(runtime->status, sizeof(runtime->status), "LOADED: %s", path);
  ++runtime->stateVersion;

  Serial.printf("[CC1101 TRANSMIT] Loaded %s\n", path);

  return true;
}

bool transmit() {
  if (runtime == nullptr) return false;
  if (!runtime->fileLoaded) {
    snprintf(runtime->status, sizeof(runtime->status), "NO FILE");
    return false;
  }

  if (!runtime->cc1101Present) {
    snprintf(runtime->status, sizeof(runtime->status), "NO CC1101");
    return false;
  }

  // Acquire CC1101
  if (!acquireRadioFabric()) return false;

  // Keep GDO0 as input (CC1101 controls it for FIFO-based TX)
  cc1101bus::setGDO0Mode(static_cast<cc1101bus::RadioId>(runtime->radioId), true);

  snprintf(runtime->status, sizeof(runtime->status), "TRANSMITTING");
  ++runtime->stateVersion;

  // Reset CC1101 once before the loop
  cc1101bus::strobe(static_cast<cc1101bus::RadioId>(runtime->radioId), cc1101bus::CC1101_SRES);
  delay(10);

  // Apply preset for TX once before the loop
  subghzpreset::applyPreset(runtime->radioId, runtime->preset, runtime->frequencyHz);
  applyTransmitTxPower(static_cast<cc1101bus::RadioId>(runtime->radioId));

  if (runtime->isRaw) {
    bool transmitted = runtime->rawTimingCount > 0U;
    for (uint8_t repeat = 0U;
         transmitted && repeat < runtime->repeats;
         ++repeat) {
      transmitted = sendRawWaveform(
          runtime->rawTimings, runtime->rawTimingCount);
      if (transmitted && repeat + 1U < runtime->repeats) delay(100U);
    }
    releaseRadioFabric();
    snprintf(runtime->status, sizeof(runtime->status),
             transmitted ? "TX DONE (%u repeats)" : "RAW TX FAILED",
             static_cast<unsigned>(runtime->repeats));
    ++runtime->stateVersion;
    Serial.printf("[CC1101 TRANSMIT] RAW transmit %s (%u repeats)\n",
                  transmitted ? "complete" : "failed",
                  static_cast<unsigned>(runtime->repeats));
    return transmitted;
  }
  
  // FIFO transmission does not use external GDO0 data. Keep the shared
  // nRF24-CE/GDO0 net high impedance while the CC1101 serializes its FIFO.
  cc1101bus::writeRegister(static_cast<cc1101bus::RadioId>(runtime->radioId),
                          cc1101bus::CC1101_IOCFG0, 0x2E);
  cc1101bus::writeRegister(static_cast<cc1101bus::RadioId>(runtime->radioId),
                          cc1101bus::CC1101_PKTCTRL0, 0x00);  // Fixed FIFO length
  
  // Convert data to bit pattern for FIFO once before the loop
  uint8_t bitPattern[64] = {0};
  uint8_t bytesToWrite = 0;
  uint32_t serializedBits = 0U;
  uint32_t bitPeriodUs = runtime->teUs > 0U ? runtime->teUs : 350U;
  
  if (runtime->isRaw) {
    // Convert raw timings to bit pattern (same logic as replay)
    uint32_t minTiming = 0xFFFFFFFF;
    for (uint16_t j = 0; j < runtime->rawTimingCount; j++) {
      uint32_t timing = abs(runtime->rawTimings[j]);
      if (timing >= 40U && timing < minTiming) minTiming = timing;
    }
    if (minTiming == 0xFFFFFFFF) minTiming = 100;

    uint32_t totalBits = 0;
    for (uint16_t j = 0; j < runtime->rawTimingCount; j++) {
      uint32_t timing = abs(runtime->rawTimings[j]);
      totalBits += (timing + minTiming / 2) / minTiming;
    }
    if (totalBits > 512) totalBits = 512;

    uint32_t bitIndex = 0;
    uint8_t byteIndex = 0;
    uint8_t bitInByte = 0;

    for (uint16_t j = 0; j < runtime->rawTimingCount && bitIndex < totalBits; j++) {
      int32_t timing = runtime->rawTimings[j];
      bool high = timing > 0;
      uint32_t duration = abs(timing);
      uint32_t numBits = (duration + minTiming / 2) / minTiming;

      for (uint32_t k = 0; k < numBits && bitIndex < totalBits; k++) {
        if (high) {
          bitPattern[byteIndex] |=
              static_cast<uint8_t>(1U << (7U - bitInByte));
        }
        bitInByte++;
        bitIndex++;
        if (bitInByte >= 8) {
          bitInByte = 0;
          byteIndex++;
        }
      }
    }
    bytesToWrite = byteIndex + (bitInByte > 0 ? 1 : 0);
    serializedBits = bitIndex;
    bitPeriodUs = minTiming;
  } else {
    // Flipper Key fields are stored right-aligned in the byte array. Honor the
    // declared Bit count instead of transmitting leading padding bytes.
    uint16_t bitIndex = 0U;
    uint8_t byteIndex = 0;
    uint8_t bitInByte = 0;

    const uint16_t availableBits =
        static_cast<uint16_t>(runtime->keyLength) * 8U;
    const uint16_t requestedBits = runtime->bitLength > 0U
        ? std::min<uint16_t>(runtime->bitLength, availableBits)
        : availableBits;
    const uint16_t bitsToSend = std::min<uint16_t>(512U, requestedBits);
    const uint16_t firstSourceBit = availableBits - bitsToSend;
    for (uint16_t offset = 0U; offset < bitsToSend; ++offset) {
      const uint16_t sourceBit = firstSourceBit + offset;
      const uint8_t sourceByte = static_cast<uint8_t>(sourceBit / 8U);
      const uint8_t sourceShift = static_cast<uint8_t>(7U - sourceBit % 8U);
      if (((runtime->keyData[sourceByte] >> sourceShift) & 0x01U) != 0U) {
        bitPattern[byteIndex] |=
            static_cast<uint8_t>(1U << (7U - bitInByte));
      }
      ++bitInByte;
      ++bitIndex;
      if (bitInByte >= 8U) {
        bitInByte = 0U;
        ++byteIndex;
      }
    }
    bytesToWrite = byteIndex + (bitInByte > 0 ? 1 : 0);
    serializedBits = bitIndex;
  }
  
  if (bytesToWrite > 64) bytesToWrite = 64;
  if (bytesToWrite == 0U || serializedBits == 0U) {
    snprintf(runtime->status, sizeof(runtime->status), "EMPTY PAYLOAD");
    ++runtime->stateVersion;
    releaseRadioFabric();
    return false;
  }
  subghzpreset::configureDataRateForBitPeriod(runtime->radioId, bitPeriodUs);
  cc1101bus::writeRegister(
      static_cast<cc1101bus::RadioId>(runtime->radioId),
      cc1101bus::CC1101_PKTLEN, bytesToWrite);
  
  // Transmit N times
  bool allTransmitted = true;
  for (uint8_t i = 0; i < runtime->repeats; i++) {
    // Flush TX FIFO
    uint8_t marcState = 0U;
    if (!cc1101bus::enterIdle(
            static_cast<cc1101bus::RadioId>(runtime->radioId),
            40U, &marcState)) {
      allTransmitted = false;
      snprintf(runtime->status, sizeof(runtime->status),
               "TX IDLE FAILED %02X", static_cast<unsigned>(marcState));
      break;
    }
    cc1101bus::strobe(static_cast<cc1101bus::RadioId>(runtime->radioId), cc1101bus::CC1101_SFTX);

    // Write bit pattern to TX FIFO
    cc1101bus::writeFIFO(static_cast<cc1101bus::RadioId>(runtime->radioId), bitPattern, bytesToWrite);

    // Start TX and wait through synthesizer calibration. Retry once after a
    // clean FIFO reload instead of claiming success while MARCSTATE is idle.
    const auto radio = static_cast<cc1101bus::RadioId>(runtime->radioId);
    cc1101bus::strobe(radio, cc1101bus::CC1101_STX);
    if (!waitForTxState(radio, 50U, marcState)) {
      if (!cc1101bus::enterIdle(radio, 40U, &marcState)) {
        allTransmitted = false;
        snprintf(runtime->status, sizeof(runtime->status),
                 "TX RECOVER FAILED %02X",
                 static_cast<unsigned>(marcState));
        break;
      }
      cc1101bus::strobe(radio, cc1101bus::CC1101_SFTX);
      cc1101bus::writeFIFO(radio, bitPattern, bytesToWrite);
      cc1101bus::strobe(radio, cc1101bus::CC1101_SCAL);
      if (!cc1101bus::waitForMarcState(
              radio, 0x01U, 40U, &marcState)) {
        allTransmitted = false;
        snprintf(runtime->status, sizeof(runtime->status),
                 "TX CAL FAILED %02X", static_cast<unsigned>(marcState));
        break;
      }
      cc1101bus::strobe(radio, cc1101bus::CC1101_STX);
      if (!waitForTxState(radio, 50U, marcState)) {
        allTransmitted = false;
        snprintf(runtime->status, sizeof(runtime->status),
                 "TX START FAILED %02X", static_cast<unsigned>(marcState));
        break;
      }
    }

    // Wait for transmission
    const uint32_t totalDuration = static_cast<uint32_t>(
        std::min<uint64_t>(UINT32_MAX - 10000ULL,
                           static_cast<uint64_t>(serializedBits) * bitPeriodUs));
    delay(totalDuration / 1000U);
    delayMicroseconds(totalDuration % 1000U + 10000U);

    // Stop TX
    cc1101bus::enterIdle(
        static_cast<cc1101bus::RadioId>(runtime->radioId), 40U);
    
    // Delay between repeats
    if (i < runtime->repeats - 1) {
      delay(100);
    }
  }
  
  // Release CC1101
  releaseRadioFabric();

  if (!allTransmitted) {
    ++runtime->stateVersion;
    Serial.printf("[CC1101 TRANSMIT] TX failed to enter TX state\n");
    return false;
  }

  snprintf(runtime->status, sizeof(runtime->status), "TX DONE (%d repeats)", runtime->repeats);
  ++runtime->stateVersion;

  Serial.printf("[CC1101 TRANSMIT] Transmit complete (%d repeats)\n", runtime->repeats);
  
  return true;
}

void fillSnapshot(TransmitSnapshot& snapshot) {
  if (runtime == nullptr) return;
  snapshot.cc1101Present = runtime->cc1101Present;
  snapshot.fileLoaded = runtime->fileLoaded;
  strcpy(snapshot.filePath, runtime->filePath);
  snapshot.frequencyHz = runtime->frequencyHz;
  snapshot.preset = runtime->preset;
  strcpy(snapshot.protocol, runtime->protocol);
  memcpy(snapshot.keyData, runtime->keyData, sizeof(runtime->keyData));
  snapshot.keyLength = runtime->keyLength;
  snapshot.bitLength = runtime->bitLength;
  snapshot.teUs = runtime->teUs;
  snapshot.rawTimingCount = runtime->rawTimingCount;
  snapshot.repeats = runtime->repeats;
  snapshot.stateVersion = runtime->stateVersion;
  snprintf(snapshot.status, sizeof(snapshot.status), "%s", runtime->status);
  snapshot.isRaw = runtime->isRaw;
}

}  // anonymous namespace

void beginTransmit() {
  if (runtime != nullptr && runtime->initialized) return;

  // Allocate runtime in PSRAM
  if (runtime == nullptr) {
    runtime = static_cast<TransmitRuntime*>(heap_caps_malloc(
        sizeof(TransmitRuntime), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (runtime == nullptr) {
      Serial.println("[CC1101 TRANSMIT] PSRAM allocation failed");
      return;
    }
    memset(runtime, 0, sizeof(TransmitRuntime));
  }

  cc1101bus::begin();

  // Prefer the consistently stable CC-B for saved-file transmissions.
  runtime->cc1101Present = cc1101bus::probe(cc1101bus::RadioId::Radio2);
  if (runtime->cc1101Present) {
    runtime->radioId = 1;
  } else {
    runtime->cc1101Present = cc1101bus::probe(cc1101bus::RadioId::Radio1);
    if (runtime->cc1101Present) {
      runtime->radioId = 0;
    }
  }

  runtime->initialized = true;
  runtime->fileLoaded = false;
  runtime->repeats = 3;
  snprintf(runtime->status, sizeof(runtime->status),
            runtime->cc1101Present ? "IDLE" : "NO CC1101");
  ++runtime->stateVersion;

  Serial.printf("[CC1101 TRANSMIT] Init // CC1101=%s // RADIO=%c\n",
              runtime->cc1101Present ? "PRESENT" : "MISSING",
              runtime->radioId == 1U ? 'B' : 'A');
}

void serviceTransmit() {
  // No continuous service needed for transmit
}

bool handleTransmitCommand(TransmitCommand command, TransmitSnapshot& snapshot) {
  if (runtime == nullptr || !runtime->initialized) beginTransmit();
  if (runtime == nullptr) return false;

  switch (command) {
    case TransmitCommand::LoadFile:
      if (loadFile(snapshot.filePath)) {
        fillSnapshot(snapshot);
        return true;
      }
      fillSnapshot(snapshot);
      return false;

    case TransmitCommand::Transmit:
      if (transmit()) {
        fillSnapshot(snapshot);
        return true;
      }
      fillSnapshot(snapshot);
      return false;

    case TransmitCommand::SetFrequency:
      runtime->frequencyHz = snapshot.frequencyHz;
      snprintf(runtime->status, sizeof(runtime->status), "FREQ SET");
      ++runtime->stateVersion;
      fillSnapshot(snapshot);
      return true;

    case TransmitCommand::SetModulation:
      runtime->preset = snapshot.preset;
      snprintf(runtime->status, sizeof(runtime->status), "PRESET SET");
      ++runtime->stateVersion;
      fillSnapshot(snapshot);
      return true;

    case TransmitCommand::SetRepeats:
      runtime->repeats = snapshot.repeats;
      if (runtime->repeats < 1) runtime->repeats = 1;
      if (runtime->repeats > 10) runtime->repeats = 10;
      snprintf(runtime->status, sizeof(runtime->status), "REPEATS SET");
      ++runtime->stateVersion;
      fillSnapshot(snapshot);
      return true;

    case TransmitCommand::Shutdown:
      snprintf(runtime->status, sizeof(runtime->status), "SHUTDOWN");
      ++runtime->stateVersion;
      fillSnapshot(snapshot);
      return true;

    case TransmitCommand::Snapshot:
    default:
      refreshPresenceIfIdle();
      fillSnapshot(snapshot);
      return runtime->cc1101Present;
  }
}

}  // namespace cc1101transmit
}  // namespace skull
