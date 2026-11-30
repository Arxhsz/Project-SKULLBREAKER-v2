#include "ProtoKill.h"

#include <Arduino.h>
#include "esp_wifi.h"
#include "Nrf24Bus.h"
#include "radio/RadioManager.h"

namespace skull {
namespace {

// ── Protocol channel lists ─────────────────────────────────────────────
static const uint8_t kBleAdv_Channels[] = {2, 26, 80};  // BLE adv channels 37/38/39
static const uint8_t kBleData_Channels[37] = {
  4,  6,  8, 10, 12, 14, 16, 18, 20,
  22, 24, 26, 28, 30, 32, 34, 36, 38, 40,
  42, 44, 46, 48, 50, 52, 54, 56, 58, 60,
  62, 64, 66, 68, 70, 72, 74, 76
};
static const uint8_t kBtClassic_Channels[] = {32, 34, 46, 48, 50, 52, 0, 1, 2, 4, 6, 8, 22, 24, 26, 28, 30, 74, 76, 78, 80};
static const uint8_t kWifi2_4G_Channels[] = {
  2, 7, 12, 17, 22,   // WiFi ch 1
  27, 32, 37, 42, 47,  // WiFi ch 6
  52, 57, 62, 67, 72   // WiFi ch 11
};
static const uint8_t kZigbee_Channels[] = {
  5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80
};
static uint8_t kFullBand_Channels[126];
// BT5: all 79 RF channels mapped to NRF (BT RF ch N = 2402+N*2 MHz, NRF ch X = 2400+X MHz)
// X = 2 + N*2 = 2*(N+1). BT RF ch 0-78 → NRF ch 2-158, but NRF only goes to 125.
// We'll map BT RF ch 0-61 to NRF ch 2-124 (62 channels cover 2402-2424 MHz)
static uint8_t kBluetooth5_Channels[62];
static uint8_t kCustom_Channels[1] = {10};  // Default, updated by SetCustomChannel

// ── Runtime state ───────────────────────────────────────────────────────
struct ProtoKillRuntime {
  bool initialized      = false;
  bool radio1Present    = false;
  bool radio2Present    = false;
  bool running          = false;
  bool onboardParked    = false;
  ProtoKillProtocol protocol = ProtoKillProtocol::BleAdv;
  ProtoKillHopPattern hopPattern = ProtoKillHopPattern::Random;
  uint8_t customChannel = 10;
  uint8_t radio1Channel = 0;
  uint8_t radio2Channel = 0;
  uint32_t hopCount     = 0;
  uint32_t stateVersion = 0;
  uint32_t lastPresenceProbeAt = 0;
  char status[48]       = "IDLE";
  uint8_t channelCount  = 0;
  uint8_t sweepIndex    = 0;
  int8_t  pingPongDir   = 1;
};

static ProtoKillRuntime runtime;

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

// ── Protocol channel lookup ─────────────────────────────────────────────

void getProtocolChannels(ProtoKillProtocol protocol, const uint8_t*& channels, uint8_t& count) {
  switch (protocol) {
    case ProtoKillProtocol::BleAdv:
      channels = kBleAdv_Channels;
      count = 3;
      break;
    case ProtoKillProtocol::BleData:
      channels = kBleData_Channels;
      count = 37;
      break;
    case ProtoKillProtocol::BtClassic:
      channels = kBtClassic_Channels;
      count = 21;
      break;
    case ProtoKillProtocol::Wifi2_4G:
      channels = kWifi2_4G_Channels;
      count = 15;
      break;
    case ProtoKillProtocol::Bluetooth5:
      channels = kBluetooth5_Channels;
      count = 62;
      break;
    case ProtoKillProtocol::Zigbee:
      channels = kZigbee_Channels;
      count = 16;
      break;
    case ProtoKillProtocol::FullBand:
      channels = kFullBand_Channels;
      count = 126;
      break;
    case ProtoKillProtocol::Custom:
      kCustom_Channels[0] = runtime.customChannel;
      channels = kCustom_Channels;
      count = 1;
      break;
    default:
      channels = kBleAdv_Channels;
      count = 3;
      break;
  }
}

// ── Hop pattern application ─────────────────────────────────────────────

uint8_t applyHopPattern(ProtoKillHopPattern pattern,
                         const uint8_t* channels,
                         uint8_t chCount,
                         uint8_t* sweepIndex,
                         int8_t* pingPongDir,
                         uint8_t radioOffset) {
  switch (pattern) {
    case ProtoKillHopPattern::Random:
      return channels[esp_random() % chCount];

    case ProtoKillHopPattern::Sequential:
      *sweepIndex = (*sweepIndex + 1U) % chCount;
      return channels[(*sweepIndex + radioOffset) % chCount];

    case ProtoKillHopPattern::PingPong:
      *sweepIndex = (*sweepIndex + *pingPongDir + chCount) % chCount;
      if (*sweepIndex == 0 || *sweepIndex == chCount - 1) {
        *pingPongDir = -*pingPongDir;
      }
      return channels[*sweepIndex];

    case ProtoKillHopPattern::FocusFirst:
      return (esp_random() % 10 < 7) ? channels[0] : channels[esp_random() % chCount];

    case ProtoKillHopPattern::FocusLast:
      return (esp_random() % 10 < 7) ? channels[chCount - 1] : channels[esp_random() % chCount];

    default:
      return channels[esp_random() % chCount];
  }
}

// ── Start/Stop ─────────────────────────────────────────────────────────

bool startProtoKill() {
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

  // Get current protocol channels
  const uint8_t* channels;
  uint8_t chCount;
  getProtocolChannels(runtime.protocol, channels, chCount);
  runtime.channelCount = chCount;

  // Start CW carrier on first channel for each radio
  if (runtime.radio1Present) {
    nrf24bus::startConstCarrier(nrf24bus::RadioId::RadioA, channels[0]);
    delay(10);
    runtime.radio1Channel = channels[0];
  }
  if (runtime.radio2Present) {
    nrf24bus::startConstCarrier(nrf24bus::RadioId::RadioB, channels[0]);
    delay(10);
    runtime.radio2Channel = channels[0];
  }

  runtime.running = true;
  runtime.hopCount = 0;
  runtime.sweepIndex = 0;
  runtime.pingPongDir = 1;

  const char* protoName = protoKillProtocolName(runtime.protocol);
  std::snprintf(runtime.status, sizeof(runtime.status), "%s JAMMING", protoName);
  ++runtime.stateVersion;
  Serial.printf("[PROTOKILL] CW carrier active -- %s\n", runtime.status);

  return true;
}

void stopProtoKill() {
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
  Serial.println("[PROTOKILL] Stopped");
}

// ── Snapshot ────────────────────────────────────────────────────────────

void fillSnapshot(ProtoKillSnapshot& snapshot) {
  snapshot.radio1Present  = runtime.radio1Present;
  snapshot.radio2Present  = runtime.radio2Present;
  snapshot.running        = runtime.running;
  snapshot.protocol       = runtime.protocol;
  snapshot.hopPattern     = runtime.hopPattern;
  snapshot.customChannel  = runtime.customChannel;
  snapshot.radio1Channel  = runtime.radio1Channel;
  snapshot.radio2Channel  = runtime.radio2Channel;
  snapshot.hopCount       = runtime.hopCount;
  snapshot.stateVersion   = runtime.stateVersion;
  std::snprintf(snapshot.status, sizeof(snapshot.status), "%s", runtime.status);
  snapshot.channelCount   = runtime.channelCount;
  snapshot.sweepIndex     = runtime.sweepIndex;
  snapshot.pingPongDir    = runtime.pingPongDir;
}

}  // anonymous namespace

// ════════════════════════════════════════════════════════════════════════
// Public interface
// ════════════════════════════════════════════════════════════════════════

void beginProtoKill() {
  if (runtime.initialized) return;

  // Initialize BT5 channel mapping
  for (uint8_t i = 0; i < 62; i++) {
    kBluetooth5_Channels[i] = 2 + i * 2;  // BT RF ch i → NRF ch 2+i*2
  }

  // Initialize FullBand channel mapping
  for (uint8_t i = 0; i < 126; i++) {
    kFullBand_Channels[i] = i;  // NRF ch 0-125 = 2400-2525 MHz
  }

  probeRadios();
  runtime.lastPresenceProbeAt = millis();
  const uint8_t* channels = nullptr;
  uint8_t channelCount = 0;
  getProtocolChannels(runtime.protocol, channels, channelCount);
  runtime.channelCount = channelCount;
  runtime.initialized = true;
  runtime.running     = false;
  std::snprintf(runtime.status, sizeof(runtime.status),
                (runtime.radio1Present || runtime.radio2Present)
                    ? "IDLE"
                    : "NO RADIOS");
  ++runtime.stateVersion;

  Serial.printf(
      "[PROTOKILL] Init // A=%s SPI2 // B=%s SPI3\n",
      runtime.radio1Present ? "READY" : "MISSING",
      runtime.radio2Present ? "READY" : "MISSING");
}

void serviceProtoKill() {
  if (!runtime.running) return;

  // Get channel list from current protocol
  const uint8_t* channels;
  uint8_t chCount;
  getProtocolChannels(runtime.protocol, channels, chCount);

  // Apply hop pattern to pick chA and chB
  // Use local copies of sweepIndex/pingPongDir to avoid double-advancing shared state
  uint8_t sweepIndexA = runtime.sweepIndex;
  int8_t pingPongDirA = runtime.pingPongDir;
  uint8_t chA = applyHopPattern(runtime.hopPattern, channels, chCount,
                                &sweepIndexA, &pingPongDirA, 0);

  uint8_t sweepIndexB = runtime.sweepIndex;
  int8_t pingPongDirB = runtime.pingPongDir;
  uint8_t chB = applyHopPattern(runtime.hopPattern, channels, chCount,
                                &sweepIndexB, &pingPongDirB, 1);

  // Update shared state once per hop (using radio A's mutated state)
  runtime.sweepIndex = sweepIndexA;
  runtime.pingPongDir = pingPongDirA;

  // Hop both radios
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

bool handleProtoKillCommand(ProtoKillCommand command, ProtoKillSnapshot& snapshot) {
  if (!runtime.initialized) beginProtoKill();

  switch (command) {
    case ProtoKillCommand::Start:
      if (startProtoKill()) {
        fillSnapshot(snapshot);
        return true;
      }
      fillSnapshot(snapshot);
      return false;

    case ProtoKillCommand::Stop:
      stopProtoKill();
      fillSnapshot(snapshot);
      return true;

    case ProtoKillCommand::SetProtocol:
      // Protocol is set directly via snapshot
      runtime.protocol = snapshot.protocol;
      runtime.channelCount = snapshot.channelCount;
      runtime.sweepIndex = 0;
      runtime.pingPongDir = 1;
      std::snprintf(runtime.status, sizeof(runtime.status), "PROTOCOL SET");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;

    case ProtoKillCommand::NextProtocol:
      if (runtime.running) {
        stopProtoKill();
        runtime.protocol = static_cast<ProtoKillProtocol>(
            (static_cast<uint8_t>(runtime.protocol) + 1U) %
            static_cast<uint8_t>(ProtoKillProtocol::ProtocolCount));
        const uint8_t* channels;
        uint8_t chCount;
        getProtocolChannels(runtime.protocol, channels, chCount);
        runtime.channelCount = chCount;
        runtime.sweepIndex = 0;
        runtime.pingPongDir = 1;
        startProtoKill();
      } else {
        runtime.protocol = static_cast<ProtoKillProtocol>(
            (static_cast<uint8_t>(runtime.protocol) + 1U) %
            static_cast<uint8_t>(ProtoKillProtocol::ProtocolCount));
        const uint8_t* channels;
        uint8_t chCount;
        getProtocolChannels(runtime.protocol, channels, chCount);
        runtime.channelCount = chCount;
        runtime.sweepIndex = 0;
        runtime.pingPongDir = 1;
      }
      std::snprintf(runtime.status, sizeof(runtime.status), "PROTOCOL CHANGED");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;

    case ProtoKillCommand::PreviousProtocol:
      if (runtime.running) {
        stopProtoKill();
        runtime.protocol = static_cast<ProtoKillProtocol>(
            (static_cast<uint8_t>(runtime.protocol) +
             static_cast<uint8_t>(ProtoKillProtocol::ProtocolCount) - 1U) %
            static_cast<uint8_t>(ProtoKillProtocol::ProtocolCount));
        const uint8_t* channels;
        uint8_t chCount;
        getProtocolChannels(runtime.protocol, channels, chCount);
        runtime.channelCount = chCount;
        runtime.sweepIndex = 0;
        runtime.pingPongDir = 1;
        startProtoKill();
      } else {
        runtime.protocol = static_cast<ProtoKillProtocol>(
            (static_cast<uint8_t>(runtime.protocol) +
             static_cast<uint8_t>(ProtoKillProtocol::ProtocolCount) - 1U) %
            static_cast<uint8_t>(ProtoKillProtocol::ProtocolCount));
        const uint8_t* channels;
        uint8_t chCount;
        getProtocolChannels(runtime.protocol, channels, chCount);
        runtime.channelCount = chCount;
        runtime.sweepIndex = 0;
        runtime.pingPongDir = 1;
      }
      std::snprintf(runtime.status, sizeof(runtime.status), "PROTOCOL CHANGED");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;

    case ProtoKillCommand::SetHopPattern:
      runtime.hopPattern = snapshot.hopPattern;
      runtime.sweepIndex = 0;
      runtime.pingPongDir = 1;
      std::snprintf(runtime.status, sizeof(runtime.status), "PATTERN SET");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;

    case ProtoKillCommand::NextHopPattern:
      runtime.hopPattern = static_cast<ProtoKillHopPattern>(
          (static_cast<uint8_t>(runtime.hopPattern) + 1U) %
          static_cast<uint8_t>(ProtoKillHopPattern::HopPatternCount));
      runtime.sweepIndex = 0;
      runtime.pingPongDir = 1;
      std::snprintf(runtime.status, sizeof(runtime.status), "PATTERN CHANGED");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;

    case ProtoKillCommand::PreviousHopPattern:
      runtime.hopPattern = static_cast<ProtoKillHopPattern>(
          (static_cast<uint8_t>(runtime.hopPattern) +
           static_cast<uint8_t>(ProtoKillHopPattern::HopPatternCount) - 1U) %
          static_cast<uint8_t>(ProtoKillHopPattern::HopPatternCount));
      runtime.sweepIndex = 0;
      runtime.pingPongDir = 1;
      std::snprintf(runtime.status, sizeof(runtime.status), "PATTERN CHANGED");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;

    case ProtoKillCommand::SetCustomChannel:
      runtime.customChannel = snapshot.customChannel;
      if (runtime.customChannel > 125) runtime.customChannel = 125;
      std::snprintf(runtime.status, sizeof(runtime.status), "CUSTOM CH SET");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;

    case ProtoKillCommand::Shutdown:
      if (runtime.running) stopProtoKill();
      std::snprintf(runtime.status, sizeof(runtime.status), "SHUTDOWN");
      ++runtime.stateVersion;
      fillSnapshot(snapshot);
      return true;

    case ProtoKillCommand::Snapshot:
      refreshRadioPresenceIfIdle();
      fillSnapshot(snapshot);
      return runtime.radio1Present || runtime.radio2Present;

    default:
      fillSnapshot(snapshot);
      return runtime.radio1Present || runtime.radio2Present;
  }
}

const char* protoKillProtocolName(ProtoKillProtocol protocol) {
  switch (protocol) {
    case ProtoKillProtocol::BleAdv:     return "BLE ADV";
    case ProtoKillProtocol::BleData:    return "BLE DATA";
    case ProtoKillProtocol::BtClassic:  return "BT CLASSIC";
    case ProtoKillProtocol::Wifi2_4G:   return "WIFI 2.4G";
    case ProtoKillProtocol::Bluetooth5: return "BT5 EXTENDED";
    case ProtoKillProtocol::Zigbee:     return "ZIGBEE";
    case ProtoKillProtocol::FullBand:   return "FULL BAND";
    case ProtoKillProtocol::Custom:     return "CUSTOM";
    default:                            return "BLE ADV";
  }
}

const char* protoKillHopPatternName(ProtoKillHopPattern pattern) {
  switch (pattern) {
    case ProtoKillHopPattern::Random:     return "RANDOM";
    case ProtoKillHopPattern::Sequential: return "SEQUENTIAL";
    case ProtoKillHopPattern::PingPong:   return "PING PONG";
    case ProtoKillHopPattern::FocusFirst: return "FOCUS FIRST";
    case ProtoKillHopPattern::FocusLast:  return "FOCUS LAST";
    default:                              return "RANDOM";
  }
}

}  // namespace skull
