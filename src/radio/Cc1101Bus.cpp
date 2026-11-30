#include "Cc1101Bus.h"

#include <algorithm>
#include <freertos/semphr.h>
#include "driver/gpio.h"

#include "BoardConfig.h"
#include "SharedSpiBus.h"

namespace skull {

// Shared SPI mutex from main.cpp (same as TFT/SD/NRF24 RadioA)
extern SemaphoreHandle_t sharedSpiMutex;

namespace cc1101bus {
namespace {

struct RadioPins {
  uint8_t sck;
  uint8_t miso;
  uint8_t mosi;
  uint8_t gdo0;  // Shared with nRF24 CE
  uint8_t cs;
  bool sharedSpi;  // true = shares SPI2 with TFT/SD
};

const RadioPins kRadio1{
    CC1101_RADIO1_SCK,
    CC1101_RADIO1_MISO,
    CC1101_RADIO1_MOSI,
    CC1101_RADIO1_GDO0,
    CC1101_RADIO1_CS,
    true  // Shares SPI2
};

const RadioPins kRadio2{
    CC1101_RADIO2_SCK,
    CC1101_RADIO2_MISO,
    CC1101_RADIO2_MOSI,
    CC1101_RADIO2_GDO0,
    CC1101_RADIO2_CS,
    true  // Shares SPI2
};

SemaphoreHandle_t gOwnerMutex = nullptr;
Owner gOwner = Owner::None;
bool gInitialized = false;
bool gRadio1Probed = false;
bool gRadio2Probed = false;
bool gRadio1Present = false;
bool gRadio2Present = false;

// Helper to get radio pins
const RadioPins& getPins(RadioId radio) {
  switch (radio) {
    case RadioId::Radio1: return kRadio1;
    case RadioId::Radio2: return kRadio2;
    default: return kRadio1;
  }
}

// SPI transaction wrapper for CC1101 (shares SPI2 with TFT/SD)
class BusTransaction {
public:
  BusTransaction(const RadioPins& pins,
                 uint32_t clockHz = CC1101_SPI_HZ) : pins_(pins) {
    xSemaphoreTake(sharedSpiMutex, portMAX_DELAY);

    // Every CC1101 shares SPI2 with the display, SD card, and nRF-A. Put every
    // chip select HIGH before starting the transaction, then select only the
    // requested CC1101.
    sharedspi::deselectAll();

    // Start the SPI transaction before asserting CSn. Every CC1101 command is
    // framed by its own CSn edge; keeping CSn low across reset/register reads
    // makes the following header bytes part of the previous access.
    SPI.beginTransaction(SPISettings(clockHz, MSBFIRST, SPI_MODE0));
    sharedspi::selectOnly(pins_.cs);

    // SO/MISO goes low when the CC1101 crystal and SPI interface are ready.
    // Use a bounded wait so a missing module cannot stall the firmware.
    const uint32_t readyStartedAt = micros();
    while (digitalRead(pins_.miso) != LOW &&
           static_cast<uint32_t>(micros() - readyStartedAt) < 1200U) {
      delayMicroseconds(2);
    }
  }
  
