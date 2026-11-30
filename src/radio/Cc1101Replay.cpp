#include "Cc1101Replay.h"
#include "BoardConfig.h"
#include "Cc1101Bus.h"
#include "Nrf24Bus.h"
#include "SubGhzPreset.h"
#include "SubGhzFile.h"
#include "StoragePaths.h"
#include <algorithm>
#include <climits>
#include <cstring>
#include <esp_heap_caps.h>

namespace skull {
namespace cc1101replay {
namespace {

struct ReplayRuntime {
  bool initialized = false;
  bool cc1101Present = false;
  ReplayState state = ReplayState::Idle;
  uint32_t frequencyHz = 433920000;
  subghzpreset::Preset preset = subghzpreset::Preset::Ook650Async;
  char protocolName[32] = "";
  uint8_t keyData[subghzfile::MAX_KEY_DATA] = {};
  uint8_t keyLength = 0;
  uint8_t bitLength = 0;
  uint16_t teUs = 0;
  int32_t rawTimings[subghzfile::MAX_RAW_TIMINGS] = {};
  uint16_t rawTimingCount = 0;
  uint32_t stateVersion = 0;
  char status[48] = "IDLE";
  char savedFilePath[64] = "";
  uint32_t captureStartTime = 0;
  uint32_t captureDurationMs = 0;
  uint8_t radioId = 0;
  uint16_t replayIndex = 0;
  uint32_t replayStartTime = 0;
  volatile bool gdo0LastState = false;
  volatile uint32_t gdo0LastTime = 0;
  uint32_t lastEdgeAtMs = 0;
  bool captureStarted = false;
  bool captureInterruptAttached = false;
  int16_t noiseDbm = -112;
  int16_t thresholdDbm = -98;
  int16_t rssiDbm = -112;
  uint8_t rssiConfidence = 0U;
  uint32_t lastRssiSampleAtMs = 0U;
  uint32_t squelchHoldUntilMs = 0U;
  bool modulationLocked = false;
  bool strongSignalSeen = false;
  uint8_t autoPresetIndex = 0U;
  uint32_t presetStartedAtMs = 0U;
  bool nrfOwnerHeld = false;
  uint32_t lastPresenceProbeAt = 0U;
};

static ReplayRuntime* runtime = nullptr;
static volatile int32_t* gCaptureTimings = nullptr;
static volatile uint16_t gCaptureTimingCount = 0U;
static volatile bool gCaptureStarted = false;
static volatile bool gCaptureLastState = false;
static volatile uint32_t gCaptureLastEdgeUs = 0U;
static uint8_t gCapturePin = 0U;

void refreshPresenceIfIdle() {
  if (runtime == nullptr ||
      runtime->state == ReplayState::Listening ||
      runtime->state == ReplayState::Capturing ||
      runtime->state == ReplayState::Replaying ||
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
                present ? "IDLE" : "NO CC1101");
  ++runtime->stateVersion;
}

constexpr subghzpreset::Preset kAutoPresets[] = {
    subghzpreset::Preset::Ook650Async,
    subghzpreset::Preset::TwoFSKDev476Async,
    subghzpreset::Preset::TwoFSKDev12KAsync,
    subghzpreset::Preset::TwoFSKDev238Async,
    subghzpreset::Preset::Ook270Async,
};
constexpr uint8_t kAutoPresetCount =
    sizeof(kAutoPresets) / sizeof(kAutoPresets[0]);

bool acquireRadioFabric() {
  if (!nrf24bus::acquire(nrf24bus::Owner::SubGhzSurvey,
                         pdMS_TO_TICKS(1000))) {
    snprintf(runtime->status, sizeof(runtime->status), "2.4G RADIO BUSY");
    return false;
  }
  runtime->nrfOwnerHeld = true;
  nrf24bus::powerDown(nrf24bus::RadioId::RadioA);
  nrf24bus::powerDown(nrf24bus::RadioId::RadioB);
  if (!cc1101bus::acquire(cc1101bus::Owner::Replay,
                          pdMS_TO_TICKS(1000))) {
    nrf24bus::release(nrf24bus::Owner::SubGhzSurvey);
    runtime->nrfOwnerHeld = false;
    snprintf(runtime->status, sizeof(runtime->status), "SUB-GHZ RADIO BUSY");
    return false;
  }
  return true;
}

void releaseRadioFabric() {
  cc1101bus::release(cc1101bus::Owner::Replay);
  if (runtime != nullptr && runtime->nrfOwnerHeld) {
    nrf24bus::release(nrf24bus::Owner::SubGhzSurvey);
    runtime->nrfOwnerHeld = false;
  }
}

void IRAM_ATTR captureEdgeIsr(void*) {
  const bool currentState = digitalRead(gCapturePin) == HIGH;
  if (currentState == gCaptureLastState) return;
  const uint32_t nowUs = micros();
  const uint32_t elapsedUs = nowUs - gCaptureLastEdgeUs;
  if (gCaptureStarted && elapsedUs < 30U) {
    return;
  }
  if (!gCaptureStarted) {
    // The first transition defines the start of a RAW frame; the idle time
    // before it is deliberately excluded from the saved waveform.
    gCaptureStarted = true;
  } else if (gCaptureTimingCount < subghzfile::MAX_RAW_TIMINGS) {
    const int32_t bounded = elapsedUs > static_cast<uint32_t>(INT32_MAX)
        ? INT32_MAX
        : static_cast<int32_t>(elapsedUs);
    gCaptureTimings[gCaptureTimingCount++] =
        gCaptureLastState ? bounded : -bounded;
  }
  gCaptureLastState = currentState;
  gCaptureLastEdgeUs = nowUs;
}

int16_t rawRssiToDbm(uint8_t raw) {
  const int16_t signedRaw = raw >= 128U
      ? static_cast<int16_t>(raw) - 256
      : static_cast<int16_t>(raw);
  return static_cast<int16_t>(signedRaw / 2 - 74);
}

bool waitForRxState(cc1101bus::RadioId radio, uint32_t timeoutMs) {
  const uint32_t deadline = millis() + timeoutMs;
  do {
    const uint8_t state = cc1101bus::readRegister(
        radio, cc1101bus::CC1101_MARCSTATE) & 0x1FU;
    if (state == 0x0DU) return true;
    delayMicroseconds(200U);
  } while (static_cast<int32_t>(deadline - millis()) > 0);
  return false;
}

void detachCaptureInterrupt() {
  if (runtime == nullptr || !runtime->captureInterruptAttached) return;
  detachInterrupt(digitalPinToInterrupt(gCapturePin));
  runtime->captureInterruptAttached = false;
}

void attachCaptureInterrupt() {
  if (runtime == nullptr || runtime->captureInterruptAttached) return;
  gCaptureLastState = digitalRead(gCapturePin) == HIGH;
  gCaptureLastEdgeUs = micros();
  attachInterruptArg(digitalPinToInterrupt(gCapturePin), captureEdgeIsr,
                     nullptr, CHANGE);
  runtime->captureInterruptAttached = true;
}

bool configureReplayReceiver() {
  if (runtime == nullptr) return false;
  const auto radio = static_cast<cc1101bus::RadioId>(runtime->radioId);
  detachCaptureInterrupt();
  cc1101bus::strobe(radio, cc1101bus::CC1101_SIDLE);
  subghzpreset::applyPreset(
      runtime->radioId, runtime->preset, runtime->frequencyHz);
  cc1101bus::writeRegister(
      radio, cc1101bus::CC1101_IOCFG0, 0x0DU);
  cc1101bus::writeRegister(
      radio, cc1101bus::CC1101_PKTCTRL0, 0x30U);
  cc1101bus::strobe(radio, cc1101bus::CC1101_SFRX);
  cc1101bus::strobe(radio, cc1101bus::CC1101_SRX);
  return waitForRxState(radio, 30U);
}

bool advanceAutoPreset() {
  if (runtime == nullptr || runtime->modulationLocked) return false;
  runtime->autoPresetIndex = static_cast<uint8_t>(
      (runtime->autoPresetIndex + 1U) % kAutoPresetCount);
  runtime->preset = kAutoPresets[runtime->autoPresetIndex];
  noInterrupts();
  gCaptureTimingCount = 0U;
  gCaptureStarted = false;
  interrupts();
  runtime->rawTimingCount = 0U;
  runtime->captureStarted = false;
  runtime->strongSignalSeen = false;
  runtime->rssiConfidence = 0U;
  runtime->squelchHoldUntilMs = 0U;
  runtime->presetStartedAtMs = millis();
  if (!configureReplayReceiver()) return false;
  snprintf(runtime->status, sizeof(runtime->status), "AUTO TRY // %s",
           subghzpreset::presetName(runtime->preset));
  ++runtime->stateVersion;
  return true;
}

void applyReplayTxPower(cc1101bus::RadioId radio) {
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

void delayRawDuration(uint32_t durationUs) {
  // Preserve microsecond timing for normal symbols while yielding during the
  // unusually long gaps that can appear in RAW files.
  if (durationUs <= 5000U) {
    delayMicroseconds(durationUs);
    return;
  }
  const uint32_t wholeMs = durationUs / 1000U;
  if (wholeMs > 1U) delay(wholeMs - 1U);
  delayMicroseconds(durationUs - (wholeMs - 1U) * 1000U);
}

bool waitForRawTxState(cc1101bus::RadioId radio,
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
    if (waitForRawTxState(radio, 50U, lastState)) return true;
  }
  return false;
}

bool sendRawWaveform(const int32_t* timings, uint16_t count) {
  if (runtime == nullptr || timings == nullptr || count == 0U) return false;
  const auto radio = static_cast<cc1101bus::RadioId>(runtime->radioId);
  // TI asynchronous serial mode makes GDO0 the TX data input. Driving the
  // captured signed durations directly avoids FIFO truncation and bit-period
  // quantization, and matches the RAW_Data level/duration representation.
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

bool startListening() {
  if (runtime == nullptr) return false;
  if (runtime->state == ReplayState::Listening ||
      runtime->state == ReplayState::Capturing ||
      runtime->state == ReplayState::Replaying) return false;
  if (!runtime->cc1101Present) {
    snprintf(runtime->status, sizeof(runtime->status), "NO CC1101");
    return false;
  }
  if (gCaptureTimings == nullptr) {
    snprintf(runtime->status, sizeof(runtime->status), "CAPTURE RAM UNAVAILABLE");
    return false;
  }

  // Acquire CC1101
  if (!acquireRadioFabric()) return false;

  runtime->modulationLocked = false;
  runtime->strongSignalSeen = false;
  runtime->autoPresetIndex = 0U;
  for (uint8_t index = 0U; index < kAutoPresetCount; ++index) {
    if (kAutoPresets[index] == runtime->preset) {
      runtime->autoPresetIndex = index;
      break;
    }
  }

  // Set GDO0 to input mode for CC1101
  cc1101bus::setGDO0Mode(static_cast<cc1101bus::RadioId>(runtime->radioId), true);

  // Reset CC1101
  cc1101bus::strobe(static_cast<cc1101bus::RadioId>(runtime->radioId), cc1101bus::CC1101_SRES);
  delay(10);

  // Apply preset for RX
  subghzpreset::applyPreset(runtime->radioId, runtime->preset, runtime->frequencyHz);

  // Configure for RX with GDO0 as async data output
  cc1101bus::writeRegister(static_cast<cc1101bus::RadioId>(runtime->radioId),
                          cc1101bus::CC1101_IOCFG0, 0x0D);  // GDO0 = RX packet data
  cc1101bus::writeRegister(static_cast<cc1101bus::RadioId>(runtime->radioId),
                          cc1101bus::CC1101_PKTCTRL0, 0x30);  // Asynchronous serial RX

  // Flush RX FIFO
  cc1101bus::strobe(static_cast<cc1101bus::RadioId>(runtime->radioId), cc1101bus::CC1101_SFRX);

  // Start RX
  const auto radio = static_cast<cc1101bus::RadioId>(runtime->radioId);
  cc1101bus::strobe(radio, cc1101bus::CC1101_SRX);
  if (!waitForRxState(radio, 30U)) {
    cc1101bus::strobe(radio, cc1101bus::CC1101_SIDLE);
    releaseRadioFabric();
    runtime->state = ReplayState::Idle;
    snprintf(runtime->status, sizeof(runtime->status), "RX START FAILED");
    ++runtime->stateVersion;
    return false;
  }

  int16_t floorSamples[24]{};
  for (uint8_t sample = 0; sample < 24U; ++sample) {
    floorSamples[sample] = rawRssiToDbm(
        cc1101bus::readRegister(radio, cc1101bus::CC1101_RSSI));
    delayMicroseconds(350U);
  }
  std::sort(floorSamples, floorSamples + 24U);
  runtime->noiseDbm = floorSamples[12U];
  runtime->thresholdDbm = static_cast<int16_t>(
      std::max<int16_t>(-96, std::min<int16_t>(
          -42, runtime->noiseDbm + 12)));

  // Reset capture state
  runtime->rawTimingCount = 0;
  gCaptureTimingCount = 0U;
  gCaptureStarted = false;
  gCapturePin = runtime->radioId == 0U ? CC1101_RADIO1_GDO0
                                      : CC1101_RADIO2_GDO0;
  gCaptureLastState = digitalRead(gCapturePin) == HIGH;
  gCaptureLastEdgeUs = micros();
  runtime->captureInterruptAttached = false;
  runtime->rssiConfidence = 0U;
  runtime->lastRssiSampleAtMs = 0U;
  runtime->squelchHoldUntilMs = 0U;
  runtime->presetStartedAtMs = millis();
  runtime->gdo0LastState = gCaptureLastState;
  runtime->gdo0LastTime = gCaptureLastEdgeUs;
  runtime->lastEdgeAtMs = millis();
  runtime->captureStarted = false;
  runtime->protocolName[0] = '\0';

  runtime->state = ReplayState::Listening;
  runtime->captureStartTime = millis();
  snprintf(runtime->status, sizeof(runtime->status),
           "AUTO %s // %d dBm",
           subghzpreset::presetName(runtime->preset),
           runtime->thresholdDbm);
  ++runtime->stateVersion;

  Serial.println("[CC1101 REPLAY] Started listening");

  return true;
}

void stopListening() {
  if (runtime == nullptr) return;
  if (runtime->state != ReplayState::Listening && runtime->state != ReplayState::Capturing) return;

  detachCaptureInterrupt();
  noInterrupts();
  uint16_t capturedCount = gCaptureTimingCount;
  const bool capturedStarted = gCaptureStarted;
  const bool finalState = gCaptureLastState;
  const uint32_t finalEdgeUs = gCaptureLastEdgeUs;
  interrupts();
  if (capturedStarted && capturedCount < subghzfile::MAX_RAW_TIMINGS) {
    const uint32_t elapsedUs = micros() - finalEdgeUs;
    // Preserve a manually stopped final pulse, but do not append the two-second
    // end-of-frame silence used by automatic capture completion.
    if (elapsedUs >= 35U && elapsedUs <= 100000U) {
      const int32_t bounded = static_cast<int32_t>(
          std::min<uint32_t>(elapsedUs, INT32_MAX));
      gCaptureTimings[capturedCount++] = finalState ? bounded : -bounded;
    }
  }
  runtime->rawTimingCount = capturedCount;
  for (uint16_t index = 0; index < capturedCount; ++index) {
    runtime->rawTimings[index] = gCaptureTimings[index];
  }

  // Stop RX
  cc1101bus::strobe(static_cast<cc1101bus::RadioId>(runtime->radioId), cc1101bus::CC1101_SIDLE);

  // Release CC1101
  releaseRadioFabric();

  if (runtime->modulationLocked && runtime->rawTimingCount >= 6U) {
    // Attempt protocol decode (simplified - just mark as RAW for now)
    runtime->state = ReplayState::RawCaptured;
    strcpy(runtime->protocolName, "RAW");
    snprintf(runtime->status, sizeof(runtime->status), "RAW CAPTURED (%u edges)", runtime->rawTimingCount);
  } else {
    runtime->rawTimingCount = 0U;
    runtime->state = ReplayState::Idle;
    snprintf(runtime->status, sizeof(runtime->status), "NO VALID MODULATION");
  }

  runtime->captureDurationMs = millis() - runtime->captureStartTime;
  ++runtime->stateVersion;

  Serial.printf("[CC1101 REPLAY] Stopped listening, captured %u edges\n", runtime->rawTimingCount);
}

void serviceCapture() {
  if (runtime == nullptr) return;
  if (runtime->state != ReplayState::Listening && runtime->state != ReplayState::Capturing) return;

  const uint32_t nowMs = millis();
  if (nowMs - runtime->lastRssiSampleAtMs >= 4U) {
    runtime->lastRssiSampleAtMs = nowMs;
    const auto radio = static_cast<cc1101bus::RadioId>(runtime->radioId);
    runtime->rssiDbm = rawRssiToDbm(
        cc1101bus::readRegister(radio, cc1101bus::CC1101_RSSI));
    if (runtime->rssiDbm >= runtime->thresholdDbm) {
      runtime->strongSignalSeen = true;
      runtime->rssiConfidence = std::min<uint8_t>(
          3U, static_cast<uint8_t>(runtime->rssiConfidence + 1U));
      if (runtime->rssiConfidence >= 2U) {
        runtime->squelchHoldUntilMs = nowMs + 160U;
        attachCaptureInterrupt();
      }
    } else {
      runtime->rssiConfidence = 0U;
      if (runtime->captureInterruptAttached &&
          static_cast<int32_t>(nowMs - runtime->squelchHoldUntilMs) >= 0) {
        detachCaptureInterrupt();
      }
      if (!runtime->captureStarted &&
          runtime->rssiDbm < runtime->thresholdDbm - 3) {
        runtime->noiseDbm = static_cast<int16_t>(
            (static_cast<int32_t>(runtime->noiseDbm) * 31 +
             runtime->rssiDbm) / 32);
        runtime->thresholdDbm = static_cast<int16_t>(
            std::max<int16_t>(-96, std::min<int16_t>(
                -42, runtime->noiseDbm + 12)));
      }
    }
  }

  const uint16_t capturedCount = gCaptureTimingCount;
  const bool captureStarted = gCaptureStarted;
  if (!runtime->modulationLocked && capturedCount >= 6U) {
    runtime->modulationLocked = true;
    snprintf(runtime->status, sizeof(runtime->status),
             "DETECTED // %s",
             subghzpreset::presetName(runtime->preset));
    ++runtime->stateVersion;
  }
  if (!runtime->modulationLocked && runtime->strongSignalSeen &&
      nowMs - runtime->presetStartedAtMs >= 220U &&
      capturedCount < 6U) {
    if (!advanceAutoPreset()) {
      stopListening();
    }
    return;
  }
  if (captureStarted && runtime->modulationLocked) {
    const uint16_t previewCount = std::min<uint16_t>(
        capturedCount, kReplayWaveformTimingCount);
    noInterrupts();
    for (uint16_t index = 0; index < previewCount; ++index) {
      runtime->rawTimings[index] = gCaptureTimings[index];
    }
    interrupts();
    runtime->rawTimingCount = capturedCount;
    if (!runtime->captureStarted) {
      runtime->captureStarted = true;
      runtime->state = ReplayState::Capturing;
      snprintf(runtime->status, sizeof(runtime->status), "CAPTURING // SELECT TO STOP");
      ++runtime->stateVersion;
    }
  }

  // Wait long enough for a user to press a remote and for multi-frame bursts
  // to finish. SELECT remains an immediate manual stop.
  const uint32_t idleUs = micros() - gCaptureLastEdgeUs;
  if ((!runtime->captureStarted &&
       millis() - runtime->captureStartTime >= 15000U) ||
      (runtime->captureStarted &&
       !runtime->captureInterruptAttached && idleUs >= 250000UL)) {
    stopListening();
  }

  if (capturedCount >= subghzfile::MAX_RAW_TIMINGS) {
    stopListening();
  }
}

bool replayCapture() {
  if (runtime == nullptr) return false;
  if (runtime->state != ReplayState::Decoded && runtime->state != ReplayState::RawCaptured) return false;
  if (runtime->rawTimingCount == 0) return false;

  // Acquire CC1101
  if (!acquireRadioFabric()) return false;

  // Reset CC1101
  cc1101bus::strobe(static_cast<cc1101bus::RadioId>(runtime->radioId), cc1101bus::CC1101_SRES);
  delay(10);

  // Apply preset for TX
  subghzpreset::applyPreset(runtime->radioId, runtime->preset, runtime->frequencyHz);
  applyReplayTxPower(static_cast<cc1101bus::RadioId>(runtime->radioId));

  runtime->state = ReplayState::Replaying;
  runtime->replayIndex = 0;
  runtime->replayStartTime = micros();
  snprintf(runtime->status, sizeof(runtime->status), "REPLAYING");
  ++runtime->stateVersion;

  const bool transmitted =
      sendRawWaveform(runtime->rawTimings, runtime->rawTimingCount);

  // Release CC1101
  releaseRadioFabric();

  // Return to previous state
  if (strcmp(runtime->protocolName, "RAW") == 0) {
    runtime->state = ReplayState::RawCaptured;
  } else {
    runtime->state = ReplayState::Decoded;
  }

  snprintf(runtime->status, sizeof(runtime->status),
           transmitted ? "REPLAY DONE" : "TX START FAILED");
  ++runtime->stateVersion;

  Serial.printf("[CC1101 REPLAY] Replay %s (asynchronous GDO0)\n",
                transmitted ? "complete" : "failed");

  return transmitted;
}

bool saveCapture() {
  if (runtime == nullptr) return false;
  if (runtime->state != ReplayState::Decoded && runtime->state != ReplayState::RawCaptured) return false;

  // Get next filename
  char filepath[128];
  if (!subghzfile::getNextFilename(storage_paths::kSubGhzCaptures, filepath, sizeof(filepath))) {
    snprintf(runtime->status, sizeof(runtime->status), "SAVE FAILED");
    return false;
  }

  // This object contains a 1024-entry RAW array and is too large for the
  // already-deep UI/loop stack. Keep it in PSRAM for the duration of the save.
  auto* data = static_cast<subghzfile::SubGhzFileData*>(heap_caps_calloc(
      1U, sizeof(subghzfile::SubGhzFileData),
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (data == nullptr) {
    snprintf(runtime->status, sizeof(runtime->status), "SAVE RAM FAILED");
    return false;
  }
  strcpy(data->filetype, strcmp(runtime->protocolName, "RAW") == 0 ?
         "Flipper SubGhz RAW File" : "Flipper SubGhz Key File");
  data->version = 1;
  data->frequencyHz = runtime->frequencyHz;
  strcpy(data->preset, subghzpreset::presetToFlipperString(runtime->preset));
  strcpy(data->protocol, runtime->protocolName);
  data->isRaw = (strcmp(runtime->protocolName, "RAW") == 0);

  if (!data->isRaw) {
    memcpy(data->keyData, runtime->keyData, runtime->keyLength);
    data->keyLength = runtime->keyLength;
    data->bitLength = runtime->bitLength;
    data->teUs = runtime->teUs;
  } else {
    memcpy(data->rawTimings, runtime->rawTimings,
           sizeof(int32_t) * runtime->rawTimingCount);
    data->rawTimingCount = runtime->rawTimingCount;
  }

  const bool written = subghzfile::writeSubFile(filepath, *data);
  heap_caps_free(data);
  if (!written) {
    snprintf(runtime->status, sizeof(runtime->status), "WRITE FAILED");
    return false;
  }

  snprintf(runtime->savedFilePath, sizeof(runtime->savedFilePath),
           "%s", filepath);
  snprintf(runtime->status, sizeof(runtime->status), "SAVED: %s", filepath);
  ++runtime->stateVersion;

  Serial.printf("[CC1101 REPLAY] Saved to %s\n", filepath);

  return true;
}

void fillSnapshot(ReplaySnapshot& snapshot) {
  if (runtime == nullptr) return;
  snapshot.cc1101Present = runtime->cc1101Present;
  snapshot.state = runtime->state;
  snapshot.frequencyHz = runtime->frequencyHz;
  snapshot.preset = runtime->preset;
  strcpy(snapshot.protocolName, runtime->protocolName);
  memcpy(snapshot.keyData, runtime->keyData, sizeof(runtime->keyData));
  snapshot.keyLength = runtime->keyLength;
  snapshot.bitLength = runtime->bitLength;
  snapshot.teUs = runtime->teUs;
  snapshot.rawTimingCount = runtime->rawTimingCount;
  snapshot.waveformTimingCount = std::min<uint16_t>(
      runtime->rawTimingCount, kReplayWaveformTimingCount);
  std::memcpy(snapshot.waveformTimings, runtime->rawTimings,
              sizeof(int32_t) * snapshot.waveformTimingCount);
  snapshot.stateVersion = runtime->stateVersion;
  snprintf(snapshot.status, sizeof(snapshot.status), "%s", runtime->status);
  strcpy(snapshot.savedFilePath, runtime->savedFilePath);
  snapshot.captureStartTime = runtime->captureStartTime;
  snapshot.captureDurationMs = runtime->captureDurationMs;
}

}  // anonymous namespace

void beginReplay() {
  if (runtime != nullptr && runtime->initialized) return;

  // Allocate runtime in PSRAM
  if (runtime == nullptr) {
    runtime = static_cast<ReplayRuntime*>(heap_caps_malloc(
        sizeof(ReplayRuntime), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (runtime == nullptr) {
      Serial.println("[CC1101 REPLAY] PSRAM allocation failed");
      return;
    }
    memset(runtime, 0, sizeof(ReplayRuntime));
  }
  if (gCaptureTimings == nullptr) {
    gCaptureTimings = static_cast<volatile int32_t*>(heap_caps_malloc(
        sizeof(int32_t) * subghzfile::MAX_RAW_TIMINGS,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (gCaptureTimings == nullptr) {
      Serial.println("[CC1101 REPLAY] ISR capture allocation failed");
    }
  }

  cc1101bus::begin();

  // Prefer the consistently stable CC-B for capture/replay, then fall back A.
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
  runtime->state = ReplayState::Idle;
  snprintf(runtime->status, sizeof(runtime->status),
            runtime->cc1101Present ? "IDLE" : "NO CC1101");
  ++runtime->stateVersion;

  Serial.printf("[CC1101 REPLAY] Init // CC1101=%s // RADIO=%c\n",
              runtime->cc1101Present ? "PRESENT" : "MISSING",
              runtime->radioId == 1U ? 'B' : 'A');
}

void serviceReplay() {
  if (runtime == nullptr) return;
  if (runtime->state == ReplayState::Listening || runtime->state == ReplayState::Capturing) {
    serviceCapture();
  }
}

bool handleReplayCommand(ReplayCommand command, ReplaySnapshot& snapshot) {
  if (runtime == nullptr || !runtime->initialized) beginReplay();
  if (runtime == nullptr) return false;

  switch (command) {
    case ReplayCommand::StartListening:
      if (startListening()) {
        fillSnapshot(snapshot);
        return true;
      }
      fillSnapshot(snapshot);
      return false;

    case ReplayCommand::StopListening:
      stopListening();
      fillSnapshot(snapshot);
      return true;

    case ReplayCommand::Replay:
      if (replayCapture()) {
        fillSnapshot(snapshot);
        return true;
      }
      fillSnapshot(snapshot);
      return false;

    case ReplayCommand::Save:
      if (saveCapture()) {
        fillSnapshot(snapshot);
        return true;
      }
      fillSnapshot(snapshot);
      return false;

    case ReplayCommand::SetFrequency:
      runtime->frequencyHz = snapshot.frequencyHz;
      snprintf(runtime->status, sizeof(runtime->status), "FREQ SET");
      ++runtime->stateVersion;
      fillSnapshot(snapshot);
      return true;

    case ReplayCommand::SetModulation:
      runtime->preset = snapshot.preset;
      snprintf(runtime->status, sizeof(runtime->status), "PRESET SET");
      ++runtime->stateVersion;
      fillSnapshot(snapshot);
      return true;

    case ReplayCommand::Shutdown:
      if (runtime->state == ReplayState::Listening || runtime->state == ReplayState::Capturing) {
        stopListening();
      }
      snprintf(runtime->status, sizeof(runtime->status), "SHUTDOWN");
      ++runtime->stateVersion;
      fillSnapshot(snapshot);
      return true;

    case ReplayCommand::Snapshot:
    default:
      refreshPresenceIfIdle();
      fillSnapshot(snapshot);
      return runtime->cc1101Present;
  }
}

const char* stateName(ReplayState state) {
  switch (state) {
    case ReplayState::Idle: return "IDLE";
    case ReplayState::Listening: return "LISTENING";
    case ReplayState::Capturing: return "CAPTURING";
    case ReplayState::Decoded: return "DECODED";
    case ReplayState::RawCaptured: return "RAW CAPTURED";
    case ReplayState::Replaying: return "REPLAYING";
    default: return "UNKNOWN";
  }
}

}  // namespace cc1101replay
}  // namespace skull
