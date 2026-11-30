#pragma once

#include <Arduino.h>
#include <SPI.h>
#include <freertos/FreeRTOS.h>

#include "BoardConfig.h"

namespace skull {
namespace nrf24bus {

enum class RadioId : uint8_t {
  RadioA = 0,
  RadioB,
};

enum class Owner : uint8_t {
  None = 0,
  PassiveSurvey,
  SubGhzSurvey,
  FutureTx,
};

struct RadioPins {
  uint8_t sck = 0;
  uint8_t miso = 0;
  uint8_t mosi = 0;
  uint8_t ce = 0;
  uint8_t csn = 0;
  bool sharesDisplayStorageBus = false;
};

// Initializes both radio buses, leaves CE as a pulled-down input, and drives
// CSN HIGH. An nRF operation claims CE as an output immediately before use.
// This function is idempotent and does not put either radio into transmit mode.
void begin();
bool initialized();

const RadioPins& pins(RadioId id);
SPIClass& spi(RadioId id);
const char* name(RadioId id);

// Two-value RF_CH write/readback probe. This rejects floating MISO values and
// is used by boot POST and manual diagnostics.
bool probe(RadioId id);

// Receive-only helpers used by the passive 2.4 GHz tools.
bool configurePassiveRx(RadioId id);
bool powerUpRx(RadioId id);
bool powerDown(RadioId id);
bool setChannel(RadioId id, uint8_t channel);
bool readRpd(RadioId id, bool& detected);
void setCe(RadioId id, bool enabled);

// Low-level register helpers retained for future authorized radio features.
// Each call obtains the correct per-controller lock and SPI transaction.
bool readRegister(RadioId id, uint8_t reg, uint8_t& value,
                  uint32_t clockHz = NRF24_SPI_HZ,
                  TickType_t timeout = pdMS_TO_TICKS(50));
bool writeRegister(RadioId id, uint8_t reg, uint8_t value,
                   uint32_t clockHz = NRF24_SPI_HZ,
                   TickType_t timeout = pdMS_TO_TICKS(50));
bool command(RadioId id, uint8_t command,
             uint32_t clockHz = NRF24_SPI_HZ,
             TickType_t timeout = pdMS_TO_TICKS(50));

// Transaction-safe access for another peripheral on either physical SPI bus.
// The corresponding nRF24 (and TFT/SD on SPI2) are deselected before CS is
// asserted. This lets the receive-only CC1101 pair reuse the established bus
// arbitration without changing any nRF24 RX or TX implementation.
bool transferPeripheral(RadioId busId,
                        uint8_t chipSelect,
                        const uint8_t* transmit,
                        uint8_t* receive,
                        size_t length,
                        uint32_t clockHz,
                        TickType_t timeout = pdMS_TO_TICKS(50),
                        uint16_t readyTimeoutUs = 0,
                        bool logChipSelect = false);

// Prevents the passive survey engine and a future TX implementation from
// owning the same radio hardware at the same time.
bool acquire(Owner owner, TickType_t timeout = pdMS_TO_TICKS(1000));
void release(Owner owner);
Owner owner();
const char* ownerName(Owner value);

// TX payload helper for packet flooding jammer
bool writePayload(RadioId id, const uint8_t* data, uint8_t length);

// REUSE_TX_PL command for CW jammer optimization
// This tells the nRF24L01+ to retransmit the last payload without FIFO reload
bool reUseTxPayload(RadioId id);

// CW (continuous wave) carrier methods for RF Clown-style jamming
bool startConstCarrier(RadioId id, uint8_t channel);
bool stopConstCarrier(RadioId id);

// Fast channel change for active jamming (no mutex, no transaction)
// Caller must own the bus. ~2-3μs vs ~50-100μs for setChannel().
void setChannelFast(RadioId id, uint8_t channel);

}  // namespace nrf24bus
}  // namespace skull
