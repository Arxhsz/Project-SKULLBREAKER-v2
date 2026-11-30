#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_wifi.h>
#include <cstdio>
#include <WiFi.h>

#include "radio/RadioManager.h"

namespace skull {

// Rick Roll Beacon - Actual song lyrics from "Never Gonna Give You Up"
const char ssids[] PROGMEM = {
    "Never Gonna Give You Up\n"
    "Never Gonna Let You Down\n"
    "Never Gonna Run Around\n"
    "And Desert You\n"
    "Never Gonna Make You Cry\n"
    "Never Gonna Say Goodbye\n"
    "Never Gonna Tell A Lie\n"
    "And Hurt You\n"
};

const uint8_t channels[] = {1, 6, 11};
const bool wpa2 = true;
const int packetsPerSSID = 5;

// Runtime variables
static char emptySSID[32];
static uint8_t channelIndex = 0;
static uint8_t macAddr[6];
static uint8_t wifi_channel = 1;
static uint32_t packetCounter = 0;
static uint32_t attackTime = 0;
static bool beaconActive = false;

// UI state
static char currentSsid[33] = {0};
static uint32_t totalFramesSent = 0;
static uint32_t framesThisSecond = 0;
static uint32_t lastReportedRate = 0;
static int ssidPosition = 0;
static int ssidNum = 1;
static char macStr[18] = {0};

// Beacon packet template
static uint8_t beaconPacket[109] = {
    0x80, 0x00, 0x00, 0x00,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
    0x00, 0x00,
    0x83, 0x51, 0xf7, 0x8f, 0x0f, 0x00, 0x00, 0x00,
    0xe8, 0x03,
    0x31, 0x00,
    0x00, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x01, 0x08,
    0x82, 0x84, 0x8b, 0x96, 0x24, 0x30, 0x48, 0x6c,
    0x03, 0x01, 0x01,
    0x30, 0x18, 0x01, 0x00,
    0x00, 0x0f, 0xac, 0x02, 0x02, 0x00,
    0x00, 0x0f, 0xac, 0x04, 0x00, 0x0f, 0xac, 0x04,
    0x01, 0x00, 0x00, 0x0f, 0xac, 0x02, 0x00, 0x00
};

static void nextChannel() {
  if (sizeof(channels) > 1) {
    uint8_t ch = channels[channelIndex];
    channelIndex++;
    if (channelIndex >= sizeof(channels) / sizeof(channels[0])) channelIndex = 0;
    if (ch != wifi_channel && ch >= 1 && ch <= 14) {
      wifi_channel = ch;
      skull::radio::wifiSetChannel(wifi_channel);
    }
  }
}

static void randomMac() {
  for (int i = 0; i < 6; i++) macAddr[i] = random(256);
  std::snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X",
                macAddr[0], macAddr[1], macAddr[2], macAddr[3], macAddr[4], macAddr[5]);
}

void initRickRollBeacon() {
  beaconActive = false;

  for (int i = 0; i < 32; i++) emptySSID[i] = ' ';
  randomSeed(esp_random());
  
  if (wpa2) beaconPacket[34] = 0x31;
  else beaconPacket[34] = 0x21;
  
  randomMac();
  
  if (!skull::radio::ensureWifiMode(WIFI_MODE_STA)) {
    Serial.println("[RICKROLL] ERROR: Failed to set WiFi mode");
    return;
  }
  
  skull::radio::wifiSetPromiscuous(true);
  skull::radio::wifiSetChannel(wifi_channel);
  
  beaconActive = true;
  ssidPosition = 0;
  ssidNum = 1;
  totalFramesSent = 0;
  framesThisSecond = 0;
  lastReportedRate = 0;
  attackTime = millis() - 101;
  
  // Set first SSID
  int j = 0;
  while (j < 32 && ssids[ssidPosition] != '\n' && ssids[ssidPosition] != '\0') {
    currentSsid[j++] = ssids[ssidPosition++];
  }
  while (j < 32) currentSsid[j++] = ' ';
  currentSsid[32] = '\0';
  
  Serial.println("[RICKROLL] Rick Roll Beacon started!");
}

void stopRickRollBeacon() {
  if (!beaconActive) return;
  beaconActive = false;
  skull::radio::wifiSetPromiscuous(false);
  skull::radio::releaseWifi();
  Serial.printf("[RICKROLL] Stopped. Sent %lu frames\n", totalFramesSent);
}

bool isRickRollBeaconActive() {
  return beaconActive;
}

bool rickRollBeaconRadioTxEnabled() {
  return beaconActive;
}

void updateRickRollBeacon() {
  if (!beaconActive) return;
  
  uint32_t currentTime = millis();
  
  // Update rate calculation
  static uint32_t lastRateUpdate = 0;
  if (currentTime - lastRateUpdate >= 1000) {
    lastReportedRate = framesThisSecond;
    framesThisSecond = 0;
    lastRateUpdate = currentTime;
  }
  
  // Send beacons
  if (currentTime - attackTime >= 50) {
    attackTime = currentTime;
    
    // Send multiple packets per SSID
    for (int p = 0; p < packetsPerSSID; p++) {
      // Set MAC address
      for (int i = 0; i < 6; i++) {
        beaconPacket[10 + i] = macAddr[i];
        beaconPacket[16 + i] = macAddr[i];
      }
      
      // Set SSID
      for (int i = 0; i < 32; i++) {
        beaconPacket[38 + i] = currentSsid[i];
      }
      
      // Set channel
      beaconPacket[82] = wifi_channel;
      
      // Send packet
      skull::radio::wifiTx80211(WIFI_IF_STA, beaconPacket, sizeof(beaconPacket));
      packetCounter++;
      totalFramesSent++;
      framesThisSecond++;
    }
    
    // Move to next SSID
    ssidPosition++;
    if (ssids[ssidPosition] == '\n') ssidPosition++;
    if (ssids[ssidPosition] == '\0') {
      ssidPosition = 0;
      nextChannel();
      randomMac();
    }
    
    // Read new SSID
    int j = 0;
    while (j < 32 && ssids[ssidPosition] != '\n' && ssids[ssidPosition] != '\0') {
      currentSsid[j++] = ssids[ssidPosition++];
    }
    while (j < 32) currentSsid[j++] = ' ';
    currentSsid[32] = '\0';
  }
}

const char* getRickRollBeaconCurrentSsid() {
  return currentSsid;
}

uint32_t getRickRollBeaconTotalFrames() {
  return totalFramesSent;
}

uint32_t getRickRollBeaconFrameRate() {
  return lastReportedRate;
}

uint8_t getRickRollBeaconChannel() {
  return wifi_channel;
}

const char* getRickRollBeaconMacAddress() {
  return macStr;
}

}  // namespace skull
