#include "Nrf24Bus.h"

#include <freertos/semphr.h>
#include "driver/gpio.h"

#include "BoardConfig.h"
#include "SharedSpiBus.h"

namespace skull {

// Defined in main.cpp and used by every TFT/SD transaction. Radio A joins the
// same lock because it is physically connected to the SPI2/FSPI data lines.
extern SemaphoreHandle_t sharedSpiMutex;

namespace nrf24bus {
namespace {

constexpr uint8_t kCmdReadRegister  = 0x00U;
constexpr uint8_t kCmdWriteRegister = 0x20U;
constexpr uint8_t kCmdFlushRx       = 0xE2U;
constexpr uint8_t kRegConfig        = 0x00U;
constexpr uint8_t kRegEnAa          = 0x01U;
constexpr uint8_t kRegEnRxAddr      = 0x02U;
constexpr uint8_t kRegSetupAw       = 0x03U;
constexpr uint8_t kRegSetupRetr     = 0x04U;
constexpr uint8_t kRegRfChannel     = 0x05U;
constexpr uint8_t kRegRfSetup       = 0x06U;
constexpr uint8_t kRegStatus        = 0x07U;
constexpr uint8_t kRegRpd           = 0x09U;
constexpr uint8_t kRegDynpd         = 0x1CU;
constexpr uint8_t kRegFeature       = 0x1DU;

// Power-down with PRIM_RX=1 so the radio stays in a known RX-standby state.
constexpr uint8_t kConfigPowerDownRx = 0x71U;
// RX mode: PWR_UP=1, PRIM_RX=1, EN_CRC=1, CRCO=1, IRQs enabled.
constexpr uint8_t kConfigPowerUpRx   = 0x73U;

// TX mode for CW jamming: PWR_UP=1, PRIM_RX=0, NO CRC (EN_CRC=0).
// Previous value 0x0E had EN_CRC=1 which interferes with CONT_WAVE on SI24R1.
constexpr uint8_t kConfigPowerUpTx   = 0x02U;

constexpr uint8_t kStatusClearAll = 0x70U;

// RF_SETUP without CONT_WAVE: 2Mbps + max internal PA.
//   Bit 5 RF_DR_LOW=1, Bit 3 RF_DR_HIGH=0 -> 2 Mbps
//   Bits 2-1 RF_PWR=11 (0 dBm internal)
//   Bit 0 = 1 -> SI24R1 5th power level (~+3dBm internal vs 0dBm)
//     (nRF24L01+ treats bit 0 as obsolete; SI24R1 uses it)
//   = 0x27
// Previous value 0x8E was 250kbps + CONT_WAVE which locked the SI24R1 PLL
// and produced ZERO RF output.
constexpr uint8_t kRfSetupBase = 0x27U;

// RF_SETUP with CONT_WAVE enabled (bit 7).
// Must be written LAST, after CONFIG puts chip in TX standby mode,
// so the PLL has already locked to the channel frequency.
//   0x27 | 0x80 = 0xA7
constexpr uint8_t kRfSetupCw = 0xA7U;

const RadioPins kRadioA{
    NRF24_RADIO1_SCK,
    NRF24_RADIO1_MISO,
    NRF24_RADIO1_MOSI,
    NRF24_RADIO1_CE,
    NRF24_RADIO1_CSN,
    true};

const RadioPins kRadioB{
    NRF24_RADIO2_SCK,
    NRF24_RADIO2_MISO,
    NRF24_RADIO2_MOSI,
    NRF24_RADIO2_CE,
    NRF24_RADIO2_CSN,
    false};

SPIClass gRadioBSpi(HSPI);
SemaphoreHandle_t gRadioBMutex = nullptr;
SemaphoreHandle_t gOwnerMutex  = nullptr;
Owner gOwner   = Owner::None;
bool gInitialized = false;

const RadioPins& config(RadioId id) {
  return id == RadioId::RadioA ? kRadioA : kRadioB;
}

void claimCeOutput(RadioId id) {
  const uint8_t pin = config(id).ce;
  pinMode(pin, OUTPUT);
  gpio_set_level(static_cast<gpio_num_t>(pin), 0);
}

SPIClass& controller(RadioId id) {
  return id == RadioId::RadioA ? SPI : gRadioBSpi;
}

SemaphoreHandle_t busMutex(RadioId id) {
  return id == RadioId::RadioA ? sharedSpiMutex : gRadioBMutex;
}

class BusTransaction {
 public:
  BusTransaction(RadioId id, uint32_t clockHz, TickType_t timeout)
      : id_(id), bus_(&controller(id)) {
    SemaphoreHandle_t mutex = busMutex(id_);
    if (mutex != nullptr) {
      locked_ = xSemaphoreTake(mutex, timeout) == pdTRUE;
      if (!locked_) return;
    } else {
      locked_ = true;
    }

    const RadioPins& radio = config(id_);
    if (radio.sharesDisplayStorageBus) {
      // Radio A shares SPI2 with the display, SD card, and both CC1101s.
      // Deselect every sibling before starting the nRF transaction.
      sharedspi::deselectAll();
    }
    digitalWrite(radio.csn, HIGH);
    bus_->beginTransaction(SPISettings(clockHz, MSBFIRST, SPI_MODE0));
    active_ = true;
  }

