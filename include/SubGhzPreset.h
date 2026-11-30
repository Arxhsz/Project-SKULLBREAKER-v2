#pragma once

#include <Arduino.h>

namespace skull {
namespace subghzpreset {

// Flipper-compatible preset names
enum class Preset : uint8_t {
  Ook270Async = 0,      // OOK, 270kHz bandwidth, async GDO0
  Ook650Async,          // OOK, 650kHz bandwidth, async GDO0
  TwoFSKDev238Async,    // 2-FSK, deviation 2kHz, async
  TwoFSKDev12KAsync,    // 2-FSK, deviation 12kHz, async
  TwoFSKDev476Async,    // 2-FSK, deviation 47kHz, async
  Custom,               // Custom register configuration
  Count
};

// Get preset name for display
const char* presetName(Preset preset);

// Get Flipper-compatible preset string name
const char* presetToFlipperString(Preset preset);

// Apply preset to CC1101 radio
void applyPreset(uint8_t radioId, Preset preset, uint32_t freqHz);

// Apply custom preset from register array
void applyCustomPreset(uint8_t radioId, const uint8_t* regs, const uint8_t* paTable);

// Get default PATABLE for given preset
void getDefaultPATable(Preset preset, uint8_t* paTable);

// Match the CC1101 modem rate to one serialized FIFO bit period.
void configureDataRateForBitPeriod(uint8_t radioId, uint32_t bitPeriodUs);

// Common frequency presets (MHz)
enum class FreqPreset : uint8_t {
  Freq315 = 0,
  Freq390,
  Freq43392,
  Freq43442,
  Freq868,
  Freq915,
  Count
};

uint32_t freqPresetToHz(FreqPreset preset);
const char* freqPresetName(FreqPreset preset);

}  // namespace subghzpreset
}  // namespace skull
