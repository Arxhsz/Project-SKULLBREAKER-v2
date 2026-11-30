#include "SubGhzPreset.h"
#include "Cc1101Bus.h"
#include <algorithm>
#include <cstring>

namespace skull {
namespace subghzpreset {
namespace {

// Flipper-compatible preset register configurations
// Based on Flipper Zero firmware: lib/subghz/devices/cc1101_int.c

// OOK 270kHz Async
static const uint8_t kPresetOok270[] = {
  0x02, 0x00,  // IOCFG0: GDO0 = async data output
  0x04, 0x00,  // SYNC1: no sync word
  0x05, 0x00,  // SYNC0: no sync word
  0x06, 0xC8,  // PKTLEN: 128 bytes
  0x07, 0x04,  // PKTCTRL1: CRC off, no address check
  0x08, 0x00,  // PKTCTRL0: no packet automation
  0x09, 0x00,  // ADDR: no address
  0x0B, 0x06,  // FSCTRL1
  0x0C, 0x00,  // FSCTRL0
  0x0D, 0x0D,  // FREQ2 (placeholder, will be set by frequency)
  0x0E, 0x3D,  // FREQ1 (placeholder)
  0x0F, 0x1B,  // FREQ0 (placeholder)
  0x10, 0xF8,  // MDMCFG4: 270kHz BW, OOK
  0x11, 0x43,  // MDMCFG3: data rate
  0x12, 0x30,  // MDMCFG2: OOK, no manchester
  0x13, 0x22,  // MDMCFG1: no FEC, 4 byte preamble
  0x14, 0xF8,  // MDMCFG0: channel spacing
  0x15, 0x47,  // DEVIATN: no deviation for OOK
  0x17, 0x0C,  // MCSM1: auto-calibrate when going from IDLE to TX/RX
  0x18, 0x18,  // MCSM0
  0x19, 0x16,  // FOCCFG
  0x1A, 0x1C,  // BSCFG: data rate bandwidth
  0x1B, 0x43,  // AGCTRL2
  0x1C, 0x40,  // AGCTRL1
  0x1D, 0x91,  // AGCTRL0
  0x20, 0xFB,  // WORCTRL
  0x21, 0x56,  // FREQEST
  0x22, 0x10,  // MDMCFG1 (copy)
  0x23, 0xC9,  // FSCAL3
  0x24, 0x2A,  // FSCAL2
  0x25, 0x00,  // FSCAL1
  0x26, 0x1F,  // FSCAL0
  0x00, 0x00,  // End marker
  0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00  // PATABLE
};

// OOK 650kHz Async (most common for 433MHz remotes)
static const uint8_t kPresetOok650[] = {
  0x02, 0x00,  // IOCFG0: GDO0 = async data output
  0x04, 0x00,  // SYNC1
  0x05, 0x00,  // SYNC0
  0x06, 0xC8,  // PKTLEN
  0x07, 0x04,  // PKTCTRL1
  0x08, 0x00,  // PKTCTRL0
  0x09, 0x00,  // ADDR
  0x0B, 0x06,  // FSCTRL1
  0x0C, 0x00,  // FSCTRL0
  0x0D, 0x0D,  // FREQ2
  0x0E, 0x3D,  // FREQ1
  0x0F, 0x1B,  // FREQ0
  0x10, 0x78,  // MDMCFG4: 650kHz BW, OOK
  0x11, 0x43,  // MDMCFG3
  0x12, 0x30,  // MDMCFG2: OOK
  0x13, 0x22,  // MDMCFG1
  0x14, 0xF8,  // MDMCFG0
  0x15, 0x47,  // DEVIATN
  0x17, 0x0C,  // MCSM1: auto-calibrate when going from IDLE to TX/RX
  0x18, 0x18,  // MCSM0
  0x19, 0x16,  // FOCCFG
  0x1A, 0x1C,  // BSCFG: data rate bandwidth
  0x1B, 0x43,  // AGCTRL2
  0x1C, 0x40,  // AGCTRL1
  0x1D, 0x91,  // AGCTRL0
  0x20, 0xFB,  // WORCTRL
  0x21, 0x56,  // FREQEST
  0x22, 0x10,  // MDMCFG1
  0x23, 0xC9,  // FSCAL3
  0x24, 0x2A,  // FSCAL2
  0x25, 0x00,  // FSCAL1
  0x26, 0x1F,  // FSCAL0
  0x00, 0x00,  // End marker
  0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00  // PATABLE
};

// 2-FSK Deviation 2kHz Async
static const uint8_t kPreset2FSKDev238[] = {
  0x02, 0x00,  // IOCFG0
  0x04, 0x00,  // SYNC1
  0x05, 0x00,  // SYNC0
  0x06, 0xC8,  // PKTLEN
  0x07, 0x04,  // PKTCTRL1
  0x08, 0x00,  // PKTCTRL0
  0x09, 0x00,  // ADDR
  0x0B, 0x06,  // FSCTRL1
  0x0C, 0x00,  // FSCTRL0
  0x0D, 0x0D,  // FREQ2
  0x0E, 0x3D,  // FREQ1
  0x0F, 0x1B,  // FREQ0
  0x10, 0xF8,  // MDMCFG4: 270kHz BW, 2-FSK
  0x11, 0x43,  // MDMCFG3
  0x12, 0x00,  // MDMCFG2: 2-FSK, no manchester
  0x13, 0x22,  // MDMCFG1
  0x14, 0xF8,  // MDMCFG0
  0x15, 0x15,  // DEVIATN: 2kHz deviation
  0x17, 0x0C,  // MCSM1: auto-calibrate when going from IDLE to TX/RX
  0x18, 0x18,  // MCSM0
  0x19, 0x16,  // FOCCFG
  0x1A, 0x1C,  // BSCFG: data rate bandwidth
  0x1B, 0x43,  // AGCTRL2
  0x1C, 0x40,  // AGCTRL1
  0x1D, 0x91,  // AGCTRL0
  0x20, 0xFB,  // WORCTRL
  0x21, 0x56,  // FREQEST
  0x22, 0x10,  // MDMCFG1
  0x23, 0xC9,  // FSCAL3
  0x24, 0x2A,  // FSCAL2
  0x25, 0x00,  // FSCAL1
  0x26, 0x1F,  // FSCAL0
  0x00, 0x00,  // End marker
  0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00  // PATABLE
};

// 2-FSK Deviation 12kHz Async
static const uint8_t kPreset2FSKDev12K[] = {
  0x02, 0x00,  // IOCFG0
  0x04, 0x00,  // SYNC1
  0x05, 0x00,  // SYNC0
  0x06, 0xC8,  // PKTLEN
  0x07, 0x04,  // PKTCTRL1
  0x08, 0x00,  // PKTCTRL0
  0x09, 0x00,  // ADDR
  0x0B, 0x06,  // FSCTRL1
  0x0C, 0x00,  // FSCTRL0
  0x0D, 0x0D,  // FREQ2
  0x0E, 0x3D,  // FREQ1
  0x0F, 0x1B,  // FREQ0
  0x10, 0xF8,  // MDMCFG4: 270kHz BW, 2-FSK
  0x11, 0x43,  // MDMCFG3
  0x12, 0x00,  // MDMCFG2: 2-FSK
  0x13, 0x22,  // MDMCFG1
  0x14, 0xF8,  // MDMCFG0
  0x15, 0x47,  // DEVIATN: 12kHz deviation
  0x17, 0x0C,  // MCSM1: auto-calibrate when going from IDLE to TX/RX
  0x18, 0x18,  // MCSM0
  0x19, 0x16,  // FOCCFG
  0x1A, 0x1C,  // BSCFG: data rate bandwidth
  0x1B, 0x43,  // AGCTRL2
  0x1C, 0x40,  // AGCTRL1
  0x1D, 0x91,  // AGCTRL0
  0x20, 0xFB,  // WORCTRL
  0x21, 0x56,  // FREQEST
  0x22, 0x10,  // MDMCFG1
  0x23, 0xC9,  // FSCAL3
  0x24, 0x2A,  // FSCAL2
  0x25, 0x00,  // FSCAL1
  0x26, 0x1F,  // FSCAL0
  0x00, 0x00,  // End marker
  0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00  // PATABLE
};

// 2-FSK Deviation 47kHz Async
static const uint8_t kPreset2FSKDev476[] = {
  0x02, 0x00,  // IOCFG0
  0x04, 0x00,  // SYNC1
  0x05, 0x00,  // SYNC0
  0x06, 0xC8,  // PKTLEN
  0x07, 0x04,  // PKTCTRL1
  0x08, 0x00,  // PKTCTRL0
  0x09, 0x00,  // ADDR
  0x0B, 0x06,  // FSCTRL1
  0x0C, 0x00,  // FSCTRL0
  0x0D, 0x0D,  // FREQ2
  0x0E, 0x3D,  // FREQ1
  0x0F, 0x1B,  // FREQ0
  0x10, 0xF8,  // MDMCFG4: 270kHz BW, 2-FSK
  0x11, 0x43,  // MDMCFG3
  0x12, 0x00,  // MDMCFG2: 2-FSK
  0x13, 0x22,  // MDMCFG1
  0x14, 0xF8,  // MDMCFG0
  0x15, 0x62,  // DEVIATN: 47kHz deviation
  0x17, 0x0C,  // MCSM1: auto-calibrate when going from IDLE to TX/RX
  0x18, 0x18,  // MCSM0
  0x19, 0x16,  // FOCCFG
  0x1A, 0x1C,  // BSCFG: data rate bandwidth
  0x1B, 0x43,  // AGCTRL2
  0x1C, 0x40,  // AGCTRL1
  0x1D, 0x91,  // AGCTRL0
  0x20, 0xFB,  // WORCTRL
  0x21, 0x56,  // FREQEST
  0x22, 0x10,  // MDMCFG1
  0x23, 0xC9,  // FSCAL3
  0x24, 0x2A,  // FSCAL2
  0x25, 0x00,  // FSCAL1
  0x26, 0x1F,  // FSCAL0
  0x00, 0x00,  // End marker
  0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00  // PATABLE
};

// Correct asynchronous presets. These use the CC1101 register/value layout
// used by Flipper: IOCFG0=0x0D, PKT_FORMAT=3, and the documented 270/650 kHz
// channel filters. The earlier tables used IOCFG0=0x00 and mislabeled 0x78 as
// a 650 kHz bandwidth, leaving GDO0 without recovered raw data.
static const uint8_t kFlipperOok270[] = {
  0x02, 0x0D, 0x03, 0x47, 0x08, 0x32, 0x0B, 0x06,
  0x14, 0x00, 0x13, 0x00, 0x12, 0x30, 0x11, 0x32,
  0x10, 0x67, 0x18, 0x18, 0x19, 0x18, 0x1D, 0x91,
  0x1C, 0x00, 0x1B, 0x03, 0x20, 0xFB, 0x22, 0x11,
  0x21, 0xB6, 0x00, 0x00,
  0x00, 0x85, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const uint8_t kFlipperOok650[] = {
  0x02, 0x0D, 0x03, 0x07, 0x08, 0x32, 0x0B, 0x06,
  0x14, 0x00, 0x13, 0x00, 0x12, 0x30, 0x11, 0x32,
  0x10, 0x17, 0x18, 0x18, 0x19, 0x18, 0x1D, 0x91,
  0x1C, 0x00, 0x1B, 0x07, 0x20, 0xFB, 0x22, 0x11,
  0x21, 0xB6, 0x00, 0x00,
  0x00, 0x85, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const uint8_t kFlipper2Fsk238[] = {
  0x02, 0x0D, 0x03, 0x47, 0x08, 0x32, 0x0B, 0x06,
  0x14, 0x00, 0x13, 0x00, 0x12, 0x04, 0x11, 0x83,
  0x10, 0x67, 0x15, 0x04, 0x18, 0x18, 0x19, 0x16,
  0x1D, 0x91, 0x1C, 0x00, 0x1B, 0x07, 0x20, 0xFB,
  0x22, 0x10, 0x21, 0x56, 0x00, 0x00,
  0x85, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const uint8_t kFlipper2Fsk12K[] = {
  0x02, 0x0D, 0x03, 0x47, 0x08, 0x32, 0x0B, 0x06,
  0x14, 0x00, 0x13, 0x00, 0x12, 0x04, 0x11, 0x83,
  0x10, 0x67, 0x15, 0x30, 0x18, 0x18, 0x19, 0x16,
  0x1D, 0x91, 0x1C, 0x00, 0x1B, 0x07, 0x20, 0xFB,
  0x22, 0x10, 0x21, 0x56, 0x00, 0x00,
  0x85, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const uint8_t kFlipper2Fsk476[] = {
  0x02, 0x0D, 0x03, 0x47, 0x08, 0x32, 0x0B, 0x06,
  0x14, 0x00, 0x13, 0x00, 0x12, 0x04, 0x11, 0x83,
  0x10, 0x67, 0x15, 0x47, 0x18, 0x18, 0x19, 0x16,
  0x1D, 0x91, 0x1C, 0x00, 0x1B, 0x07, 0x20, 0xFB,
  0x22, 0x10, 0x21, 0x56, 0x00, 0x00,
  0x85, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

}  // anonymous namespace

const char* presetName(Preset preset) {
  switch (preset) {
    case Preset::Ook270Async: return "OOK270";
    case Preset::Ook650Async: return "OOK650";
    case Preset::TwoFSKDev238Async: return "2FSK2K";
    case Preset::TwoFSKDev12KAsync: return "2FSK12K";
    case Preset::TwoFSKDev476Async: return "2FSK47K";
    case Preset::Custom: return "CUSTOM";
    default: return "UNKNOWN";
  }
}

const char* presetToFlipperString(Preset preset) {
  switch (preset) {
    case Preset::Ook270Async: return "FuriHalSubGhzPresetOok270Async";
    case Preset::Ook650Async: return "FuriHalSubGhzPresetOok650Async";
    case Preset::TwoFSKDev238Async: return "FuriHalSubGhzPreset2FSKDev238Async";
    case Preset::TwoFSKDev12KAsync: return "FuriHalSubGhzPreset2FSKDev12KAsync";
    case Preset::TwoFSKDev476Async: return "FuriHalSubGhzPreset2FSKDev476Async";
    case Preset::Custom: return "FuriHalSubGhzPresetCustom";
    default: return "FuriHalSubGhzPresetOok650Async";
  }
}

void applyPreset(uint8_t radioId, Preset preset, uint32_t freqHz) {
  const uint8_t* presetData = nullptr;
  uint8_t presetLen = 0;
  
  switch (preset) {
    case Preset::Ook270Async:
      presetData = kFlipperOok270;
      presetLen = sizeof(kFlipperOok270);
      break;
    case Preset::Ook650Async:
      presetData = kFlipperOok650;
      presetLen = sizeof(kFlipperOok650);
      break;
    case Preset::TwoFSKDev238Async:
      presetData = kFlipper2Fsk238;
      presetLen = sizeof(kFlipper2Fsk238);
      break;
    case Preset::TwoFSKDev12KAsync:
      presetData = kFlipper2Fsk12K;
      presetLen = sizeof(kFlipper2Fsk12K);
      break;
    case Preset::TwoFSKDev476Async:
      presetData = kFlipper2Fsk476;
      presetLen = sizeof(kFlipper2Fsk476);
      break;
    default:
      return;
  }
  
  // Apply register configuration (skip frequency registers, set separately)
  uint8_t i = 0;
  while (i < presetLen - 10) {  // -10 to skip end marker + PATABLE
    uint8_t addr = presetData[i];
    uint8_t value = presetData[i + 1];
    
    // Skip frequency registers (will be set by setFrequency)
    if (addr != cc1101bus::CC1101_FREQ2 && 
        addr != cc1101bus::CC1101_FREQ1 && 
        addr != cc1101bus::CC1101_FREQ0) {
      cc1101bus::writeRegister(static_cast<cc1101bus::RadioId>(radioId), addr, value);
    }
    
    i += 2;
    
    // Check for end marker
    if (addr == 0x00 && value == 0x00) break;
  }
  
  // Set frequency
  cc1101bus::setFrequency(static_cast<cc1101bus::RadioId>(radioId), freqHz);
  
  // Apply PATABLE (last 8 bytes)
  const uint8_t* paTable = presetData + presetLen - 8;
  cc1101bus::writePATable(static_cast<cc1101bus::RadioId>(radioId), paTable);
}

void applyCustomPreset(uint8_t radioId, const uint8_t* regs, const uint8_t* paTable) {
  if (regs == nullptr) return;
  // A missing end marker must not walk off the end of the register list.
  for (uint8_t i = 0; i < 128; i = static_cast<uint8_t>(i + 2U)) {
    const uint8_t addr = regs[i];
    const uint8_t value = regs[i + 1];
    if (addr == 0x00 && value == 0x00) break;
    cc1101bus::writeRegister(static_cast<cc1101bus::RadioId>(radioId), addr, value);
  }
  
  // Apply PATABLE
  if (paTable != nullptr) {
    cc1101bus::writePATable(static_cast<cc1101bus::RadioId>(radioId), paTable);
  }
}

void getDefaultPATable(Preset preset, uint8_t* paTable) {
  std::memset(paTable, 0, 8U);
  if (preset == Preset::Ook270Async ||
      preset == Preset::Ook650Async) {
    paTable[1] = 0x85;  // OOK: entry 0 off, entry 1 +5 dBm on.
  } else {
    paTable[0] = 0x85;  // FSK/GFSK: constant +5 dBm.
  }
}

void configureDataRateForBitPeriod(uint8_t radioId, uint32_t bitPeriodUs) {
  if (bitPeriodUs == 0U) bitPeriodUs = 100U;
  const uint32_t targetRate = std::max<uint32_t>(
      1U, static_cast<uint32_t>(1000000ULL / bitPeriodUs));
  uint8_t bestExponent = 0U;
  uint8_t bestMantissa = 0U;
  uint32_t bestError = UINT32_MAX;

  for (uint8_t exponent = 0U; exponent < 16U; ++exponent) {
    for (uint16_t mantissa = 0U; mantissa < 256U; ++mantissa) {
      const uint32_t actualRate = static_cast<uint32_t>(
          ((static_cast<uint64_t>(256U + mantissa) << exponent) *
               26000000ULL +
           (1ULL << 27U)) >>
          28U);
      const uint32_t error = actualRate > targetRate
          ? actualRate - targetRate : targetRate - actualRate;
      if (error < bestError) {
        bestError = error;
        bestExponent = exponent;
        bestMantissa = static_cast<uint8_t>(mantissa);
      }
    }
  }

  const auto radio = static_cast<cc1101bus::RadioId>(radioId);
  const uint8_t currentMdmcfg4 =
      cc1101bus::readRegister(radio, cc1101bus::CC1101_MDMCFG4);
  cc1101bus::writeRegister(
      radio, cc1101bus::CC1101_MDMCFG4,
      static_cast<uint8_t>((currentMdmcfg4 & 0xF0U) | bestExponent));
  cc1101bus::writeRegister(
      radio, cc1101bus::CC1101_MDMCFG3, bestMantissa);
}

uint32_t freqPresetToHz(FreqPreset preset) {
  switch (preset) {
    case FreqPreset::Freq315: return 315000000;
    case FreqPreset::Freq390: return 390000000;
    case FreqPreset::Freq43392: return 433920000;
    case FreqPreset::Freq43442: return 434420000;
    case FreqPreset::Freq868: return 868000000;
    case FreqPreset::Freq915: return 915000000;
    default: return 433920000;
  }
}

const char* freqPresetName(FreqPreset preset) {
  switch (preset) {
    case FreqPreset::Freq315: return "315 MHz";
    case FreqPreset::Freq390: return "390 MHz";
    case FreqPreset::Freq43392: return "433.92 MHz";
    case FreqPreset::Freq43442: return "434.42 MHz";
    case FreqPreset::Freq868: return "868 MHz";
    case FreqPreset::Freq915: return "915 MHz";
    default: return "433.92 MHz";
  }
}

}  // namespace subghzpreset
}  // namespace skull