  ~BusTransaction() {
    if (active_) bus_->endTransaction();
    if (locked_) {
      SemaphoreHandle_t mutex = busMutex(id_);
      if (mutex != nullptr) xSemaphoreGive(mutex);
    }
  }

  bool active() const { return active_; }
  SPIClass& bus() { return *bus_; }

 private:
  RadioId id_;
  SPIClass* bus_ = nullptr;
  bool locked_ = false;
  bool active_ = false;
};

uint8_t readRegisterInTransaction(RadioId id, SPIClass& bus, uint8_t reg) {
  const RadioPins& radio = config(id);
  gpio_set_level((gpio_num_t)radio.csn, 0);
  bus.transfer(static_cast<uint8_t>(kCmdReadRegister | (reg & 0x1FU)));
  const uint8_t value = bus.transfer(0xFFU);
  gpio_set_level((gpio_num_t)radio.csn, 1);
  return value;
}

void writeRegisterInTransaction(RadioId id, SPIClass& bus,
                                uint8_t reg, uint8_t value) {
  const RadioPins& radio = config(id);
  gpio_set_level((gpio_num_t)radio.csn, 0);
  bus.transfer(static_cast<uint8_t>(kCmdWriteRegister | (reg & 0x1FU)));
  bus.transfer(value);
  gpio_set_level((gpio_num_t)radio.csn, 1);
}

void commandInTransaction(RadioId id, SPIClass& bus, uint8_t commandValue) {
  const RadioPins& radio = config(id);
  gpio_set_level((gpio_num_t)radio.csn, 0);
  bus.transfer(commandValue);
  gpio_set_level((gpio_num_t)radio.csn, 1);
}

}  // namespace

void begin() {
  if (gInitialized) return;

  if (gRadioBMutex == nullptr) gRadioBMutex = xSemaphoreCreateMutex();
  if (gOwnerMutex == nullptr) gOwnerMutex = xSemaphoreCreateMutex();

  pinMode(TFT_CS, OUTPUT);
  pinMode(SD_CS, OUTPUT);
  pinMode(NRF24_RADIO2_MISO, INPUT_PULLUP);
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);

  const RadioId radioIds[2] = {RadioId::RadioA, RadioId::RadioB};
  for (uint8_t index = 0; index < 2U; ++index) {
    const RadioPins& radio = config(radioIds[index]);
    pinMode(radio.ce, INPUT_PULLDOWN);
    pinMode(radio.csn, OUTPUT);
    digitalWrite(radio.csn, HIGH);
  }

