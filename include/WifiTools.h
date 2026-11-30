#pragma once

#include <Arduino.h>

namespace skull {

constexpr uint8_t kWifiMaxEntries = 64;
constexpr uint8_t kWifiChannelCount = 13;

enum class WifiToolId : uint8_t {
  ProbeRequestSniff = 0,
  BeaconSniff,
  ChannelAnalyzer,
  DeauthSniff,
  PacketCount,
  PacketMonitor,
  PacketSniffer,
  EapolPmkidScan,
  ScanAps,
  ScanAll,
  RawSniff,
  ScanStations,
  SignalMonitor,
  HiddenSsidSniff,
  SecuritySniff,
  VendorSummary,
  FlockDetector,  // hidden WiFi detector launched from BLE Manufacturer Sniff
  Count,
};

enum class WifiCommand : uint8_t {
  Snapshot,
  Start,
  Stop,
  Rescan,
  FocusEntry,
  ClearFocus,
  NextView,
  PreviousView,
  NextChannel,
  PreviousChannel,
  ToggleChannelMode,
  Reset,
};

constexpr uint8_t kWifiVendorNameLength = 49;
constexpr uint8_t kWifiWaterfallWidth = 216;
constexpr uint8_t kWifiMaxBssidDetails = 12;

struct WifiBssidDetail {
  char bssid[18] = {0};
  char vendor[kWifiVendorNameLength] = {0};
  char security[20] = {0};
  int8_t rssi = -127;
  uint8_t channel = 0;
  uint16_t distanceDm = 0;
  bool pmfCapable = false;
  bool pmfRequired = false;
  bool wpsPresent = false;
};

struct WifiListEntry {
  char primary[33] = {0};
  char secondary[64] = {0};
  char mac[18] = {0};
  char vendor[kWifiVendorNameLength] = {0};
  char security[20] = {0};
  int8_t rssi = -127;
  uint16_t channelMask = 0;
  uint32_t count = 0;
  uint16_t uniqueCount = 0;
  uint32_t lastSeenMs = 0;
  uint16_t distanceDm = 0;
  uint16_t frameLength = 0;
  uint16_t reasonCode = 0;
  uint8_t frameType = 0;
  uint8_t frameSubtype = 0;
  uint32_t firstSeenMs = 0;
  int8_t smoothedRssi = -127;
  bool hidden = false;
  bool stale = false;
  bool securityMixed = false;
  bool pmfCapable = false;
  bool pmfRequired = false;
  bool wpsPresent = false;
};

struct WifiSnapshot {
  WifiToolId tool = WifiToolId::ProbeRequestSniff;
  bool running = false;
  bool scanning = false;
  bool finished = false;
  bool radioReady = false;
  bool focusActive = false;
  bool automaticChannel = true;
  uint8_t channel = 1;
  uint8_t entryCount = 0;
  uint8_t apCount = 0;
  uint8_t stationCount = 0;
  uint8_t viewIndex = 0;
  uint8_t viewCount = 1;
  uint8_t bssidDetailCount = 0;
  uint32_t totalPackets = 0;
  uint32_t managementPackets = 0;
  uint32_t controlPackets = 0;
  uint32_t dataPackets = 0;
  uint32_t probeRequests = 0;
  uint32_t probeResponses = 0;
  uint32_t beacons = 0;
  uint32_t authenticationFrames = 0;
  uint32_t associationFrames = 0;
  uint32_t deauthFrames = 0;
  uint32_t disassociationFrames = 0;
  bool deauthAlertActive = false;
  uint32_t eapolFrames = 0;
  uint32_t pmkidCandidates = 0;
  uint16_t packetsPerSecond = 0;
  uint32_t droppedEvents = 0;
  uint16_t queueDepth = 0;
  uint32_t serviceLoopMicros = 0;
  uint32_t lastFrameAgeMs = UINT32_MAX;
  uint32_t freeHeap = 0;
  uint32_t freePsram = 0;
  uint32_t pcapSavedPackets = 0;
  uint32_t pcapDroppedPackets = 0;
  uint16_t pcapQueuedPackets = 0;
  bool pcapLogging = false;
  char pcapPath[72] = {0};
  uint16_t localMacCount = 0;
  uint32_t stateVersion = 0;
  char status[28] = "IDLE";
  char detail[48] = "RX ONLY // AUTHORIZED USE";
  char targetSsid[33] = {0};
  char targetBssid[18] = {0};
  char targetVendor[kWifiVendorNameLength] = {0};
  char targetSecurity[20] = {0};
  int8_t targetRssi = -127;
  uint8_t targetChannel = 0;
  uint16_t targetChannelMask = 0;
  uint16_t targetDistanceDm = 0;
  uint32_t targetLastSeenMs = 0;
  char focusPrimary[33] = {0};
  char focusMac[18] = {0};
  uint32_t channelPackets[kWifiChannelCount] = {0};
  uint16_t channelRate[kWifiChannelCount] = {0};
  uint16_t channelPeak[kWifiChannelCount] = {0};
  uint8_t channelApCount[kWifiChannelCount] = {0};
  int8_t channelRssi[kWifiChannelCount] = {
      -127, -127, -127, -127, -127, -127, -127,
      -127, -127, -127, -127, -127, -127};
  char channelSsid[kWifiChannelCount][13] = {{0}};
  uint16_t rateGraph[48] = {0};
  uint8_t waterfallRow[kWifiWaterfallWidth] = {0};
  uint32_t waterfallSequence = 0;
  bool targetChanged = false;
  WifiBssidDetail bssidDetails[kWifiMaxBssidDetails]{};
  WifiListEntry entries[kWifiMaxEntries]{};
};

using WifiProvider = bool (*)(WifiCommand command,
                              WifiToolId tool,
                              WifiSnapshot& snapshot);

void beginWifiTools();
void serviceWifiTools();
void shutdownWifiRadioForBluetooth();
bool wifiRadioActive();

// Hybrid Flock mode is the only passive tool that intentionally keeps WiFi
// promiscuous receive and BLE advertisement scanning active together. BLE
// observations are merged into the Flock WiFi result list from the main loop,
// never from a radio callback.
void wifiSubmitFlockBleObservation(const char* name, const char* address,
                                   const char* vendor, int8_t rssi,
                                   uint16_t observations, uint32_t lastSeenMs);
void wifiSetFlockBleActive(bool active);
bool wifiFlockHybridActive();
bool handleWifiCommand(WifiCommand command,
                       WifiToolId tool,
                       WifiSnapshot& snapshot);
const char* wifiToolName(WifiToolId tool);
const char* wifiVendorForMacString(const char* mac);
void formatWifiChannels(uint16_t channelMask, char* output, size_t outputSize);

}  // namespace skull
