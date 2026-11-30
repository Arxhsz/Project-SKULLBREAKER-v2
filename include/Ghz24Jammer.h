#pragma once

#include <Arduino.h>

namespace skull {

enum class JammerMode : uint8_t {
  Ble = 0,       // BLE advertising channels (37/38/39)
  Bluetooth = 1, // BT Classic AFH channels
  BleData = 2,   // BLE data channels (0-36)
  Wifi = 3,      // WiFi 2.4 GHz channels (1/6/11)
  Count,
};

enum class JammerCommand : uint8_t {
  Snapshot = 0,
  Start,
  Stop,
  SetMode,
  ModeNext,
  SweepToggle,
  Shutdown,
};

struct JammerSnapshot {
  bool radio1Present   = false;
  bool radio2Present   = false;
  bool running         = false;
  JammerMode mode      = JammerMode::Ble;
  bool sweepMode       = false;
  uint8_t radio1Channel = 0;
  uint8_t radio2Channel = 0;
  uint32_t hopCount     = 0;
  uint32_t stateVersion = 0;
  char status[48]       = "IDLE";
};

using JammerProvider = bool (*)(JammerCommand command, JammerSnapshot& snapshot);

void beginGhz24Jammer();
void serviceGhz24Jammer();
bool handleJammerCommand(JammerCommand command, JammerSnapshot& snapshot);

bool ghz24JammerRadio1Present();
bool ghz24JammerRadio2Present();
bool ghz24JammerRunning();

const char* jammerModeName(JammerMode mode);

}  // namespace skull