  ~BusTransaction() {
    sharedspi::release(pins_.cs);
    SPI.endTransaction();
    xSemaphoreGive(sharedSpiMutex);
  }
  
private:
  const RadioPins& pins_;
};

}  // anonymous namespace

void begin() {
  if (gInitialized) return;
  
  gOwnerMutex = xSemaphoreCreateMutex();
  
  // Initialize CS pins
  pinMode(kRadio1.cs, OUTPUT);
  pinMode(kRadio2.cs, OUTPUT);
  digitalWrite(kRadio1.cs, HIGH);
  digitalWrite(kRadio2.cs, HIGH);
  
  // Initialize GDO0 pins as inputs (CC1101 mode)
  pinMode(kRadio1.gdo0, INPUT);
  pinMode(kRadio2.gdo0, INPUT);
  
  gInitialized = true;
}

bool probe(RadioId radio) {
  if (!gInitialized) begin();
  
  // Always perform an identity read when explicitly asked to probe. Caching a
  // successful boot-time result made a disconnected or unpowered module look
  // present forever. Callers only probe while the shared radio fabric is idle.
  
  const RadioPins& pins = getPins(radio);
  
  // Ensure GDO0 is in input mode for CC1101
  setGDO0Mode(radio, true);
  
  // Reset and each status-register read require separate CSn frames. CC1101
  // status registers (0x30-0x3D) also require the burst/status read header.
  {
    BusTransaction tx(pins, CC1101_PROBE_SPI_HZ);
    SPI.transfer(CC1101_SRES);
  }
  delay(10);

  uint8_t partnum = 0xFFU;
  {
    BusTransaction tx(pins, CC1101_PROBE_SPI_HZ);
    SPI.transfer(CC1101_PARTNUM | 0xC0U);
    partnum = SPI.transfer(0x00);
  }

  uint8_t version = 0xFFU;
  {
    BusTransaction tx(pins, CC1101_PROBE_SPI_HZ);
    SPI.transfer(CC1101_VERSION | 0xC0U);
    version = SPI.transfer(0x00);
  }

  // SO is multiplexed with GDO1. Force the TI-documented three-state setting
  // and verify it at probe speed before allowing another SPI2 device to run.
  {
    BusTransaction tx(pins, CC1101_PROBE_SPI_HZ);
    SPI.transfer(CC1101_IOCFG1);
    SPI.transfer(0x2EU);
  }
  uint8_t iocfg1 = 0xFFU;
  {
    BusTransaction tx(pins, CC1101_PROBE_SPI_HZ);
    SPI.transfer(CC1101_IOCFG1 | 0x80U);
    iocfg1 = SPI.transfer(0x00U);
  }

  // Genuine revisions and compatible modules use different non-zero VERSION
  // values. PARTNUM=0 plus a driven VERSION excludes an open MISO bus.
  const bool present = partnum == 0x00U &&
      version != 0x00U && version != 0xFFU && iocfg1 == 0x2EU;

  // Leave the shared GDO0/nRF24-CE net electrically safe after a probe. The
  // CC1101 is parked first, then the ESP32 resumes driving CE low.
  if (present) {
    writeRegister(radio, CC1101_IOCFG0, 0x2EU);
  }
  setGDO0Mode(radio, false);
  
  // Retain the most recent result for status accessors, not as a probe bypass.
  if (radio == RadioId::Radio1) {
    gRadio1Probed = true;
    gRadio1Present = present;
  } else if (radio == RadioId::Radio2) {
    gRadio2Probed = true;
    gRadio2Present = present;
  }
  
  return present;
}

void powerDown(RadioId radio) {
  const RadioPins& pins = getPins(radio);
  BusTransaction tx(pins);
  SPI.transfer(CC1101_SPWD);  // Enter power down
}

uint8_t readRegister(RadioId radio, uint8_t addr) {
  const RadioPins& pins = getPins(radio);
  BusTransaction tx(pins);

  // CC1101 status registers must be read with both READ and BURST bits set,
  // even for a single byte. Configuration registers use a normal read.
  const bool statusRegister = addr >= 0x30U && addr <= 0x3DU;
  SPI.transfer(addr | (statusRegister ? 0xC0U : 0x80U));
  return SPI.transfer(0x00);
}

uint8_t readStableStatusRegister(RadioId radio, uint8_t addr,
                                 uint8_t maxReads) {
  uint8_t previous = readRegister(radio, addr);
  for (uint8_t read = 1U; read < std::max<uint8_t>(2U, maxReads); ++read) {
    const uint8_t current = readRegister(radio, addr);
    if (current == previous) return current;
    previous = current;
  }
  return previous;
}

void writeRegister(RadioId radio, uint8_t addr, uint8_t value) {
  const RadioPins& pins = getPins(radio);
  BusTransaction tx(pins);
  
  SPI.transfer(addr);  // Write command
  SPI.transfer(value);
}

void writeBurstRegister(RadioId radio, uint8_t addr, const uint8_t* data, uint8_t len) {
  const RadioPins& pins = getPins(radio);
  BusTransaction tx(pins);
  
  SPI.transfer(addr | 0x40);  // Burst write
  for (uint8_t i = 0; i < len; i++) {
    SPI.transfer(data[i]);
  }
}

uint8_t strobe(RadioId radio, uint8_t cmd) {
  const RadioPins& pins = getPins(radio);
  BusTransaction tx(pins);
  
  return SPI.transfer(cmd);
}

bool waitForMarcState(RadioId radio, uint8_t expectedState,
                      uint32_t timeoutMs, uint8_t* lastState) {
  const uint32_t startedAt = millis();
  uint8_t state = 0xFFU;
  do {
    state = readStableStatusRegister(radio, CC1101_MARCSTATE) & 0x1FU;
    if (state == expectedState) {
      if (lastState != nullptr) *lastState = state;
      return true;
    }
    delayMicroseconds(200U);
  } while (millis() - startedAt < timeoutMs);
  if (lastState != nullptr) *lastState = state;
  return false;
}

bool enterIdle(RadioId radio, uint32_t timeoutMs, uint8_t* lastState) {
  strobe(radio, CC1101_SIDLE);
  return waitForMarcState(radio, 0x01U, timeoutMs, lastState);
}

void writeFIFO(RadioId radio, const uint8_t* data, uint8_t len) {
  const RadioPins& pins = getPins(radio);
  BusTransaction tx(pins);
  
  SPI.transfer(CC1101_FIFO | 0x40);  // Burst write to TX FIFO
  for (uint8_t i = 0; i < len; i++) {
    SPI.transfer(data[i]);
  }
}

void readFIFO(RadioId radio, uint8_t* data, uint8_t len) {
  const RadioPins& pins = getPins(radio);
  BusTransaction tx(pins);
  
  SPI.transfer(CC1101_FIFO | 0x80);  // Burst read from RX FIFO
  for (uint8_t i = 0; i < len; i++) {
    data[i] = SPI.transfer(0x00);
  }
}

void writePATable(RadioId radio, const uint8_t* paTable) {
  writeBurstRegister(radio, CC1101_PATABLE, paTable, 8);
}

void readPATable(RadioId radio, uint8_t* paTable) {
  const RadioPins& pins = getPins(radio);
  BusTransaction tx(pins);
  
  SPI.transfer(CC1101_PATABLE | 0xC0);  // Burst read
  for (uint8_t i = 0; i < 8; i++) {
    paTable[i] = SPI.transfer(0x00);
  }
}

uint32_t calculateFrequencyWord(uint32_t freqHz) {
  // CC1101: F_carrier = (FREQ_WORD * 26MHz) / 2^16
  // So: FREQ_WORD = freqHz * 2^16 / 26000000
  return ((uint64_t)freqHz << 16) / 26000000ULL;
}

void setFrequency(RadioId radio, uint32_t freqHz) {
  uint32_t freqWord = calculateFrequencyWord(freqHz);
  
  writeRegister(radio, CC1101_FREQ2, (freqWord >> 16) & 0xFF);
  writeRegister(radio, CC1101_FREQ1, (freqWord >> 8) & 0xFF);
  writeRegister(radio, CC1101_FREQ0, freqWord & 0xFF);
}

void setGDO0Mode(RadioId radio, bool asInput) {
  const RadioPins& pins = getPins(radio);
  if (asInput) {
    pinMode(pins.gdo0, INPUT);
  } else {
    pinMode(pins.gdo0, OUTPUT);
    digitalWrite(pins.gdo0, LOW);  // Default to LOW
  }
}

void setGDO0(RadioId radio, bool high) {
  const RadioPins& pins = getPins(radio);
  digitalWrite(pins.gdo0, high ? HIGH : LOW);
}

bool readGDO0(RadioId radio) {
  const RadioPins& pins = getPins(radio);
  return digitalRead(pins.gdo0) == HIGH;
}

bool acquire(Owner owner, uint32_t timeoutMs) {
  if (!gInitialized) begin();
  
  TickType_t timeout = (timeoutMs == portMAX_DELAY) ? portMAX_DELAY : pdMS_TO_TICKS(timeoutMs);
  if (xSemaphoreTake(gOwnerMutex, timeout) != pdTRUE) {
    return false;
  }
  
  if (gOwner != Owner::None) {
    xSemaphoreGive(gOwnerMutex);
    return false;
  }
  
  gOwner = owner;
  xSemaphoreGive(gOwnerMutex);
  return true;
}

void release(Owner owner) {
  if (!gInitialized) return;
  
  xSemaphoreTake(gOwnerMutex, portMAX_DELAY);
  if (gOwner == owner) {
    // Every Sub-GHz application may configure GDO0 differently. Return both
    // detected modules to high impedance before reclaiming the shared nRF24
    // CE pins, so leaving a transmit screen cannot disturb 2.4 GHz radios.
    if (gRadio1Present) {
      writeRegister(RadioId::Radio1, CC1101_IOCFG0, 0x2EU);
      setGDO0Mode(RadioId::Radio1, false);
    }
    if (gRadio2Present) {
      writeRegister(RadioId::Radio2, CC1101_IOCFG0, 0x2EU);
      setGDO0Mode(RadioId::Radio2, false);
    }
    gOwner = Owner::None;
  }
  xSemaphoreGive(gOwnerMutex);
}

Owner owner() {
  if (!gInitialized) return Owner::None;
  
  xSemaphoreTake(gOwnerMutex, portMAX_DELAY);
  Owner current = gOwner;
  xSemaphoreGive(gOwnerMutex);
  return current;
}

const char* ownerName(Owner owner) {
  switch (owner) {
    case Owner::None: return "NONE";
    case Owner::Jammer: return "JAMMER";
    case Owner::Replay: return "REPLAY";
    case Owner::Transmit: return "TRANSMIT";
    default: return "UNKNOWN";
  }
}

}  // namespace cc1101bus
}  // namespace skull
