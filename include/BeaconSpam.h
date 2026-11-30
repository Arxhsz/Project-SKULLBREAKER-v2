#pragma once

#include <stdint.h>

namespace skull {

// Initialize active beacon-frame transmission.
void initBeaconSpam();

// Stop beacon-frame transmission and release Wi-Fi.
void stopBeaconSpam();

// Check if the transmitter is active.
bool isBeaconSpamActive();

// True when this build contains the radio TX implementation.
bool beaconSpamRadioTxEnabled();

// Service transmission and statistics (call regularly in the main loop).
void updateBeaconSpam();

// Get the current simulated SSID label
const char* getBeaconSpamCurrentSsid();

// Get the total transmitted frame count.
uint32_t getBeaconSpamTotalFrames();

// Get the transmitted frame rate.
uint32_t getBeaconSpamFrameRate();

// Get the simulated channel
uint8_t getBeaconSpamChannel();

// Get the locally administered display-only identifier
const char* getBeaconSpamMacAddress();

}  // namespace skull
