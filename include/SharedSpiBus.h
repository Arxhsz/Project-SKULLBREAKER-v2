#pragma once

#include <Arduino.h>
#include "driver/gpio.h"
#include "BoardConfig.h"

namespace skull {
namespace sharedspi {

// All SPI2 peripherals must be actively deselected before another device may
// drive MISO. Reassert OUTPUT mode as part of every handoff so an accidental
// pin-mode change cannot leave a CS line weakly pulled up instead of driven.
inline void driveHigh(uint8_t pin) {
  pinMode(pin, OUTPUT);
  digitalWrite(pin, HIGH);
  gpio_set_drive_capability(static_cast<gpio_num_t>(pin), GPIO_DRIVE_CAP_3);
  digitalWrite(pin, HIGH);
}

inline void deselectAll() {
  driveHigh(TFT_CS);
  driveHigh(SD_CS);
  driveHigh(NRF24_RADIO1_CSN);
  driveHigh(CC1101_RADIO1_CS);
  driveHigh(CC1101_RADIO2_CS);
}

inline void selectOnly(uint8_t chipSelect) {
  deselectAll();
  delayMicroseconds(2U);
  digitalWrite(chipSelect, LOW);
  delayMicroseconds(1U);
}

inline void release(uint8_t chipSelect) {
  digitalWrite(chipSelect, HIGH);
  delayMicroseconds(2U);
}

}  // namespace sharedspi
}  // namespace skull
