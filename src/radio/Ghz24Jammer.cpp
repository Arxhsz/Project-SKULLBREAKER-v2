#include "Ghz24Jammer.h"

#include <Arduino.h>
#include "esp_wifi.h"
#include "Nrf24Bus.h"
#include "radio/RadioManager.h"

namespace skull {
namespace {

// ── RF Clown channel lists ─────────────────────────────────────────────
static const uint8_t kBLE_Channels[] = {2, 26, 80};  // BLE adv channels 37/38/39
static const uint8_t kBT_Channels[] = {32, 34, 46, 48, 50, 52, 0, 1, 2, 4, 6, 8, 22, 24, 26, 28, 30, 74, 76, 78, 80};
static const uint8_t kBleData_Channels[37] = {
  4,  6,  8, 10, 12, 14, 16, 18, 20,
  22, 24, 26, 28, 30, 32, 34, 36, 38, 40,
  42, 44, 46, 48, 50, 52, 54, 56, 58, 60,
  62, 64, 66, 68, 70, 72, 74, 76
};
static const uint8_t kWifi_Channels[] = {
  2, 7, 12, 17, 22,   // WiFi ch 1
  27, 32, 37, 42, 47,  // WiFi ch 6
  52, 57, 62, 67, 72   // WiFi ch 11
};

// ── Startup channel groups (RF Clown style) ─────────────────────────────
static const uint8_t kStartupGroup_A[] = {2, 5, 8, 11};
static const uint8_t kStartupGroup_B[] = {26, 29, 32, 35};

// ── Runtime state ───────────────────────────────────────────────────────
struct JammerRuntime {
  bool initialized      = false;
  bool radio1Present    = false;
  bool radio2Present    = false;
  bool running          = false;
  bool onboardParked    = false;
  JammerMode mode      = JammerMode::Ble;
  bool sweepMode       = false;
  uint8_t radio1Channel = 0;
  uint8_t radio2Channel = 0;
  uint32_t hopCount     = 0;
  uint32_t stateVersion = 0;
  uint32_t lastPresenceProbeAt = 0;
  char status[48]       = "IDLE";
  uint8_t sweepIndex    = 0;  // For sequential sweep
};

static JammerRuntime runtime;

// ── Probe ───────────────────────────────────────────────────────────────

void probeRadios() {
  nrf24bus::begin();
  runtime.radio1Present = nrf24bus::probe(nrf24bus::RadioId::RadioA);
  runtime.radio2Present = nrf24bus::probe(nrf24bus::RadioId::RadioB);
  if (runtime.radio1Present) nrf24bus::powerDown(nrf24bus::RadioId::RadioA);
  if (runtime.radio2Present) nrf24bus::powerDown(nrf24bus::RadioId::RadioB);
}

void refreshRadioPresenceIfIdle() {
  if (runtime.running || nrf24bus::owner() != nrf24bus::Owner::None) return;

  const uint32_t now = millis();
  if (now - runtime.lastPresenceProbeAt < 3000U) return;
  runtime.lastPresenceProbeAt = now;

  if (!nrf24bus::acquire(nrf24bus::Owner::FutureTx, pdMS_TO_TICKS(300))) return;
  const bool previousRadio1 = runtime.radio1Present;
  const bool previousRadio2 = runtime.radio2Present;
  probeRadios();
  nrf24bus::release(nrf24bus::Owner::FutureTx);

  if (previousRadio1 == runtime.radio1Present &&
      previousRadio2 == runtime.radio2Present) {
    return;
  }

  std::snprintf(runtime.status, sizeof(runtime.status),
                (runtime.radio1Present || runtime.radio2Present)
                    ? "IDLE"
                    : "NO RADIOS");
  ++runtime.stateVersion;
}

// ── Start / Stop ────────────────────────────────────────────────────────

bool startJammer() {
  if (runtime.running) return true;
  if (!runtime.radio1Present && !runtime.radio2Present) {
    std::snprintf(runtime.status, sizeof(runtime.status), "NO RADIOS");
    return false;
  }

  if (!radio::parkOnboardRadiosForExternalScan()) {
    std::snprintf(runtime.status, sizeof(runtime.status), "RADIO BUSY");
    return false;
  }
  runtime.onboardParked = true;

  if (!nrf24bus::acquire(nrf24bus::Owner::FutureTx, pdMS_TO_TICKS(1000))) {
    std::snprintf(runtime.status, sizeof(runtime.status), "BUS OWNED BY %s",
                  nrf24bus::ownerName(nrf24bus::owner()));
    if (runtime.onboardParked) {
      radio::releaseOnboardRadiosAfterExternalScan();
      runtime.onboardParked = false;
    }
    return false;
  }

  // Run startup channel groups on each radio
  if (runtime.radio1Present) {
    for (uint8_t i = 0; i < 4; i++) {
      nrf24bus::startConstCarrier(nrf24bus::RadioId::RadioA, kStartupGroup_A[i]);
      delay(10);
    }
    runtime.radio1Channel = kStartupGroup_A[3];
  }
  if (runtime.radio2Present) {
    for (uint8_t i = 0; i < 4; i++) {
      nrf24bus::startConstCarrier(nrf24bus::RadioId::RadioB, kStartupGroup_B[i]);
      delay(10);
    }
    runtime.radio2Channel = kStartupGroup_B[3];
  }

  runtime.running = true;
  runtime.hopCount = 0;

  const char* modeName = jammerModeName(runtime.mode);
  std::snprintf(runtime.status, sizeof(runtime.status), "%s JAMMING", modeName);
  ++runtime.stateVersion;
  Serial.printf("[JAMMER] CW carrier active -- %s\n", runtime.status);

  return true;
}

void stopJammer() {
  if (!runtime.running) return;

  std::snprintf(runtime.status, sizeof(runtime.status), "STOPPING");
  ++runtime.stateVersion;

  runtime.running = false;

  if (runtime.radio1Present) {
    nrf24bus::stopConstCarrier(nrf24bus::RadioId::RadioA);
  }
  if (runtime.radio2Present) {
    nrf24bus::stopConstCarrier(nrf24bus::RadioId::RadioB);
  }

  nrf24bus::release(nrf24bus::Owner::FutureTx);
  if (runtime.onboardParked) {
    radio::releaseOnboardRadiosAfterExternalScan();
    runtime.onboardParked = false;
  }

  std::snprintf(runtime.status, sizeof(runtime.status), "IDLE");
  ++runtime.stateVersion;
  Serial.println("[JAMMER] Stopped");
}

// ── Snapshot ────────────────────────────────────────────────────────────

void fillSnapshot(JammerSnapshot& snapshot) {
  snapshot.radio1Present  = runtime.radio1Present;
  snapshot.radio2Present  = runtime.radio2Present;
  snapshot.running        = runtime.running;
  snapshot.mode           = runtime.mode;
  snapshot.sweepMode      = runtime.sweepMode;
  snapshot.radio1Channel  = runtime.radio1Channel;
  snapshot.radio2Channel  = runtime.radio2Channel;
  snapshot.hopCount       = runtime.hopCount;
  snapshot.stateVersion   = runtime.stateVersion;
  std::snprintf(snapshot.status, sizeof(snapshot.status), "%s", runtime.status);
}

}  // anonymous namespace

// ════════════════════════════════════════════════════════════════════════
// Public interface
// ════════════════════════════════════════════════════════════════════════

void beginGhz24Jammer() {
  if (runtime.initialized) return;

  probeRadios();
  runtime.lastPresenceProbeAt = millis();
  runtime.initialized = true;
  runtime.running     = false;
  std::snprintf(runtime.status, sizeof(runtime.status),
                (runtime.radio1Present || runtime.radio2Present)
                    ? "IDLE"
                    : "NO RADIOS");
  ++runtime.stateVersion;

  Serial.printf(
      "[2.4GHZ-TX] Jammer init // A=%s SPI2 // B=%s SPI3\n",
      runtime.radio1Present ? "READY" : "MISSING",
      runtime.radio2Present ? "READY" : "MISSING");
}

void serviceGhz24Jammer() {
  if (!runtime.running) return;

  const uint8_t* channels;
  uint8_t chCount;
  switch (runtime.mode) {
    case JammerMode::Ble:       channels = kBLE_Channels;     chCount = 3;  break;
    case JammerMode::Bluetooth: channels = kBT_Channels;      chCount = 21; break;
    case JammerMode::BleData:   channels = kBleData_Channels; chCount = 37; break;
    case JammerMode::Wifi:      channels = kWifi_Channels;    chCount = 15; break;
    default: return;
  }

  uint8_t chA, chB;

  if (runtime.sweepMode) {
    chA = channels[runtime.sweepIndex];
    chB = channels[(runtime.sweepIndex + chCount / 2) % chCount];  // opposite side
    runtime.sweepIndex = (runtime.sweepIndex + 1) % chCount;
  } else {
    chA = channels[esp_random() % chCount];
    chB = channels[esp_random() % chCount];
  }

  if (runtime.radio1Present) {
    nrf24bus::setChannelFast(nrf24bus::RadioId::RadioA, chA);
    runtime.radio1Channel = chA;
  }
  if (runtime.radio2Present) {
    nrf24bus::setChannelFast(nrf24bus::RadioId::RadioB, chB);
    runtime.radio2Channel = chB;
  }

  runtime.hopCount++;
}

bool handleJammerCommand(JammerCommand command, JammerSnapshot& snapshot) {
  if (!runtime.initialized) beginGhz24Jammer();

  switch (command) {
    case JammerCommand::Start:
      startJammer();
      break;

    case JammerCommand::Stop:
    case JammerCommand::Shutdown:
      stopJammer();
      break;

    case JammerCommand::SetMode:
      if (runtime.running) {
        stopJammer();
        runtime.mode = snapshot.mode;
        startJammer();
      } else {
        runtime.mode = snapshot.mode;
      }
      std::snprintf(runtime.status, sizeof(runtime.status), "MODE CHANGED");
      ++runtime.stateVersion;
      break;

    case JammerCommand::ModeNext:
      if (runtime.running) {
        stopJammer();
        runtime.mode = static_cast<JammerMode>(
            (static_cast<uint8_t>(runtime.mode) + 1U) %
            static_cast<uint8_t>(JammerMode::Count));
        runtime.sweepIndex = 0;  // Reset sweep index on mode change
        startJammer();
      } else {
        runtime.mode = static_cast<JammerMode>(
            (static_cast<uint8_t>(runtime.mode) + 1U) %
            static_cast<uint8_t>(JammerMode::Count));
        runtime.sweepIndex = 0;
      }
      std::snprintf(runtime.status, sizeof(runtime.status), "MODE CHANGED");
      ++runtime.stateVersion;
      break;

    case JammerCommand::SweepToggle:
      runtime.sweepMode = !runtime.sweepMode;
      runtime.sweepIndex = 0;
      std::snprintf(runtime.status, sizeof(runtime.status), runtime.sweepMode ? "SWEEP ON" : "RANDOM ON");
      ++runtime.stateVersion;
      break;

    case JammerCommand::Snapshot:
      refreshRadioPresenceIfIdle();
      break;

    default:
      break;
  }

  fillSnapshot(snapshot);
  return runtime.radio1Present || runtime.radio2Present;
}

bool ghz24JammerRadio1Present()  { return runtime.radio1Present; }
bool ghz24JammerRadio2Present()  { return runtime.radio2Present; }
bool ghz24JammerRunning()        { return runtime.running; }

const char* jammerModeName(JammerMode mode) {
  switch (mode) {
    case JammerMode::Ble:       return "BLE";
    case JammerMode::Bluetooth: return "BT CLASSIC";
    case JammerMode::BleData:   return "BLE DATA";
    case JammerMode::Wifi:      return "WIFI";
    default:                     return "BLE";
  }
}

}  // namespace skull
