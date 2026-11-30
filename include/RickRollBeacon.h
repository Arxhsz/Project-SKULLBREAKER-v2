#pragma once

#include <stdint.h>

namespace skull {

// Initialize the Rick Roll Beacon (like BeaconSpam but with Rick Astley lyrics)
void initRickRollBeacon();

// Stop the Rick Roll Beacon
void stopRickRollBeacon();

// Check if the Rick Roll Beacon is active
bool isRickRollBeaconActive();

// Check if radio TX is enabled
bool rickRollBeaconRadioTxEnabled();

// Update statistics (call regularly in the main loop)
void updateRickRollBeacon();

// Get the current Rick Roll lyric SSID
const char* getRickRollBeaconCurrentSsid();

// Get the total frames sent
uint32_t getRickRollBeaconTotalFrames();

// Get the frame rate
uint32_t getRickRollBeaconFrameRate();

// Get the current channel
uint8_t getRickRollBeaconChannel();

// Get the MAC address
const char* getRickRollBeaconMacAddress();

}  // namespace skull
