#pragma once

#include <Arduino.h>

namespace skull {

struct BatterySnapshot {
  bool valid = false;
  uint16_t batteryMv = 0;
  uint16_t adcPinMv = 0;
  uint16_t adcRaw = 0;
  uint8_t percent = 0;
  bool percentValid = false;
  bool percentHeld = false;
  bool externalPower = false;
  bool chargingEstimate = false;
  bool fullEstimate = false;
  uint16_t estimatedRemainingMah = 0;
  int16_t trendMvPerMinute = 0;
  uint32_t sampledAtMs = 0;
  uint32_t stateVersion = 0;
};

void beginBatteryMonitor();
void serviceBatteryMonitor();
BatterySnapshot batterySnapshot();

}  // namespace skull
