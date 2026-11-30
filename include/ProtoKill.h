#pragma once

#include <Arduino.h>

namespace skull {

enum class ProtoKillProtocol : uint8_t {
  BleAdv      = 0,   // BLE adv channels 37/38/39 → NRF ch 2/26/80
  BleData     = 1,   // BLE data ch 0-36 → NRF ch 4,6,8,...,76
  BtClassic   = 2,   // BT AFH channels (21 ch)
  Wifi2_4G    = 3,   // WiFi ch 1/6/11 (15 NRF ch)
  Bluetooth5  = 4,   // BT5 extended — all 79 RF channels mapped to NRF
  Zigbee      = 5,   // Zigbee ch 11-26 → NRF ch 5,10,15,...,80
  FullBand    = 6,   // All 126 NRF channels — mice, keyboards, controllers, etc.
  Custom      = 7,   // User-defined single channel
  ProtocolCount,
};

enum class ProtoKillHopPattern : uint8_t {
  Random      = 0,   // esp_random() per hop
  Sequential  = 1,   // Walk 0→N→0→N
  PingPong    = 2,   // Bounce: 0→N→0→N (alternating direction)
  FocusFirst  = 3,   // 70% on first channel, 30% spread
  FocusLast   = 4,   // 70% on last channel, 30% spread
  HopPatternCount,
};

enum class ProtoKillCommand : uint8_t {
  Snapshot = 0,
  Start,
  Stop,
  SetProtocol,
  NextProtocol,
  PreviousProtocol,
  SetHopPattern,
  NextHopPattern,
  PreviousHopPattern,
  SetCustomChannel,  // For Custom protocol mode
  Shutdown,
};

struct ProtoKillSnapshot {
  bool radio1Present    = false;
  bool radio2Present    = false;
  bool running          = false;
  ProtoKillProtocol protocol    = ProtoKillProtocol::BleAdv;
  ProtoKillHopPattern hopPattern = ProtoKillHopPattern::Random;
  uint8_t customChannel = 10;  // For Custom mode
  uint8_t radio1Channel = 0;
  uint8_t radio2Channel = 0;
  uint32_t hopCount     = 0;
  uint32_t stateVersion = 0;
  char status[48]       = "IDLE";
  uint8_t channelCount  = 0;  // How many channels in current protocol
  uint8_t sweepIndex    = 0;
  int8_t  pingPongDir   = 1;  // +1 or -1 for PingPong
};

using ProtoKillProvider = bool (*)(ProtoKillCommand command, ProtoKillSnapshot& snapshot);

void beginProtoKill();
void serviceProtoKill();
bool handleProtoKillCommand(ProtoKillCommand command, ProtoKillSnapshot& snapshot);
const char* protoKillProtocolName(ProtoKillProtocol protocol);
const char* protoKillHopPatternName(ProtoKillHopPattern pattern);

}  // namespace skull