  // SPI2/FSPI is initialized once by prepareSharedSpiBus() in main.cpp.
  // Only Radio B owns this dedicated SPI3/HSPI instance.
  gRadioBSpi.begin(
      NRF24_RADIO2_SCK,
      NRF24_RADIO2_MISO,
      NRF24_RADIO2_MOSI,
      -1);

  gInitialized = true;

  Serial.printf(
      "[NRF24-BUS] A=SPI2 SCK=%u MISO=%u MOSI=%u CE=%u CSN=%u shared=TFT/SD @%luHz\n",
      static_cast<unsigned>(NRF24_RADIO1_SCK),
      static_cast<unsigned>(NRF24_RADIO1_MISO),
      static_cast<unsigned>(NRF24_RADIO1_MOSI),
      static_cast<unsigned>(NRF24_RADIO1_CE),
      static_cast<unsigned>(NRF24_RADIO1_CSN),
      static_cast<unsigned long>(NRF24_SPI_HZ));
  Serial.printf(
      "[NRF24-BUS] B=SPI3 SCK=%u MISO=%u MOSI=%u CE=%u CSN=%u dedicated @%luHz\n",
      static_cast<unsigned>(NRF24_RADIO2_SCK),
      static_cast<unsigned>(NRF24_RADIO2_MISO),
      static_cast<unsigned>(NRF24_RADIO2_MOSI),
      static_cast<unsigned>(NRF24_RADIO2_CE),
      static_cast<unsigned>(NRF24_RADIO2_CSN),
      static_cast<unsigned long>(NRF24_SPI_HZ));
}

bool initialized() { return gInitialized; }

const RadioPins& pins(RadioId id) { return config(id); }

SPIClass& spi(RadioId id) { return controller(id); }
const char* name(RadioId id) { return id == RadioId::RadioA ? "NRF-A" : "NRF-B"; }

bool readRegister(RadioId id, uint8_t reg, uint8_t& value,
                  uint32_t clockHz, TickType_t timeout) {
  begin();
  BusTransaction tx(id, clockHz, timeout);
  if (!tx.active()) return false;
  value = readRegisterInTransaction(id, tx.bus(), reg);
  return true;
}

bool writeRegister(RadioId id, uint8_t reg, uint8_t value,
                   uint32_t clockHz, TickType_t timeout) {
  begin();
  BusTransaction tx(id, clockHz, timeout);
  if (!tx.active()) return false;
  writeRegisterInTransaction(id, tx.bus(), reg, value);
  return true;
}

bool command(RadioId id, uint8_t commandValue,
             uint32_t clockHz, TickType_t timeout) {
  begin();
  BusTransaction tx(id, clockHz, timeout);
  if (!tx.active()) return false;
  commandInTransaction(id, tx.bus(), commandValue);
  return true;
}

bool transferPeripheral(RadioId id,
                        uint8_t chipSelect,
                        const uint8_t* transmit,
                        uint8_t* receive,
                        size_t length,
                        uint32_t clockHz,
                        TickType_t timeout,
                        uint16_t readyTimeoutUs,
                        bool logChipSelect) {
  begin();
  if (length == 0U) return true;

  pinMode(chipSelect, OUTPUT);
  digitalWrite(chipSelect, HIGH);

  BusTransaction tx(id, clockHz, timeout);
  if (!tx.active()) return false;

  const RadioPins& radio = config(id);
  // This path carries CC1101 traffic for SubGhzTools. Repeat the complete
  // shared-bus deselection immediately before the requested peripheral CS edge.
  sharedspi::deselectAll();
  if (logChipSelect) {
    Serial.printf("[SPI-DIAG] CS GPIO%u -> LOW\n",
                  static_cast<unsigned>(chipSelect));
  }
  sharedspi::selectOnly(chipSelect);

  if (readyTimeoutUs > 0U) {
    const uint32_t startedAt = micros();
    while (digitalRead(radio.miso) != LOW) {
      if (micros() - startedAt >= readyTimeoutUs) {
        sharedspi::release(chipSelect);
        if (logChipSelect) {
          Serial.printf("[SPI-DIAG] CS GPIO%u -> HIGH\n",
                        static_cast<unsigned>(chipSelect));
        }
        return false;
      }
    }
  }

  SPIClass& bus = tx.bus();
  for (size_t index = 0; index < length; ++index) {
    const uint8_t incoming =
        bus.transfer(transmit != nullptr ? transmit[index] : 0xFFU);
    if (receive != nullptr) receive[index] = incoming;
  }
  sharedspi::release(chipSelect);
  if (logChipSelect) {
    Serial.printf("[SPI-DIAG] CS GPIO%u -> HIGH\n",
                  static_cast<unsigned>(chipSelect));
  }
  return true;
}

bool probe(RadioId id) {
  begin();
  constexpr uint8_t kProbeChannelA = 42U;
  constexpr uint8_t kProbeChannelB = 85U;
  const RadioPins& radio = config(id);
  claimCeOutput(id);

  for (uint8_t attempt = 0; attempt < 3U; ++attempt) {
    gpio_set_level(static_cast<gpio_num_t>(radio.ce), 0);
    digitalWrite(radio.csn, HIGH);
    delay(attempt == 0U ? 2U : 8U);

    BusTransaction tx(id, NRF24_PROBE_SPI_HZ, pdMS_TO_TICKS(1800));
    if (!tx.active()) continue;

    const uint8_t original = readRegisterInTransaction(id, tx.bus(), kRegRfChannel);
    writeRegisterInTransaction(id, tx.bus(), kRegRfChannel, kProbeChannelA);
    const uint8_t readA = readRegisterInTransaction(id, tx.bus(), kRegRfChannel);
    writeRegisterInTransaction(id, tx.bus(), kRegRfChannel, kProbeChannelB);
    const uint8_t readB = readRegisterInTransaction(id, tx.bus(), kRegRfChannel);
    writeRegisterInTransaction(
        id, tx.bus(), kRegRfChannel, original <= 125U ? original : 0U);

    if (readA == kProbeChannelA && readB == kProbeChannelB) return true;
  }

  return false;
}

bool configurePassiveRx(RadioId id) {
  begin();
  const RadioPins& radio = config(id);
  claimCeOutput(id);

  BusTransaction tx(id, NRF24_SPI_HZ, pdMS_TO_TICKS(1800));
  if (!tx.active()) return false;
  writeRegisterInTransaction(id, tx.bus(), kRegConfig, kConfigPowerDownRx);
  writeRegisterInTransaction(id, tx.bus(), kRegEnAa, 0x00U);
  writeRegisterInTransaction(id, tx.bus(), kRegEnRxAddr, 0x03U);
  writeRegisterInTransaction(id, tx.bus(), kRegSetupAw, 0x01U);
  writeRegisterInTransaction(id, tx.bus(), kRegRfSetup, 0x00U);
  writeRegisterInTransaction(id, tx.bus(), kRegDynpd, 0x00U);
  writeRegisterInTransaction(id, tx.bus(), kRegFeature, 0x00U);
  writeRegisterInTransaction(id, tx.bus(), kRegStatus, kStatusClearAll);
  commandInTransaction(id, tx.bus(), kCmdFlushRx);
  return true;
}

bool powerUpRx(RadioId id) {
  begin();
  const RadioPins& radio = config(id);
  claimCeOutput(id);
  {
    BusTransaction tx(id, NRF24_SPI_HZ, pdMS_TO_TICKS(1800));
    if (!tx.active()) return false;
    writeRegisterInTransaction(id, tx.bus(), kRegStatus, kStatusClearAll);
    commandInTransaction(id, tx.bus(), kCmdFlushRx);
    writeRegisterInTransaction(id, tx.bus(), kRegConfig, kConfigPowerUpRx);
  }
  delay(5);
  return true;
}

bool powerDown(RadioId id) {
  begin();
  claimCeOutput(id);
  return writeRegister(id, kRegConfig, kConfigPowerDownRx, NRF24_SPI_HZ,
                       pdMS_TO_TICKS(1500));
}

bool setChannel(RadioId id, uint8_t channelValue) {
  if (channelValue > 125U) return false;
  return writeRegister(id, kRegRfChannel, channelValue, NRF24_SPI_HZ,
                       pdMS_TO_TICKS(30));
}

bool readRpd(RadioId id, bool& detected) {
  uint8_t value = 0;
  if (!readRegister(id, kRegRpd, value, NRF24_SPI_HZ,
                    pdMS_TO_TICKS(30))) {
    detected = false;
    return false;
  }
  detected = (value & 0x01U) != 0U;
  return true;
}

void setCe(RadioId id, bool enabled) {
  begin();
  pinMode(config(id).ce, OUTPUT);
  // Use direct hardware access for maximum speed (nanoseconds instead of microseconds)
  gpio_set_level((gpio_num_t)config(id).ce, enabled ? 1 : 0);
}

bool acquire(Owner requested, TickType_t timeout) {
  begin();
  if (requested == Owner::None || gOwnerMutex == nullptr) return false;
  if (xSemaphoreTake(gOwnerMutex, timeout) != pdTRUE) return false;
  const bool granted = gOwner == Owner::None || gOwner == requested;
  if (granted) gOwner = requested;
  xSemaphoreGive(gOwnerMutex);
  return granted;
}

void release(Owner releasing) {
  if (gOwnerMutex == nullptr || releasing == Owner::None) return;
  if (xSemaphoreTake(gOwnerMutex, pdMS_TO_TICKS(1000)) != pdTRUE) return;
  if (gOwner == releasing) gOwner = Owner::None;
  xSemaphoreGive(gOwnerMutex);
}

Owner owner() {
  if (gOwnerMutex == nullptr) return gOwner;
  if (xSemaphoreTake(gOwnerMutex, pdMS_TO_TICKS(100)) != pdTRUE) return gOwner;
  const Owner value = gOwner;
  xSemaphoreGive(gOwnerMutex);
  return value;
}

const char* ownerName(Owner value) {
  switch (value) {
    case Owner::PassiveSurvey: return "PASSIVE SURVEY";
    case Owner::SubGhzSurvey: return "SUB-GHZ SURVEY";
    case Owner::FutureTx: return "FUTURE TX";
    default: return "NONE";
  }
}

// ════════════════════════════════════════════════════════════════════════
// TX payload + CW carrier — the fixed version
// ════════════════════════════════════════════════════════════════════════

bool writePayload(RadioId id, const uint8_t* data, uint8_t length) {
  begin();
  BusTransaction tx(id, NRF24_SPI_HZ, pdMS_TO_TICKS(50));
  if (!tx.active()) return false;

  const RadioPins& radio = config(id);
  SPIClass& bus = tx.bus();

  gpio_set_level((gpio_num_t)radio.csn, 0);
  bus.transfer(0xA0);  // W_TX_PAYLOAD command
  bus.writeBytes(data, length);
  gpio_set_level((gpio_num_t)radio.csn, 1);
  return true;
}

bool reUseTxPayload(RadioId id) {
  begin();
  BusTransaction tx(id, NRF24_SPI_HZ, pdMS_TO_TICKS(50));
  if (!tx.active()) return false;

  const RadioPins& radio = config(id);
  SPIClass& bus = tx.bus();

  gpio_set_level((gpio_num_t)radio.csn, 0);
  bus.transfer(0xE3);  // REUSE_TX_PL command
  gpio_set_level((gpio_num_t)radio.csn, 1);
  return true;
}

bool startConstCarrier(RadioId id, uint8_t channel) {
  begin();
  if (channel > 125U) return false;

  const RadioPins& radio = config(id);
  claimCeOutput(id);
  gpio_set_level((gpio_num_t)radio.ce, 0);

  // ── Phase 1: Configure all registers (single SPI transaction) ───────
  // Register order matches the RF24 library's startConstCarrier() which
  // is proven to work on SI24R1 / E01-2G4M27D modules.
  {
    BusTransaction tx(id, NRF24_SPI_HZ, pdMS_TO_TICKS(50));
    if (!tx.active()) return false;

    // 1. Disable auto-acknowledge on all pipes
    writeRegisterInTransaction(id, tx.bus(), kRegEnAa, 0x00);
    // 2. Disable all RX pipes
    writeRegisterInTransaction(id, tx.bus(), kRegEnRxAddr, 0x00);
    // 3. 5-byte address width
    writeRegisterInTransaction(id, tx.bus(), kRegSetupAw, 0x03);
    // 4. No auto-retransmit
    writeRegisterInTransaction(id, tx.bus(), kRegSetupRetr, 0x00);
    // 5. Set channel BEFORE RF_SETUP so PLL target is known
    writeRegisterInTransaction(id, tx.bus(), kRegRfChannel, channel);
    // 6. Disable dynamic payload and features
    writeRegisterInTransaction(id, tx.bus(), kRegDynpd, 0x00);
    writeRegisterInTransaction(id, tx.bus(), kRegFeature, 0x00);
    // 7. Clear all status flags
    writeRegisterInTransaction(id, tx.bus(), kRegStatus, kStatusClearAll);
    // 8. Set TX address (0xFF x 5)
    for (uint8_t reg = 0x10; reg <= 0x14; reg++) {
      writeRegisterInTransaction(id, tx.bus(), reg, 0xFF);
    }
    // 9. RF_SETUP: 2Mbps + max PA, NO CONT_WAVE yet.
    //    This lets the PLL lock to the channel at normal 2Mbps first.
    writeRegisterInTransaction(id, tx.bus(), kRegRfSetup, kRfSetupBase);
    // 10. CONFIG: TX mode, PWR_UP=1, CRC DISABLED.
    //     This puts the chip into TX standby — PLL starts locking.
    writeRegisterInTransaction(id, tx.bus(), kRegConfig, kConfigPowerUpTx);
    // 11. NOW enable CONT_WAVE — PLL is already locked to the channel.
    //     This is the critical fix: CONT_WAVE must be set AFTER CONFIG
    //     puts the chip in TX mode, matching RF24 library behavior.
    writeRegisterInTransaction(id, tx.bus(), kRegRfSetup, kRfSetupCw);
  }

  // ── Phase 2: Load payload and start carrier ────────────────────────
  delayMicroseconds(1500);  // T_stby2a = 130us max, 1500us is plenty

  uint8_t dummyPayload[32];
  memset(dummyPayload, 0xFF, sizeof(dummyPayload));
  if (!writePayload(id, dummyPayload, sizeof(dummyPayload))) {
    Serial.printf("[NRF24-BUS] %s writePayload FAILED\n", name(id));
    return false;
  }

  gpio_set_level((gpio_num_t)radio.ce, 1);  // CE HIGH → carrier starts

  Serial.printf("[NRF24-BUS] %s CW carrier started ch=%u RF_SETUP=0x%02X\n",
                name(id), channel, kRfSetupCw);
  return true;
}

bool stopConstCarrier(RadioId id) {
  begin();
  const RadioPins& radio = config(id);
  claimCeOutput(id);
  gpio_set_level((gpio_num_t)radio.ce, 0);
  Serial.printf("[NRF24-BUS] %s CW carrier stopped\n", name(id));
  return powerDown(id);
}

void setChannelFast(RadioId id, uint8_t channel) {
  const RadioPins& radio = config(id);
  SPIClass& bus = controller(id);

  if (radio.sharesDisplayStorageBus) {
    digitalWrite(TFT_CS, HIGH);
    digitalWrite(SD_CS, HIGH);
  }

  gpio_set_level((gpio_num_t)radio.csn, 0);
  bus.transfer(0x25);  // W_REGISTER | RF_CH
  bus.transfer(channel);
  gpio_set_level((gpio_num_t)radio.csn, 1);
}

}  // namespace nrf24bus
}  // namespace skull
