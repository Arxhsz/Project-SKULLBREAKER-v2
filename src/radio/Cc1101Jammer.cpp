#include "Cc1101Jammer.h"
#include "BoardConfig.h"
#include "Cc1101Bus.h"
#include "Nrf24Bus.h"
#include "SubGhzPreset.h"
#include <algorithm>
#include <cstring>

namespace skull {
namespace cc1101jammer {
namespace {

struct JammerRuntime {
  bool initialized = false;
  bool cc1101Present = false;
  bool running = false;
  uint32_t frequencyHz = 433920000;
  JammerModulation modulation = JammerModulation::OOK;
  subghzpreset::Preset preset = subghzpreset::Preset::Ook650Async;
  subghzpreset::FreqPreset freqPreset = subghzpreset::FreqPreset::Freq43392;
  uint8_t powerLevel = 5;  // 0 dBm default; level 0 is RF off.
  uint32_t stateVersion = 0;
  char status[48] = "IDLE";
  uint32_t startTime = 0;
  uint8_t radioId = 0;  // Use Radio1 by default
  bool hardwareClockAttached = false;
  bool nrfOwnerHeld = false;
  uint32_t lastPresenceProbeAt = 0;
};

static JammerRuntime runtime;

void refreshPresenceIfIdle() {
  if (runtime.running || cc1101bus::owner() != cc1101bus::Owner::None) return;
  const uint32_t now = millis();
  if (now - runtime.lastPresenceProbeAt < 3000U) return;
  runtime.lastPresenceProbeAt = now;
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
  if (present == runtime.cc1101Present &&
      (!present || radioId == runtime.radioId)) return;
  runtime.cc1101Present = present;
  runtime.radioId = radioId;
  std::snprintf(runtime.status, sizeof(runtime.status), "%s",
                present ? "IDLE" : "NO CC1101");
  ++runtime.stateVersion;
}

// Channels 0/4/5/6 belong to IR, backlight, and buzzer. Channel 3 is reserved
// here for the CC1101 asynchronous TX data input.
constexpr uint8_t kSubGhzTxLedcChannel = 3U;
constexpr uint32_t kSubGhzTxDataHz = 4000U;
constexpr uint8_t kSubGhzTxPwmBits = 8U;

uint8_t txDataPin(cc1101bus::RadioId radio) {
  return radio == cc1101bus::RadioId::Radio1
      ? CC1101_RADIO1_GDO0 : CC1101_RADIO2_GDO0;
}

bool startHardwareDataStream(cc1101bus::RadioId radio) {
  const uint8_t pin = txDataPin(radio);
  cc1101bus::setGDO0Mode(radio, false);
  if (runtime.modulation == JammerModulation::OOK) {
    // A constant logic 1 is the steady ON state of OOK. This produces the
    // stable carrier expected in the continuous-TX screen instead of an
    // intentionally rising/falling keyed envelope.
    digitalWrite(pin, HIGH);
    runtime.hardwareClockAttached = false;
    return true;
  }
  const double actualHz = ledcSetup(
      kSubGhzTxLedcChannel, kSubGhzTxDataHz, kSubGhzTxPwmBits);
  if (actualHz <= 0.0) return false;
  ledcAttachPin(pin, kSubGhzTxLedcChannel);
  ledcWrite(kSubGhzTxLedcChannel, 128U);
  runtime.hardwareClockAttached = true;
  return true;
}

void stopHardwareDataStream(cc1101bus::RadioId radio) {
  const uint8_t pin = txDataPin(radio);
  if (runtime.hardwareClockAttached) {
    ledcWrite(kSubGhzTxLedcChannel, 0U);
    ledcDetachPin(pin);
    runtime.hardwareClockAttached = false;
  }
  pinMode(pin, OUTPUT);
  digitalWrite(pin, LOW);
}

bool acquireRadioFabric() {
  if (!nrf24bus::acquire(nrf24bus::Owner::SubGhzSurvey,
                         pdMS_TO_TICKS(1000))) {
    snprintf(runtime.status, sizeof(runtime.status), "2.4G RADIO BUSY");
    return false;
  }
  runtime.nrfOwnerHeld = true;
  nrf24bus::powerDown(nrf24bus::RadioId::RadioA);
  nrf24bus::powerDown(nrf24bus::RadioId::RadioB);
  if (!cc1101bus::acquire(cc1101bus::Owner::Jammer,
                          pdMS_TO_TICKS(1000))) {
    nrf24bus::release(nrf24bus::Owner::SubGhzSurvey);
    runtime.nrfOwnerHeld = false;
    snprintf(runtime.status, sizeof(runtime.status), "SUB-GHZ RADIO BUSY");
    return false;
  }
  return true;
}

void releaseRadioFabric() {
  cc1101bus::release(cc1101bus::Owner::Jammer);
  if (runtime.nrfOwnerHeld) {
    nrf24bus::release(nrf24bus::Owner::SubGhzSurvey);
    runtime.nrfOwnerHeld = false;
  }
}

// PATABLE power levels (index 0-7)
static const uint8_t kPATable[] = {
  0x00,  // -30 dBm (off)
  0x03,  // ~-20 dBm
  0x0C,  // ~-15 dBm
  0x1D,  // ~-10 dBm
  0x34,  // ~-5 dBm
  0x51,  // 0 dBm
  0x85,  // +5 dBm
  0xC0   // +10 dBm (max)
};

void applyPowerTable(cc1101bus::RadioId radio, uint8_t level) {
  level = std::min<uint8_t>(level, 7U);
  uint8_t paTable[8]{};
  if (runtime.modulation == JammerModulation::OOK) {
    // In ASK/OOK, index 0 is the OFF level and index 1 is the ON level.
    // Writing power into index 0 made high settings alternate incorrectly.
    paTable[0] = 0x00U;
    paTable[1] = kPATable[level];
    cc1101bus::writeRegister(radio, cc1101bus::CC1101_FREND0, 0x11U);
  } else {
    paTable[0] = kPATable[level];
    cc1101bus::writeRegister(radio, cc1101bus::CC1101_FREND0, 0x10U);
  }
  cc1101bus::writePATable(radio, paTable);
}

bool waitForTxState(cc1101bus::RadioId radio,
                    uint32_t timeoutMs,
                    uint8_t& lastState) {
  return cc1101bus::waitForMarcState(
      radio, 0x13U, timeoutMs, &lastState);
}

bool enterTx(cc1101bus::RadioId radio, uint8_t& lastState) {
  for (uint8_t attempt = 0; attempt < 2U; ++attempt) {
    if (!cc1101bus::enterIdle(radio, 40U, &lastState)) continue;
    if (attempt > 0U) {
      cc1101bus::strobe(radio, cc1101bus::CC1101_SCAL);
      if (!cc1101bus::waitForMarcState(
              radio, 0x01U, 40U, &lastState)) continue;
    }
    cc1101bus::strobe(radio, cc1101bus::CC1101_STX);
    if (waitForTxState(radio, 40U, lastState)) return true;
    delay(2U);
  }
  return false;
}

bool configureContinuousTx(cc1101bus::RadioId radio, bool resetRadio) {
  if (resetRadio) {
    cc1101bus::strobe(radio, cc1101bus::CC1101_SRES);
    delay(10U);
  } else if (!cc1101bus::enterIdle(radio, 40U)) {
    // If the oscillator/state machine genuinely stopped, a reset gives the
    // full preset restore below a known IDLE starting point.
    cc1101bus::strobe(radio, cc1101bus::CC1101_SRES);
    delay(10U);
  }
  subghzpreset::applyPreset(
      runtime.radioId, runtime.preset, runtime.frequencyHz);
  // Asynchronous serial TX consumes the waveform directly from GDO0. It has
  // no packet/FIFO byte counter and therefore cannot underflow if UI/SD work
  // delays the Arduino loop.
  cc1101bus::writeRegister(
      radio, cc1101bus::CC1101_PKTCTRL0, 0x30U);
  cc1101bus::writeRegister(
      radio, cc1101bus::CC1101_IOCFG0, 0x2EU);
  applyPowerTable(radio, std::min<uint8_t>(runtime.powerLevel, 5U));

  if (!startHardwareDataStream(radio)) return false;
  uint8_t marcState = 0U;
  if (!enterTx(radio, marcState)) {
    stopHardwareDataStream(radio);
    return false;
  }
  if (runtime.powerLevel >= 6U) {
    delay(5U);
    applyPowerTable(radio, 6U);
  }
  if (runtime.powerLevel >= 7U) {
    delay(5U);
    applyPowerTable(radio, 7U);
  }
  return true;
}

bool startJammer() {
  if (runtime.running) return true;
  if (!runtime.cc1101Present) {
    snprintf(runtime.status, sizeof(runtime.status), "NO CC1101");
    return false;
  }
  
  // Acquire CC1101
  if (!acquireRadioFabric()) return false;
  
  const auto radio = static_cast<cc1101bus::RadioId>(runtime.radioId);
  if (!configureContinuousTx(radio, true)) {
    cc1101bus::enterIdle(radio, 40U);
    stopHardwareDataStream(radio);
    releaseRadioFabric();
    snprintf(runtime.status, sizeof(runtime.status), "TX START FAILED");
    ++runtime.stateVersion;
    return false;
  }
  
  runtime.running = true;
  runtime.startTime = millis();
  snprintf(runtime.status, sizeof(runtime.status), "JAMMING");
  ++runtime.stateVersion;
  
  Serial.printf("[CC1101 JAMMER] Started on %u Hz, power level %d\n",
              runtime.frequencyHz, runtime.powerLevel);
  
  return true;
}

void stopJammer() {
  if (!runtime.running) return;
  
  snprintf(runtime.status, sizeof(runtime.status), "STOPPING");
  ++runtime.stateVersion;

  const auto radio = static_cast<cc1101bus::RadioId>(runtime.radioId);
  const uint8_t version = cc1101bus::readStableStatusRegister(
      radio, cc1101bus::CC1101_VERSION);
  const uint8_t marcState = cc1101bus::readStableStatusRegister(
      radio, cc1101bus::CC1101_MARCSTATE) & 0x1FU;
  Serial.printf("[CC1101 JAMMER] Manual stop // VERSION=%02X MARCSTATE=%02X\n",
                static_cast<unsigned>(version),
                static_cast<unsigned>(marcState));
  
  // Stop TX
  cc1101bus::enterIdle(radio, 40U);
  stopHardwareDataStream(radio);
  
  runtime.running = false;
  
  // Release CC1101
  releaseRadioFabric();
  
  snprintf(runtime.status, sizeof(runtime.status), "IDLE");
  ++runtime.stateVersion;
  
  Serial.println("[CC1101 JAMMER] Stopped");
}

void fillSnapshot(JammerSnapshot& snapshot) {
  snapshot.cc1101Present = runtime.cc1101Present;
  snapshot.running = runtime.running;
  snapshot.frequencyHz = runtime.frequencyHz;
  snapshot.modulation = runtime.modulation;
  snapshot.preset = runtime.preset;
  snapshot.freqPreset = runtime.freqPreset;
  snapshot.powerLevel = runtime.powerLevel;
  snapshot.stateVersion = runtime.stateVersion;
  snprintf(snapshot.status, sizeof(snapshot.status), "%s", runtime.status);
  snapshot.startTime = runtime.startTime;
  if (runtime.running) {
    snapshot.elapsedMs = millis() - runtime.startTime;
  } else {
    snapshot.elapsedMs = 0;
  }
}

}  // anonymous namespace

void beginJammer() {
  if (runtime.initialized) return;
  
  cc1101bus::begin();
  
  // Prefer Radio2 for active TX. On the assembled unit CC-B has stable 0x14
  // identity reads while CC-A's shared-bus readback varies across cold boots.
  runtime.cc1101Present = cc1101bus::probe(cc1101bus::RadioId::Radio2);
  if (runtime.cc1101Present) {
    runtime.radioId = 1;
  } else {
    runtime.cc1101Present = cc1101bus::probe(cc1101bus::RadioId::Radio1);
    if (runtime.cc1101Present) {
      runtime.radioId = 0;
    }
  }
  
  runtime.initialized = true;
  runtime.running = false;
  snprintf(runtime.status, sizeof(runtime.status),
            runtime.cc1101Present ? "IDLE" : "NO CC1101");
  ++runtime.stateVersion;
  
  Serial.printf("[CC1101 JAMMER] Init // CC1101=%s // RADIO=%c\n",
              runtime.cc1101Present ? "PRESENT" : "MISSING",
              runtime.radioId == 1U ? 'B' : 'A');
}

void serviceJammer() {
  // Continuous TX is generated entirely by CC1101 + LEDC hardware. Do not
  // poll or strobe the radio while it is active: shared-bus read glitches must
  // never become a reason for firmware to interrupt a healthy transmission.
}

bool handleJammerCommand(JammerCommand command, JammerSnapshot& snapshot) {
  if (!runtime.initialized) beginJammer();
  
  switch (command) {
    case JammerCommand::Start:
      if (startJammer()) {
        fillSnapshot(snapshot);
        return true;
      }
      fillSnapshot(snapshot);
      return false;
      
    case JammerCommand::Stop:
      stopJammer();
      fillSnapshot(snapshot);
      return true;
      
    case JammerCommand::SetFrequency:
      runtime.frequencyHz = snapshot.frequencyHz;
      snprintf(runtime.status, sizeof(runtime.status), "FREQ SET");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;
      
    case JammerCommand::SetModulation:
      runtime.modulation = snapshot.modulation;
      // Map modulation to preset
      switch (snapshot.modulation) {
        case JammerModulation::OOK:
          runtime.preset = subghzpreset::Preset::Ook650Async;
          break;
        case JammerModulation::TwoFSK:
          runtime.preset = subghzpreset::Preset::TwoFSKDev476Async;
          break;
        default:
          runtime.preset = subghzpreset::Preset::Ook650Async;
          break;
      }
      snprintf(runtime.status, sizeof(runtime.status), "MOD SET");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;
      
    case JammerCommand::SetPower:
      runtime.powerLevel = snapshot.powerLevel;
      if (runtime.powerLevel > 7) runtime.powerLevel = 7;
      snprintf(runtime.status, sizeof(runtime.status), "POWER SET");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;
      
    case JammerCommand::NextFreqPreset:
      runtime.freqPreset = static_cast<subghzpreset::FreqPreset>(
          (static_cast<uint8_t>(runtime.freqPreset) + 1U) %
          static_cast<uint8_t>(subghzpreset::FreqPreset::Count));
      runtime.frequencyHz = subghzpreset::freqPresetToHz(runtime.freqPreset);
      snprintf(runtime.status, sizeof(runtime.status), "FREQ PRESET CHANGED");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;
      
    case JammerCommand::PreviousFreqPreset:
      runtime.freqPreset = static_cast<subghzpreset::FreqPreset>(
          (static_cast<uint8_t>(runtime.freqPreset) +
           static_cast<uint8_t>(subghzpreset::FreqPreset::Count) - 1U) %
          static_cast<uint8_t>(subghzpreset::FreqPreset::Count));
      runtime.frequencyHz = subghzpreset::freqPresetToHz(runtime.freqPreset);
      snprintf(runtime.status, sizeof(runtime.status), "FREQ PRESET CHANGED");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;
      
    case JammerCommand::NextModulation:
      runtime.modulation = static_cast<JammerModulation>(
          (static_cast<uint8_t>(runtime.modulation) + 1U) %
          static_cast<uint8_t>(JammerModulation::Count));
      // Update preset
      switch (runtime.modulation) {
        case JammerModulation::OOK:
          runtime.preset = subghzpreset::Preset::Ook650Async;
          break;
        case JammerModulation::TwoFSK:
          runtime.preset = subghzpreset::Preset::TwoFSKDev476Async;
          break;
        default:
          runtime.preset = subghzpreset::Preset::Ook650Async;
          break;
      }
      snprintf(runtime.status, sizeof(runtime.status), "MOD CHANGED");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;
      
    case JammerCommand::PreviousModulation:
      runtime.modulation = static_cast<JammerModulation>(
          (static_cast<uint8_t>(runtime.modulation) +
           static_cast<uint8_t>(JammerModulation::Count) - 1U) %
          static_cast<uint8_t>(JammerModulation::Count));
      switch (runtime.modulation) {
        case JammerModulation::OOK:
          runtime.preset = subghzpreset::Preset::Ook650Async;
          break;
        case JammerModulation::TwoFSK:
          runtime.preset = subghzpreset::Preset::TwoFSKDev476Async;
          break;
        default:
          runtime.preset = subghzpreset::Preset::Ook650Async;
          break;
      }
      snprintf(runtime.status, sizeof(runtime.status), "MOD CHANGED");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;
      
    case JammerCommand::Shutdown:
      if (runtime.running) stopJammer();
      snprintf(runtime.status, sizeof(runtime.status), "SHUTDOWN");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;
      
    case JammerCommand::Snapshot:
    default:
      refreshPresenceIfIdle();
      fillSnapshot(snapshot);
      return runtime.cc1101Present;
  }
}

const char* modulationName(JammerModulation mod) {
  switch (mod) {
    case JammerModulation::OOK: return "OOK";
    case JammerModulation::TwoFSK: return "2-FSK";
    default: return "UNKNOWN";
  }
}

const char* powerLevelName(uint8_t powerLevel) {
  static const char* const kNames[] = {
      "RF OFF", "-20 dBm", "-15 dBm", "-10 dBm",
      "-5 dBm", "0 dBm", "+5 dBm", "+10 dBm"};
  return kNames[std::min<uint8_t>(powerLevel, 7U)];
}

}  // namespace cc1101jammer
}  // namespace skull
