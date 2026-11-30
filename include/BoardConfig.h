#pragma once

#include <Arduino.h>

namespace skull {

// ============================================================
// VERIFIED PROJECT SKULLBREAKER V2 PIN MAP
// ============================================================

// ILI9341 TFT and integrated microSD share the SPI data pins.
constexpr uint8_t TFT_DC = 9;
constexpr uint8_t TFT_CS = 10;
constexpr uint8_t TFT_MOSI = 11;
constexpr uint8_t TFT_SCK = 12;
constexpr uint8_t TFT_MISO = 13;
constexpr uint8_t TFT_RST = 14;
constexpr uint8_t SD_CS = 8;
// The current TFT socket does not expose a card-detect switch. Firmware polls
// the mounted root every 1.2 s and safely unmounts after removal.
constexpr int8_t SD_CARD_DETECT_PIN = -1;

// GPIO18 drives the gate of the external IRF9510 P-channel MOSFET.
// The gate drive is active LOW: LOW = backlight ON, HIGH = backlight OFF.
// Keep a 100-330 ohm resistor in series with the gate and a 10k pull-up
// from Gate to Source so the backlight stays OFF while the ESP32 boots.
//
// Normal UI brightness uses high-frequency PWM. Screen-saver mode forces a
// steady fully-ON gate state instead of a dim PWM duty cycle, which removes
// the audible whine that only appeared while the saver was active.
constexpr uint8_t TFT_BACKLIGHT_PIN = 18;
constexpr uint8_t TFT_BACKLIGHT_PWM_CHANNEL = 5;
constexpr uint32_t TFT_BACKLIGHT_PWM_HZ = 40000;
constexpr uint8_t TFT_BACKLIGHT_PWM_BITS = 8;
constexpr bool TFT_BACKLIGHT_ACTIVE_LOW = true;

// Five-way navigation module. Buttons are active LOW.
constexpr uint8_t JOY_UP = 4;
constexpr uint8_t JOY_DOWN = 5;
constexpr uint8_t JOY_LEFT = 6;
constexpr uint8_t JOY_RIGHT = 7;
constexpr uint8_t JOY_SELECT = 15;
constexpr uint8_t BOOT_BUTTON = 0;

// The installed navigation board is mirrored when viewed from the front.
constexpr bool SWAP_LEFT_RIGHT = true;

// GPS UART. The existing GPS module TX remains connected to ESP32 GPIO16.
// GPIO20 adds the return path from the ESP32 to the GPS module RX input.
// No existing peripheral GPIO is moved.
constexpr uint8_t GPS_RX = 16;
constexpr uint8_t GPS_TX = 20;
constexpr uint8_t BUZZER_PIN = 21;

// The WS2812 status LED has one fixed purpose and one fixed pin. GPIO38 is no
// longer offered as an alternate LED output because it is dedicated to charger
// detection below.
constexpr uint8_t RGB_DEFAULT_PIN = 48;

// Dedicated battery and charger inputs. Each GPIO has one exact purpose.
//
// Battery voltage divider on GPIO19 / ADC2_CH8:
//   BAT+          -> 100k -> GPIO19
//   GPIO19        -> 100k -> GND
//   GPIO19        -> 100nF ceramic -> GND
//
// Charger-present divider on GPIO38:
//   Charger 5V+   -> 68k  -> GPIO38
//   GPIO38        -> 100k -> GND
//   GPIO38        -> 100nF ceramic -> GND (recommended)
//
// GPIO19 is sampled before Wi-Fi starts. During runtime, ADC2 sampling pauses
// while the Wi-Fi radio is active and the last trustworthy value remains
// visible. The battery estimator never stops or changes Wi-Fi/BLE operation.
// GPIO20 remains GPS TX. GPIO38 remains dedicated charger detection.
constexpr uint8_t BATTERY_ADC_PIN = 19;
constexpr uint8_t CHARGER_DETECT_PIN = 38;
constexpr bool CHARGER_DETECT_ACTIVE_HIGH = true;
constexpr uint16_t BATTERY_CAPACITY_MAH = 3000;
constexpr uint16_t BATTERY_ESTIMATED_CHARGE_MA = 750;
constexpr float BATTERY_DIVIDER_TOP_OHMS = 100000.0f;
constexpr float BATTERY_DIVIDER_BOTTOM_OHMS = 100000.0f;
constexpr float BATTERY_VOLTAGE_CALIBRATION = 1.0f;

// Dual Ebyte E01-2G4M27D / nRF24L01+ PA+LNA layout.
//
// Radio A uses the primary SPI2/FSPI controller together with the TFT and SD.
// It has its own CSN, and every Radio-A transaction uses the same project-wide
// SPI mutex as the display and storage drivers.
constexpr uint8_t NRF24_RADIO1_SCK = TFT_SCK;    // GPIO12
constexpr uint8_t NRF24_RADIO1_MISO = TFT_MISO;  // GPIO13
constexpr uint8_t NRF24_RADIO1_MOSI = TFT_MOSI;  // GPIO11
constexpr uint8_t NRF24_RADIO1_CE = 40;
constexpr uint8_t NRF24_RADIO1_CSN = 41;

// Radio B uses the second general-purpose SPI controller (SPI3/HSPI) and is
// electrically isolated from TFT/SD traffic.
// SPIClass::begin() order is SCK, MISO, MOSI, SS, so this resolves to
// begin(45, 3, 46, -1).
constexpr uint8_t NRF24_RADIO2_SCK = 45;
constexpr uint8_t NRF24_RADIO2_MISO = 3;
constexpr uint8_t NRF24_RADIO2_MOSI = 46;
constexpr uint8_t NRF24_RADIO2_CE = 42;
constexpr uint8_t NRF24_RADIO2_CSN = 47;

// Conservative clock speeds for reliable operation with PA/LNA modules.
// 4MHz normal operation, 1MHz for POST/probe to ensure reliable detection.
constexpr uint32_t NRF24_SPI_HZ = 4000000;
constexpr uint32_t NRF24_PROBE_SPI_HZ = 1000000;

// Both CC1101 Sub-GHz receivers share the existing SPI2/FSPI data lines and
// use independent chip-select pins. GPIO17 is reserved exclusively for
// CC1101-B CSn; never connect the GPS module TX output to it.
//
// GDO0 shares each nRF24's CE line. Firmware switches the pins between nRF CE
// outputs and CC1101 GDO inputs only after putting the other device into a
// safe state. GDO2 is not connected. Fit a 10k pull-up from each CC1101 CSn
// to 3.3V and a 10k pull-down on each shared CE/GDO0 line.
constexpr uint8_t CC1101_RADIO1_SCK = NRF24_RADIO1_SCK;
constexpr uint8_t CC1101_RADIO1_MISO = NRF24_RADIO1_MISO;
constexpr uint8_t CC1101_RADIO1_MOSI = NRF24_RADIO1_MOSI;
constexpr uint8_t CC1101_RADIO1_CS = 1;
constexpr uint8_t CC1101_RADIO1_GDO0 = NRF24_RADIO1_CE;  // GPIO40

constexpr uint8_t CC1101_RADIO2_SCK = NRF24_RADIO1_SCK;
constexpr uint8_t CC1101_RADIO2_MISO = NRF24_RADIO1_MISO;
constexpr uint8_t CC1101_RADIO2_MOSI = NRF24_RADIO1_MOSI;
constexpr uint8_t CC1101_RADIO2_CS = 17;
constexpr uint8_t CC1101_RADIO2_GDO0 = NRF24_RADIO2_CE;  // GPIO42

constexpr uint32_t CC1101_SPI_HZ = 2000000;
constexpr uint32_t CC1101_PROBE_SPI_HZ = 500000;

// Infrared tool hardware. GPIO2 drives a dedicated IRF9510 P-channel
// MOSFET, so the transmitter output is active LOW and idles HIGH. GPIO39
// receives the demodulated active-LOW output from the salvaged IR receiver.
constexpr uint8_t IR_TX_PIN = 2;
constexpr uint8_t IR_RX_PIN = 39;
constexpr bool IR_TX_ACTIVE_LOW = true;
constexpr uint32_t IR_CARRIER_HZ = 38000;

// Upright portrait for this panel. Colors stay non-inverted.
constexpr uint8_t DISPLAY_ROTATION = 2;
constexpr bool DISPLAY_INVERT_COLORS = false;
// The framebuffer is committed in completed blocks. The TFT now uses
// Arduino_HWSPI on the same SPIClass instance as the SD library, allowing
// transaction-safe sharing without a second driver resetting the peripheral.
constexpr uint32_t DISPLAY_SPI_HZ = 32000000;

}  // namespace skull
