#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_wifi.h>
#include <cstdio>
#include <WiFi.h>

#include "radio/RadioManager.h"

namespace skull {

// ===== Settings =====
const uint8_t channels[] = {1, 6, 11};  // used Wi-Fi channels (available: 1-14)
const bool wpa2 = true;  // WPA2 networks
const bool appendSpaces = true;  // makes all SSIDs 32 characters long to improve performance
const bool randomizeSSIDs = true;  // randomize SSID names for more variety
const int packetsPerSSID = 5;  // send multiple packets per SSID for better visibility

/*
  SSIDs:
  - don't forget the \n at the end of each SSID!
  - max. 32 characters per SSID
  - don't add duplicates! You have to change one character at least
*/
const char ssids[] PROGMEM = {
    "Mom Use This One\n"
    "Abraham Linksys\n"
    "Benjamin FrankLAN\n"
    "Martin Router King\n"
    "John Wilkes Bluetooth\n"
    "Pretty Fly for a Wi-Fi\n"
    "Bill Wi the Science Fi\n"
    "I Believe Wi Can Fi\n"
    "Tell My Wi-Fi Love Her\n"
    "No More Mister Wi-Fi\n"
    "LAN Solo\n"
    "The LAN Before Time\n"
    "Silence of the LANs\n"
    "House LANister\n"
    "Winternet Is Coming\n"
    "Ping's Landing\n"
    "The Ping in the North\n"
    "This LAN Is My LAN\n"
    "Get Off My LAN\n"
    "The Promised LAN\n"
    "The LAN Down Under\n"
    "FBI Surveillance Van\n"
    "Area 51 Relay Site\n"
    "Drive-By Wi-Fi\n"
    "Planet Express\n"
    "Wu Tang LAN\n"
    "Darude LANstorm\n"
    "Never Gonna Give You Up\n"
    "Hide Yo Kids Hide Yo WiFi\n"
    "Loading\n"
    "Searching\n"
    "VIRUS.EXE\n"
    "Virus-Infected Wi-Fi\n"
    "Starbucks Wi-Fi\n"
    "Text for Password\n"
    "Yell for Password\n"
    "The Password Is 1234\n"
    "Free Public Wi-Fi\n"
    "No Free Wi-Fi Here\n"
    "Get Your Own Damn Wi-Fi\n"
    "It Hurts When IP\n"
    "Dora the Explorer\n"
    "404 Wi-Fi Unavailable\n"
    "Porque-Fi\n"
    "Titanic Syncing\n"
    "Wi-Fi Please Ignore\n"
    "Drop It Like Hotspot\n"
    "Life in the Fast LAN\n"
    "The Creep Next Door\n"
    "Ye Olde Internet\n"
};

// Suffixes for randomization
const char* randomSuffixes[] = {
    "", " 2", " 3", " 5G", " Pro", " Plus", " Ext", " Guest",
    " VIP", " Secure", " 5G", " Max", " Ultra", " Prime"
};
const int numSuffixes = 14;

// run-time variables
static char emptySSID[32];
static uint8_t channelIndex = 0;
static uint8_t macAddr[6];
static uint8_t wifi_channel = 1;
static uint32_t currentTime = 0;
static uint32_t packetSize = 0;
static uint32_t packetCounter = 0;
static uint32_t attackTime = 0;
static uint32_t packetRateTime = 0;
static bool beaconSpamActive = false;

// UI state tracking
static char currentSsid[33] = {0};
static uint32_t totalFramesSent = 0;
static uint32_t framesThisSecond = 0;
static uint32_t lastReportedRate = 0;
static uint32_t ssidIndex = 0;
static uint32_t totalSsidsSent = 0;

// Loop state tracking for non-blocking transmission
static int ssidPosition = 0;
static int ssidNum = 1;

// Update timing for non-blocking operation
static uint32_t updateCycleTime = 0;
static bool needsChannelSwitch = false;

// beacon frame definition
static uint8_t beaconPacket[109] = {
    /*  0 - 3  */ 0x80, 0x00, 0x00, 0x00,  // Type/Subtype: managment beacon frame
    /*  4 - 9  */ 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // Destination: broadcast
    /* 10 - 15 */ 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,  // Source
    /* 16 - 21 */ 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,  // Source

    // Fixed parameters
    /* 22 - 23 */ 0x00, 0x00,  // Fragment & sequence number
    /* 24 - 31 */ 0x83, 0x51, 0xf7, 0x8f, 0x0f, 0x00, 0x00, 0x00,  // Timestamp
    /* 32 - 33 */ 0xe8, 0x03,  // Interval: 0x64, 0x00 => every 100ms - 0xe8, 0x03 => every 1s
    /* 34 - 35 */ 0x31, 0x00,  // capabilities Tnformation

    // Tagged parameters
    // SSID parameters
    /* 36 - 37 */ 0x00, 0x20,  // Tag: Set SSID length, Tag length: 32
    /* 38 - 69 */ 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,  // SSID

    // Supported Rates
    /* 70 - 71 */ 0x01, 0x08,  // Tag: Supported Rates, Tag length: 8
    /* 72 */ 0x82,  // 1(B)
    /* 73 */ 0x84,  // 2(B)
    /* 74 */ 0x8b,  // 5.5(B)
    /* 75 */ 0x96,  // 11(B)
    /* 76 */ 0x24,  // 18
    /* 77 */ 0x30,  // 24
    /* 78 */ 0x48,  // 36
    /* 79 */ 0x6c,  // 54

    // Current Channel
    /* 80 - 81 */ 0x03, 0x01,  // Channel set, length
    /* 82 */ 0x01,             // Current Channel

    // RSN information
    /*  83 -  84 */ 0x30, 0x18,
    /*  85 -  86 */ 0x01, 0x00,
    /*  87 -  90 */ 0x00, 0x0f, 0xac, 0x02,
    /*  91 -  92 */ 0x02, 0x00,
    /*  93 - 100 */ 0x00, 0x0f, 0xac, 0x04, 0x00, 0x0f, 0xac, 0x04,
    /* 101 - 102 */ 0x01, 0x00,
    /* 103 - 106 */ 0x00, 0x0f, 0xac, 0x02,
    /* 107 - 108 */ 0x00, 0x00};

// goes to next channel
void nextChannel() {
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

// generates random MAC
void randomMac() {
  for (int i = 0; i < 6; i++)
    macAddr[i] = random(256);
}

void initBeaconSpam() {
  beaconSpamActive = false;

  // create empty SSID
  for (int i = 0; i < 32; i++)
    emptySSID[i] = ' ';

  // Initialize random seed for randomization
  randomSeed(esp_random());

  // set packetSize
  packetSize = sizeof(beaconPacket);
  if (wpa2) {
    beaconPacket[34] = 0x31;
  } else {
    beaconPacket[34] = 0x21;
    packetSize -= 26;
  }

  // generate random mac address
  randomMac();

  // Try to enable WiFi for raw packet transmission
  if (!skull::radio::ensureWifiMode(WIFI_MODE_STA)) {
    Serial.println("[BEACON SPAM] ERROR: Failed to set WiFi mode");
    return;
  }

  // Disable power saving for consistent transmission
  skull::radio::wifiSetPowerSave(WIFI_PS_NONE);

  // set channel
  if (!skull::radio::wifiSetChannel(channels[0])) {
    Serial.println("[BEACON SPAM] ERROR: Failed to set channel");
    return;
  }

  beaconSpamActive = true;
  packetCounter = 0;
  attackTime = millis() - 101; // Force first transmission immediately
  packetRateTime = millis();
  updateCycleTime = millis();
  channelIndex = 0;
  wifi_channel = channels[0];
  ssidPosition = 0;
  ssidNum = 1;
  totalFramesSent = 0;
  framesThisSecond = 0;

  // Initialize currentSsid with the first SSID so UI doesn't show "INITIALIZING..."
  memset(currentSsid, 0, sizeof(currentSsid));
  int j = 0;
  char tmp;
  do {
    tmp = pgm_read_byte(ssids + j);
    if (tmp != '\n' && j < 32) {
      currentSsid[j] = tmp;
    }
    j++;
  } while (tmp != '\n' && j <= 32);

  Serial.printf("[BEACON SPAM] Init: WiFi mode set, channel=%u, packetSize=%u bytes\n", wifi_channel, packetSize);
  Serial.printf("[BEACON SPAM] Randomization=%s, PacketsPerSSID=%d, Speed=TURBO (50ms)\n", 
                randomizeSSIDs ? "ON" : "OFF", packetsPerSSID);
  Serial.println("[BEACON SPAM] Initialized and ready for broadcast");
}

void stopBeaconSpam() {
  beaconSpamActive = false;
  Serial.printf("[BEACON SPAM] Stopped (packets sent: %u)\n", packetCounter);
  skull::radio::releaseWifi();
  
  // Reset state for next run
  ssidPosition = 0;
  ssidNum = 1;
  totalFramesSent = 0;
  framesThisSecond = 0;
  lastReportedRate = 0;
  memset(currentSsid, 0, sizeof(currentSsid));
}

bool isBeaconSpamActive() {
  return beaconSpamActive;
}

bool beaconSpamRadioTxEnabled() {
  return beaconSpamActive;
}

void updateBeaconSpam() {
  if (!beaconSpamActive) return;

  // Debug: Log first few update calls
  static int callCount = 0;
  if (callCount < 3) {
    Serial.printf("[BEACON SPAM] updateBeaconSpam() call #%d\n", ++callCount);
  }

  currentTime = millis();

  // Channel switch every 2 seconds
  if (currentTime - updateCycleTime > 2000) {
    updateCycleTime = currentTime;
    needsChannelSwitch = true;
  }

  // Send SSIDs every 50ms (faster for more spam - was 100ms)
  if (currentTime - attackTime > 50) {
    attackTime = currentTime;

    // Switch channel periodically
    if (needsChannelSwitch) {
      nextChannel();
      needsChannelSwitch = false;
    }

    // Loop tracking variables
    int i = ssidPosition;
    int j = 0;
    char tmp;
    int ssidsLen = strlen_P(ssids);
    int transmittedCount = 0;
    
    // Debug: Log timing on first cycle
    static bool firstCycle = true;
    if (firstCycle) {
      Serial.printf("[BEACON SPAM] First update cycle: ssidsLen=%d, packetSize=%u\n", ssidsLen, packetSize);
      firstCycle = false;
    }

    // Send more SSIDs per cycle (10 instead of 5)
    while (i < ssidsLen && transmittedCount < 10) {
      // read out next SSID
      j = 0;
      do {
        tmp = pgm_read_byte(ssids + i + j);
        j++;
      } while (tmp != '\n' && j <= 32 && i + j < ssidsLen);

      uint8_t ssidLen = j - 1;

      // Store base SSID for UI display
      ssidIndex = i;
      memset(currentSsid, 0, sizeof(currentSsid));
      for (uint8_t k = 0; k < ssidLen && k < 32; k++) {
        currentSsid[k] = pgm_read_byte(ssids + i + k);
      }

      // Create randomized SSID variant
      char randomizedSsid[33];
      memset(randomizedSsid, 0, sizeof(randomizedSsid));
      
      if (randomizeSSIDs) {
        // Add random suffix to create variations
        const char* suffix = randomSuffixes[random(numSuffixes)];
        int baseLen = ssidLen;
        int suffixLen = strlen(suffix);
        int totalLen = baseLen + suffixLen;
        
        // Copy base SSID
        for (uint8_t k = 0; k < baseLen && k < 32; k++) {
          randomizedSsid[k] = pgm_read_byte(ssids + i + k);
        }
        
        // Add suffix if it fits
        if (totalLen <= 32) {
          for (int k = 0; k < suffixLen; k++) {
            randomizedSsid[baseLen + k] = suffix[k];
          }
          ssidLen = totalLen;
        }
      } else {
        // Use original SSID
        for (uint8_t k = 0; k < ssidLen && k < 32; k++) {
          randomizedSsid[k] = pgm_read_byte(ssids + i + k);
        }
      }

      // set MAC address (randomize for each SSID)
      randomMac();
      macAddr[5] = ssidNum;
      ssidNum++;

      // write MAC address into beacon frame
      memcpy(&beaconPacket[10], macAddr, 6);
      memcpy(&beaconPacket[16], macAddr, 6);

      // reset SSID
      memcpy(&beaconPacket[38], emptySSID, 32);

      // write randomized SSID into beacon frame
      memcpy(&beaconPacket[38], randomizedSsid, ssidLen);

      // set channel for beacon frame
      beaconPacket[82] = wifi_channel;

      // Send multiple packets per SSID for better visibility
      if (appendSpaces) {
        for (int p = 0; p < packetsPerSSID; p++) {
          int txResult = skull::radio::wifiTx80211(WIFI_IF_STA, beaconPacket, packetSize);
          if (txResult == ESP_OK) {
            packetCounter++;
            framesThisSecond++;
            totalFramesSent++;
            
            // Log first successful transmission
            static bool firstSuccess = true;
            if (firstSuccess) {
              Serial.printf("[BEACON SPAM] First TX success: SSID='%s', CH=%u, size=%u\n", 
                            randomizedSsid, wifi_channel, packetSize);
              firstSuccess = false;
            }
          } else {
            // Log first failure
            static bool firstFail = true;
            if (firstFail) {
              Serial.printf("[BEACON SPAM] TX FAILED: result=%d (expected ESP_OK)\n", txResult);
              firstFail = false;
            }
          }
        }
      } else {
        uint16_t tmpPacketSize = (109 - 32) + ssidLen;
        uint8_t* tmpPacket = new uint8_t[tmpPacketSize];
        memcpy(&tmpPacket[0], &beaconPacket[0], 37 + ssidLen);
        tmpPacket[37] = ssidLen;
        memcpy(&tmpPacket[38 + ssidLen], &beaconPacket[70], 39);

        for (int p = 0; p < packetsPerSSID; p++) {
          int txResult = skull::radio::wifiTx80211(WIFI_IF_STA, tmpPacket, tmpPacketSize);
          if (txResult == ESP_OK) {
            packetCounter++;
            framesThisSecond++;
            totalFramesSent++;
          }
        }
        delete tmpPacket;
      }

      i += j;
      transmittedCount++;
    }

    // Persist position for next call
    ssidPosition = i;
    if (ssidPosition >= ssidsLen) {
      ssidPosition = 0;  // Loop back to start
      ssidNum = 1;       // Reset SSID number for MAC cycling
    }
  }

  // Update frame rate each second
  if (currentTime - packetRateTime > 1000) {
    packetRateTime = currentTime;
    lastReportedRate = framesThisSecond;
    Serial.printf("[BEACON SPAM] %u FPS | %lu total | CH:%u | SSID: %s\n",
                  framesThisSecond, totalFramesSent, wifi_channel, currentSsid);
    framesThisSecond = 0;
  }
}

// Getter functions for UI
const char* getBeaconSpamCurrentSsid() {
  return currentSsid;
}

uint32_t getBeaconSpamTotalFrames() {
  return totalFramesSent;
}

uint32_t getBeaconSpamFrameRate() {
  return lastReportedRate;
}

uint8_t getBeaconSpamChannel() {
  return wifi_channel;
}

const char* getBeaconSpamMacAddress() {
  static char macStr[18] = {0};
  std::snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X",
                macAddr[0], macAddr[1], macAddr[2], macAddr[3], macAddr[4], macAddr[5]);
  return macStr;
}

}  // namespace skull
