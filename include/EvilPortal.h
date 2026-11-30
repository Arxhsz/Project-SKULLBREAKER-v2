#pragma once

#include <stdint.h>

namespace skull {

// Initialize Evil Portal (creates AP and captive portal)
void initEvilPortal();

// Stop Evil Portal and clean up
void stopEvilPortal();

// Check if Evil Portal is active
bool isEvilPortalActive();

// Update Evil Portal (call regularly in main loop to handle DNS/HTTP)
void updateEvilPortal();

// Get current AP SSID
const char* getEvilPortalSSID();

// Get total number of connected clients
uint32_t getEvilPortalClientCount();

// Get total credentials captured
uint32_t getEvilPortalCredCount();

// Get last captured username
const char* getEvilPortalLastUser();

// Get AP IP address
const char* getEvilPortalIP();

// Check if SD card is available for saving credentials
bool isEvilPortalSDAvailable();

// Set custom SSID for Evil Portal AP
void setEvilPortalSSID(const char* ssid);

// Password protection functions
bool isEvilPortalPasswordEnabled();
void setEvilPortalPasswordEnabled(bool enabled);
const char* getEvilPortalPassword();
void setEvilPortalPassword(const char* password);

// Load custom HTML from SD card (/wifi/portal_html.txt)
bool loadCustomPortalHTML();

// Get whether custom HTML is active
bool isCustomPortalHTMLActive();

// Reset to default portal HTML
void resetPortalHTMLToDefault();

}  // namespace skull
