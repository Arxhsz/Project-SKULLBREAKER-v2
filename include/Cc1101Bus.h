#pragma once

#include <Arduino.h>
#include <SPI.h>

namespace skull {
namespace cc1101bus {

// CC1101 Register Addresses
constexpr uint8_t CC1101_IOCFG2      = 0x00;
constexpr uint8_t CC1101_IOCFG1      = 0x01;
constexpr uint8_t CC1101_IOCFG0      = 0x02;
constexpr uint8_t CC1101_FIFOTHR     = 0x03;

constexpr uint8_t CC1101_SYNC1       = 0x04;
constexpr uint8_t CC1101_SYNC0       = 0x05;
constexpr uint8_t CC1101_PKTLEN      = 0x06;
constexpr uint8_t CC1101_PKTCTRL1    = 0x07;
constexpr uint8_t CC1101_PKTCTRL0    = 0x08;
constexpr uint8_t CC1101_ADDR        = 0x09;
constexpr uint8_t CC1101_CHANNR      = 0x0A;
constexpr uint8_t CC1101_FSCTRL1     = 0x0B;
constexpr uint8_t CC1101_FSCTRL0     = 0x0C;
constexpr uint8_t CC1101_FREQ2       = 0x0D;
constexpr uint8_t CC1101_FREQ1       = 0x0E;
constexpr uint8_t CC1101_FREQ0       = 0x0F;
constexpr uint8_t CC1101_MDMCFG4     = 0x10;
constexpr uint8_t CC1101_MDMCFG3     = 0x11;
constexpr uint8_t CC1101_MDMCFG2     = 0x12;
constexpr uint8_t CC1101_MDMCFG1     = 0x13;
constexpr uint8_t CC1101_MDMCFG0     = 0x14;
constexpr uint8_t CC1101_DEVIATN     = 0x15;
constexpr uint8_t CC1101_MCSM2       = 0x16;
constexpr uint8_t CC1101_MCSM1       = 0x17;
constexpr uint8_t CC1101_MCSM0       = 0x18;
constexpr uint8_t CC1101_FOCCFG      = 0x19;
constexpr uint8_t CC1101_BSCFG       = 0x1A;
constexpr uint8_t CC1101_AGCCTRL2    = 0x1B;
constexpr uint8_t CC1101_AGCCTRL1    = 0x1C;
constexpr uint8_t CC1101_AGCCTRL0    = 0x1D;
constexpr uint8_t CC1101_WOREVT1     = 0x1E;
constexpr uint8_t CC1101_WOREVT0     = 0x1F;
constexpr uint8_t CC1101_WORCTRL     = 0x20;
constexpr uint8_t CC1101_FREND1      = 0x21;
constexpr uint8_t CC1101_FREND0      = 0x22;
constexpr uint8_t CC1101_FSCAL3      = 0x23;
constexpr uint8_t CC1101_FSCAL2      = 0x24;
constexpr uint8_t CC1101_FSCAL1      = 0x25;
constexpr uint8_t CC1101_FSCAL0      = 0x26;
constexpr uint8_t CC1101_RCCTRL1     = 0x27;
constexpr uint8_t CC1101_RCCTRL0     = 0x28;
constexpr uint8_t CC1101_FSTEST      = 0x29;
constexpr uint8_t CC1101_PTEST       = 0x2A;
constexpr uint8_t CC1101_AGCTEST     = 0x2B;
constexpr uint8_t CC1101_FTEST       = 0x2C;
constexpr uint8_t CC1101_TEST2       = 0x2D;
constexpr uint8_t CC1101_TEST1       = 0x2E;
constexpr uint8_t CC1101_TEST0       = 0x2F;
constexpr uint8_t CC1101_PARTNUM     = 0x30;
constexpr uint8_t CC1101_VERSION     = 0x31;
constexpr uint8_t CC1101_FREQEST     = 0x32;
constexpr uint8_t CC1101_LQI         = 0x33;
constexpr uint8_t CC1101_RSSI        = 0x34;
constexpr uint8_t CC1101_MARCSTATE   = 0x35;
constexpr uint8_t CC1101_WOR_TIME    = 0x36;
constexpr uint8_t CC1101_PKTSTATUS   = 0x37;
constexpr uint8_t CC1101_VCO_DAC     = 0x38;
constexpr uint8_t CC1101_RXBYTES     = 0x39;
constexpr uint8_t CC1101_TXBYTES     = 0x3A;  // Status register (0x3A is also SFRX strobe - context dependent)
constexpr uint8_t CC1101_FIFO        = 0x3F;
constexpr uint8_t CC1101_PATABLE     = 0x3E;

// CC1101 Strobe Commands
constexpr uint8_t CC1101_SRES        = 0x30;  // Reset chip
constexpr uint8_t CC1101_SFSTXON     = 0x31;  // Enable and calibrate frequency synthesizer
constexpr uint8_t CC1101_SXOFF       = 0x32;  // Turn off crystal oscillator
constexpr uint8_t CC1101_SCAL        = 0x33;  // Calibrate frequency synthesizer and turn it off
constexpr uint8_t CC1101_SRX         = 0x34;  // Enable RX
constexpr uint8_t CC1101_STX         = 0x35;  // Enable TX
constexpr uint8_t CC1101_SIDLE       = 0x36;  // Exit RX/TX, enter IDLE
constexpr uint8_t CC1101_SWOR        = 0x38;  // Start automatic RX polling
constexpr uint8_t CC1101_SPWD        = 0x39;  // Enter power down mode
constexpr uint8_t CC1101_SFRX        = 0x3A;  // Flush RX FIFO
constexpr uint8_t CC1101_SFTX        = 0x3B;  // Flush TX FIFO
constexpr uint8_t CC1101_SWORRST     = 0x3C;  // Reset real-time clock
constexpr uint8_t CC1101_SNOP        = 0x3D;  // No operation

// Radio ID enum
enum class RadioId : uint8_t {
  Radio1 = 0,
  Radio2 = 1,
  Count
};

// Owner enum for mutual exclusion
enum class Owner : uint8_t {
  None = 0,
  Jammer = 1,
  Replay = 2,
  Transmit = 3,
  Count
};

const char* ownerName(Owner owner);

// Initialize CC1101 bus
void begin();

// Probe for CC1101 presence
bool probe(RadioId radio);

// Power down radio
void powerDown(RadioId radio);

// Register access
uint8_t readRegister(RadioId radio, uint8_t addr);
// MARCSTATE/TXBYTES can occasionally change during a single SPI read. Return
// two matching samples when possible, as recommended for live status fields.
uint8_t readStableStatusRegister(RadioId radio, uint8_t addr,
                                 uint8_t maxReads = 6U);
void writeRegister(RadioId radio, uint8_t addr, uint8_t value);
void writeBurstRegister(RadioId radio, uint8_t addr, const uint8_t* data, uint8_t len);

// Strobe commands
uint8_t strobe(RadioId radio, uint8_t cmd);
bool waitForMarcState(RadioId radio, uint8_t expectedState,
                      uint32_t timeoutMs, uint8_t* lastState = nullptr);
bool enterIdle(RadioId radio, uint32_t timeoutMs = 30U,
               uint8_t* lastState = nullptr);

// FIFO access
void writeFIFO(RadioId radio, const uint8_t* data, uint8_t len);
void readFIFO(RadioId radio, uint8_t* data, uint8_t len);

// PATABLE access
void writePATable(RadioId radio, const uint8_t* paTable);
void readPATable(RadioId radio, uint8_t* paTable);

// Frequency configuration
void setFrequency(RadioId radio, uint32_t freqHz);
uint32_t calculateFrequencyWord(uint32_t freqHz);

// GDO0 pin control (shared with nRF24 CE)
void setGDO0Mode(RadioId radio, bool asInput);  // true = input (CC1101 GDO0), false = output (nRF24 CE)

// Owner/acquire/release pattern
bool acquire(Owner owner, uint32_t timeoutMs);
void release(Owner owner);
Owner owner();

// Direct pin control for GDO0 (for OOK modulation)
void setGDO0(RadioId radio, bool high);
bool readGDO0(RadioId radio);

}  // namespace cc1101bus
}  // namespace skull
