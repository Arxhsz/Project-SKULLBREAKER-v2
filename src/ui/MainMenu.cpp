#include "ui/MainMenu.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <strings.h>

#include <Preferences.h>
#include <esp_heap_caps.h>
#include <nvs_flash.h>
#include <SD.h>

#include "ui/AsciiSkullAssets.h"
#include "BluetoothCompanyDatabase.h"
#include "BluetoothAttacks.h"
#include "VendorDatabase.h"
#include "BeaconSpam.h"
#include "RickRollBeacon.h"
#include "EvilPortal.h"
#include "WiFiAttacks.h"
#include "BoardConfig.h"
#include "StoragePaths.h"
#include "SubGhzFile.h"
#include <Ghz24Jammer.h>
#include "radio/RadioManager.h"

namespace skull {
extern RubberDuckySnapshot rubberDuckySnapshot;
namespace {

uint16_t kBlack = RGB565_BLACK;
uint16_t kStatus = RGB565(8, 8, 8);
uint16_t kStatusLine = RGB565(30, 30, 30);
uint16_t kPanel = RGB565(8, 8, 8);
uint16_t kPanelSelected = RGB565(15, 15, 15);
uint16_t kBorder = RGB565(30, 30, 30);
uint16_t kBorderSelected = RGB565(226, 226, 226);
uint16_t kWhite = RGB565(238, 238, 238);
uint16_t kSoft = RGB565(122, 122, 122);
uint16_t kDim = RGB565(50, 50, 50);
uint16_t kLabel = RGB565(198, 198, 198);

void applyUiTheme(bool light) {
  if (!light) {
    kBlack = RGB565_BLACK;
    kStatus = RGB565(8, 8, 8);
    kStatusLine = RGB565(30, 30, 30);
    kPanel = RGB565(8, 8, 8);
    kPanelSelected = RGB565(15, 15, 15);
    kBorder = RGB565(30, 30, 30);
    kBorderSelected = RGB565(226, 226, 226);
    kWhite = RGB565(238, 238, 238);
    kSoft = RGB565(122, 122, 122);
    kDim = RGB565(50, 50, 50);
    kLabel = RGB565(198, 198, 198);
    return;
  }
  kBlack = RGB565(244, 244, 244);
  kStatus = RGB565(232, 232, 232);
  kStatusLine = RGB565(176, 176, 176);
  kPanel = RGB565(236, 236, 236);
  kPanelSelected = RGB565(214, 214, 214);
  kBorder = RGB565(168, 168, 168);
  kBorderSelected = RGB565(24, 24, 24);
  kWhite = RGB565(16, 16, 16);
  kSoft = RGB565(82, 82, 82);
  kDim = RGB565(132, 132, 132);
  kLabel = RGB565(36, 36, 36);
}
constexpr uint16_t kWifiBlue = RGB565(0, 145, 255);
constexpr uint16_t kWifiBlueDim = RGB565(0, 56, 96);
constexpr uint16_t kBluetoothBlue = RGB565(28, 82, 152);
constexpr uint16_t kBluetoothBlueBright = RGB565(56, 132, 220);
constexpr uint16_t kBluetoothBlueDim = RGB565(8, 28, 58);
constexpr uint16_t kSignalGreen = RGB565(36, 210, 86);
constexpr uint16_t kSignalYellow = RGB565(235, 186, 38);
constexpr uint16_t kSignalRed = RGB565(230, 55, 55);
constexpr uint32_t kAppLoaderThresholdMs = 90U;
constexpr uint32_t kAppLoaderFrameDurationMs = 180U;
constexpr uint32_t kAppLoaderMinimumVisibleMs = 540U;

constexpr uint8_t kToolsWrenchFrameCount = 8;
constexpr int16_t kToolsWrenchBitmapSize = 31;
constexpr uint32_t kToolsWrenchRows[kToolsWrenchBitmapSize] = {
    0x00000000U, 0x03E00000U, 0x07F80000U, 0x039C0000U, 0x11CC0000U, 0x38E60000U, 0x3C660000U, 0x36660000U,
    0x33C60000U, 0x33860000U, 0x18030000U, 0x1C018000U, 0x0FE6C000U, 0x03F76000U, 0x001BB000U, 0x000DD800U,
    0x0006EC00U, 0x000377E0U, 0x0001BBF8U, 0x0000D01CU, 0x000061CCU, 0x000033E6U, 0x00003776U, 0x00003636U,
    0x000037E6U, 0x000033E6U, 0x0000198CU, 0x00001C1CU, 0x00000FF8U, 0x000003E0U, 0x00000000U};

uint16_t scaleRgb565(uint16_t color, uint8_t percent) {
  const uint16_t red = static_cast<uint16_t>(((color >> 11U) & 0x1FU) * percent / 100U);
  const uint16_t green = static_cast<uint16_t>(((color >> 5U) & 0x3FU) * percent / 100U);
  const uint16_t blue = static_cast<uint16_t>((color & 0x1FU) * percent / 100U);
  return static_cast<uint16_t>((red << 11U) | (green << 5U) | blue);
}

uint16_t blendRgb565(uint16_t from, uint16_t to, uint8_t amountPercent) {
  const uint8_t amount = std::min<uint8_t>(100U, amountPercent);
  const uint8_t inverse = static_cast<uint8_t>(100U - amount);
  const uint16_t fromRed = static_cast<uint16_t>((from >> 11U) & 0x1FU);
  const uint16_t fromGreen = static_cast<uint16_t>((from >> 5U) & 0x3FU);
  const uint16_t fromBlue = static_cast<uint16_t>(from & 0x1FU);
  const uint16_t toRed = static_cast<uint16_t>((to >> 11U) & 0x1FU);
  const uint16_t toGreen = static_cast<uint16_t>((to >> 5U) & 0x3FU);
  const uint16_t toBlue = static_cast<uint16_t>(to & 0x1FU);
  const uint16_t red = static_cast<uint16_t>((fromRed * inverse + toRed * amount + 50U) / 100U);
  const uint16_t green = static_cast<uint16_t>((fromGreen * inverse + toGreen * amount + 50U) / 100U);
  const uint16_t blue = static_cast<uint16_t>((fromBlue * inverse + toBlue * amount + 50U) / 100U);
  return static_cast<uint16_t>((red << 11U) | (green << 5U) | blue);
}

constexpr int16_t kCardWidth = 104;
constexpr int16_t kCardHeight = 60;
constexpr int16_t kCardLeftX = 10;
constexpr int16_t kCardRightX = 126;
constexpr int16_t kRowY[] = {68, 135, 202};
constexpr int16_t kSettingsX = 10;
constexpr int16_t kSettingsY = 269;
constexpr int16_t kSettingsWidth = 220;
constexpr int16_t kSettingsHeight = 41;
constexpr uint8_t kItemCount = 7;

constexpr const char* kLabels[kItemCount] = {
    "WIFI", "BLUETOOTH", "SUB-GHZ", "2.4GHZ", "TOOLS", "FILES", "SETTINGS"};

constexpr uint8_t kSettingsItemCount = 11;
constexpr const char* kSettingsLabels[kSettingsItemCount] = {
    "DISPLAY", "SOUND", "LED", "BATTERY", "STORAGE", "EVIL PORTAL",
    "ESP32 RADIO", "SUB-GHZ", "2.4GHZ", "GPS", "ABOUT"};

constexpr uint8_t kDisplaySettingCount = 8;
constexpr const char* kDisplaySettingLabels[kDisplaySettingCount] = {
    "BRIGHTNESS", "SCREEN SAVER", "TIMEOUT", "SAVER STYLE",
    "CUSTOM SAVER", "PREVIEW", "THEME", "STATUS TIME"};

constexpr uint8_t kWifiSettingCount = 5;
constexpr const char* kWifiSettingLabels[kWifiSettingCount] = {
    "EVIL PORTAL SSID", "PASSWORD PROTECTION", "SET PASSWORD", "LOAD CUSTOM HTML", "RESET TO DEFAULT HTML"};

constexpr uint8_t kSoundSettingCount = 10;
constexpr const char* kSoundSettingLabels[kSoundSettingCount] = {
    "SOUND", "VOLUME", "STARTUP CHIME", "SELECT CHIME", "ERROR CHIME",
    "CUSTOM SOUND", "PLAY STARTUP", "PLAY SELECT", "PLAY ERROR", "PLAY CUSTOM"};
constexpr const char* kStartupChimeLabels[] = {
    "OFF", "BOOT", "PULSE", "GLITCH", "ASCEND", "CORE", "SYNTH", "CUSTOM"};
constexpr const char* kSelectionChimeLabels[] = {
    "OFF", "TICK", "PING", "SNAP", "CHIP", "DOUBLE", "SOFT", "CUSTOM"};
constexpr const char* kErrorChimeLabels[] = {
    "OFF", "LOW", "ALERT", "GLITCH", "DENIED", "SIREN", "CRASH", "CUSTOM"};
constexpr uint8_t kChimeProfileCount = 8;
constexpr uint8_t kLedSettingCount = 11;
constexpr const char* kLedSettingLabels[kLedSettingCount] = {
    "LED", "LED PIN", "BRIGHTNESS", "IDLE EFFECT", "SNIFF EFFECT",
    "EVENT FLASHES", "STARTUP EFFECT", "ERROR EFFECT", "CUSTOM LED",
    "PREVIEW LED", "PREVIEW ERROR LED"};
constexpr const char* kLedPinLabels[] = {"GPIO48 FIXED"};
constexpr const char* kLedIdleLabels[] = {"OFF", "SOLID", "BREATHE", "RAINBOW", "CUSTOM"};
constexpr const char* kLedSniffLabels[] = {"SOLID", "PULSE", "ACTIVITY", "CHANNEL", "CUSTOM"};
constexpr const char* kLedStartupLabels[] = {"OFF", "BOOT", "PULSE", "CHASE", "FADE", "CUSTOM"};
constexpr const char* kLedErrorLabels[] = {"OFF", "RED", "TRIPLE", "STROBE", "CUSTOM"};
constexpr const char* kCustomSoundFolder = "/system/sounds";
constexpr const char* kCustomSoundTarget = "/system/sounds/custom.txt";
constexpr const char* kCustomLedFolder = "/system/led";
constexpr const char* kCustomLedTarget = "/system/led/custom.led";
constexpr const char* kCustomSaverFolder = "/system/screensavers";
constexpr const char* kCustomSaverTarget = "/system/screensavers/custom.txt";
constexpr uint8_t kStorageActionCount = 5;
constexpr uint8_t kAboutActionCount = 2;
constexpr const char* kAboutActionLabels[kAboutActionCount] = {
    "REBOOT DEVICE", "RESET ALL SETTINGS"};

constexpr uint8_t kWifiHomeItemCount = 2;
constexpr const char* kWifiHomeLabels[kWifiHomeItemCount] = {
    "SNIFFERS / SURVEYS", "ATTACKS"};
constexpr const char* kWifiHomeSubLabels[kWifiHomeItemCount] = {
    "14 RECEIVE-ONLY TOOLS", "11 TRANSMISSION ATTACKS"};
constexpr WifiToolId kWifiMenuTools[] = {
    WifiToolId::ProbeRequestSniff, WifiToolId::BeaconSniff, WifiToolId::ChannelAnalyzer,
    WifiToolId::DeauthSniff, WifiToolId::PacketSniffer, WifiToolId::EapolPmkidScan, WifiToolId::ScanAps, WifiToolId::ScanAll,
    WifiToolId::RawSniff, WifiToolId::ScanStations, WifiToolId::SignalMonitor,
    WifiToolId::HiddenSsidSniff, WifiToolId::SecuritySniff, WifiToolId::VendorSummary,
};
constexpr uint8_t kWifiSnifferCount = sizeof(kWifiMenuTools) / sizeof(kWifiMenuTools[0]);
constexpr uint8_t kWifiVisibleRows = 8;
constexpr const char* kWifiAttackLabels[] = {
    "BEACON SPAM", "EVIL PORTAL",
    "RICK ROLL BEACON", "PROBE REQUEST FLOOD", "DEAUTH FLOOD",
    "AP CLONE SPAM", "BAD MSG", "SLEEP ATTACK", "SAE COMMIT FLOOD",
    "CHANNEL SWITCH", "QUIET TIME",
};
constexpr const char* kWifiAttackDescriptions[] = {
    "BROADCASTS ROTATING AP BEACON NAMES",
    "HOSTS A CAPTIVE-PORTAL WIFI NETWORK",
    "BROADCASTS RICKROLL-THEMED SSIDS",
    "SENDS PROBE REQUESTS TO LAB TARGETS",
    "SENDS DEAUTH FRAMES TO LAB TARGETS",
    "REBROADCASTS CLONED AP BEACONS",
    "SENDS MALFORMED MANAGEMENT FRAMES",
    "SENDS POWER-SAVE ASSOCIATION FRAMES",
    "SENDS WPA3 SAE COMMIT FRAMES",
    "SENDS CHANNEL-SWITCH ANNOUNCEMENTS",
    "SENDS 802.11 QUIET ACTION FRAMES",
};
constexpr uint8_t kWifiAttackCount =
    sizeof(kWifiAttackLabels) / sizeof(kWifiAttackLabels[0]);
constexpr uint8_t kWifiAttackVisibleRows = 8;
constexpr uint8_t kBluetoothHomeItemCount = 2;
constexpr const char* kBluetoothHomeLabels[kBluetoothHomeItemCount] = {
    "SNIFFERS / DETECT", "ATTACKS"};
constexpr const char* kBluetoothHomeSubLabels[kBluetoothHomeItemCount] = {
    "7 DISTINCT PASSIVE TOOLS", "7 ACTIVE EXPLOITS"};
constexpr BluetoothToolId kBluetoothMenuTools[] = {
    BluetoothToolId::Analyzer, BluetoothToolId::Radar, BluetoothToolId::Sniffer,
    BluetoothToolId::AdvertisementMonitor, BluetoothToolId::AirTagMonitor,
    BluetoothToolId::ManufacturerSniff, BluetoothToolId::VendorSummary,
};
constexpr uint8_t kBluetoothSnifferCount = sizeof(kBluetoothMenuTools) / sizeof(kBluetoothMenuTools[0]);
constexpr uint8_t kBluetoothVisibleRows = 8;
constexpr const char* kBluetoothAttackLabels[] = {
    "SOUR APPLE", "SWIFTPAIR SPAM", "SWIFTPAIR MSG",
    "ANDROID SPAM", "BLE BEACON SPAM", "BT SPAM ALL", "BLE SPOOFER",
};
constexpr const char* kBluetoothAttackDescriptions[] = {
    "ROTATES APPLE PROXIMITY POPUP FRAMES",
    "BROADCASTS MICROSOFT SWIFTPAIR POPUPS",
    "BROADCASTS A CUSTOM SWIFTPAIR MESSAGE",
    "BROADCASTS SAMSUNG QUICK-PAIR POPUPS",
    "ROTATES BLE BEACON ADVERTISEMENTS",
    "ROTATES ALL SUPPORTED BLE POPUPS",
    "REBROADCASTS A SELECTED BLE IDENTITY",
};

constexpr const char* kWifiSnifferDescriptions[] = {
    "CAPTURES CLIENT PROBE REQUESTS",
    "CAPTURES ACCESS-POINT BEACONS",
    "GRAPHS PASSIVE ENERGY BY WIFI CHANNEL",
    "CAPTURES OBSERVED DEAUTH FRAMES",
    "CAPTURES RAW 802.11 PACKETS TO PCAP",
    "CAPTURES EAPOL AND PMKID CANDIDATES",
    "LISTS OBSERVED ACCESS POINTS",
    "SUMMARIZES APS STATIONS AND EVENTS",
    "LISTS RAW PROMISCUOUS RX EVENTS",
    "LISTS OBSERVED CLIENT STATIONS",
    "TRACKS RSSI FOR THE SELECTED TARGET",
    "RECOVERS SSIDS FROM PROBE TRAFFIC",
    "SUMMARIZES OBSERVED WIFI SECURITY",
    "GROUPS OBSERVED DEVICES BY OUI VENDOR",
};

constexpr const char* kBluetoothSnifferDescriptions[] = {
    "SUMMARIZES PASSIVE BLE ADVERTISEMENTS",
    "MAPS NEARBY BLE DEVICES BY RSSI",
    "LISTS PASSIVE BLE ADVERTISEMENTS",
    "SHOWS THE LIVE ADVERTISEMENT STREAM",
    "TRACKS FIND MY TAGS AND LIVE DISTANCE",
    "FILTERS BLE DEVICES BY COMPANY ID",
    "GROUPS BLE DEVICES BY VENDOR",
};
constexpr uint8_t kBluetoothAttackCount =
    sizeof(kBluetoothAttackLabels) / sizeof(kBluetoothAttackLabels[0]);
constexpr uint8_t kBluetoothAttackVisibleRows = 6;

constexpr uint8_t kSubGhzHomeItemCount = 2;
constexpr const char* kSubGhzHomeLabels[kSubGhzHomeItemCount] = {
    "SNIFFERS / SDR", "TRANSMISSIONS"};
constexpr const char* kSubGhzHomeSubLabels[kSubGhzHomeItemCount] = {
    "5 DISTINCT RECEIVE-ONLY TOOLS", "JAM / REPLAY / SAVED FILES"};
constexpr uint8_t kSubGhzTransmissionCount = 3;
constexpr const char* kSubGhzTransmissionLabels[kSubGhzTransmissionCount] = {
    "JAMMER", "REPLAY", "SAVED FILES"};
constexpr const char* kSubGhzTransmissionSubLabels[kSubGhzTransmissionCount] = {
    "CC1101 CONTINUOUS JAMMING", "CC1101 CAPTURE & REPLAY",
    "LOAD SAVED .SUB FILES"};
constexpr uint8_t kSubGhzJammerSettingCount = 3;
constexpr uint8_t kSubGhzReplaySettingCount = 4;
constexpr uint8_t kSubGhzTransmitSettingCount = 3;
constexpr uint32_t kSubGhzUiFrequencies[] = {
    315000000UL, 390000000UL, 433920000UL,
    434420000UL, 868000000UL, 915000000UL};
constexpr uint8_t kSubGhzUiFrequencyCount =
    sizeof(kSubGhzUiFrequencies) / sizeof(kSubGhzUiFrequencies[0]);

uint32_t adjacentSubGhzUiFrequency(uint32_t current, bool next) {
  uint8_t nearest = 0;
  uint32_t nearestDistance = UINT32_MAX;
  for (uint8_t index = 0; index < kSubGhzUiFrequencyCount; ++index) {
    const uint32_t candidate = kSubGhzUiFrequencies[index];
    const uint32_t distance = candidate > current
        ? candidate - current : current - candidate;
    if (distance < nearestDistance) {
      nearest = index;
      nearestDistance = distance;
    }
  }
  const uint8_t target = next
      ? static_cast<uint8_t>((nearest + 1U) % kSubGhzUiFrequencyCount)
      : (nearest == 0U ? kSubGhzUiFrequencyCount - 1U
                       : static_cast<uint8_t>(nearest - 1U));
  return kSubGhzUiFrequencies[target];
}
constexpr SubGhzToolId kSubGhzMenuTools[] = {
    SubGhzToolId::FrequencyAnalyzer,
    SubGhzToolId::SignalHunter,
    SubGhzToolId::PulseScope,
    SubGhzToolId::BandSurvey,
    SubGhzToolId::OokMonitor,
};
constexpr uint8_t kSubGhzSnifferCount =
    sizeof(kSubGhzMenuTools) / sizeof(kSubGhzMenuTools[0]);
constexpr uint8_t kSubGhzVisibleRows = 5;
constexpr uint8_t kSubGhzWaterfallHistoryRows = 96;

constexpr uint8_t kGhz24HomeItemCount = 2;
constexpr const char* kGhz24HomeLabels[kGhz24HomeItemCount] = {
    "SNIFFERS / SURVEYS", "ATTACKS"};
constexpr const char* kGhz24HomeSubLabels[kGhz24HomeItemCount] = {
    "5 PASSIVE DUAL-RADIO TOOLS", "2 ACTIVE DUAL-RADIO TOOLS"};
constexpr const char* kGhz24AttackLabels[] = {
    "2.4GHZ JAMMER", "PROTOKILL",
};
constexpr const char* kGhz24AttackSubLabels[] = {
    "DUAL NRF24 CARRIER // 6 MODES", "MULTI-PROTOCOL CW // 7 MODES",
};
constexpr uint8_t kGhz24AttackCount =
    sizeof(kGhz24AttackLabels) / sizeof(kGhz24AttackLabels[0]);
constexpr Ghz24ToolId kGhz24MenuTools[] = {
    Ghz24ToolId::SpectrumAnalyzer, Ghz24ToolId::InterferenceDetector,
    Ghz24ToolId::ChannelOccupancy, Ghz24ToolId::BurstMonitor,
    Ghz24ToolId::QuietChannels,
};
constexpr uint8_t kGhz24SnifferCount =
    sizeof(kGhz24MenuTools) / sizeof(kGhz24MenuTools[0]);
constexpr uint8_t kGhz24VisibleRows = 5;
constexpr uint8_t kGhz24WaterfallHistoryRows = 112;

StatusLedProfile wifiToolLedProfile(WifiToolId tool) {
  switch (tool) {
    case WifiToolId::ProbeRequestSniff: return StatusLedProfile::WifiProbeSniffer;
    case WifiToolId::BeaconSniff: return StatusLedProfile::WifiBeaconSniffer;
    case WifiToolId::ChannelAnalyzer: return StatusLedProfile::WifiChannelAnalyzer;
    case WifiToolId::DeauthSniff: return StatusLedProfile::WifiDeauthSniffer;
    case WifiToolId::PacketSniffer: return StatusLedProfile::WifiPacketSniffer;
    case WifiToolId::EapolPmkidScan: return StatusLedProfile::WifiHandshakeSniffer;
    case WifiToolId::ScanAps: return StatusLedProfile::WifiApSurvey;
    case WifiToolId::ScanAll: return StatusLedProfile::WifiAllSurvey;
    case WifiToolId::RawSniff: return StatusLedProfile::WifiRawSniffer;
    case WifiToolId::ScanStations: return StatusLedProfile::WifiStationSniffer;
    case WifiToolId::SignalMonitor: return StatusLedProfile::WifiSignalTracker;
    case WifiToolId::HiddenSsidSniff: return StatusLedProfile::WifiHiddenSsid;
    case WifiToolId::SecuritySniff: return StatusLedProfile::WifiSecuritySurvey;
    case WifiToolId::VendorSummary: return StatusLedProfile::WifiVendorSurvey;
    default: return StatusLedProfile::WifiPassive;
  }
}

StatusLedProfile bluetoothToolLedProfile(BluetoothToolId tool) {
  switch (tool) {
    case BluetoothToolId::Analyzer: return StatusLedProfile::BluetoothAnalyzer;
    case BluetoothToolId::Radar: return StatusLedProfile::BluetoothRadar;
    case BluetoothToolId::Sniffer: return StatusLedProfile::BluetoothSniffer;
    case BluetoothToolId::AdvertisementMonitor: return StatusLedProfile::BluetoothAdvMonitor;
    case BluetoothToolId::AirTagMonitor: return StatusLedProfile::BluetoothAirTagMonitor;
    case BluetoothToolId::ManufacturerSniff: return StatusLedProfile::BluetoothManufacturer;
    case BluetoothToolId::VendorSummary: return StatusLedProfile::BluetoothVendor;
    default: return StatusLedProfile::BluetoothPassive;
  }
}

StatusLedProfile subGhzToolLedProfile(SubGhzToolId tool) {
  switch (tool) {
    case SubGhzToolId::FrequencyAnalyzer: return StatusLedProfile::SubGhzFrequencyAnalyzer;
    case SubGhzToolId::SignalHunter: return StatusLedProfile::SubGhzSignalHunter;
    case SubGhzToolId::PulseScope: return StatusLedProfile::SubGhzPulseScope;
    case SubGhzToolId::BandSurvey: return StatusLedProfile::SubGhzBandSurvey;
    case SubGhzToolId::OokMonitor: return StatusLedProfile::SubGhzRawMonitor;
  }
  return StatusLedProfile::SubGhzPassive;
}

StatusLedProfile ghz24ToolLedProfile(Ghz24ToolId tool) {
  switch (tool) {
    case Ghz24ToolId::SpectrumAnalyzer: return StatusLedProfile::Ghz24SpectrumAnalyzer;
    case Ghz24ToolId::InterferenceDetector: return StatusLedProfile::Ghz24Interference;
    case Ghz24ToolId::ChannelOccupancy: return StatusLedProfile::Ghz24Occupancy;
    case Ghz24ToolId::BurstMonitor: return StatusLedProfile::Ghz24BurstMonitor;
    case Ghz24ToolId::QuietChannels: return StatusLedProfile::Ghz24QuietChannels;
  }
  return StatusLedProfile::Ghz24Passive;
}

constexpr const char* kToolLabels[] = {"GPS", "FIND MY", "IR", "RUBBER DUCKY"};
constexpr const char* kToolSubLabels[] = {
    "LIVE GNSS TELEMETRY",
    "OWNER KEY BLE TRACKER",
    "LEARN // ANALYZE // REPLAY",
    "USB // BLE HID PAYLOADS",
};
constexpr uint8_t kToolCount = sizeof(kToolLabels) / sizeof(kToolLabels[0]);

constexpr uint8_t kGpsHomeItemCount = 3;
constexpr const char* kGpsHomeLabels[kGpsHomeItemCount] = {
    "LIVE POSITION",
    "SATELLITE RADAR",
    "WARDRIVING",
};
constexpr const char* kGpsHomeSubLabels[kGpsHomeItemCount] = {
    "LAT // LON // SPEED",
    "SKY PLOT // SNR // PRN",
    "WIGLE WIFI // BLE // BOTH",
};
constexpr uint8_t kGpsSettingCount = 6;
constexpr uint8_t kGpsSettingVisible = 8;
constexpr uint8_t kGpsSetTimeIndex = 3;
constexpr uint8_t kGpsSyncNowIndex = 4;
constexpr uint8_t kGpsDiagnosticsIndex = 5;
constexpr const char* kGpsSettingLabels[kGpsSettingCount] = {
    "STATUS CLOCK", "TIME ZONE", "TIME FORMAT", "SET TIME", "SYNC TIME NOW", "DIAGNOSTICS"};
constexpr uint8_t kGpsWardriveItemCount = 3;
constexpr const char* kGpsWardriveLabels[kGpsWardriveItemCount] = {
    "CAPTURE MODE",
    "CSV FILE MODE",
    "SESSION",
};

constexpr uint8_t kRubberDuckyHomeItemCount = 2;
constexpr const char* kRubberDuckyHomeLabels[kRubberDuckyHomeItemCount] = {
    "BLE HID", "USB HID"};
constexpr const char* kRubberDuckyHomeSubLabels[kRubberDuckyHomeItemCount] = {
    "WIRELESS KEYBOARD EMULATION", "WIRED KEYBOARD EMULATION"};
constexpr uint8_t kRubberDuckyPayloadVisibleRows = 6;

bool rubberDuckyEntryIsPayload(const FileManagerEntry& entry) {
  if (entry.isDirectory || entry.name[0] == '\0') return false;
  const size_t length = std::strlen(entry.name);
  return (length >= 5U && strcasecmp(entry.name + length - 5U, ".duck") == 0) ||
         (length >= 4U && strcasecmp(entry.name + length - 4U, ".txt") == 0) ||
         (length >= 3U && strcasecmp(entry.name + length - 3U, ".ds") == 0);
}

uint8_t rubberDuckyPayloadCount(const FileManagerSnapshot& snapshot) {
  uint8_t count = 0;
  for (uint8_t index = 0; index < snapshot.entryCount; ++index) {
    if (rubberDuckyEntryIsPayload(snapshot.entries[index])) ++count;
  }
  return count;
}

int16_t rubberDuckyPayloadOrdinal(const FileManagerSnapshot& snapshot,
                                  uint8_t rawIndex) {
  int16_t ordinal = 0;
  for (uint8_t index = 0; index < snapshot.entryCount; ++index) {
    if (!rubberDuckyEntryIsPayload(snapshot.entries[index])) continue;
    if (index == rawIndex) return ordinal;
    ++ordinal;
  }
  return -1;
}

bool rubberDuckyFindAdjacentPayload(const FileManagerSnapshot& snapshot,
                                    uint8_t currentRawIndex,
                                    int8_t direction,
                                    uint8_t& nextRawIndex) {
  if (rubberDuckyPayloadCount(snapshot) == 0U) return false;

  if (direction > 0) {
    for (uint8_t index = static_cast<uint8_t>(currentRawIndex + 1U);
         index < snapshot.entryCount; ++index) {
      if (rubberDuckyEntryIsPayload(snapshot.entries[index])) {
        nextRawIndex = index;
        return true;
      }
    }
    for (uint8_t index = 0; index < snapshot.entryCount; ++index) {
      if (rubberDuckyEntryIsPayload(snapshot.entries[index])) {
        nextRawIndex = index;
        return true;
      }
    }
  } else {
    for (int16_t index = static_cast<int16_t>(currentRawIndex) - 1;
         index >= 0; --index) {
      if (rubberDuckyEntryIsPayload(snapshot.entries[index])) {
        nextRawIndex = static_cast<uint8_t>(index);
        return true;
      }
    }
    for (int16_t index = static_cast<int16_t>(snapshot.entryCount) - 1;
         index >= 0; --index) {
      if (rubberDuckyEntryIsPayload(snapshot.entries[index])) {
        nextRawIndex = static_cast<uint8_t>(index);
        return true;
      }
    }
  }
  return false;
}

constexpr const char* kIrActionLabels[] = {
    "IR REMOTE", "IR ANALYZER", "SAVED REMOTES", "SIGNAL GENERATOR",
    "IR JAMMER"};
constexpr uint8_t kIrActionCount =
    sizeof(kIrActionLabels) / sizeof(kIrActionLabels[0]);
constexpr uint8_t kIrRawRowsPerPage = 12;

constexpr uint8_t kFindMyLabActionCount = 5;
constexpr const char* kFindMyLabActionLabels[kFindMyLabActionCount] = {
    "ACCESSORY", "BROADCAST", "INTERVAL", "TX POWER", "RELOAD KEYS"};

constexpr uint32_t kScreenSaverTimeoutSeconds[] = {30, 60, 120, 300, 600};
constexpr const char* kScreenSaverTimeoutLabels[] = {
    "30 SEC", "1 MIN", "2 MIN", "5 MIN", "10 MIN"};
constexpr const char* kScreenSaverStyleLabels[] = {
    "TERMINAL", "ASCII SKULL", "COLOR MOIRE", "SIGNAL", "BLANK",
    "3D CUBE", "3D SHAPES", "POLICE DRONE", "MATRIX GREEN",
    "MATRIX WHITE", "PIXEL DRIFT", "RADAR SWEEP", "STARFIELD", "IMPORTED"};
constexpr uint8_t kScreenSaverTimeoutCount =
    sizeof(kScreenSaverTimeoutSeconds) / sizeof(kScreenSaverTimeoutSeconds[0]);
constexpr uint8_t kScreenSaverStyleCount =
    sizeof(kScreenSaverStyleLabels) / sizeof(kScreenSaverStyleLabels[0]);

// Native 5x7 uppercase display font. Each row uses its low five bits.
struct Glyph {
  char character;
  uint8_t rows[7];
};

constexpr Glyph kGlyphs[] = {
    {'A',{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}}, {'B',{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}},
    {'C',{0x0F,0x10,0x10,0x10,0x10,0x10,0x0F}}, {'D',{0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}},
    {'E',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}}, {'F',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}},
    {'G',{0x0F,0x10,0x10,0x17,0x11,0x11,0x0E}}, {'H',{0x11,0x11,0x11,0x1F,0x11,0x11,0x11}},
    {'I',{0x1F,0x04,0x04,0x04,0x04,0x04,0x1F}}, {'J',{0x07,0x02,0x02,0x02,0x12,0x12,0x0C}},
    {'K',{0x11,0x12,0x14,0x18,0x14,0x12,0x11}}, {'L',{0x10,0x10,0x10,0x10,0x10,0x10,0x1F}},
    {'M',{0x11,0x1B,0x15,0x15,0x11,0x11,0x11}}, {'N',{0x11,0x19,0x15,0x13,0x11,0x11,0x11}},
    {'O',{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}}, {'P',{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
    {'Q',{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}}, {'R',{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}},
    {'S',{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}}, {'T',{0x1F,0x04,0x04,0x04,0x04,0x04,0x04}},
    {'U',{0x11,0x11,0x11,0x11,0x11,0x11,0x0E}}, {'V',{0x11,0x11,0x11,0x11,0x11,0x0A,0x04}},
    {'W',{0x11,0x11,0x11,0x15,0x15,0x1B,0x11}}, {'X',{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}},
    {'Y',{0x11,0x11,0x0A,0x04,0x04,0x04,0x04}}, {'Z',{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}},
    {'0',{0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}}, {'1',{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
    {'2',{0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}}, {'3',{0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}},
    {'4',{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}}, {'5',{0x1F,0x10,0x10,0x1E,0x01,0x01,0x1E}},
    {'6',{0x0E,0x10,0x10,0x1E,0x11,0x11,0x0E}}, {'7',{0x1F,0x01,0x02,0x04,0x08,0x08,0x08}},
    {'8',{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}}, {'9',{0x0E,0x11,0x11,0x0F,0x01,0x01,0x0E}},
    {'-',{0x00,0x00,0x00,0x1F,0x00,0x00,0x00}}, {'.',{0x00,0x00,0x00,0x00,0x00,0x06,0x06}},
    {'/',{0x01,0x02,0x04,0x08,0x10,0x00,0x00}}, {':',{0x00,0x04,0x04,0x00,0x04,0x04,0x00}},
    {'%',{0x19,0x1A,0x04,0x08,0x16,0x06,0x00}}, {'_',{0x00,0x00,0x00,0x00,0x00,0x00,0x1F}},
    {'?',{0x0E,0x11,0x01,0x02,0x04,0x00,0x04}}, {'+',{0x00,0x04,0x04,0x1F,0x04,0x04,0x00}},
    {'>',{0x10,0x08,0x04,0x02,0x04,0x08,0x10}}, {'<',{0x01,0x02,0x04,0x08,0x04,0x02,0x01}},
    {'=',{0x00,0x1F,0x00,0x1F,0x00,0x00,0x00}}, {' ',{0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
};

const uint8_t* glyphRows(char character) {
  if (character >= 'a' && character <= 'z') {
    character = static_cast<char>(character - 'a' + 'A');
  }
  for (const Glyph& glyph : kGlyphs) {
    if (glyph.character == character) {
      return glyph.rows;
    }
  }
  return kGlyphs[sizeof(kGlyphs) / sizeof(kGlyphs[0]) - 1].rows;
}

uint16_t moireColorWheel(uint8_t position) {
  // Smooth RGB565 color wheel adapted for the persistent line-based saver.
  position = static_cast<uint8_t>(255U - position);
  if (position < 85U) {
    return RGB565(static_cast<uint8_t>(255U - position * 3U), 0,
                  static_cast<uint8_t>(position * 3U));
  }
  if (position < 170U) {
    position = static_cast<uint8_t>(position - 85U);
    return RGB565(0, static_cast<uint8_t>(position * 3U),
                  static_cast<uint8_t>(255U - position * 3U));
  }
  position = static_cast<uint8_t>(position - 170U);
  return RGB565(static_cast<uint8_t>(position * 3U),
                static_cast<uint8_t>(255U - position * 3U), 0);
}

struct SaverVec3 {
  float x;
  float y;
  float z;
};

struct SaverEdge {
  uint8_t a;
  uint8_t b;
};

constexpr int16_t kSaverSceneX = 8;
constexpr int16_t kSaverSceneY = 40;
constexpr int16_t kSaverSceneWidth = 224;
constexpr int16_t kSaverSceneHeight = 244;
constexpr size_t kSaverScenePixels =
    static_cast<size_t>(kSaverSceneWidth) * static_cast<size_t>(kSaverSceneHeight);

// Every morph target uses the same eight logical vertices. Keeping one stable
// vertex set allows the shape to transform continuously instead of cutting
// between separate models.
constexpr SaverVec3 kMorphTargets[3][8] = {
    { // Cube
      {-1.0f,-1.0f,-1.0f},{ 1.0f,-1.0f,-1.0f},
      { 1.0f,-1.0f, 1.0f},{-1.0f,-1.0f, 1.0f},
      {-1.0f, 1.0f,-1.0f},{ 1.0f, 1.0f,-1.0f},
      { 1.0f, 1.0f, 1.0f},{-1.0f, 1.0f, 1.0f},
    },
    { // Pyramid: the upper four vertices collapse into one apex.
      {-1.18f,-1.05f,-1.18f},{ 1.18f,-1.05f,-1.18f},
      { 1.18f,-1.05f, 1.18f},{-1.18f,-1.05f, 1.18f},
      { 0.0f, 1.48f, 0.0f},{ 0.0f, 1.48f, 0.0f},
      { 0.0f, 1.48f, 0.0f},{ 0.0f, 1.48f, 0.0f},
    },
    { // Octahedron: paired logical vertices share the top and bottom poles.
      {-1.36f,0.0f,0.0f},{0.0f,0.0f, 1.36f},
      { 1.36f,0.0f,0.0f},{0.0f,0.0f,-1.36f},
      {0.0f, 1.42f,0.0f},{0.0f, 1.42f,0.0f},
      {0.0f,-1.42f,0.0f},{0.0f,-1.42f,0.0f},
    },
};

// Union topology. Edge brightness is interpolated between per-shape weights,
// so edges fade out and new edges fade in while the vertices are moving.
constexpr SaverEdge kMorphEdges[] = {
    {0,1},{1,2},{2,3},{3,0},
    {4,5},{5,6},{6,7},{7,4},
    {0,4},{1,5},{2,6},{3,7},
    {1,4},{2,5},{3,5},{0,6},{1,6},{2,7},
};

constexpr uint8_t kMorphEdgeWeights[3][sizeof(kMorphEdges) / sizeof(kMorphEdges[0])] = {
    // Cube
    {255,255,255,255, 255,255,255,255, 255,255,255,255, 0,0,0,0,0,0},
    // Pyramid
    {255,255,255,255, 0,0,0,0, 255,255,255,255, 0,0,0,0,0,0},
    // Octahedron
    {255,255,255,255, 0,0,0,0, 255,0,0,255, 255,255,255,255,255,255},
};

constexpr const char* kMorphShapeNames[] = {"CUBE", "PYRAMID", "OCTAHEDRON"};

float smoothMorph(float value) {
  if (value <= 0.0f) return 0.0f;
  if (value >= 1.0f) return 1.0f;
  return value * value * (3.0f - 2.0f * value);
}

float lerpFloat(float from, float to, float amount) {
  return from + (to - from) * amount;
}

void itemBounds(uint8_t index, int16_t& x, int16_t& y, int16_t& width, int16_t& height) {
  if (index < 6) {
    x = (index & 1U) ? kCardRightX : kCardLeftX;
    y = kRowY[index / 2U];
    width = kCardWidth;
    height = kCardHeight;
    return;
  }
  x = kSettingsX;
  y = kSettingsY;
  width = kSettingsWidth;
  height = kSettingsHeight;
}

}  // namespace

MainMenu::MainMenu(Arduino_GFX& display) : display_(display) {}

void MainMenu::playBootSequence(const BootDiagnostics& diagnostics) {
  display_.fillScreen(kBlack);
  presentFull();
  display_.setTextWrap(false);
  display_.setTextSize(1);

  auto typeText = [&](const char* text,
                      uint16_t color,
                      uint16_t characterDelayMs) {
    display_.setTextColor(color);
    for (size_t index = 0; text[index] != '\0'; ++index) {
      const int16_t characterX = display_.getCursorX();
      const int16_t characterY = display_.getCursorY();
      display_.print(text[index]);
      presentRegion(characterX, characterY, 7, 9);
      delay(characterDelayMs);
    }
  };

  auto typeLine = [&](int16_t x,
                      int16_t y,
                      const char* text,
                      uint16_t color,
                      uint16_t characterDelayMs,
                      uint16_t lineDelayMs) {
    display_.setCursor(x, y);
    typeText(text, color, characterDelayMs);
    delay(lineDelayMs);
  };

  auto typeStatusLine = [&](int16_t y,
                            const char* prefix,
                            bool success,
                            const char* successText = "SUCCESS",
                            const char* failureText = "FAILED") {
    display_.setCursor(8, y);
    typeText(prefix, kWhite, 3);
    typeText(success ? successText : failureText, success ? kWhite : kSoft, 5);
    delay(52);
  };

  auto typeProbedStatusLine = [&](int16_t y,
                                  const char* prefix,
                                  BootProbe probe,
                                  const char* successText = "SUCCESS",
                                  const char* failureText = "FAILED") {
    display_.setCursor(8, y);
    typeText(prefix, kWhite, 3);

    // Leave the prefix visible while the real peripheral check runs. This
    // creates an authentic POST pause rather than showing invented results.
    const bool success = probe != nullptr && probe();
    typeText(success ? successText : failureText, success ? kWhite : kSoft, 5);
    delay(58);
    return success;
  };

  typeLine(8, 8,  "SKULLBREAKER SYSTEM BIOS 2.1", kWhite, 5, 65);
  typeLine(8, 21, "COPYRIGHT (C) ARXHSZ",          kSoft,  4, 72);
  typeLine(8, 36, "--------------------------------", kDim, 2, 62);

  // Radio checks are intentionally forced to SUCCESS during the current
  // UI-only phase because the four external radios are not connected yet.
  // The BootDiagnostics fields are ready to accept real hardware probes later.
  typeStatusLine(54,  "RADIO 1 / NRF-A ........ ", diagnostics.radio1Ok);
  typeStatusLine(70,  "RADIO 2 / NRF-B ........ ", diagnostics.radio2Ok);
  typeStatusLine(86,  "RADIO 3 / CC-A ......... ", diagnostics.radio3Ok);
  typeStatusLine(102, "RADIO 4 / CC-B ......... ", diagnostics.radio4Ok);

  const bool gpsOk = typeProbedStatusLine(
      118, "GPS / UART .............. ", diagnostics.gpsProbe);

  // Show the SD state while the fast boot probe is actually running. A failed
  // quick attempt is non-fatal and is reported as DEFERRED because the Storage
  // page retains the complete multi-attempt mount sequence.
  display_.setCursor(8, 134);
  typeText("SD / SPI ................ ", kWhite, 3);
  const int16_t sdStateX = display_.getCursorX();
  typeText("MOUNTING", kSoft, 4);
  delay(35);
  const bool sdMountedDuringBoot =
      diagnostics.sdProbe != nullptr && diagnostics.sdProbe();
  display_.fillRect(sdStateX, 134, 68, 10, kBlack);
  presentRegion(sdStateX, 134, 68, 10);
  display_.setCursor(sdStateX, 134);
  typeText(sdMountedDuringBoot ? "MOUNTED" : "DEFERRED",
           sdMountedDuringBoot ? kWhite : kSoft, 5);
  delay(58);
  const bool sdOk = true;

  typeStatusLine(
      150,
      "SYSTEM CHECK ............ ",
      diagnostics.radio1Ok && diagnostics.radio2Ok &&
          diagnostics.radio3Ok && diagnostics.radio4Ok && gpsOk && sdOk,
      "READY",
      "DEGRADED");

  typeLine(8, 174, "> EXECUTE SKULL_UI.BIN", kWhite, 6, 74);

  constexpr int16_t cursorX = 8;
  constexpr int16_t cursorY = 190;
  for (uint8_t blink = 0; blink < 3; ++blink) {
    display_.fillRect(cursorX, cursorY, 6, 8, kWhite);
    presentRegion(cursorX, cursorY, 6, 8);
    delay(95);
    display_.fillRect(cursorX, cursorY, 6, 8, kBlack);
    presentRegion(cursorX, cursorY, 6, 8);
    delay(75);
  }

  // CRT-style scan wipe into the branded loader.
  for (int16_t y = 0; y < 320; y += 4) {
    if (y >= 4) {
      display_.fillRect(0, y - 4, 240, 6, kBlack);
    }
    display_.fillRect(0, y, 240, 2, kWhite);
    presentRegion(0, y >= 4 ? y - 4 : y, 240, y >= 4 ? 10 : 2);
    delay(2);
  }
  display_.fillScreen(kBlack);
  presentFull();

  drawCenteredTechText(120, 82, "SKULL BREAKER V2", kWhite, 2, 2);
  drawCenteredTechText(120, 111, "BY ARXHSZ", kSoft, 1, 1);
  display_.drawFastHLine(58, 135, 124, kStatusLine);

  constexpr int16_t barX = 22;
  constexpr int16_t barY = 151;
  constexpr int16_t barWidth = 196;
  constexpr int16_t barHeight = 18;
  constexpr int16_t innerX = barX + 4;
  constexpr int16_t innerY = barY + 4;
  constexpr int16_t innerWidth = barWidth - 8;
  constexpr int16_t innerHeight = barHeight - 8;

  display_.fillRoundRect(barX, barY, barWidth, barHeight, 4, kPanel);
  display_.drawRoundRect(barX, barY, barWidth, barHeight, 4, kBorderSelected);
  display_.drawRoundRect(barX + 1, barY + 1, barWidth - 2, barHeight - 2, 3, kBorder);
  presentFull();

  const char* currentStage = nullptr;
  for (int16_t fillWidth = 0; fillWidth <= innerWidth; ++fillWidth) {
    const uint8_t percent = static_cast<uint8_t>((fillWidth * 100) / innerWidth);
    const char* nextStage = percent < 26
        ? "BOOTSTRAP"
        : (percent < 56
            ? "UI CORE"
            : (percent < 86 ? "MODULE INDEX" : "FINALIZING"));

    if (nextStage != currentStage) {
      currentStage = nextStage;
      display_.fillRect(0, 181, 240, 12, kBlack);
      drawCenteredTechText(120, 182, currentStage, kSoft, 1, 1);
      presentRegion(0, 181, 240, 12);
    }

    if (fillWidth > 0) {
      display_.drawFastVLine(innerX + fillWidth - 1, innerY, innerHeight, kWhite);
      presentRegion(innerX + fillWidth - 1, innerY, 1, innerHeight);
    }

    delay(7);
  }

  display_.fillRect(0, 181, 240, 12, kBlack);
  drawCenteredTechText(120, 182, "READY", kWhite, 1, 1);
  presentRegion(0, 181, 240, 12);
  delay(260);

  for (int16_t y = 318; y >= 0; y -= 4) {
    display_.fillRect(0, y, 240, 2, kWhite);
    if (y + 4 < 320) {
      display_.fillRect(0, y + 4, 240, 6, kBlack);
    }
    presentRegion(0, y, 240, y + 10 <= 320 ? 10 : 320 - y);
    delay(1);
  }
  display_.fillScreen(kBlack);
  presentFull();
}

void MainMenu::setStorageProvider(StorageProvider provider) {
  storageProvider_ = provider;
}

void MainMenu::setFileManagerProvider(FileManagerProvider provider) {
  fileManagerProvider_ = provider;
}

void MainMenu::setWifiProvider(WifiProvider provider) {
  wifiProvider_ = provider;
}

void MainMenu::setBluetoothProvider(BluetoothProvider provider) {
  bluetoothProvider_ = provider;
}

void MainMenu::setSubGhzProvider(SubGhzProvider provider) {
  subGhzProvider_ = provider;
}

void MainMenu::setGhz24Provider(Ghz24Provider provider) {
  ghz24Provider_ = provider;
}

void MainMenu::setJammerProvider(JammerProvider provider) {
  jammerProvider_ = provider;
}

void MainMenu::setProtoKillProvider(ProtoKillProvider provider) {
  protoKillProvider_ = provider;
}

void MainMenu::setSubGhzJammerProvider(cc1101jammer::JammerProvider provider) {
  subGhzJammerProvider_ = provider;
}

void MainMenu::setSubGhzReplayProvider(cc1101replay::ReplayProvider provider) {
  subGhzReplayProvider_ = provider;
}

void MainMenu::setSubGhzTransmitProvider(cc1101transmit::TransmitProvider provider) {
  subGhzTransmitProvider_ = provider;
}

void MainMenu::setFindMyLabProvider(FindMyLabProvider provider) {
  findMyLabProvider_ = provider;
}

void MainMenu::setIrProvider(IrProvider provider) {
  irProvider_ = provider;
}

void MainMenu::setRubberDuckyProvider(RubberDuckyProvider provider) {
  rubberDuckyProvider_ = provider;
}

void MainMenu::setSdMounted(bool mounted) {
  const bool changed = sdMounted_ != mounted;
  sdMounted_ = mounted;
  storage_.sdMounted = mounted;
  fileManager_.sdMounted = mounted;
  if (!mounted && (screen_ == Screen::FileManager || screen_ == Screen::FileViewer ||
                   screen_ == Screen::FileActions || screen_ == Screen::FileRenameKeyboard ||
                   screen_ == Screen::FileDeleteConfirm)) {
    screen_ = Screen::FileManager;
    fileManager_.entryCount = 0;
    std::snprintf(fileManager_.message, sizeof(fileManager_.message), "%s", "SD CARD REMOVED");
    drawFileManagerScreen();
    return;
  }
  if (changed && screen_ != Screen::ScreenSaverActive) {
    drawStatusBar();
    presentRegion(0, 0, 240, 20);

    // Refresh SD-dependent views immediately. The icon changes globally;
    // these redraws also update each app's local empty/offline state.
    if (screen_ == Screen::FindMyLab) {
      refreshFindMyLabSnapshot(FindMyLabCommand::Snapshot);
      lastFindMyLabDrawVersion_ = findMyLabSnapshot_.stateVersion;
      drawFindMyLabBody();
    } else if (screen_ == Screen::RubberDuckyPayloads) {
      drawRubberDuckyPayloadsScreen();
    } else if (screen_ == Screen::Storage) {
      refreshStorageSnapshot(StorageCommand::Snapshot);
      drawStorageScreen();
    }
  }
}

void MainMenu::setBacklightHandler(BacklightHandler handler) {
  backlightHandler_ = handler;
}

void MainMenu::setSoundHandler(SoundHandler handler) {
  soundHandler_ = handler;
}

void MainMenu::setLedHandler(LedHandler handler) {
  ledHandler_ = handler;
}

void MainMenu::setFramePresenter(FramePresenter presenter) {
  framePresenter_ = presenter;
}

void MainMenu::setTransitionHandlers(TransitionCapture capture, TransitionPresenter presenter) {
  transitionCapture_ = capture;
  transitionPresenter_ = presenter;
}

void MainMenu::beginAtomicRender() {
  if (atomicRenderDepth_ < 255U) ++atomicRenderDepth_;
}

void MainMenu::endAtomicRender() {
  if (atomicRenderDepth_ == 0U) return;
  --atomicRenderDepth_;
  if (atomicRenderDepth_ == 0U) presentFull();
}

void MainMenu::presentFull() {
  if (atomicRenderDepth_ != 0U || presentationSuppressed_) return;
  if (framePresenter_ != nullptr) {
    framePresenter_(0, 0, display_.width(), display_.height());
  } else {
    display_.flush();
  }
}

void MainMenu::presentRegion(int16_t x, int16_t y, int16_t width, int16_t height) {
  if (atomicRenderDepth_ != 0U || presentationSuppressed_ || width <= 0 || height <= 0) return;
  if (framePresenter_ != nullptr) {
    framePresenter_(x, y, width, height);
  } else {
    display_.flush();
  }
}


void MainMenu::drawHourglassLoadingFrame(uint8_t sandPhase) {
  // Small, thin, Watch Dogs-style pixel hourglass. The frame stays fixed;
  // only the sand moves. Overall footprint is 29 x 43 pixels.
  constexpr int16_t kCenterX = 120;
  constexpr int16_t kCenterY = 160;
  constexpr int16_t kGridW = 29;
  constexpr int16_t kGridH = 43;
  constexpr int16_t kOriginX = kCenterX - kGridW / 2;
  constexpr int16_t kOriginY = kCenterY - kGridH / 2;
  constexpr int16_t kMidX = kGridW / 2;

  display_.fillScreen(kBlack);

  auto pixel = [&](int16_t x, int16_t y, uint16_t color) {
    display_.drawPixel(static_cast<int16_t>(kOriginX + x),
                       static_cast<int16_t>(kOriginY + y), color);
  };

  auto edgeInset = [](int16_t y) -> int16_t {
    const int16_t mirrored = y <= 21 ? y : static_cast<int16_t>(42 - y);
    if (mirrored <= 5) return 4;
    if (mirrored <= 8) return 5;
    if (mirrored <= 11) return 7;
    if (mirrored <= 14) return 9;
    if (mirrored <= 17) return 11;
    if (mirrored <= 19) return 12;
    return 13;
  };

  // Single-pixel caps and shoulders keep the icon narrow and technical.
  for (int16_t x = 2; x <= 26; ++x) {
    pixel(x, 1, kWhite);
    pixel(x, 41, kWhite);
  }
  pixel(1, 2, kWhite);
  pixel(27, 2, kWhite);
  pixel(1, 40, kWhite);
  pixel(27, 40, kWhite);

  // Thin stepped glass outline.
  for (int16_t y = 3; y <= 39; ++y) {
    const int16_t left = edgeInset(y);
    const int16_t right = static_cast<int16_t>((kGridW - 1) - left);
    pixel(left, y, kWhite);
    pixel(right, y, kWhite);
  }

  const uint8_t phase = static_cast<uint8_t>(sandPhase % 10U);

  auto fillInteriorRow = [&](int16_t y, uint16_t color) {
    const int16_t left = static_cast<int16_t>(edgeInset(y) + 2);
    const int16_t right = static_cast<int16_t>((kGridW - 1) - edgeInset(y) - 2);
    for (int16_t x = left; x <= right; ++x) pixel(x, y, color);
  };

  // Upper pile drains downward. The visible surface moves toward the neck.
  const int16_t upperSurface = static_cast<int16_t>(6 + phase);
  for (int16_t y = upperSurface; y <= 18; ++y) {
    if (((y + phase) & 1) == 0 || y >= 16) fillInteriorRow(y, kSoft);
  }

  // Lower pile grows upward.
  const int16_t lowerSurface = static_cast<int16_t>(37 - phase);
  for (int16_t y = lowerSurface; y <= 38; ++y) {
    if (((y + phase) & 1) == 0 || y >= 36) fillInteriorRow(y, kSoft);
  }

  // One-pixel falling stream with a small alternating gap for motion.
  pixel(kMidX, 20, kSoft);
  if ((phase & 1U) == 0U) pixel(kMidX, 21, kSoft);
  pixel(kMidX, 22, kSoft);
  if ((phase & 1U) != 0U) pixel(kMidX, 23, kSoft);
  pixel(kMidX, 24, kSoft);

  presentFull();
}

void MainMenu::launchTaskEntry(void* context) {
  MainMenu* menu = static_cast<MainMenu*>(context);
  if (menu == nullptr) {
    vTaskDelete(nullptr);
    return;
  }

  const LaunchJob job = menu->launchJob_;
  const uint8_t argument = menu->launchArgument_;
  const bool succeeded = menu->performLaunchJob(job, argument);
  if (menu->launchCancelRequested_) {
    menu->cleanupCancelledLaunch(job, argument);
    menu->launchCleanupDone_ = true;
  }
  menu->launchSucceeded_ = succeeded;
  menu->launchFinished_ = true;
  menu->launchTaskHandle_ = nullptr;
  vTaskDelete(nullptr);
}

void MainMenu::markBluetoothAttackHandoff(uint32_t settleMs) {
  bluetoothAttackHandoffPending_ = true;
  bluetoothHandoffReadyAt_ = millis() + settleMs;
}

bool MainMenu::waitForBluetoothHandoff(uint32_t durationMs) {
  const uint32_t deadline = millis() + durationMs;
  while (static_cast<int32_t>(deadline - millis()) > 0) {
    if (launchCancelRequested_) return false;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  return !launchCancelRequested_;
}

bool MainMenu::prepareBluetoothPassiveHandoff() {
  const bool attackStillRunning = isBLEAttackRunning();
  if (!bluetoothAttackHandoffPending_ && !attackStillRunning) return true;

  Serial.printf("[BLE-UI] Passive handoff requested // attack=%s // pending=%s\n",
                attackStillRunning ? "ACTIVE" : "IDLE",
                bluetoothAttackHandoffPending_ ? "YES" : "NO");

  // Stop the attack worker first and wait for RadioManager's owner
  // acknowledgement before touching the controller lifecycle.
  shutdownBLEAttacks();

  const uint32_t stopDeadline = millis() + 1800U;
  while (isBLEAttackRunning() &&
         static_cast<int32_t>(stopDeadline - millis()) > 0) {
    if (launchCancelRequested_) return false;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  if (isBLEAttackRunning()) {
    Serial.println("[BLE-UI] Passive handoff failed // attack worker did not stop");
    return false;
  }

  // Release any passive scanner object left by a previous screen, then perform
  // a verified controller-level OFF -> IDLE -> ON cycle. Attack payloads,
  // timing, MAC generation and advertising loops are not modified.
  if (bluetoothProvider_ != nullptr) {
    bluetoothProvider_(BluetoothCommand::Shutdown, bluetoothSnapshot_.tool,
                       bluetoothSnapshot_.manufacturerFilter, bluetoothSnapshot_);
  }
  if (launchCancelRequested_) return false;

  Serial.println("[BLE-UI] Cold restart requested // controller OFF -> ON");
  if (!skull::radio::coldRestartBleForPassiveScan(350U)) {
    Serial.println("[BLE-UI] Cold restart failed // scanner launch blocked");
    markBluetoothAttackHandoff(500U);
    return false;
  }
  if (launchCancelRequested_) {
    skull::radio::releaseBle();
    return false;
  }

  bluetoothHandoffReadyAt_ = 0;
  Serial.println("[BLE-UI] Cold restart complete // passive scanner allowed");
  return true;
}

bool MainMenu::startLaunchJob(LaunchJob job, uint8_t argument, const char* label) {
  if (launchActive_ || job == LaunchJob::None) return false;

  launchJob_ = job;
  launchArgument_ = argument;
  launchFinished_ = false;
  launchSucceeded_ = false;
  launchCancelRequested_ = false;
  launchCleanupDone_ = false;
  launchHourglassVisible_ = false;
  launchForceHourglass_ =
      job == LaunchJob::IrAnalyzer ||
      job == LaunchJob::IrSavedRemotes ||
      job == LaunchJob::IrSignalGenerator ||
      job == LaunchJob::IrNoiseGenerator ||
      job == LaunchJob::IrClose;
  launchCancelScreenRestored_ = false;
  launchHourglassFrame_ = 0;
  launchStartedAt_ = millis();
  launchLastFrameAt_ = launchStartedAt_;
  launchMinimumVisibleUntil_ = launchForceHourglass_
      ? launchStartedAt_ + kAppLoaderMinimumVisibleMs : launchStartedAt_;
  std::snprintf(launchLabel_, sizeof(launchLabel_), "%s",
                label != nullptr ? label : "APP");
  launchActive_ = true;

  if (launchForceHourglass_) {
    launchHourglassVisible_ = true;
    drawHourglassLoadingFrame(launchHourglassFrame_);
    Serial.printf("[UI] Hourglass shown immediately // %s // IR transition\n",
                  launchLabel_);
  }

  const BaseType_t created = xTaskCreatePinnedToCore(
      MainMenu::launchTaskEntry,
      "ui-app-launch",
      8192,
      this,
      1,
      &launchTaskHandle_,
      0);
  if (created != pdPASS) {
    Serial.printf("[UI] Async launch task unavailable for %s; using synchronous fallback\n",
                  launchLabel_);
    launchSucceeded_ = performLaunchJob(job, argument);
    launchFinished_ = true;
    while (launchForceHourglass_ &&
           static_cast<int32_t>(launchMinimumVisibleUntil_ - millis()) > 0) {
      if (millis() - launchLastFrameAt_ >= kAppLoaderFrameDurationMs) {
        launchLastFrameAt_ = millis();
        launchHourglassFrame_ = static_cast<uint8_t>((launchHourglassFrame_ + 1U) % 10U);
        drawHourglassLoadingFrame(launchHourglassFrame_);
      }
      delay(1);
    }
    finishLaunchJob();
    return launchSucceeded_;
  }

  Serial.printf("[UI] App launch started // %s // loader=%s\n",
                launchLabel_, launchForceHourglass_ ? "IMMEDIATE" : "THRESHOLD 200 MS");
  return true;
}

bool MainMenu::performLaunchJob(LaunchJob job, uint8_t argument) {
  switch (job) {
    case LaunchJob::WifiTool: {
      const uint8_t index = std::min<uint8_t>(argument, kWifiSnifferCount - 1U);
      wifiSnapshot_ = WifiSnapshot{};
      wifiSnapshot_.tool = kWifiMenuTools[index];
      return wifiProvider_ != nullptr &&
          wifiProvider_(WifiCommand::Start, wifiSnapshot_.tool, wifiSnapshot_);
    }
    case LaunchJob::WifiTargetScan:
      wifiSnapshot_ = WifiSnapshot{};
      wifiSnapshot_.tool = WifiToolId::ScanAps;
      return wifiProvider_ != nullptr &&
          wifiProvider_(WifiCommand::Start, wifiSnapshot_.tool, wifiSnapshot_);
    case LaunchJob::WifiTargetAttack:
      if (wifiProvider_ != nullptr) {
        wifiProvider_(WifiCommand::Stop, wifiSnapshot_.tool, wifiSnapshot_);
      }
      switch (argument) {
        case 3: initProbeFlood(); return isProbeFloodActive();
        case 4: initDeauthFlood(); return isDeauthFloodActive();
        case 5: initAPCloneSpam(); return isAPCloneSpamActive();
        case 6: initBadMsg(); return isBadMsgActive();
        case 7: initAssocSleep(); return isAssocSleepActive();
        case 8: initSAECommitFlood(); return isSAECommitFloodActive();
        case 9: initChannelSwitch(); return isChannelSwitchActive();
        case 10: initQuietAttack(); return isQuietAttackActive();
        default: return false;
      }
    case LaunchJob::BeaconSpam:
      initBeaconSpam();
      return isBeaconSpamActive();
    case LaunchJob::EvilPortal:
      initEvilPortal();
      return isEvilPortalActive();
    case LaunchJob::RickRollBeacon:
      initRickRollBeacon();
      return isRickRollBeaconActive();
    case LaunchJob::BluetoothTool: {
      const uint8_t index = std::min<uint8_t>(argument, kBluetoothSnifferCount - 1U);
      const BluetoothToolId tool = kBluetoothMenuTools[index];
      const uint8_t filter = tool == BluetoothToolId::ManufacturerSniff
          ? bluetoothManufacturerSelected_ : 0;
      const bool guardedHandoff = bluetoothAttackHandoffPending_ || isBLEAttackRunning();

      if (guardedHandoff && !prepareBluetoothPassiveHandoff()) return false;
      if (launchCancelRequested_ || bluetoothProvider_ == nullptr) return false;

      bluetoothSnapshot_ = BluetoothSnapshot{};
      bluetoothSnapshot_.tool = tool;
      bluetoothSnapshot_.manufacturerFilter = filter;
      bool started = bluetoothProvider_(BluetoothCommand::Start, tool, filter,
                                        bluetoothSnapshot_);

      // A stale NimBLE controller state previously surfaced as rc=530. When
      // this launch followed an attack, perform one bounded clean retry instead
      // of leaving every sniffer broken until the device is rebooted.
      if (!started && guardedHandoff && !launchCancelRequested_) {
        Serial.println("[BLE-UI] Passive scan first start failed // clean retry");
        bluetoothProvider_(BluetoothCommand::Shutdown, tool, filter, bluetoothSnapshot_);
        if (!waitForBluetoothHandoff(650U)) return false;
        bluetoothSnapshot_ = BluetoothSnapshot{};
        bluetoothSnapshot_.tool = tool;
        bluetoothSnapshot_.manufacturerFilter = filter;
        started = bluetoothProvider_(BluetoothCommand::Start, tool, filter,
                                     bluetoothSnapshot_);
      }

      if (started) {
        bluetoothAttackHandoffPending_ = false;
        bluetoothHandoffReadyAt_ = 0;
      } else if (guardedHandoff) {
        markBluetoothAttackHandoff(500U);
      }
      return started;
    }
    case LaunchJob::FlockHybrid:
      return startFlockHybridSession(argument);
    case LaunchJob::BluetoothAttack:
      // Any active attack or one-shot advertiser requires a guarded handoff
      // before the next passive sniffer starts.
      bluetoothAttackHandoffPending_ = true;
      bluetoothHandoffReadyAt_ = 0;
      if (argument != 6U && bluetoothProvider_ != nullptr) {
        bluetoothProvider_(BluetoothCommand::Shutdown, bluetoothSnapshot_.tool,
                           bluetoothSnapshot_.manufacturerFilter, bluetoothSnapshot_);
      }
      switch (argument) {
        case 0: initSourApple(); return isBLEAttackRunning();
        case 1: initSwiftPairSpam(); return isBLEAttackRunning();
        case 3: initSamsungSpam(); return isBLEAttackRunning();
        case 4: initBLEBeaconSpam(); return isBLEAttackRunning();
        case 5: initBTSpamAll(); return isBLEAttackRunning();
        case 6:
          if (bluetoothProvider_ != nullptr) {
            bluetoothProvider_(BluetoothCommand::Shutdown, bluetoothSnapshot_.tool,
                               bluetoothSnapshot_.manufacturerFilter, bluetoothSnapshot_);
          }
          initBLESpoofer();
          return true;  // Menu mode starts its one-shot task only on SELECT.
        default: return false;
      }
    case LaunchJob::FindMyLab:
      if (findMyLabProvider_ == nullptr) return false;
      return findMyLabProvider_(FindMyLabCommand::ReloadProfiles, findMyLabSnapshot_);
    case LaunchJob::FileManager:
      std::snprintf(fileCurrentPath_, sizeof(fileCurrentPath_), "%s", "/");
      fileSelected_ = 0;
      fileScroll_ = 0;
      if (fileManagerProvider_ == nullptr) {
        std::memset(&fileManager_, 0, sizeof(fileManager_));
        std::snprintf(fileManager_.message, sizeof(fileManager_.message), "%s",
                      "FILE SERVICE UNAVAILABLE");
        return false;
      }
      return refreshFileDirectory(fileCurrentPath_, false);
    case LaunchJob::IrAnalyzer:
      refreshIrSnapshot(IrCommand::ClearCapture);
      refreshIrSnapshot(IrCommand::StartReceiver);
      return irSnapshot_.receiverRunning;
    case LaunchJob::IrSavedRemotes:
      return refreshIrBrowser(storage_paths::kIrRemotes, false);
    case LaunchJob::IrSignalGenerator:
      refreshIrSnapshot(IrCommand::StopReceiver);
      refreshIrSnapshot(IrCommand::StopNoiseGenerator);
      refreshIrSnapshot(IrCommand::StopGenerator);
      return true;
    case LaunchJob::IrNoiseGenerator:
      refreshIrSnapshot(IrCommand::StopReceiver);
      refreshIrSnapshot(IrCommand::StopGenerator);
      refreshIrSnapshot(IrCommand::StopNoiseGenerator);
      return true;
    case LaunchJob::IrClose: {
      const bool customIrWasActive = irSnapshot_.generatorRunning ||
                                     irSnapshot_.noiseGeneratorRunning;
      refreshIrSnapshot(IrCommand::Shutdown);
      if (customIrWasActive) restoreBacklightPwmAfterIr();
      return true;
    }
    case LaunchJob::SubGhzJammer:
      subGhzJammerSnapshot_ = cc1101jammer::JammerSnapshot{};
      return subGhzJammerProvider_ != nullptr &&
          subGhzJammerProvider_(cc1101jammer::JammerCommand::Snapshot, subGhzJammerSnapshot_);
    case LaunchJob::SubGhzTransmit:
      subGhzTransmitSnapshot_ = cc1101transmit::TransmitSnapshot{};
      return subGhzTransmitProvider_ != nullptr &&
          subGhzTransmitProvider_(cc1101transmit::TransmitCommand::Snapshot, subGhzTransmitSnapshot_);
    case LaunchJob::None:
    default:
      return false;
  }
}

void MainMenu::cleanupCancelledLaunch(LaunchJob job, uint8_t argument) {
  switch (job) {
    case LaunchJob::WifiTool:
    case LaunchJob::WifiTargetScan:
      if (wifiProvider_ != nullptr) {
        wifiProvider_(WifiCommand::Stop, wifiSnapshot_.tool, wifiSnapshot_);
      }
      if (job == LaunchJob::WifiTargetScan) {
        attackTargetSelectionMode_ = false;
        clearAttackTargets();
      }
      break;
    case LaunchJob::WifiTargetAttack:
      switch (argument) {
        case 3: stopProbeFlood(); break;
        case 4: stopDeauthFlood(); break;
        case 5: stopAPCloneSpam(); break;
        case 6: stopBadMsg(); break;
        case 7: stopAssocSleep(); break;
        case 8: stopSAECommitFlood(); break;
        case 9: stopChannelSwitch(); break;
        case 10: stopQuietAttack(); break;
        default: break;
      }
      break;
    case LaunchJob::BeaconSpam: stopBeaconSpam(); break;
    case LaunchJob::EvilPortal: stopEvilPortal(); break;
    case LaunchJob::RickRollBeacon: stopRickRollBeacon(); break;
    case LaunchJob::BluetoothTool:
      if (bluetoothProvider_ != nullptr) {
        bluetoothProvider_(BluetoothCommand::Shutdown, bluetoothSnapshot_.tool,
                           bluetoothSnapshot_.manufacturerFilter, bluetoothSnapshot_);
      }
      break;
    case LaunchJob::FlockHybrid:
      stopFlockHybridSession("LOAD CANCEL");
      break;
    case LaunchJob::BluetoothAttack:
      switch (argument) {
        case 0: stopSourApple(); break;
        case 1: stopSwiftPairSpam(); break;
        case 3: stopSamsungSpam(); break;
        case 4: stopBLEBeaconSpam(); break;
        case 5: stopBTSpamAll(); break;
        case 6: stopBLESpoofer(); break;
        default: break;
      }
      markBluetoothAttackHandoff(500U);
      break;
    case LaunchJob::FindMyLab:
      if (findMyLabProvider_ != nullptr) {
        findMyLabProvider_(FindMyLabCommand::Shutdown, findMyLabSnapshot_);
      }
      break;
    case LaunchJob::IrAnalyzer:
      refreshIrSnapshot(IrCommand::StopReceiver);
      break;
    case LaunchJob::IrSignalGenerator:
      refreshIrSnapshot(IrCommand::StopGenerator);
      refreshIrSnapshot(IrCommand::StopReceiver);
      break;
    case LaunchJob::IrNoiseGenerator:
      refreshIrSnapshot(IrCommand::StopNoiseGenerator);
      refreshIrSnapshot(IrCommand::StopReceiver);
      break;
    case LaunchJob::SubGhzJammer:
      if (subGhzJammerProvider_ != nullptr) {
        subGhzJammerProvider_(cc1101jammer::JammerCommand::Shutdown, subGhzJammerSnapshot_);
      }
      break;
    case LaunchJob::SubGhzTransmit:
      if (subGhzTransmitProvider_ != nullptr) {
        subGhzTransmitProvider_(cc1101transmit::TransmitCommand::Shutdown, subGhzTransmitSnapshot_);
      }
      break;
    case LaunchJob::FileManager:
    case LaunchJob::IrSavedRemotes:
    case LaunchJob::IrClose:
    case LaunchJob::None:
    default:
      break;
  }
}

void MainMenu::finishLaunchJob() {
  if (!launchActive_ || !launchFinished_) return;

  const LaunchJob job = launchJob_;
  const uint8_t argument = launchArgument_;
  const bool succeeded = launchSucceeded_;
  const bool cancelled = launchCancelRequested_;
  const uint32_t elapsed = millis() - launchStartedAt_;

  launchActive_ = false;
  launchFinished_ = false;
  launchTaskHandle_ = nullptr;
  launchJob_ = LaunchJob::None;
  launchLabel_[0] = '\0';

  if (cancelled) {
    if (!launchCleanupDone_) {
      cleanupCancelledLaunch(job, argument);
      launchCleanupDone_ = true;
    }
    if (!launchCancelScreenRestored_) redrawCurrentScreen();
    launchCancelScreenRestored_ = false;
    launchHourglassVisible_ = false;
    launchForceHourglass_ = false;
    launchMinimumVisibleUntil_ = 0;
    Serial.printf("[UI] App launch cancelled after %lu ms\n",
                  static_cast<unsigned long>(elapsed));
    return;
  }

  if (!succeeded) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    triggerStatusLedEvent(StatusLedEvent::Error);
  } else {
    triggerStatusLedEvent(StatusLedEvent::Success);
  }

  if (!succeeded &&
      (job == LaunchJob::WifiTargetAttack ||
       job == LaunchJob::BeaconSpam ||
       job == LaunchJob::EvilPortal ||
       job == LaunchJob::RickRollBeacon ||
       job == LaunchJob::BluetoothAttack)) {
    cleanupCancelledLaunch(job, argument);
    if (job == LaunchJob::WifiTargetAttack) {
      attackTargetSelectionMode_ = false;
      clearAttackTargets();
      transitionTo(Screen::WifiAttacks, false);
    } else {
      redrawCurrentScreen();
    }
    launchHourglassVisible_ = false;
    launchForceHourglass_ = false;
    launchMinimumVisibleUntil_ = 0;
    Serial.printf("[UI] Attack launch failed after %lu ms // screen restored\n",
                  static_cast<unsigned long>(elapsed));
    return;
  }

  switch (job) {
    case LaunchJob::WifiTool:
      wifiToolSelected_ = 0;
      wifiToolScroll_ = 0;
      wifiToolAnchorRow_ = 0;
      wifiListFocusActive_ = false;
      wifiWaterfallSequence_ = 0;
      wifiWaterfallHead_ = 0;
      wifiWaterfallRows_ = 0;
      lastWifiVisualDrawAt_ = 0;
      if (wifiWaterfallHistory_ != nullptr) {
        std::memset(wifiWaterfallHistory_, 0,
                    static_cast<size_t>(kWifiWaterfallWidth) * 128U);
      }
      wifiDetailPrimary_[0] = '\0';
      wifiDetailMac_[0] = '\0';
      wifiSelectedPrimary_[0] = '\0';
      wifiSelectedMac_[0] = '\0';
      lastWifiRefreshAt_ = 0;
      lastWifiDrawVersion_ = 0;
      transitionTo(Screen::WifiTool, true);
      Serial.printf("[WIFI] Opened %s // %s\n", wifiToolName(wifiSnapshot_.tool),
                    succeeded ? "STARTED" : "START FAILED");
      break;
    case LaunchJob::WifiTargetScan:
      if (succeeded) {
        wifiToolSelected_ = 0;
        wifiToolScroll_ = 0;
        wifiListFocusActive_ = false;
        lastWifiRefreshAt_ = millis();
        lastWifiDrawVersion_ = 0;
        transitionTo(Screen::WifiTool, true);
        Serial.printf("[ATTACK] Target picker started for attack %u (10s AP scan)\n",
                      static_cast<unsigned>(pendingAttackIndex_));
      } else {
        attackTargetSelectionMode_ = false;
        clearAttackTargets();
        redrawCurrentScreen();
      }
      break;
    case LaunchJob::WifiTargetAttack:
      lastBeaconSpamRefreshAt_ = millis();
      switch (argument) {
        case 3: transitionTo(Screen::ProbeFlood, true); break;
        case 4: transitionTo(Screen::DeauthFlood, true); break;
        case 5: transitionTo(Screen::APCloneSpam, true); break;
        case 6: transitionTo(Screen::BadMsg, true); break;
        case 7: transitionTo(Screen::AssocSleep, true); break;
        case 8: transitionTo(Screen::SAECommitFlood, true); break;
        case 9: transitionTo(Screen::ChannelSwitch, true); break;
        case 10: transitionTo(Screen::QuietAttack, true); break;
        default: redrawCurrentScreen(); break;
      }
      break;
    case LaunchJob::BeaconSpam:
      lastBeaconSpamRefreshAt_ = millis();
      transitionTo(Screen::BeaconSpam, true);
      break;
    case LaunchJob::EvilPortal:
      lastEvilPortalRefreshAt_ = millis();
      transitionTo(Screen::EvilPortal, true);
      break;
    case LaunchJob::RickRollBeacon:
      lastBeaconSpamRefreshAt_ = millis();
      transitionTo(Screen::RickRollBeacon, true);
      break;
    case LaunchJob::BluetoothTool:
      bluetoothToolSelected_ = 0;
      bluetoothToolScroll_ = 0;
      bluetoothToolAnchorRow_ = 0;
      bluetoothSelectedIdentityKey_ = 0;
      bluetoothSelectedAddress_[0] = '\0';
      lastBluetoothRefreshAt_ = 0;
      lastBluetoothDrawVersion_ = 0;
      if (succeeded) {
        transitionTo(Screen::BluetoothTool, true);
      } else {
        // Do not enter a dead sniffer screen. Stay on the source menu so the
        // guarded handoff can be retried without rebooting the device.
        redrawCurrentScreen();
      }
      Serial.printf("[BLE] Opened %s // %s\n", bluetoothToolName(bluetoothSnapshot_.tool),
                    succeeded ? "STARTED" : "START FAILED - MENU RESTORED");
      break;
    case LaunchJob::FlockHybrid:
      wifiToolSelected_ = wifiToolScroll_ = 0;
      wifiToolAnchorRow_ = 0;
      wifiSelectedPrimary_[0] = '\0';
      wifiSelectedMac_[0] = '\0';
      wifiListFocusActive_ = true;
      lastWifiRefreshAt_ = lastWifiDrawVersion_ = 0;
      if (succeeded) transitionTo(Screen::WifiTool, true);
      else redrawCurrentScreen();
      break;
    case LaunchJob::BluetoothAttack:
      lastBLEAttackRefreshAt_ = 0;
      switch (argument) {
        case 0: transitionTo(Screen::BLEAttackSourApple, true); break;
        case 1: transitionTo(Screen::BLEAttackSwiftPair, true); break;
        case 3: transitionTo(Screen::BLEAttackSamsung, true); break;
        case 4: transitionTo(Screen::BLEAttackBeaconSpam, true); break;
        case 5: transitionTo(Screen::BLEAttackSpamAll, true); break;
        case 6:
          bleSpooferSentCount_ = 0;
          bleSpooferSelected_ = 0;
          bleSpooferScroll_ = 0;
          transitionTo(Screen::BLESpooferMenu, true);
          break;
        default: redrawCurrentScreen(); break;
      }
      break;
    case LaunchJob::FindMyLab:
      findMyLabSelected_ = 0;
      lastFindMyLabDrawVersion_ = 0;
      transitionTo(Screen::FindMyLab, true);
      break;
    case LaunchJob::FileManager:
      transitionTo(Screen::FileManager, true);
      break;
    case LaunchJob::IrAnalyzer:
      clearIrSaveConfirmation();
      irAnalyzerPage_ = 0;
      irRawPage_ = 0;
      irGraphZoom_ = 1;
      irViewMode_ = IrViewMode::AnalyzerGraph;
      lastIrDrawVersion_ = 0;
      transitionTo(Screen::IrRawView, true);
      break;
    case LaunchJob::IrSavedRemotes:
      irRemoteLearning_ = false;
      irViewMode_ = IrViewMode::SavedBrowser;
      if (!succeeded) {
        std::snprintf(irSuiteMessage_, sizeof(irSuiteMessage_), "%s", "OPEN REMOTES FAILED");
      }
      transitionTo(Screen::IrRawView, true);
      break;
    case LaunchJob::IrSignalGenerator:
      irViewMode_ = IrViewMode::SignalGenerator;
      lastIrGeneratorDrawAt_ = 0;
      lastIrDrawVersion_ = 0;
      transitionTo(Screen::IrRawView, true);
      break;
    case LaunchJob::IrNoiseGenerator:
      irViewMode_ = IrViewMode::NoiseGenerator;
      lastIrGeneratorDrawAt_ = 0;
      lastIrDrawVersion_ = 0;
      transitionTo(Screen::IrRawView, true);
      break;
    case LaunchJob::IrClose:
      transitionTo(Screen::IrTools, false);
      break;
    case LaunchJob::SubGhzJammer:
      subGhzJammerSelected_ = 0;
      lastSubGhzJammerRefreshAt_ = millis();
      lastSubGhzJammerDrawVersion_ = 0;
      transitionTo(Screen::SubGhzJammer, true);
      Serial.printf("[SUBGHZ] Jammer opened // %s\n", succeeded ? "STARTED" : "START FAILED");
      break;
    case LaunchJob::SubGhzTransmit:
      subGhzTransmitSelected_ = 0;
      lastSubGhzTransmitRefreshAt_ = millis();
      lastSubGhzTransmitDrawVersion_ = 0;
      transitionTo(Screen::SubGhzTransmit, true);
      Serial.printf("[SUBGHZ] Transmit opened // %s\n", succeeded ? "STARTED" : "START FAILED");
      break;
    case LaunchJob::None:
    default:
      redrawCurrentScreen();
      break;
  }

  Serial.printf("[UI] App launch complete // %lu ms // loader=%s\n",
                static_cast<unsigned long>(elapsed),
                launchHourglassVisible_ ? "SHOWN" : "SKIPPED");
  launchHourglassVisible_ = false;
  launchForceHourglass_ = false;
  launchMinimumVisibleUntil_ = 0;
}

void MainMenu::cancelLaunchJob() {
  if (!launchActive_) return;
  if (launchJob_ == LaunchJob::IrClose) {
    Serial.println("[UI] IR close already in progress // BOOT ignored until safe shutdown");
    return;
  }
  launchCancelRequested_ = true;
  if (!launchCancelScreenRestored_) {
    launchCancelScreenRestored_ = true;
    redrawCurrentScreen();
  }
  Serial.printf("[UI] BOOT requested launch cancellation // %s\n", launchLabel_);
}

void MainMenu::serviceLaunchJob() {
  if (!launchActive_) return;

  const uint32_t now = millis();
  const auto showLoader = [&]() {
    launchHourglassVisible_ = true;
    launchHourglassFrame_ = 0;
    launchLastFrameAt_ = now;
    launchMinimumVisibleUntil_ = now + kAppLoaderMinimumVisibleMs;
    drawHourglassLoadingFrame(launchHourglassFrame_);
    Serial.printf("[UI] Hourglass shown // %s exceeded %lu ms\n", launchLabel_,
                  static_cast<unsigned long>(kAppLoaderThresholdMs));
  };

  if (launchFinished_) {
    // A launch that completes near 0.1 seconds still gets a normal-speed
    // loader instead of a sped-up flash. Very fast sub-threshold launches
    // transition directly without fabricating a loading delay.
    if (!launchHourglassVisible_ &&
        now - launchStartedAt_ >= kAppLoaderThresholdMs) {
      showLoader();
      return;
    }
    if (launchHourglassVisible_ &&
        static_cast<int32_t>(launchMinimumVisibleUntil_ - now) > 0) {
      if (now - launchLastFrameAt_ >= kAppLoaderFrameDurationMs) {
        launchLastFrameAt_ = now;
        launchHourglassFrame_ = static_cast<uint8_t>((launchHourglassFrame_ + 1U) % 10U);
        drawHourglassLoadingFrame(launchHourglassFrame_);
      }
      return;
    }
    finishLaunchJob();
    return;
  }
  if (launchCancelRequested_) return;

  if (!launchHourglassVisible_) {
    if (now - launchStartedAt_ < kAppLoaderThresholdMs) return;
    showLoader();
    return;
  }

  if (now - launchLastFrameAt_ >= kAppLoaderFrameDurationMs) {
    launchLastFrameAt_ = now;
    launchHourglassFrame_ = static_cast<uint8_t>((launchHourglassFrame_ + 1U) % 10U);
    drawHourglassLoadingFrame(launchHourglassFrame_);
  }
}

void MainMenu::setBatteryStatus(const BatterySnapshot& data) {
  const bool changed = data.stateVersion != battery_.stateVersion ||
      data.valid != battery_.valid ||
      data.percent != battery_.percent ||
      data.percentValid != battery_.percentValid ||
      data.percentHeld != battery_.percentHeld ||
      data.externalPower != battery_.externalPower ||
      data.chargingEstimate != battery_.chargingEstimate ||
      data.fullEstimate != battery_.fullEstimate ||
      std::abs(static_cast<int>(data.batteryMv) -
               static_cast<int>(battery_.batteryMv)) >= 5;
  battery_ = data;
  if (changed) batteryDirty_ = true;
}

void MainMenu::setGpsStatus(bool detected, uint8_t rxPin, uint32_t baud) {
  gpsDetected_ = detected;
  gpsRxPin_ = rxPin;
  gpsBaud_ = baud;
  gpsLiveDirty_ = true;
}

void MainMenu::setGpsSuiteProvider(GpsSuiteProvider provider) {
  gpsSuiteProvider_ = provider;
  refreshGpsSuiteSnapshot(GpsSuiteCommand::Snapshot);
}

void MainMenu::setGpsLiveData(const GpsLiveData& data) {
  const bool satellitesChanged =
      data.satelliteCount != gpsLive_.satelliteCount ||
      std::memcmp(data.satellites, gpsLive_.satellites,
                  sizeof(data.satellites)) != 0;
  const bool changed =
      data.streamActive != gpsLive_.streamActive ||
      data.locationValid != gpsLive_.locationValid ||
      data.altitudeValid != gpsLive_.altitudeValid ||
      data.altitudeCm != gpsLive_.altitudeCm ||
      data.speedValid != gpsLive_.speedValid ||
      data.speedKphX100 != gpsLive_.speedKphX100 ||
      data.courseValid != gpsLive_.courseValid ||
      data.courseDegX100 != gpsLive_.courseDegX100 ||
      data.dateValid != gpsLive_.dateValid ||
      data.year != gpsLive_.year ||
      data.month != gpsLive_.month ||
      data.day != gpsLive_.day ||
      data.timeValid != gpsLive_.timeValid ||
      data.hour != gpsLive_.hour ||
      data.minute != gpsLive_.minute ||
      data.second != gpsLive_.second ||
      data.satellitesUsedValid != gpsLive_.satellitesUsedValid ||
      data.satellitesUsed != gpsLive_.satellitesUsed ||
      data.satellitesInViewValid != gpsLive_.satellitesInViewValid ||
      data.satellitesInView != gpsLive_.satellitesInView ||
      data.fixQuality != gpsLive_.fixQuality ||
      data.fixType != gpsLive_.fixType ||
      data.hdopValid != gpsLive_.hdopValid ||
      data.hdopX100 != gpsLive_.hdopX100 ||
      data.nmeaBytesPerSecond != gpsLive_.nmeaBytesPerSecond ||
      data.failedChecksum != gpsLive_.failedChecksum ||
      data.locationAgeMs / 1000U != gpsLive_.locationAgeMs / 1000U ||
      satellitesChanged ||
      (data.locationValid &&
       (std::fabs(data.latitude - gpsLive_.latitude) > 0.000001 ||
        std::fabs(data.longitude - gpsLive_.longitude) > 0.000001));

  gpsLive_ = data;
  if (changed) gpsLiveDirty_ = true;
  noteGpsClock(data);
}

void MainMenu::applyBrightness(uint8_t percent) {
  if (percent < 5) percent = 5;
  if (percent > 100) percent = 100;
  if (backlightHandler_ != nullptr) backlightHandler_(percent);
}

void MainMenu::restoreBacklightPwmAfterIr() {
  // Defensive recovery for any stale firmware/session that reconfigured LEDC
  // channel 5. Channel 5 belongs exclusively to GPIO18 backlight PWM.
  pinMode(TFT_BACKLIGHT_PIN, OUTPUT);
  digitalWrite(TFT_BACKLIGHT_PIN, TFT_BACKLIGHT_ACTIVE_LOW ? HIGH : LOW);
  ledcDetachPin(TFT_BACKLIGHT_PIN);
  ledcSetup(TFT_BACKLIGHT_PWM_CHANNEL,
            TFT_BACKLIGHT_PWM_HZ,
            TFT_BACKLIGHT_PWM_BITS);
  ledcAttachPin(TFT_BACKLIGHT_PIN, TFT_BACKLIGHT_PWM_CHANNEL);
  applyBrightness(brightnessPercent_);
  Serial.printf("[BACKLIGHT] PWM RESTORED // GPIO%u // channel=%u // %uHz // brightness=%u%%\n",
                static_cast<unsigned>(TFT_BACKLIGHT_PIN),
                static_cast<unsigned>(TFT_BACKLIGHT_PWM_CHANNEL),
                static_cast<unsigned>(TFT_BACKLIGHT_PWM_HZ),
                static_cast<unsigned>(brightnessPercent_));
}



void MainMenu::loadUiPreferences() {
  Preferences preferences;
  if (!preferences.begin("skull-ui", true)) return;
  screenSaverEnabled_ = preferences.getBool("saverOn", true);
  screenSaverTimeoutIndex_ = preferences.getUChar("saverTime", 2);
  screenSaverStyleIndex_ = preferences.getUChar("saverStyle", 0);
  brightnessPercent_ = preferences.getUChar("brightness", 80);
  soundEnabled_ = preferences.getBool("soundOn", true);
  soundVolumePercent_ = preferences.getUChar("soundVol", 60);
  startupChime_ = preferences.getUChar("startChime", 1);
  selectionChime_ = preferences.getUChar("selectChime", 1);
  errorChime_ = preferences.getUChar("errorChime", 1);
  ledEnabled_ = preferences.getBool("ledOn", true);
  ledPinMode_ = preferences.getUChar("ledPin", 0);
  ledBrightnessPercent_ = preferences.getUChar("ledBright", 30);
  ledIdleEffect_ = preferences.getUChar("ledIdle", 1);
  ledSniffEffect_ = preferences.getUChar("ledSniff", 2);
  ledEventFlashes_ = preferences.getBool("ledFlash", true);
  ledStartupEffect_ = preferences.getUChar("ledStart", 1);
  ledErrorEffect_ = preferences.getUChar("ledError", 1);
  lightTheme_ = preferences.getBool("lightTheme", false);
  showStatusClock_ = preferences.getBool("showClock", true);
  gpsClockSync_ = preferences.getBool("gpsClock", true);
  militaryTime_ = preferences.getBool("milTime", true);
  timeZoneMinutes_ = static_cast<int16_t>(preferences.getInt("tzMin", 0));
  preferences.end();
  if (screenSaverTimeoutIndex_ >= kScreenSaverTimeoutCount) screenSaverTimeoutIndex_ = 2;
  if (screenSaverStyleIndex_ >= kScreenSaverStyleCount) screenSaverStyleIndex_ = 0;
  if (brightnessPercent_ < 10 || brightnessPercent_ > 100) brightnessPercent_ = 80;
  if (soundVolumePercent_ > 100) soundVolumePercent_ = 60;
  if (startupChime_ >= kChimeProfileCount) startupChime_ = 1;
  if (selectionChime_ >= kChimeProfileCount) selectionChime_ = 1;
  if (errorChime_ >= kChimeProfileCount) errorChime_ = 1;
  ledPinMode_ = 0;  // GPIO48 fixed; migrate all legacy pin selections.
  if (timeZoneMinutes_ > 14 * 60 || timeZoneMinutes_ < -12 * 60 ||
      (timeZoneMinutes_ % 30) != 0) {
    timeZoneMinutes_ = 0;
  }
  if (ledBrightnessPercent_ > 100) ledBrightnessPercent_ = 30;
  if (ledIdleEffect_ > 4) ledIdleEffect_ = 1;
  if (ledSniffEffect_ > 4) ledSniffEffect_ = 2;
  if (ledStartupEffect_ > 5) ledStartupEffect_ = 1;
  if (ledErrorEffect_ > 4) ledErrorEffect_ = 1;
  applyTheme();
  loadStatusClock();
}



void MainMenu::saveUiPreferences() {
  Preferences preferences;
  if (!preferences.begin("skull-ui", false)) return;
  preferences.putBool("saverOn", screenSaverEnabled_);
  preferences.putUChar("saverTime", screenSaverTimeoutIndex_);
  preferences.putUChar("saverStyle", screenSaverStyleIndex_);
  preferences.putUChar("brightness", brightnessPercent_);
  preferences.putBool("soundOn", soundEnabled_);
  preferences.putUChar("soundVol", soundVolumePercent_);
  preferences.putUChar("startChime", startupChime_);
  preferences.putUChar("selectChime", selectionChime_);
  preferences.putUChar("errorChime", errorChime_);
  preferences.putBool("ledOn", ledEnabled_);
  preferences.putUChar("ledPin", ledPinMode_);
  preferences.putUChar("ledBright", ledBrightnessPercent_);
  preferences.putUChar("ledIdle", ledIdleEffect_);
  preferences.putUChar("ledSniff", ledSniffEffect_);
  preferences.putBool("ledFlash", ledEventFlashes_);
  preferences.putUChar("ledStart", ledStartupEffect_);
  preferences.putUChar("ledError", ledErrorEffect_);
  preferences.putBool("lightTheme", lightTheme_);
  preferences.putBool("showClock", showStatusClock_);
  preferences.putBool("gpsClock", gpsClockSync_);
  preferences.putBool("milTime", militaryTime_);
  preferences.putInt("tzMin", timeZoneMinutes_);
  preferences.end();
}

void MainMenu::applyTheme() {
  applyUiTheme(lightTheme_);
}

void MainMenu::loadStatusClock() {
  Preferences clock;
  if (!clock.begin("skull-clk", true)) return;
  clockValid_ = clock.getBool("valid", false);
  clockHour_ = clock.getUChar("hour", 0);
  clockMinute_ = clock.getUChar("minute", 0);
  clockSecond_ = clock.getUChar("second", 0);
  clock.end();
  if (clockHour_ > 23U || clockMinute_ > 59U || clockSecond_ > 59U) {
    clockValid_ = false;
  }
  clockBaseMs_ = millis();
  clockSavedAt_ = clockBaseMs_;
  drawnClockMinute_ = 0xFF;
}

void MainMenu::bakeStatusClock(uint32_t now) {
  if (!clockValid_) return;
  const uint32_t elapsed = (now - clockBaseMs_) / 1000U;
  uint32_t total = static_cast<uint32_t>(clockHour_) * 3600U +
      static_cast<uint32_t>(clockMinute_) * 60U + clockSecond_ + elapsed;
  total %= 86400U;
  clockHour_ = static_cast<uint8_t>(total / 3600U);
  clockMinute_ = static_cast<uint8_t>((total % 3600U) / 60U);
  clockSecond_ = static_cast<uint8_t>(total % 60U);
  clockBaseMs_ = now;
}

void MainMenu::saveStatusClock() {
  if (!clockValid_) return;
  bakeStatusClock(millis());
  Preferences clock;
  if (!clock.begin("skull-clk", false)) return;
  clock.putBool("valid", true);
  clock.putUChar("hour", clockHour_);
  clock.putUChar("minute", clockMinute_);
  clock.putUChar("second", clockSecond_);
  clock.end();
  clockSavedAt_ = millis();
}

bool MainMenu::gpsTimeReliable(const GpsLiveData& data) const {
  if (!data.timeValid || data.hour > 23U || data.minute > 59U || data.second > 59U) {
    return false;
  }
  if (!data.dateValid || data.year < 2024U || data.year > 2099U ||
      data.month < 1U || data.month > 12U || data.day < 1U || data.day > 31U) {
    return false;
  }
  const bool positioned = data.locationValid || data.fixQuality > 0U || data.fixType >= 2U;
  const bool enoughSatellites = data.satellitesUsedValid && data.satellitesUsed >= 4U;
  return positioned || enoughSatellites;
}

void MainMenu::noteGpsClock(const GpsLiveData& data) {
  if (!gpsClockSync_) {
    gpsTimeWaiting_ = false;
    return;
  }
  if (!gpsTimeReliable(data)) {
    if (!gpsTimeWaiting_) {
      gpsTimeWaiting_ = true;
      playSoundEvent(SoundEvent::Error, errorChime_);
      triggerStatusLedEvent(StatusLedEvent::Error);
      if (screen_ == Screen::GpsSettings) drawGpsSettingsScreen();
    }
    return;
  }
  const bool wasWaiting = gpsTimeWaiting_;
  gpsTimeWaiting_ = false;
  uint8_t shownHour = 0;
  uint8_t shownMinute = 0;
  const bool hadClock = statusClockNow(shownHour, shownMinute);
  const bool changed = !hadClock || shownHour != data.hour ||
      shownMinute != data.minute;
  clockHour_ = data.hour;
  clockMinute_ = data.minute;
  clockSecond_ = data.second;
  clockBaseMs_ = millis();
  clockValid_ = true;
  if (changed) saveStatusClock();
  if (wasWaiting && screen_ == Screen::GpsSettings) drawGpsSettingsScreen();
}

bool MainMenu::statusClockNow(uint8_t& hour, uint8_t& minute) const {
  if (!clockValid_) return false;
  const uint32_t elapsed = (millis() - clockBaseMs_) / 1000U;
  uint32_t total = static_cast<uint32_t>(clockHour_) * 3600U +
      static_cast<uint32_t>(clockMinute_) * 60U + clockSecond_ + elapsed;
  total %= 86400U;
  hour = static_cast<uint8_t>(total / 3600U);
  minute = static_cast<uint8_t>((total % 3600U) / 60U);
  return true;
}

bool MainMenu::localStatusClock(uint8_t& hour, uint8_t& minute) const {
  if (!statusClockNow(hour, minute)) return false;
  int total = static_cast<int>(hour) * 60 + static_cast<int>(minute) +
      timeZoneMinutes_;
  total %= 24 * 60;
  if (total < 0) total += 24 * 60;
  hour = static_cast<uint8_t>(total / 60);
  minute = static_cast<uint8_t>(total % 60);
  return true;
}

void MainMenu::formatStatusClock(uint8_t hour24, uint8_t minute,
                                 char* out, size_t outSize) const {
  if (out == nullptr || outSize == 0U) return;
  if (!militaryTime_) {
    // 12-hour clock: hours run 1 through 12. Midnight is 12:00 AM
    // and noon is 12:00 PM.
    const bool postMeridiem = hour24 >= 12U;
    uint8_t hour12 = static_cast<uint8_t>(hour24 % 12U);
    if (hour12 == 0U) hour12 = 12U;
    std::snprintf(out, outSize, "%u:%02u %s",
                  static_cast<unsigned>(hour12),
                  static_cast<unsigned>(minute),
                  postMeridiem ? "PM" : "AM");
    return;
  }
  // 24-hour military clock: 00 is midnight, 12 is noon, 13 is 1 PM.
  std::snprintf(out, outSize, "%02u:%02u",
                static_cast<unsigned>(hour24),
                static_cast<unsigned>(minute));
}

void MainMenu::setManualLocalTime(uint8_t localHour, uint8_t localMinute,
                                  uint8_t localSecond, bool enterManual) {
  if (localHour > 23U || localMinute > 59U || localSecond > 59U) return;
  int total = static_cast<int>(localHour) * 60 + static_cast<int>(localMinute) -
      timeZoneMinutes_;
  total %= 24 * 60;
  if (total < 0) total += 24 * 60;
  clockHour_ = static_cast<uint8_t>(total / 60);
  clockMinute_ = static_cast<uint8_t>(total % 60);
  clockSecond_ = localSecond;
  clockBaseMs_ = millis();
  clockValid_ = true;
  if (enterManual) gpsClockSync_ = false;
  drawnClockMinute_ = 0xFF;
  saveStatusClock();
}

bool MainMenu::setLocalClockFromHost(uint8_t hour, uint8_t minute, uint8_t second,
                                     bool enterManual) {
  if (hour > 23U || minute > 59U || second > 59U) return false;
  setManualLocalTime(hour, minute, second, enterManual);
  saveUiPreferences();
  if (screen_ == Screen::GpsSettings) drawGpsSettingsScreen();
  return true;
}

bool MainMenu::takePcClock(uint8_t& hour, uint8_t& minute, uint8_t& second) {
  while (Serial.available() > 0) Serial.read();
  Serial.println("[TIME] SYNC?");
  char line[48] = {0};
  uint8_t used = 0;
  const uint32_t deadline = millis() + 1000U;
  while (static_cast<int32_t>(deadline - millis()) > 0) {
    while (Serial.available() > 0) {
      const int raw = Serial.read();
      if (raw < 0) break;
      const char value = static_cast<char>(raw);
      if (value == '\r') continue;
      if (value != '\n') {
        if (used < sizeof(line) - 1U) line[used++] = value;
        else used = static_cast<uint8_t>(sizeof(line));
        continue;
      }
      if (used >= sizeof(line)) {
        used = 0;
        continue;
      }
      line[used] = '\0';
      used = 0;
      const char* cursor = line;
      while (*cursor == ' ' || *cursor == '\t') ++cursor;
      if (std::toupper(static_cast<unsigned char>(cursor[0])) != 'T' ||
          std::toupper(static_cast<unsigned char>(cursor[1])) != 'I' ||
          std::toupper(static_cast<unsigned char>(cursor[2])) != 'M' ||
          std::toupper(static_cast<unsigned char>(cursor[3])) != 'E') {
        continue;
      }
      cursor += 4;
      while (*cursor == ' ' || *cursor == '\t') ++cursor;
      unsigned parsedHour = 0;
      unsigned parsedMinute = 0;
      unsigned parsedSecond = 0;
      auto readNumber = [](const char*& text, unsigned& number, unsigned maximum) {
        if (!std::isdigit(static_cast<unsigned char>(*text))) return false;
        unsigned parsed = 0;
        int digits = 0;
        while (std::isdigit(static_cast<unsigned char>(*text)) && digits < 2) {
          parsed = parsed * 10U + static_cast<unsigned>(*text - '0');
          ++text;
          ++digits;
        }
        if (digits == 0 || parsed > maximum) return false;
        number = parsed;
        return true;
      };
      bool parsed = readNumber(cursor, parsedHour, 23U) && *cursor == ':';
      if (parsed) {
        ++cursor;
        parsed = readNumber(cursor, parsedMinute, 59U);
      }
      if (parsed && *cursor == ':') {
        ++cursor;
        parsed = readNumber(cursor, parsedSecond, 59U);
      }
      while (*cursor == ' ' || *cursor == '\t') ++cursor;
      if (!parsed || *cursor != '\0') continue;
      hour = static_cast<uint8_t>(parsedHour);
      minute = static_cast<uint8_t>(parsedMinute);
      second = static_cast<uint8_t>(parsedSecond);
      return true;
    }
    delay(20);
  }
  return false;
}

bool MainMenu::syncStatusClock() {
  clockSyncResult_ = 4U;
  if (screen_ == Screen::GpsSettings) drawGpsSettingsScreen();
  uint8_t hour = 0;
  uint8_t minute = 0;
  uint8_t second = 0;
  if (takePcClock(hour, minute, second) &&
      setLocalClockFromHost(hour, minute, second, false)) {
    clockSyncResult_ = 1U;
    Serial.println("[TIME] SYNC PC");
  } else if (syncStatusClockFromGps()) {
    clockSyncResult_ = 2U;
    Serial.println("[TIME] SYNC GPS");
  } else {
    clockSyncResult_ = 3U;
    Serial.println("[TIME] NO SOURCE // CHECK USB TO PC");
  }
  if (screen_ == Screen::GpsSettings) drawGpsSettingsScreen();
  return clockSyncResult_ == 1U || clockSyncResult_ == 2U;
}

bool MainMenu::syncStatusClockFromGps() {
  if (!gpsTimeReliable(gpsLive_)) return false;
  clockHour_ = gpsLive_.hour;
  clockMinute_ = gpsLive_.minute;
  clockSecond_ = gpsLive_.second;
  clockBaseMs_ = millis();
  clockValid_ = true;
  drawnClockMinute_ = 0xFF;
  saveStatusClock();
  if (screen_ == Screen::GpsSettings) drawGpsSettingsScreen();
  return true;
}

bool MainMenu::localClockForHost(uint8_t& hour, uint8_t& minute, uint8_t& second,
                                 bool& gpsSync, int16_t& timeZoneMinutes) const {
  gpsSync = gpsClockSync_;
  timeZoneMinutes = timeZoneMinutes_;
  if (!localStatusClock(hour, minute)) {
    second = 0;
    return false;
  }
  const uint32_t elapsed = (millis() - clockBaseMs_) / 1000U;
  const uint32_t total = static_cast<uint32_t>(clockHour_) * 3600U +
      static_cast<uint32_t>(clockMinute_) * 60U + clockSecond_ + elapsed;
  second = static_cast<uint8_t>(total % 60U);
  return true;
}


UiSettingsSnapshot MainMenu::currentSettingsSnapshot() const {
  UiSettingsSnapshot snapshot;
  snapshot.screenSaverEnabled = screenSaverEnabled_;
  snapshot.screenSaverTimeoutIndex = screenSaverTimeoutIndex_;
  snapshot.screenSaverStyleIndex = screenSaverStyleIndex_;
  snapshot.brightnessPercent = brightnessPercent_;
  snapshot.soundEnabled = soundEnabled_;
  snapshot.soundVolumePercent = soundVolumePercent_;
  snapshot.startupChime = startupChime_;
  snapshot.selectionChime = selectionChime_;
  snapshot.errorChime = errorChime_;
  snapshot.ledEnabled = ledEnabled_;
  snapshot.ledPinMode = ledPinMode_;
  snapshot.ledBrightnessPercent = ledBrightnessPercent_;
  snapshot.ledIdleEffect = ledIdleEffect_;
  snapshot.ledSniffEffect = ledSniffEffect_;
  snapshot.ledEventFlashes = ledEventFlashes_;
  snapshot.ledStartupEffect = ledStartupEffect_;
  snapshot.ledErrorEffect = ledErrorEffect_;
  return snapshot;
}

void MainMenu::applyImportedSettings(const UiSettingsSnapshot& imported) {
  screenSaverEnabled_ = imported.screenSaverEnabled;
  screenSaverTimeoutIndex_ = imported.screenSaverTimeoutIndex < kScreenSaverTimeoutCount
      ? imported.screenSaverTimeoutIndex : 2;
  screenSaverStyleIndex_ = imported.screenSaverStyleIndex < kScreenSaverStyleCount
      ? imported.screenSaverStyleIndex : 0;
  brightnessPercent_ = imported.brightnessPercent >= 10 && imported.brightnessPercent <= 100
      ? imported.brightnessPercent : 80;
  soundEnabled_ = imported.soundEnabled;
  soundVolumePercent_ = imported.soundVolumePercent <= 100
      ? imported.soundVolumePercent : 60;
  startupChime_ = imported.startupChime < kChimeProfileCount ? imported.startupChime : 1;
  selectionChime_ = imported.selectionChime < kChimeProfileCount ? imported.selectionChime : 1;
  errorChime_ = imported.errorChime < kChimeProfileCount ? imported.errorChime : 1;
  ledEnabled_ = imported.ledEnabled;
  ledPinMode_ = 0;  // GPIO48 fixed; imported GPIO38/OFF selections are retired.
  ledBrightnessPercent_ = imported.ledBrightnessPercent <= 100 ? imported.ledBrightnessPercent : 30;
  ledIdleEffect_ = imported.ledIdleEffect <= 4 ? imported.ledIdleEffect : 1;
  ledSniffEffect_ = imported.ledSniffEffect <= 4 ? imported.ledSniffEffect : 2;
  ledEventFlashes_ = imported.ledEventFlashes;
  ledStartupEffect_ = imported.ledStartupEffect <= 5 ? imported.ledStartupEffect : 1;
  ledErrorEffect_ = imported.ledErrorEffect <= 4 ? imported.ledErrorEffect : 1;
  saveUiPreferences();
  applyBrightness(brightnessPercent_);
  applyLedController();
}

StatusLedSettings MainMenu::currentLedSettings() const {
  StatusLedSettings settings;
  settings.enabled = ledEnabled_;
  settings.pinMode = ledPinMode_;
  settings.brightnessPercent = ledBrightnessPercent_;
  settings.idleEffect = ledIdleEffect_;
  settings.sniffEffect = ledSniffEffect_;
  settings.eventFlashes = ledEventFlashes_;
  settings.startupEffect = ledStartupEffect_;
  settings.errorEffect = ledErrorEffect_;
  return settings;
}

void MainMenu::applyLedController(bool test) {
  if (ledHandler_ != nullptr) ledHandler_(currentLedSettings(), test);
}

void MainMenu::playSoundEvent(SoundEvent event, uint8_t profile) {
  // Error LED behavior is independent of sound enabled/volume/profile. Route
  // all existing UI error paths through the configured error overlay before
  // applying the audio-specific early exits below.
  if (event == SoundEvent::Error) {
    triggerStatusLedEvent(StatusLedEvent::Error);
  }
  if (!soundEnabled_ || profile == 0 || soundVolumePercent_ == 0 || soundHandler_ == nullptr) return;
  soundHandler_(event, soundVolumePercent_, profile);
}

void MainMenu::playStartupChime() {
  playSoundEvent(SoundEvent::Startup, startupChime_);
}

void MainMenu::runRadioStabilityTest() {
  Serial.println("[CHECK] Starting automated radio/navigation stability diagnostic...");
  Serial.printf("[CHECK] Initial Heap: %u bytes\n", (unsigned int)ESP.getFreeHeap());

  for (int cycle = 1; cycle <= 25; cycle++) {
    Serial.printf("\n--- CYCLE %d / 25 ---\n", cycle);

    // Stage 1: Transition to Wi-Fi Sniffers screen (start passive Wifi sniffer)
    Serial.println("[CHECK] Stage 1: Starting passive WiFi sniffer...");
    wifiSnapshot_ = WifiSnapshot{};
    wifiSnapshot_.tool = WifiToolId::ScanAll;
    if (wifiProvider_) {
      wifiProvider_(WifiCommand::Start, wifiSnapshot_.tool, wifiSnapshot_);
    }
    transitionTo(Screen::WifiTool, true);
    redrawCurrentScreen();
    delay(200); // Allow some run time
    uint32_t heap1 = ESP.getFreeHeap();
    Serial.printf("[CHECK] Stage 1 Heap: %u bytes\n", (unsigned int)heap1);

    // Stage 2: Transition to Wi-Fi Placeholders screen
    Serial.println("[CHECK] Stage 2: Stopping WiFi sniffer and entering WiFi diagnostic...");
    if (wifiProvider_) {
      wifiProvider_(WifiCommand::Stop, wifiSnapshot_.tool, wifiSnapshot_);
    }
    openPlaceholderApp("WIFI DIAGNOSTIC", "DIAGNOSTIC", Screen::Main);
    redrawCurrentScreen();
    delay(100);
    uint32_t heap2 = ESP.getFreeHeap();
    Serial.printf("[CHECK] Stage 2 Heap: %u bytes\n", (unsigned int)heap2);

    // Stage 3: Transition to BLE Sniffers screen (start passive BLE sniffer)
    Serial.println("[CHECK] Stage 3: Entering BLE Sniffer...");
    bluetoothSnapshot_ = BluetoothSnapshot{};
    bluetoothSnapshot_.tool = BluetoothToolId::Sniffer;
    bluetoothSnapshot_.manufacturerFilter = 0;
    if (bluetoothProvider_) {
      bluetoothProvider_(BluetoothCommand::Start, bluetoothSnapshot_.tool, 0, bluetoothSnapshot_);
    }
    transitionTo(Screen::BluetoothTool, true);
    redrawCurrentScreen();
    delay(200);
    uint32_t heap3 = ESP.getFreeHeap();
    Serial.printf("[CHECK] Stage 3 Heap: %u bytes\n", (unsigned int)heap3);

    // Stage 4: Transition to BLE Placeholders screen
    Serial.println("[CHECK] Stage 4: Stopping BLE sniffer and entering BLE diagnostic...");
    if (bluetoothProvider_) {
      bluetoothProvider_(BluetoothCommand::Stop, bluetoothSnapshot_.tool, 0, bluetoothSnapshot_);
    }
    openPlaceholderApp("BLE DIAGNOSTIC", "DIAGNOSTIC", Screen::Main);
    redrawCurrentScreen();
    delay(100);
    uint32_t heap4 = ESP.getFreeHeap();
    Serial.printf("[CHECK] Stage 4 Heap: %u bytes\n", (unsigned int)heap4);

    // Stage 5: Transition to BLE Sniffers screen (start passive BLE sniffer)
    Serial.println("[CHECK] Stage 5: Re-entering BLE Sniffer...");
    bluetoothSnapshot_ = BluetoothSnapshot{};
    bluetoothSnapshot_.tool = BluetoothToolId::Sniffer;
    bluetoothSnapshot_.manufacturerFilter = 0;
    if (bluetoothProvider_) {
      bluetoothProvider_(BluetoothCommand::Start, bluetoothSnapshot_.tool, 0, bluetoothSnapshot_);
    }
    transitionTo(Screen::BluetoothTool, true);
    redrawCurrentScreen();
    delay(200);
    uint32_t heap5 = ESP.getFreeHeap();
    Serial.printf("[CHECK] Stage 5 Heap: %u bytes\n", (unsigned int)heap5);

    // Stage 6: Transition to Wi-Fi Placeholders screen
    Serial.println("[CHECK] Stage 6: Stopping BLE sniffer and entering WiFi diagnostic...");
    if (bluetoothProvider_) {
      bluetoothProvider_(BluetoothCommand::Stop, bluetoothSnapshot_.tool, 0, bluetoothSnapshot_);
    }
    openPlaceholderApp("WIFI DIAGNOSTIC", "DIAGNOSTIC", Screen::Main);
    redrawCurrentScreen();
    delay(100);
    uint32_t heap6 = ESP.getFreeHeap();
    Serial.printf("[CHECK] Stage 6 Heap: %u bytes\n", (unsigned int)heap6);
  }

  // Final cleanup back to home
  goHome();
  redrawCurrentScreen();
  Serial.printf("\n[CHECK] Stability diagnostic completed. Final Heap: %u bytes\n", (unsigned int)ESP.getFreeHeap());
}

void MainMenu::begin() {
  loadUiPreferences();
  applyBrightness(brightnessPercent_);
  applyLedController();
  if (wifiWaterfallHistory_ == nullptr) {
    constexpr size_t kWaterfallBytes = static_cast<size_t>(kWifiWaterfallWidth) * 128U;
    wifiWaterfallHistory_ = static_cast<uint8_t*>(heap_caps_malloc(
        kWaterfallBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (wifiWaterfallHistory_ != nullptr) std::memset(wifiWaterfallHistory_, 0, kWaterfallBytes);
    Serial.printf("[WIFI] Waterfall PSRAM history: %s (%u bytes)\n",
                  wifiWaterfallHistory_ != nullptr ? "READY" : "UNAVAILABLE",
                  static_cast<unsigned>(kWaterfallBytes));
  }
  if (bluetoothWaterfallHistory_ == nullptr) {
    constexpr size_t kBleWaterfallBytes = static_cast<size_t>(kBluetoothWaterfallWidth) * 96U;
    bluetoothWaterfallHistory_ = static_cast<uint8_t*>(heap_caps_malloc(
        kBleWaterfallBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (bluetoothWaterfallHistory_ != nullptr) {
      std::memset(bluetoothWaterfallHistory_, 0, kBleWaterfallBytes);
    }
    Serial.printf("[BLE] Waterfall PSRAM history: %s (%u bytes)\n",
                  bluetoothWaterfallHistory_ != nullptr ? "READY" : "UNAVAILABLE",
                  static_cast<unsigned>(kBleWaterfallBytes));
  }
  if (ghz24WaterfallHistory_ == nullptr) {
    constexpr size_t kGhz24WaterfallBytes =
        static_cast<size_t>(kGhz24SpectrumChannelCount) * kGhz24WaterfallHistoryRows;
    ghz24WaterfallHistory_ = static_cast<uint8_t*>(heap_caps_malloc(
        kGhz24WaterfallBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (ghz24WaterfallHistory_ != nullptr) {
      std::memset(ghz24WaterfallHistory_, 0, kGhz24WaterfallBytes);
    }
    Serial.printf("[2.4GHZ] Waterfall PSRAM history: %s (%u bytes)\n",
                  ghz24WaterfallHistory_ != nullptr ? "READY" : "UNAVAILABLE",
                  static_cast<unsigned>(kGhz24WaterfallBytes));
  }
  if (subGhzWaterfallHistory_ == nullptr) {
    constexpr size_t kSubGhzWaterfallBytes =
        static_cast<size_t>(kSubGhzSpectrumBinCount) *
        kSubGhzWaterfallHistoryRows;
    subGhzWaterfallHistory_ = static_cast<uint8_t*>(heap_caps_malloc(
        kSubGhzWaterfallBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (subGhzWaterfallHistory_ != nullptr) {
      std::memset(subGhzWaterfallHistory_, 0, kSubGhzWaterfallBytes);
    }
    Serial.printf("[SUB-GHZ] Waterfall PSRAM history: %s (%u bytes)\n",
                  subGhzWaterfallHistory_ != nullptr ? "READY" : "UNAVAILABLE",
                  static_cast<unsigned>(kSubGhzWaterfallBytes));
  }
  screen_ = Screen::Main;
  animationFrame_ = 0;
  lastAnimationAt_ = millis();
  lastActivityAt_ = millis();

  // Build the complete first frame off-screen and commit it once. The old
  // card-by-card reveal exposed the black background between items.
  beginAtomicRender();
  drawStaticChrome();
  for (uint8_t index = 0; index < kItemCount; ++index) {
    drawItem(index, index == selected_);
  }
  endAtomicRender();
}



uint32_t MainMenu::screenSaverTimeoutMs() const {
  const uint32_t seconds = kScreenSaverTimeoutSeconds[screenSaverTimeoutIndex_];
  return seconds * 1000UL;
}

bool MainMenu::screenSaverAllowedOnCurrentScreen() const {
  // Automatic screen savers are deliberately limited to navigation screens.
  // Tool/detail pages such as GPS, storage, about, reboot confirmation, and
  // future radio apps must remain awake while they are displaying live data.
  switch (screen_) {
    case Screen::Main:
    case Screen::Settings:
    case Screen::DisplaySettings:
    case Screen::SoundSettings:
    case Screen::LedSettings:
    case Screen::WifiSettings:
    case Screen::WifiDiagnostics:
    case Screen::WifiSniffers:
    case Screen::WifiAttacks:
    case Screen::SubGhzHome:
    case Screen::SubGhzSniffers:
    case Screen::SubGhzTransmitters:
    case Screen::Ghz24Home:
    case Screen::Ghz24Sniffers:
    case Screen::Ghz24Attacks:
    case Screen::BluetoothHome:
    case Screen::BluetoothSniffers:
    case Screen::BluetoothAttacks:
    case Screen::BluetoothManufacturers:
    case Screen::Tools:
    case Screen::RubberDuckyHome:
      return true;
    default:
      return false;
  }
}

void MainMenu::recordActivity() {
  lastActivityAt_ = millis();
}

bool MainMenu::wakeIfScreenSaverActive() {
  if (screen_ != Screen::ScreenSaverActive) return false;
  screen_ = screenBeforeSaver_;
  screenSaverPreview_ = false;
  saverAsciiFrameValid_ = false;
  applyBrightness(brightnessPercent_);
  recordActivity();
  redrawCurrentScreen();
  Serial.println("[UI] Screen saver dismissed; backlight restored");
  return true;
}



void MainMenu::enterScreenSaver(bool previewMode) {
  if (screen_ == Screen::ScreenSaverActive) return;
  screenBeforeSaver_ = screen_;
  screen_ = Screen::ScreenSaverActive;
  screenSaverPreview_ = previewMode;
  screenSaverFrame_ = 0;
  saverAsciiFrameValid_ = false;
  lastScreenSaverFrameAt_ = millis();
  // The audible whine occurred only at the low screen-saver PWM duty.
  // Force a steady fully-ON P-channel gate state while the saver is active.
  // The saver itself remains visually dark because it draws mostly black pixels.
  constexpr uint8_t saverBacklightPercent = 100;
  applyBrightness(saverBacklightPercent);
  drawScreenSaverInitial();
  Serial.printf("[UI] Screen saver started: %s%s, backlight=steady ON (no dim PWM)\n",
                kScreenSaverStyleLabels[screenSaverStyleIndex_],
                previewMode ? " (preview)" : "");
}



void MainMenu::tick() {
  const uint32_t now = millis();

  if (launchActive_) {
    serviceLaunchJob();
    return;
  }

  if (screen_ == Screen::ScreenSaverActive) {
    updateScreenSaverFrame();
    return;
  }

  if (batteryDirty_ && now - lastBatteryStatusDrawAt_ >= 500U) {
    if (screen_ == Screen::BatterySettings) {
      drawBatterySettingsScreen();
    } else {
      drawStatusBar();
      presentRegion(0, 0, 240, 20);
    }
    batteryDirty_ = false;
    lastBatteryStatusDrawAt_ = now;
  }

  uint8_t clockHour = 0;
  uint8_t clockMinute = 0;
  if (showStatusClock_ && localStatusClock(clockHour, clockMinute) &&
      clockMinute != drawnClockMinute_) {
    drawStatusBar();
    presentRegion(0, 0, 240, 20);
    drawnClockMinute_ = clockMinute;
  }
  if (clockValid_ && now - clockSavedAt_ >= 600000U) saveStatusClock();

  if (screenSaverEnabled_ &&
      screenSaverAllowedOnCurrentScreen() &&
      now - lastActivityAt_ >= screenSaverTimeoutMs()) {
    enterScreenSaver(false);
    return;
  }

  // Re-probe external radios while their navigation/settings pages are idle.
  // This keeps hot-plug, loose-wire and power-loss status current without
  // touching a running sniffer or transmitter and without requiring a reboot.
  const bool subGhzPresencePage = screen_ == Screen::SubGhzHome ||
      screen_ == Screen::SubGhzSniffers ||
      screen_ == Screen::SubGhzTransmitters ||
      screen_ == Screen::SubGhzSettings;
  const bool ghz24PresencePage = screen_ == Screen::Ghz24Home ||
      screen_ == Screen::Ghz24Sniffers ||
      screen_ == Screen::Ghz24Attacks ||
      screen_ == Screen::Ghz24Settings;
  if ((subGhzPresencePage || ghz24PresencePage) &&
      now - lastExternalRadioPresenceProbeAt_ >= 3000U) {
    bool changed = false;
    if (subGhzPresencePage && subGhzProvider_ != nullptr) {
      const bool beforeA = subGhzSnapshot_.radio1Present;
      const bool beforeB = subGhzSnapshot_.radio2Present;
      refreshSubGhzSnapshot(SubGhzCommand::Probe);
      changed = beforeA != subGhzSnapshot_.radio1Present ||
          beforeB != subGhzSnapshot_.radio2Present;
    } else if (ghz24PresencePage && ghz24Provider_ != nullptr) {
      const bool beforeA = ghz24Snapshot_.radio1Present;
      const bool beforeB = ghz24Snapshot_.radio2Present;
      refreshGhz24Snapshot(Ghz24Command::Probe);
      changed = beforeA != ghz24Snapshot_.radio1Present ||
          beforeB != ghz24Snapshot_.radio2Present;
    }
    lastExternalRadioPresenceProbeAt_ = now;
    if (changed) redrawCurrentScreen();
  }

  if (screen_ == Screen::WifiTool || screen_ == Screen::WifiDetail) {
    // Auto-stop scanner after 10 seconds in target selection mode
    if (attackTargetSelectionMode_ && wifiSnapshot_.tool == WifiToolId::ScanAps) {
      const uint32_t elapsed = now - lastWifiRefreshAt_;
      if (elapsed >= 10000U && wifiSnapshot_.running) {
        // Stop the scanner after 10 seconds
        if (wifiProvider_ != nullptr) {
          wifiProvider_(WifiCommand::Stop, wifiSnapshot_.tool, wifiSnapshot_);
          Serial.println("[ATTACK] Target picker auto-stopped after 10 seconds");
        }
      }
    }
    
    const bool packetSnifferView = screen_ == Screen::WifiTool &&
        wifiSnapshot_.tool == WifiToolId::PacketSniffer;
    const uint32_t snapshotIntervalMs = packetSnifferView ? 70U : 80U;
    if (now - lastWifiRefreshAt_ >= snapshotIntervalMs) {
      refreshWifiSnapshot(WifiCommand::Snapshot);
      lastWifiRefreshAt_ = now;
      if (wifiSnapshot_.stateVersion != lastWifiDrawVersion_) {
        // Poll the packet engine quickly, but cap the expensive full-screen
        // redraw near 7 FPS. This keeps input and PCAP service responsive.
        const bool visualFrameDue = !packetSnifferView ||
            now - lastWifiVisualDrawAt_ >= 140U;
        if (visualFrameDue) {
          if (screen_ == Screen::WifiDetail) {
            updateWifiDetailEntry();
            drawWifiDetailBody();
          } else {
            restoreWifiToolSelection();
            drawWifiToolBody();
          }
          lastWifiVisualDrawAt_ = now;
          lastWifiDrawVersion_ = wifiSnapshot_.stateVersion;
        }
      }
    }
    return;
  }

  if (screen_ == Screen::Ghz24Tool) {
    if (now - lastGhz24RefreshAt_ >= 80U) {
      refreshGhz24Snapshot(Ghz24Command::Snapshot);
      lastGhz24RefreshAt_ = now;
      updateStatusLedAppActivity(ghz24Snapshot_.spectrumSequence);
      if (ghz24Snapshot_.stateVersion != lastGhz24DrawVersion_) {
        drawGhz24ToolBody();
        lastGhz24DrawVersion_ = ghz24Snapshot_.stateVersion;
      }
    }
    return;
  }

  if (screen_ == Screen::SubGhzTool) {
    if (now - lastSubGhzRefreshAt_ >= 90U) {
      refreshSubGhzSnapshot(SubGhzCommand::Snapshot);
      lastSubGhzRefreshAt_ = now;
      updateStatusLedAppActivity(subGhzSnapshot_.sweepCount);
      if (subGhzSnapshot_.stateVersion != lastSubGhzDrawVersion_) {
        drawSubGhzToolBody();
        lastSubGhzDrawVersion_ = subGhzSnapshot_.stateVersion;
      }
    }
    return;
  }

  if (screen_ == Screen::Ghz24Jammer) {
    if (now - lastJammerRefreshAt_ >= 120U) {
      refreshJammerSnapshot(JammerCommand::Snapshot);
      updateStatusLedAppActivity(jammerSnapshot_.hopCount);
      lastJammerRefreshAt_ = now;
      if (jammerSnapshot_.stateVersion != lastJammerDrawVersion_) {
        drawGhz24JammerBody();
        lastJammerDrawVersion_ = jammerSnapshot_.stateVersion;
      }
    }
    return;
  }

  if (screen_ == Screen::Ghz24ProtoKill) {
    if (now - lastProtoKillRefreshAt_ >= 120U) {
      const uint32_t previousHopCount = protoKillSnapshot_.hopCount;
      refreshProtoKillSnapshot(ProtoKillCommand::Snapshot);
      updateStatusLedAppActivity(protoKillSnapshot_.hopCount);
      lastProtoKillRefreshAt_ = now;
      if (protoKillSnapshot_.stateVersion != lastProtoKillDrawVersion_ ||
          (protoKillSnapshot_.running &&
           protoKillSnapshot_.hopCount != previousHopCount)) {
        drawProtoKillBody();
        lastProtoKillDrawVersion_ = protoKillSnapshot_.stateVersion;
      }
    }
    return;
  }

  if (screen_ == Screen::SubGhzJammer) {
    if (now - lastSubGhzJammerRefreshAt_ >= 120U) {
      refreshSubGhzJammerSnapshot(cc1101jammer::JammerCommand::Snapshot);
      updateStatusLedAppActivity(subGhzJammerSnapshot_.elapsedMs / 100U);
      lastSubGhzJammerRefreshAt_ = now;
      if (subGhzJammerSnapshot_.stateVersion != lastSubGhzJammerDrawVersion_) {
        drawSubGhzJammerBody();
        lastSubGhzJammerDrawVersion_ = subGhzJammerSnapshot_.stateVersion;
      }
    }
    return;
  }

  if (screen_ == Screen::SubGhzReplay) {
    if (now - lastSubGhzReplayRefreshAt_ >= 120U) {
      refreshSubGhzReplaySnapshot(cc1101replay::ReplayCommand::Snapshot);
      updateStatusLedAppActivity(
          subGhzReplaySnapshot_.stateVersion +
          subGhzReplaySnapshot_.waveformTimingCount);
      lastSubGhzReplayRefreshAt_ = now;
      if (subGhzReplaySnapshot_.stateVersion != lastSubGhzReplayDrawVersion_) {
        drawSubGhzReplayBody();
        lastSubGhzReplayDrawVersion_ = subGhzReplaySnapshot_.stateVersion;
      }
    }
    return;
  }

  if (screen_ == Screen::SubGhzSavedFiles || screen_ == Screen::SubGhzTransmit) {
    if (now - lastSubGhzTransmitRefreshAt_ >= 120U) {
      refreshSubGhzTransmitSnapshot(cc1101transmit::TransmitCommand::Snapshot);
      updateStatusLedAppActivity(subGhzTransmitSnapshot_.stateVersion);
      lastSubGhzTransmitRefreshAt_ = now;
      if (subGhzTransmitSnapshot_.stateVersion != lastSubGhzTransmitDrawVersion_) {
        if (screen_ == Screen::SubGhzSavedFiles) {
          drawSubGhzSavedFilesScreen();
        } else {
          drawSubGhzTransmitBody();
        }
        lastSubGhzTransmitDrawVersion_ = subGhzTransmitSnapshot_.stateVersion;
      }
    }
    return;
  }

  if (screen_ == Screen::BluetoothTool || screen_ == Screen::BluetoothDetail) {
    if (now - lastBluetoothRefreshAt_ >= 100U) {
      refreshBluetoothSnapshot(BluetoothCommand::Snapshot);
      lastBluetoothRefreshAt_ = now;
      const bool radarFrameDue = screen_ == Screen::BluetoothTool &&
          bluetoothSnapshot_.tool == BluetoothToolId::Radar &&
          now - lastBluetoothRadarFrameAt_ >= 80U;
      if (bluetoothSnapshot_.stateVersion != lastBluetoothDrawVersion_ || radarFrameDue) {
        if (screen_ == Screen::BluetoothDetail) {
          updatePinnedBluetoothDetailEntry();
          drawBluetoothDetailBody();
        } else {
          restoreBluetoothToolSelection();
          drawBluetoothToolBody();
          if (bluetoothSnapshot_.tool == BluetoothToolId::Radar) {
            lastBluetoothRadarFrameAt_ = now;
          }
        }
        lastBluetoothDrawVersion_ = bluetoothSnapshot_.stateVersion;
      }
    }
    return;
  }

  if (screen_ == Screen::RubberDuckyHome ||
      screen_ == Screen::RubberDuckyPayloads ||
      screen_ == Screen::RubberDuckyExecute) {
    if (now - lastRubberDuckyRefreshAt_ >= 100U) {
      if (rubberDuckyProvider_ != nullptr) {
        rubberDuckyProvider_(RubberDuckyCommand::Snapshot,
                             rubberDuckySnapshot, nullptr);
      }
      updateStatusLedAppActivity(rubberDuckySnapshot.stateVersion,
                                 rubberDuckySnapshot.executionProgressPercent);
      lastRubberDuckyRefreshAt_ = now;
      if (rubberDuckySnapshot.stateVersion != lastRubberDuckyDrawVersion_) {
        if (screen_ == Screen::RubberDuckyExecute) {
          drawRubberDuckyExecuteScreen();
        } else if (screen_ == Screen::RubberDuckyPayloads) {
          drawRubberDuckyPayloadsScreen();
        } else {
          drawRubberDuckyHomeScreen();
        }
      }
    }
    return;
  }

  if (screen_ == Screen::SwiftPairMessageKeyboard &&
      skull::isSwiftPairMessageCounterUpdated()) {
    skull::clearSwiftPairMessageCounterUpdated();

    constexpr int16_t kStatusX = 120;
    constexpr int16_t kStatusY = 300;
    constexpr int16_t kStatusWidth = 112;
    constexpr int16_t kStatusHeight = 16;
    char statusText[32] = {0};
    uint16_t statusColor = kDim;

    if (skull::isSwiftPairMessageSendInProgress()) {
      std::snprintf(statusText, sizeof(statusText), "Sending...");
      statusColor = kSoft;
    } else if (!skull::getSwiftPairMessageLastSendSucceeded()) {
      std::snprintf(statusText, sizeof(statusText), "Send failed");
      statusColor = RGB565(255, 0, 0);
    } else {
      const uint32_t successfulSends = skull::getSwiftPairMessageSuccessfulSends();
      if (successfulSends > 0) {
        std::snprintf(statusText, sizeof(statusText), "%lu sent",
                      static_cast<unsigned long>(successfulSends));
        statusColor = RGB565(0, 200, 0);
      }
    }

    display_.fillRect(kStatusX, kStatusY, kStatusWidth, kStatusHeight, kBlack);
    if (statusText[0] != '\0') {
      drawTechText(228 - measureTechText(statusText, 1, 1), 305,
                   statusText, statusColor, 1, 1);
    }
    presentRegion(kStatusX, kStatusY, kStatusWidth, kStatusHeight);
  }

  if (screen_ == Screen::FindMyLab) {
    if (now - lastFindMyLabRefreshAt_ >= 250U) {
      const bool wasSuspended = findMyLabSnapshot_.suspendedForRadio;
      const bool wasRunning = findMyLabSnapshot_.running;
      refreshFindMyLabSnapshot(FindMyLabCommand::Snapshot);
      updateStatusLedAppActivity(findMyLabSnapshot_.estimatedBroadcasts);
      lastFindMyLabRefreshAt_ = now;
      if (findMyLabSnapshot_.stateVersion != lastFindMyLabDrawVersion_) {
        if (!wasSuspended && findMyLabSnapshot_.suspendedForRadio) {
          triggerStatusLedEvent(StatusLedEvent::Pause);
        } else if (wasSuspended && !findMyLabSnapshot_.suspendedForRadio &&
                   findMyLabSnapshot_.running) {
          triggerStatusLedEvent(StatusLedEvent::Resume);
        } else if (!wasRunning && findMyLabSnapshot_.running) {
          triggerStatusLedEvent(StatusLedEvent::Success);
        }
        updateLedForCurrentScreen();
        drawFindMyLabBody();
        lastFindMyLabDrawVersion_ = findMyLabSnapshot_.stateVersion;
      }
    }
    return;
  }

  if (screen_ == Screen::IrTools || screen_ == Screen::IrRawView) {
    if (now - lastIrRefreshAt_ >= 100U) {
      refreshIrSnapshot(IrCommand::Snapshot);
      lastIrRefreshAt_ = now;

      if (screen_ == Screen::IrRawView &&
          irViewMode_ == IrViewMode::LearnWaiting &&
          irSnapshot_.signalCount > irLearnBaselineSignalCount_ &&
          irSnapshot_.lastSignalValid) {
        refreshIrSnapshot(IrCommand::StopReceiver);
        irViewMode_ = IrViewMode::LearnReview;
        lastIrDrawVersion_ = 0;
        drawIrRawView();
        return;
      }

      const bool generatorAnimation = screen_ == Screen::IrRawView &&
          (irViewMode_ == IrViewMode::SignalGenerator ||
           irViewMode_ == IrViewMode::SignalSearcher ||
           irViewMode_ == IrViewMode::NoiseGenerator);
      if (irSnapshot_.stateVersion != lastIrDrawVersion_ ||
          (generatorAnimation && now - lastIrGeneratorDrawAt_ >= 120U)) {
        if (screen_ == Screen::IrRawView) drawIrRawView();
        else drawIrToolsBody();
        lastIrDrawVersion_ = irSnapshot_.stateVersion;
        if (generatorAnimation) lastIrGeneratorDrawAt_ = now;
      }
    }
    return;
  }

  if (screen_ == Screen::BeaconSpam) {
    // UI-only placeholder simulation. transitionTo() already committed the
    // complete page once, so never issue a second full-screen draw on entry.
    updateBeaconSpam();
    updateStatusLedAppActivity(getBeaconSpamTotalFrames());

    // Refresh only the bounded value column. This remains a small TFT region
    // transfer and cannot pulse the entire panel or backlight visually.
    if (now - lastBeaconSpamRefreshAt_ >= 500U) {
      lastBeaconSpamRefreshAt_ = now;
      drawBeaconSpamBody();
    }
    return;
  }

  if (screen_ == Screen::RickRollBeacon) {
    // Rick Roll Beacon with actual radio transmission
    updateRickRollBeacon();
    updateStatusLedAppActivity(getRickRollBeaconTotalFrames());

    // Refresh UI every 500ms
    if (now - lastBeaconSpamRefreshAt_ >= 500U) {
      lastBeaconSpamRefreshAt_ = now;
      drawRickRollBeaconBody();
    }
    return;
  }

  if (screen_ == Screen::EvilPortal) {
    // Call updateEvilPortal to handle DNS and HTTP requests
    updateEvilPortal();
    updateStatusLedAppActivity(
        (getEvilPortalClientCount() << 16U) ^ getEvilPortalCredCount());

    // Refresh UI every 3 seconds to avoid flicker
    if (now - lastEvilPortalRefreshAt_ >= 3000U) {
      lastEvilPortalRefreshAt_ = now;
      drawEvilPortalBody();
    }
    return;
  }

  if (screen_ == Screen::ProbeFlood) {
    updateProbeFlood();
    updateStatusLedAppActivity(getProbeFloodPacketsSent());
    if (now - lastBeaconSpamRefreshAt_ >= 500U) {
      lastBeaconSpamRefreshAt_ = now;
      drawProbeFloodBody();
    }
    return;
  }

  if (screen_ == Screen::DeauthFlood) {
    updateDeauthFlood();
    updateStatusLedAppActivity(getDeauthFloodPacketsSent());
    if (now - lastBeaconSpamRefreshAt_ >= 500U) {
      lastBeaconSpamRefreshAt_ = now;
      drawDeauthFloodBody();
    }
    return;
  }

  if (screen_ == Screen::APCloneSpam) {
    updateAPCloneSpam();
    updateStatusLedAppActivity(getAPCloneSpamPacketsSent());
    if (now - lastBeaconSpamRefreshAt_ >= 500U) {
      lastBeaconSpamRefreshAt_ = now;
      drawAPCloneSpamBody();
    }
    return;
  }

  if (screen_ == Screen::BadMsg) {
    updateBadMsg();
    updateStatusLedAppActivity(getBadMsgPacketsSent());
    if (now - lastBeaconSpamRefreshAt_ >= 500U) {
      lastBeaconSpamRefreshAt_ = now;
      drawBadMsgBody();
    }
    return;
  }

  if (screen_ == Screen::ChannelSwitch) {
    updateChannelSwitch();
    updateStatusLedAppActivity(getChannelSwitchPacketsSent());
    if (now - lastBeaconSpamRefreshAt_ >= 500U) {
      lastBeaconSpamRefreshAt_ = now;
      drawChannelSwitchBody();
    }
    return;
  }

  if (screen_ == Screen::QuietAttack) {
    updateQuietAttack();
    updateStatusLedAppActivity(getQuietAttackPacketsSent());
    if (now - lastBeaconSpamRefreshAt_ >= 500U) {
      lastBeaconSpamRefreshAt_ = now;
      drawQuietAttackBody();
    }
    return;
  }

  if (screen_ == Screen::AssocSleep) {
    updateAssocSleep();
    updateStatusLedAppActivity(getAssocSleepPacketsSent());
    if (now - lastBeaconSpamRefreshAt_ >= 500U) {
      lastBeaconSpamRefreshAt_ = now;
      drawAssocSleepBody();
    }
    return;
  }

  if (screen_ == Screen::SAECommitFlood) {
    updateSAECommitFlood();
    updateStatusLedAppActivity(getSAECommitFloodPacketsSent());
    if (now - lastBeaconSpamRefreshAt_ >= 500U) {
      lastBeaconSpamRefreshAt_ = now;
      drawSAECommitFloodBody();
    }
    return;
  }

  // ---- BLE Attack ticks ----
  if (screen_ == Screen::BLEAttackSourApple) {
    updateSourApple();
    updateStatusLedAppActivity(getSourApplePacketsSent());
    if (now - lastBLEAttackRefreshAt_ >= 200U) {
      lastBLEAttackRefreshAt_ = now;
      drawBLEAttackSourAppleBody();
    }
    return;
  }

  if (screen_ == Screen::BLEAttackSwiftPair) {
    updateSwiftPairSpam();
    updateStatusLedAppActivity(getSwiftPairPacketsSent());
    if (now - lastBLEAttackRefreshAt_ >= 200U) {
      lastBLEAttackRefreshAt_ = now;
      drawBLEAttackSwiftPairBody();
    }
    return;
  }

  if (screen_ == Screen::BLEAttackSamsung) {
    updateSamsungSpam();
    updateStatusLedAppActivity(getSamsungPacketsSent());
    if (now - lastBLEAttackRefreshAt_ >= 200U) {
      lastBLEAttackRefreshAt_ = now;
      drawBLEAttackSamsungBody();
    }
    return;
  }

  if (screen_ == Screen::BLEAttackSwiftPairMessage) {
    updateSwiftPairMessage();
    updateStatusLedAppActivity(getSwiftPairMessagePacketsSent());
    if (now - lastBLEAttackRefreshAt_ >= 200U) {
      lastBLEAttackRefreshAt_ = now;
      drawBLEAttackSwiftPairMessageBody();
    }
    return;
  }

  if (screen_ == Screen::BLEAttackSpamAll) {
    updateBTSpamAll();
    updateStatusLedAppActivity(getBTSpamAllPacketsSent());
    if (now - lastBLEAttackRefreshAt_ >= 200U) {
      lastBLEAttackRefreshAt_ = now;
      drawBLEAttackSpamAllBody();
    }
    return;
  }

  if (screen_ == Screen::BLEAttackBeaconSpam) {
    updateBLEBeaconSpam();
    updateStatusLedAppActivity(getBLEBeaconSpamPacketsSent());
    if (now - lastBLEAttackRefreshAt_ >= 300U) {
      lastBLEAttackRefreshAt_ = now;
      getBLEBeaconSpamLastName(bleBeaconLastName_, sizeof(bleBeaconLastName_));
      drawBLEAttackBeaconSpamBody();
    }
    return;
  }

  // BLE Spoofer — packets sent on SELECT only, nothing to tick
  if (screen_ == Screen::BLESpooferMenu) {
    return;
  }

  const bool gpsScreen =
      screen_ == Screen::GpsSettings ||
      screen_ == Screen::GpsHome ||
      screen_ == Screen::GpsLive ||
      screen_ == Screen::GpsRadar ||
      screen_ == Screen::GpsTime ||
      screen_ == Screen::GpsDiagnostics ||
      screen_ == Screen::GpsTrackLogger ||
      screen_ == Screen::GpsWardriveMenu ||
      screen_ == Screen::GpsWifiWardrive ||
      screen_ == Screen::GpsBleWardrive;
  if (gpsScreen) {
    if (now - lastGpsSuiteRefreshAt_ >= 500U) {
      lastGpsSuiteRefreshAt_ = now;
      refreshGpsSuiteSnapshot(GpsSuiteCommand::Snapshot);
    }

    const bool suiteChanged =
        gpsSuite_.stateVersion != lastGpsSuiteDrawVersion_;
    if ((gpsLiveDirty_ || suiteChanged) &&
        now - lastGpsLiveDrawAt_ >= 350U) {
      switch (screen_) {
        case Screen::GpsSettings: drawGpsSettingsScreen(); break;
        case Screen::GpsDiagnostics: drawGpsDiagnosticsScreen(); break;
        case Screen::GpsHome: drawGpsHomeScreen(); break;
        case Screen::GpsLive: drawGpsLiveScreen(); break;
        case Screen::GpsRadar: drawGpsRadarScreen(); break;
        case Screen::GpsTime: drawGpsTimeScreen(); break;
        case Screen::GpsTrackLogger: drawGpsTrackLoggerScreen(); break;
        case Screen::GpsWardriveMenu: drawGpsWardriveMenuScreen(); break;
        case Screen::GpsWifiWardrive: drawGpsWardriveStatusScreen(true); break;
        case Screen::GpsBleWardrive: drawGpsWardriveStatusScreen(false); break;
        default: break;
      }
      gpsLiveDirty_ = false;
      lastGpsSuiteDrawVersion_ = gpsSuite_.stateVersion;
      lastGpsLiveDrawAt_ = now;
    }
    return;
  }

  if (screen_ == Screen::FormatProgress) {
    if (formatStartPending_) {
      // The timestamp is recorded only after transitionTo() has synchronously
      // committed the first complete frame to the physical TFT. Keep that page
      // visibly alive for a full second before the SD worker is allowed onto
      // the shared bus. This is intentionally longer than a button debounce or
      // one-frame transfer, so the operator always sees formatting begin.
      if (now - formatPreparingFrameAt_ >= 125U) {
        formatPreparingFrameAt_ = now;
        formatSpinnerFrame_ = static_cast<uint8_t>((formatSpinnerFrame_ + 1U) & 0x07U);
        const uint32_t shownMs = now - formatProgressShownAt_;
        std::snprintf(storage_.formatCurrentItem, sizeof(storage_.formatCurrentItem),
                      "%s", shownMs < 500U ? "DISPLAY READY" : "STARTING SD WORKER");
        drawFormatProgressBody();
      }
      if (now - formatProgressShownAt_ < 1000U) return;
      Serial.println("[FORMAT-UI] Preparation dwell complete; requesting worker start");
      formatStartPending_ = false;
      formatProgressShownAt_ = 0;
      formatPreparingFrameAt_ = 0;
      StorageSnapshot refreshed = storage_;
      const bool ok = storageProvider_ != nullptr &&
          storageProvider_(StorageCommand::FormatStart, refreshed, nullptr);
      Serial.printf("[FORMAT-UI] Worker start returned: %s active=%s\n",
                    ok ? "OK" : "FAILED", refreshed.formatActive ? "YES" : "NO");
      storage_ = refreshed;
      sdMounted_ = storage_.sdMounted;
      if (!ok) {
        storage_.formatActive = false;
        storage_.formatFinished = true;
        storage_.formatSuccess = false;
        std::snprintf(storage_.formatStage, sizeof(storage_.formatStage), "%s",
                      "FORMAT START FAILED");
        std::snprintf(storage_.formatCurrentItem, sizeof(storage_.formatCurrentItem), "%s",
                      "CHECK SD / RETRY");
        formatFinishedAt_ = now;
        playSoundEvent(SoundEvent::Error, errorChime_);
        drawFormatProgressBody();
      }
      lastFormatPollAt_ = now;
    }
    if (now - lastFormatPollAt_ >= 200U) {
      refreshStorageSnapshot(StorageCommand::FormatPoll);
      lastFormatPollAt_ = now;
      formatSpinnerFrame_ = static_cast<uint8_t>((formatSpinnerFrame_ + 1U) & 0x07U);
      drawFormatProgressBody();
      if (storage_.formatFinished && formatFinishedAt_ == 0U) {
        formatFinishedAt_ = now;
        if (!storage_.formatSuccess) {
          playSoundEvent(SoundEvent::Error, errorChime_);
        }
      }
    }
    if (now - formatTraceAt_ >= 1000U) {
      formatTraceAt_ = now;
      Serial.printf("[FORMAT-UI] stage=%s progress=%u active=%s finished=%s elapsed=%lu ms\n",
                    storage_.formatStage,
                    static_cast<unsigned>(storage_.formatProgressPercent),
                    storage_.formatActive ? "YES" : "NO",
                    storage_.formatFinished ? "YES" : "NO",
                    static_cast<unsigned long>(storage_.formatElapsedMs));
    }
    if (formatFinishedAt_ != 0U && now - formatFinishedAt_ >= 1100U) {
      std::snprintf(storageMessage_, sizeof(storageMessage_), "%s",
                    storage_.formatSuccess ? "SD ERASED" : "FORMAT FAILED");
      storageMessageUntil_ = now + 3200U;
      formatFinishedAt_ = 0U;
      refreshStorageSnapshot(StorageCommand::Snapshot);
      transitionTo(Screen::Storage, false);
    }
    return;
  }

  if (screen_ == Screen::Storage) {
    if (now - lastStorageRefreshAt_ >= 750U) {
      const uint32_t previousVersion = storage_.stateVersion;
      const bool previousMounted = storage_.sdMounted;
      const bool previousRecovery = storage_.sdRecoveryActive;
      refreshStorageSnapshot(StorageCommand::Snapshot);
      lastStorageRefreshAt_ = now;
      if (storage_.stateVersion != previousVersion || storage_.sdMounted != previousMounted ||
          storage_.sdRecoveryActive != previousRecovery ||
          (storageMessageUntil_ != 0U && static_cast<int32_t>(now - storageMessageUntil_) >= 0)) {
        if (storageMessageUntil_ != 0U && static_cast<int32_t>(now - storageMessageUntil_) >= 0) {
          storageMessage_[0] = '\0';
          storageMessageUntil_ = 0;
        }
        drawStorageScreen();
      }
    }
    return;
  }

  if (screen_ != Screen::Main) {
    return;
  }

  const uint8_t frameCount = animationFrameCount(selected_);
  const bool atCycleEnd = animationFrame_ + 1U >= frameCount;
  const uint32_t interval = atCycleEnd
      ? animationRepeatDelayMs(selected_)
      : animationIntervalMs(selected_);

  if (now - lastAnimationAt_ < interval) {
    return;
  }

  lastAnimationAt_ = now;
  const uint8_t previousFrame = animationFrame_;
  animationFrame_ = atCycleEnd
      ? animationRestartFrame(selected_)
      : static_cast<uint8_t>(animationFrame_ + 1U);
  drawAnimationTransition(previousFrame, animationFrame_);
}

void MainMenu::drawStaticChrome() {
  display_.fillScreen(kBlack);
  drawStatusBar();
  drawHeader();
}

void MainMenu::drawStatusBar() {
  display_.fillRect(0, 0, 240, 20, kStatus);
  display_.drawFastHLine(0, 19, 240, kStatusLine);

  const uint16_t sdColor = sdMounted_ ? kWhite : kDim;

  // Clean native-drawn microSD outline. The clipped upper-left corner,
  // exposed contacts and compact SD mark remain distinct at 240x320.
  // The 15px SD icon and 10px battery share one vertical center, 2px
  // lower than the previous status-bar placement.
  constexpr int16_t kStatusIconCenter = 11;
  constexpr int16_t sdX = 7;
  constexpr int16_t sdY = kStatusIconCenter - 7;
  display_.drawFastHLine(sdX + 4, sdY, 11, sdColor);
  display_.drawLine(sdX + 4, sdY, sdX, sdY + 4, sdColor);
  display_.drawFastVLine(sdX, sdY + 4, 11, sdColor);
  display_.drawFastHLine(sdX, sdY + 14, 16, sdColor);
  display_.drawFastVLine(sdX + 15, sdY + 2, 13, sdColor);
  display_.drawLine(sdX + 14, sdY, sdX + 15, sdY + 2, sdColor);

  display_.fillRect(sdX + 6, sdY + 2, 1, 3, sdColor);
  display_.fillRect(sdX + 8, sdY + 2, 1, 3, sdColor);
  display_.fillRect(sdX + 10, sdY + 2, 1, 3, sdColor);
  display_.fillRect(sdX + 12, sdY + 2, 1, 3, sdColor);

  constexpr uint8_t sRows[5] = {0x07, 0x04, 0x07, 0x01, 0x07};
  constexpr uint8_t dRows[5] = {0x06, 0x05, 0x05, 0x05, 0x06};
  for (uint8_t row = 0; row < 5; ++row) {
    for (uint8_t column = 0; column < 3; ++column) {
      if ((sRows[row] & (1U << (2U - column))) != 0) {
        display_.drawPixel(sdX + 4 + column, sdY + 8 + row, sdColor);
      }
      if ((dRows[row] & (1U << (2U - column))) != 0) {
        display_.drawPixel(sdX + 9 + column, sdY + 8 + row, sdColor);
      }
    }
  }

  const uint16_t normalBatteryColor =
      (battery_.valid && battery_.percentValid)
          ? batteryLevelColor(battery_.percent) : kDim;
  const uint16_t batteryStatusColor = battery_.externalPower
      ? kSignalGreen : normalBatteryColor;

  char batteryPercent[8] = "--%";
  if (battery_.valid && battery_.percentValid) {
    std::snprintf(batteryPercent, sizeof(batteryPercent), "%u%%",
                  static_cast<unsigned>(battery_.percent));
  }

  // Keep the percentage tight against the battery pack. The charging bolt is
  // drawn to the LEFT of the percentage, so unplugged mode has no empty gap.
  constexpr int16_t batteryX = 210;
  constexpr int16_t percentRight = batteryX - 5;
  const int16_t percentWidth = measureTechText(batteryPercent, 1, 1);
  const int16_t percentX =
      static_cast<int16_t>(percentRight - percentWidth);
  constexpr int16_t batteryY = kStatusIconCenter - 5;
  drawTechText(percentX, static_cast<int16_t>(batteryY + 1), batteryPercent,
               batteryStatusColor, 1, 1);

  if (battery_.externalPower) {
    constexpr int16_t boltXOffset = 9;
    const int16_t boltX = static_cast<int16_t>(percentX - boltXOffset);
    const int16_t boltY = static_cast<int16_t>(batteryY - 1);
    display_.fillTriangle(boltX + 4, boltY,
                          boltX, boltY + 6,
                          boltX + 3, boltY + 6,
                          kSignalGreen);
    display_.fillTriangle(boltX + 3, boltY + 4,
                          boltX + 6, boltY + 4,
                          boltX + 1, boltY + 11,
                          kSignalGreen);
  }

  display_.drawRoundRect(batteryX, batteryY, 23, 10, 2, batteryStatusColor);
  display_.fillRect(batteryX + 23, batteryY + 3, 3, 4, batteryStatusColor);
  if (battery_.valid && battery_.percentValid && battery_.percent > 0U) {
    const int16_t fillWidth = static_cast<int16_t>(
        (19U * battery_.percent + 99U) / 100U);
    display_.fillRect(batteryX + 2, batteryY + 2, fillWidth, 6,
                      batteryStatusColor);
  }

  uint8_t clockHour = 0;
  uint8_t clockMinute = 0;
  if (showStatusClock_ && localStatusClock(clockHour, clockMinute)) {
    char clockText[12];
    formatStatusClock(clockHour, clockMinute, clockText, sizeof(clockText));
    const int16_t clockWidth = measureTechText(clockText, 1, 1);
    drawTechText(static_cast<int16_t>(120 - clockWidth / 2), 8, clockText,
                 kLabel, 1, 1);
    drawnClockMinute_ = clockMinute;
  }
}

void MainMenu::drawHeader() {
  drawTechText(10, 27, "SKULLBREAKER", kWhite, 2, 2);
  drawTechText(11, 49, "V2 // SELECT MODULE", kSoft, 1, 1);
  display_.drawFastHLine(10, 61, 220, kStatusLine);
}

void MainMenu::moveUp() {
  if (launchActive_) return;
  if (wakeIfScreenSaverActive()) return;
  recordActivity();
  if (screen_ == Screen::Main) {
    uint8_t next = selected_;
    switch (selected_) {
      case 0: case 1: next = 6; break;
      case 2: case 3: case 4: case 5: next = selected_ - 2; break;
      case 6: next = 4; break;
      default: next = 0; break;
    }
    setSelection(next); return;
  }
  if (screen_ == Screen::FileManager) {
    if (fileManager_.entryCount > 0) {
      fileSelected_ = fileSelected_ == 0
          ? static_cast<uint8_t>(fileManager_.entryCount - 1U)
          : static_cast<uint8_t>(fileSelected_ - 1U);
      clampFileManagerSelection();
      drawFileManagerScreen();
      playSoundEvent(SoundEvent::Selection, selectionChime_);
    }
    return;
  }
  if (screen_ == Screen::FileActions) {
    if (fileActionSelected_ > 0) --fileActionSelected_;
    drawFileActionsScreen();
    return;
  }
  if (screen_ == Screen::FileRenameKeyboard ||
      screen_ == Screen::WifiSSIDKeyboard ||
      screen_ == Screen::WifiPasswordKeyboard ||
      screen_ == Screen::SwiftPairMessageKeyboard) {
    moveKeyboard(0, -1);
    return;
  }
  if (screen_ == Screen::FileViewer) {
    if (fileTextScrollLine_ > 0U) --fileTextScrollLine_;
    drawFileViewerBody();
    return;
  }
  if (screen_ == Screen::FileDeleteConfirm) {
    const uint8_t previous = fileDeleteSelected_;
    fileDeleteSelected_ = 0;
    redrawFileDeleteChoice(previous, fileDeleteSelected_);
    return;
  }
  if (screen_ == Screen::Settings) {
    const uint8_t previous=settingsSelected_;
    settingsSelected_=settingsSelected_==0?kSettingsItemCount-1:settingsSelected_-1;
    drawSettingsRow(previous,false); drawSettingsRow(settingsSelected_,true);
    presentRegion(9, static_cast<int16_t>(48 + previous * 24), 222, 24);
    presentRegion(9, static_cast<int16_t>(48 + settingsSelected_ * 24), 222, 24);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::DisplaySettings) {
    const uint8_t previous=displaySelected_;
    displaySelected_=adjacentEnabledSetting(displaySelected_, -1,
        kDisplaySettingCount, &MainMenu::displaySettingEnabled);
    drawDisplaySettingRow(previous,false); drawDisplaySettingRow(displaySelected_,true);
    presentRegion(9, static_cast<int16_t>(47 + previous * 30), 222, 28);
    presentRegion(9, static_cast<int16_t>(47 + displaySelected_ * 30), 222, 28);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiConfigSettings) {
    const uint8_t previous=wifiSettingsSelected_;
    wifiSettingsSelected_=adjacentEnabledSetting(wifiSettingsSelected_, -1,
        kWifiSettingCount, &MainMenu::wifiConfigSettingEnabled);
    drawWifiConfigSettingRow(previous,false); drawWifiConfigSettingRow(wifiSettingsSelected_,true);
    presentRegion(9, static_cast<int16_t>(53 + previous * 40), 222, 38);
    presentRegion(9, static_cast<int16_t>(53 + wifiSettingsSelected_ * 40), 222, 38);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SoundSettings) {
    const uint8_t previous=soundSelected_;
    soundSelected_=adjacentEnabledSetting(soundSelected_, -1,
        kSoundSettingCount, &MainMenu::soundSettingEnabled);
    drawSoundSettingRow(previous,false); drawSoundSettingRow(soundSelected_,true);
    presentRegion(9, static_cast<int16_t>(48 + previous * 24), 222, 24);
    presentRegion(9, static_cast<int16_t>(48 + soundSelected_ * 24), 222, 24);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::LedSettings) {
    const uint8_t previous = ledSelected_;
    ledSelected_ = adjacentEnabledSetting(ledSelected_, -1,
        kLedSettingCount, &MainMenu::ledSettingEnabled);
    drawLedSettingRow(previous, false);
    drawLedSettingRow(ledSelected_, true);
    presentRegion(9, static_cast<int16_t>(48 + previous * 24), 222, 24);
    presentRegion(9, static_cast<int16_t>(48 + ledSelected_ * 24), 222, 24);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiSettings) {
    wifiHomeSelected_ = wifiHomeSelected_ == 0 ? kWifiHomeItemCount - 1 : wifiHomeSelected_ - 1;
    drawWifiHomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiSniffers) {
    wifiSnifferSelected_ = wifiSnifferSelected_ == 0 ? kWifiSnifferCount - 1 : wifiSnifferSelected_ - 1;
    if (wifiSnifferSelected_ < wifiSnifferScroll_) wifiSnifferScroll_ = wifiSnifferSelected_;
    if (wifiSnifferSelected_ == kWifiSnifferCount - 1) wifiSnifferScroll_ = kWifiSnifferCount - kWifiVisibleRows;
    drawWifiSnifferMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiAttacks) {
    wifiAttackSelected_ = wifiAttackSelected_ == 0 ? kWifiAttackCount - 1 : wifiAttackSelected_ - 1;
    if (wifiAttackSelected_ < wifiAttackScroll_) wifiAttackScroll_ = wifiAttackSelected_;
    if (wifiAttackSelected_ == kWifiAttackCount - 1) {
      wifiAttackScroll_ = static_cast<uint8_t>(kWifiAttackCount - kWifiAttackVisibleRows);
    }
    drawWifiAttackMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzTool) {
    if (subGhzSnapshot_.tool == SubGhzToolId::OokMonitor &&
        subGhzSnapshot_.ookCaptureComplete) {
      if (subGhzOokZoom_ < 8U) ++subGhzOokZoom_;
    } else {
      refreshSubGhzSnapshot(SubGhzCommand::PreviousModulation);
      resetSubGhzWaterfall();
    }
    drawSubGhzToolBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzHome) {
    subGhzHomeSelected_ = subGhzHomeSelected_ == 0U
        ? kSubGhzHomeItemCount - 1U
        : static_cast<uint8_t>(subGhzHomeSelected_ - 1U);
    drawSubGhzHomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzSniffers) {
    subGhzSnifferSelected_ = subGhzSnifferSelected_ == 0U
        ? kSubGhzSnifferCount - 1U
        : static_cast<uint8_t>(subGhzSnifferSelected_ - 1U);
    if (subGhzSnifferSelected_ < subGhzSnifferScroll_) {
      subGhzSnifferScroll_ = subGhzSnifferSelected_;
    }
    if (subGhzSnifferSelected_ == kSubGhzSnifferCount - 1U) {
      subGhzSnifferScroll_ = kSubGhzSnifferCount - kSubGhzVisibleRows;
    }
    drawSubGhzSnifferMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzTransmitters) {
    subGhzTransmitterSelected_ = subGhzTransmitterSelected_ == 0U
        ? kSubGhzTransmissionCount - 1U
        : static_cast<uint8_t>(subGhzTransmitterSelected_ - 1U);
    drawSubGhzTransmitterMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzJammer) {
    subGhzJammerSelected_ = subGhzJammerSelected_ == 0U
        ? kSubGhzJammerSettingCount - 1U
        : static_cast<uint8_t>(subGhzJammerSelected_ - 1U);
    drawSubGhzJammerBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzReplay) {
    subGhzReplaySelected_ = subGhzReplaySelected_ == 0U
        ? kSubGhzReplaySettingCount - 1U
        : static_cast<uint8_t>(subGhzReplaySelected_ - 1U);
    drawSubGhzReplayBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzTransmit) {
    subGhzTransmitSelected_ = subGhzTransmitSelected_ == 0U
        ? kSubGhzTransmitSettingCount - 1U
        : static_cast<uint8_t>(subGhzTransmitSelected_ - 1U);
    drawSubGhzTransmitBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzSavedFiles) {
    if (subGhzFileCount_ > 0) {
      subGhzFileSelected_ = subGhzFileSelected_ == 0 ? subGhzFileCount_ - 1 : subGhzFileSelected_ - 1;
      constexpr uint8_t kVisibleFiles = 7;
      if (subGhzFileSelected_ < subGhzFileScroll_) {
        subGhzFileScroll_ = subGhzFileSelected_;
      }
      if (subGhzFileSelected_ >= subGhzFileScroll_ + kVisibleFiles) {
        subGhzFileScroll_ = subGhzFileSelected_ - kVisibleFiles + 1;
      }
    }
    drawSubGhzSavedFilesScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Home) {
    ghz24HomeSelected_ = ghz24HomeSelected_ == 0
        ? kGhz24HomeItemCount - 1U
        : static_cast<uint8_t>(ghz24HomeSelected_ - 1U);
    drawGhz24HomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Sniffers) {
    ghz24SnifferSelected_ = ghz24SnifferSelected_ == 0
        ? kGhz24SnifferCount - 1U
        : static_cast<uint8_t>(ghz24SnifferSelected_ - 1U);
    if (ghz24SnifferSelected_ < ghz24SnifferScroll_) {
      ghz24SnifferScroll_ = ghz24SnifferSelected_;
    }
    if (ghz24SnifferSelected_ == kGhz24SnifferCount - 1U &&
        kGhz24SnifferCount > kGhz24VisibleRows) {
      ghz24SnifferScroll_ = kGhz24SnifferCount - kGhz24VisibleRows;
    }
    drawGhz24SnifferMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Attacks) {
    ghz24AttackSelected_ = ghz24AttackSelected_ == 0
        ? kGhz24AttackCount - 1U
        : static_cast<uint8_t>(ghz24AttackSelected_ - 1U);
    drawGhz24AttackMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Jammer && !jammerSnapshot_.running) {
    constexpr uint8_t kJammerSettingCount = 2;
    jammerSettingSelected_ = jammerSettingSelected_ == 0
        ? kJammerSettingCount - 1U
        : static_cast<uint8_t>(jammerSettingSelected_ - 1U);
    drawGhz24JammerBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24ProtoKill && !protoKillSnapshot_.running) {
    constexpr uint8_t kProtoKillSettingCount = 3;
    protoKillSelected_ = protoKillSelected_ == 0
        ? kProtoKillSettingCount - 1U
        : static_cast<uint8_t>(protoKillSelected_ - 1U);
    drawProtoKillBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BluetoothHome) {
    bluetoothHomeSelected_ = bluetoothHomeSelected_ == 0 ? kBluetoothHomeItemCount - 1 : bluetoothHomeSelected_ - 1;
    drawBluetoothHomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BluetoothSniffers) {
    if (bluetoothSnifferSelected_ > 0) --bluetoothSnifferSelected_;
    if (bluetoothSnifferSelected_ < bluetoothSnifferScroll_) {
      bluetoothSnifferScroll_ = bluetoothSnifferSelected_;
    }
    drawBluetoothSnifferMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BluetoothAttacks) {
    bluetoothAttackSelected_ = bluetoothAttackSelected_ == 0
        ? kBluetoothAttackCount - 1 : bluetoothAttackSelected_ - 1;
    if (bluetoothAttackSelected_ == kBluetoothAttackCount - 1) {
      bluetoothAttackScroll_ = static_cast<uint8_t>(
          kBluetoothAttackCount > kBluetoothAttackVisibleRows
              ? kBluetoothAttackCount - kBluetoothAttackVisibleRows
              : 0);
    } else if (bluetoothAttackSelected_ < bluetoothAttackScroll_) {
      bluetoothAttackScroll_ = bluetoothAttackSelected_;
    }
    drawBluetoothAttackMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BLESpooferMenu) {
    const int total = getBLESpooferDeviceCount();
    constexpr uint8_t kSpooferVis = 7;
    bleSpooferSelected_ = bleSpooferSelected_ == 0
        ? static_cast<uint8_t>(total - 1) : bleSpooferSelected_ - 1;
    // When wrapping to bottom, scroll to show the last item
    if (bleSpooferSelected_ == static_cast<uint8_t>(total - 1)) {
      bleSpooferScroll_ = static_cast<uint8_t>(
          total > kSpooferVis ? total - kSpooferVis : 0);
    } else if (bleSpooferSelected_ < bleSpooferScroll_) {
      bleSpooferScroll_ = bleSpooferSelected_;
    }
    drawBLESpooferMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BluetoothManufacturers) {
    if (bluetoothManufacturerSelected_ > 0) --bluetoothManufacturerSelected_;
    if (bluetoothManufacturerSelected_ < bluetoothManufacturerScroll_) {
      bluetoothManufacturerScroll_ = bluetoothManufacturerSelected_;
    }
    drawBluetoothManufacturerMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BluetoothTool && bluetoothSnapshot_.entryCount > 0) {
    if (bluetoothSnapshot_.tool == BluetoothToolId::Radar) {
      bluetoothToolSelected_ = bluetoothToolSelected_ == 0
          ? static_cast<uint8_t>(bluetoothSnapshot_.entryCount - 1U)
          : static_cast<uint8_t>(bluetoothToolSelected_ - 1U);
    } else if (bluetoothToolSelected_ > 0) {
      --bluetoothToolSelected_;
    }
    const uint8_t visibleRows = bluetoothVisibleEntryRows();
    if (bluetoothToolSelected_ < bluetoothToolScroll_) {
      bluetoothToolScroll_ = bluetoothToolSelected_;
    }
    bluetoothToolAnchorRow_ = static_cast<uint8_t>(bluetoothToolSelected_ - bluetoothToolScroll_);
    if (bluetoothToolAnchorRow_ >= visibleRows) bluetoothToolAnchorRow_ = visibleRows - 1U;
    rememberBluetoothToolSelection();
    drawBluetoothToolBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiTool && wifiToolUsesEntryList() && wifiSnapshot_.entryCount > 0) {
    wifiListFocusActive_ = true;
    if (wifiToolSelected_ > 0) --wifiToolSelected_;
    const uint8_t visibleRows = wifiVisibleEntryRows();
    if (wifiToolSelected_ < wifiToolScroll_) wifiToolScroll_ = wifiToolSelected_;
    wifiToolAnchorRow_ = static_cast<uint8_t>(wifiToolSelected_ - wifiToolScroll_);
    if (wifiToolAnchorRow_ >= visibleRows) wifiToolAnchorRow_ = visibleRows - 1U;
    rememberWifiToolSelection();
    drawWifiToolBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Tools) {
    toolsSelected_ = toolsSelected_ == 0 ? kToolCount - 1 : toolsSelected_ - 1;
    drawToolsScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::GpsHome) {
    gpsHomeSelected_ = gpsHomeSelected_ == 0
        ? kGpsHomeItemCount - 1U
        : static_cast<uint8_t>(gpsHomeSelected_ - 1U);
    drawGpsHomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::GpsWardriveMenu) {
    gpsWardriveSelected_ = gpsWardriveSelected_ == 0
        ? kGpsWardriveItemCount - 1U
        : static_cast<uint8_t>(gpsWardriveSelected_ - 1U);
    drawGpsWardriveMenuScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::GpsSettings) {
    gpsSettingsSelected_ = gpsSettingsSelected_ == 0
        ? kGpsSettingCount - 1U
        : static_cast<uint8_t>(gpsSettingsSelected_ - 1U);
    if (gpsSettingsSelected_ < gpsSettingsScroll_) {
      gpsSettingsScroll_ = gpsSettingsSelected_;
    }
    if (gpsSettingsSelected_ >= gpsSettingsScroll_ + kGpsSettingVisible) {
      gpsSettingsScroll_ = static_cast<uint8_t>(
          gpsSettingsSelected_ + 1U - kGpsSettingVisible);
    }
    drawGpsSettingsScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::RubberDuckyHome) {
    rubberDuckyHomeSelected_ = rubberDuckyHomeSelected_ == 0
        ? kRubberDuckyHomeItemCount - 1U
        : static_cast<uint8_t>(rubberDuckyHomeSelected_ - 1U);
    drawRubberDuckyHomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::RubberDuckyPayloads) {
    uint8_t next = rubberDuckyPayloadsSelected_;
    if (rubberDuckyFindAdjacentPayload(fileManager_, rubberDuckyPayloadsSelected_, -1, next)) {
      rubberDuckyPayloadsSelected_ = next;
      const int16_t ordinal = rubberDuckyPayloadOrdinal(fileManager_, next);
      if (ordinal >= 0 && ordinal < rubberDuckyPayloadsScroll_) {
        rubberDuckyPayloadsScroll_ = static_cast<uint8_t>(ordinal);
      } else if (ordinal >= 0 && ordinal >=
                 static_cast<int16_t>(rubberDuckyPayloadsScroll_ + kRubberDuckyPayloadVisibleRows)) {
        rubberDuckyPayloadsScroll_ = static_cast<uint8_t>(
            ordinal - kRubberDuckyPayloadVisibleRows + 1);
      }
      drawRubberDuckyPayloadsScreen();
      playSoundEvent(SoundEvent::Selection, selectionChime_);
    }
    return;
  }
  if (screen_ == Screen::FindMyLab) {
    findMyLabSelected_ = findMyLabSelected_ == 0
        ? kFindMyLabActionCount - 1 : findMyLabSelected_ - 1;
    drawFindMyLabBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::IrTools) {
    irSelected_ = irSelected_ == 0 ? kIrActionCount - 1 : irSelected_ - 1;
    drawIrToolsBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::IrRawView) {
    handleIrMoveUp();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Storage) {
    const uint8_t previous = storageSelected_;
    storageSelected_ = storageSelected_ == 0 ? kStorageActionCount - 1 : storageSelected_ - 1;
    drawStorageActionRow(previous, false); drawStorageActionRow(storageSelected_, true);
    presentRegion(9, static_cast<int16_t>(163 + previous * 27), 222, 27);
    presentRegion(9, static_cast<int16_t>(163 + storageSelected_ * 27), 222, 27);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::About) {
    const uint8_t previous=aboutSelected_;
    aboutSelected_=aboutSelected_==0?kAboutActionCount-1:aboutSelected_-1;
    drawAboutActionRow(previous,false); drawAboutActionRow(aboutSelected_,true);
    presentRegion(9, static_cast<int16_t>(257 + previous * 30), 222, 29);
    presentRegion(9, static_cast<int16_t>(257 + aboutSelected_ * 30), 222, 29);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::FormatConfirm) {
    const uint8_t previous = formatSelected_;
    formatSelected_ ^= 1U;
    redrawFormatChoice(previous, formatSelected_);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::RebootConfirm) {
    const uint8_t previous = rebootSelected_;
    rebootSelected_ ^= 1U;
    redrawRebootChoice(previous, rebootSelected_);
    return;
  }
  if (screen_ == Screen::ResetConfirm) {
    const uint8_t previous = resetSelected_;
    resetSelected_ = 0;
    redrawResetChoice(previous, resetSelected_);
  }
}



void MainMenu::moveDown() {
  if (launchActive_) return;
  if (wakeIfScreenSaverActive()) return;
  recordActivity();
  if (screen_ == Screen::Main) {
    uint8_t next=selected_;
    switch(selected_) {
      case 0: case 1: case 2: case 3: next=selected_+2; break;
      case 4: case 5: next=6; break;
      case 6: next=0; break;
      default: next=0; break;
    }
    setSelection(next); return;
  }
  if (screen_ == Screen::FileManager) {
    if (fileManager_.entryCount > 0) {
      fileSelected_ = static_cast<uint8_t>((fileSelected_ + 1U) % fileManager_.entryCount);
      clampFileManagerSelection();
      drawFileManagerScreen();
      playSoundEvent(SoundEvent::Selection, selectionChime_);
    }
    return;
  }
  if (screen_ == Screen::FileActions) {
    if (fileActionSelected_ < 1U) ++fileActionSelected_;
    drawFileActionsScreen();
    return;
  }
  if (screen_ == Screen::FileRenameKeyboard ||
      screen_ == Screen::WifiSSIDKeyboard ||
      screen_ == Screen::WifiPasswordKeyboard ||
      screen_ == Screen::SwiftPairMessageKeyboard) {
    moveKeyboard(0, 1);
    return;
  }
  if (screen_ == Screen::FileViewer) {
    constexpr uint16_t kViewerRows = 15;
    if (fileTextLineCount_ > kViewerRows && fileTextScrollLine_ + kViewerRows < fileTextLineCount_) {
      ++fileTextScrollLine_;
    }
    drawFileViewerBody();
    return;
  }
  if (screen_ == Screen::FileDeleteConfirm) {
    const uint8_t previous = fileDeleteSelected_;
    fileDeleteSelected_ = 1;
    redrawFileDeleteChoice(previous, fileDeleteSelected_);
    return;
  }
  if (screen_ == Screen::Settings) {
    const uint8_t previous=settingsSelected_;
    settingsSelected_=static_cast<uint8_t>((settingsSelected_+1U)%kSettingsItemCount);
    drawSettingsRow(previous,false); drawSettingsRow(settingsSelected_,true);
    presentRegion(9, static_cast<int16_t>(48 + previous * 24), 222, 24);
    presentRegion(9, static_cast<int16_t>(48 + settingsSelected_ * 24), 222, 24);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::DisplaySettings) {
    const uint8_t previous=displaySelected_;
    displaySelected_=adjacentEnabledSetting(displaySelected_, 1,
        kDisplaySettingCount, &MainMenu::displaySettingEnabled);
    drawDisplaySettingRow(previous,false); drawDisplaySettingRow(displaySelected_,true);
    presentRegion(9, static_cast<int16_t>(47 + previous * 30), 222, 28);
    presentRegion(9, static_cast<int16_t>(47 + displaySelected_ * 30), 222, 28);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiConfigSettings) {
    const uint8_t previous=wifiSettingsSelected_;
    wifiSettingsSelected_=adjacentEnabledSetting(wifiSettingsSelected_, 1,
        kWifiSettingCount, &MainMenu::wifiConfigSettingEnabled);
    drawWifiConfigSettingRow(previous,false); drawWifiConfigSettingRow(wifiSettingsSelected_,true);
    presentRegion(9, static_cast<int16_t>(53 + previous * 40), 222, 38);
    presentRegion(9, static_cast<int16_t>(53 + wifiSettingsSelected_ * 40), 222, 38);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SoundSettings) {
    const uint8_t previous=soundSelected_;
    soundSelected_=adjacentEnabledSetting(soundSelected_, 1,
        kSoundSettingCount, &MainMenu::soundSettingEnabled);
    drawSoundSettingRow(previous,false); drawSoundSettingRow(soundSelected_,true);
    presentRegion(9, static_cast<int16_t>(48 + previous * 24), 222, 24);
    presentRegion(9, static_cast<int16_t>(48 + soundSelected_ * 24), 222, 24);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::LedSettings) {
    const uint8_t previous = ledSelected_;
    ledSelected_ = adjacentEnabledSetting(ledSelected_, 1,
        kLedSettingCount, &MainMenu::ledSettingEnabled);
    drawLedSettingRow(previous, false);
    drawLedSettingRow(ledSelected_, true);
    presentRegion(9, static_cast<int16_t>(48 + previous * 24), 222, 24);
    presentRegion(9, static_cast<int16_t>(48 + ledSelected_ * 24), 222, 24);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiSettings) {
    wifiHomeSelected_ = static_cast<uint8_t>((wifiHomeSelected_ + 1U) % kWifiHomeItemCount);
    drawWifiHomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiSniffers) {
    wifiSnifferSelected_ = static_cast<uint8_t>((wifiSnifferSelected_ + 1U) % kWifiSnifferCount);
    if (wifiSnifferSelected_ >= wifiSnifferScroll_ + kWifiVisibleRows) {
      wifiSnifferScroll_ = static_cast<uint8_t>(wifiSnifferSelected_ - kWifiVisibleRows + 1U);
    }
    if (wifiSnifferSelected_ == 0) wifiSnifferScroll_ = 0;
    drawWifiSnifferMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiAttacks) {
    wifiAttackSelected_ = static_cast<uint8_t>((wifiAttackSelected_ + 1U) % kWifiAttackCount);
    if (wifiAttackSelected_ >= wifiAttackScroll_ + kWifiAttackVisibleRows) {
      wifiAttackScroll_ = static_cast<uint8_t>(wifiAttackSelected_ - kWifiAttackVisibleRows + 1U);
    }
    if (wifiAttackSelected_ == 0) wifiAttackScroll_ = 0;
    drawWifiAttackMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzTool) {
    if (subGhzSnapshot_.tool == SubGhzToolId::OokMonitor &&
        subGhzSnapshot_.ookCaptureComplete) {
      if (subGhzOokZoom_ > 1U) --subGhzOokZoom_;
    } else {
      refreshSubGhzSnapshot(SubGhzCommand::NextModulation);
      resetSubGhzWaterfall();
    }
    drawSubGhzToolBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzHome) {
    subGhzHomeSelected_ = static_cast<uint8_t>(
        (subGhzHomeSelected_ + 1U) % kSubGhzHomeItemCount);
    drawSubGhzHomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzSniffers) {
    subGhzSnifferSelected_ = static_cast<uint8_t>(
        (subGhzSnifferSelected_ + 1U) % kSubGhzSnifferCount);
    if (subGhzSnifferSelected_ >=
        subGhzSnifferScroll_ + kSubGhzVisibleRows) {
      subGhzSnifferScroll_ = static_cast<uint8_t>(
          subGhzSnifferSelected_ - kSubGhzVisibleRows + 1U);
    }
    if (subGhzSnifferSelected_ == 0U) subGhzSnifferScroll_ = 0U;
    drawSubGhzSnifferMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzTransmitters) {
    subGhzTransmitterSelected_ = static_cast<uint8_t>(
        (subGhzTransmitterSelected_ + 1U) % kSubGhzTransmissionCount);
    drawSubGhzTransmitterMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzJammer) {
    subGhzJammerSelected_ = static_cast<uint8_t>(
        (subGhzJammerSelected_ + 1U) % kSubGhzJammerSettingCount);
    drawSubGhzJammerBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzReplay) {
    subGhzReplaySelected_ = static_cast<uint8_t>(
        (subGhzReplaySelected_ + 1U) % kSubGhzReplaySettingCount);
    drawSubGhzReplayBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzTransmit) {
    subGhzTransmitSelected_ = static_cast<uint8_t>(
        (subGhzTransmitSelected_ + 1U) % kSubGhzTransmitSettingCount);
    drawSubGhzTransmitBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzSavedFiles) {
    if (subGhzFileCount_ > 0) {
      subGhzFileSelected_ = (subGhzFileSelected_ + 1) % subGhzFileCount_;
      constexpr uint8_t kVisibleFiles = 7;
      if (subGhzFileSelected_ >= subGhzFileScroll_ + kVisibleFiles) {
        subGhzFileScroll_ = subGhzFileSelected_ - kVisibleFiles + 1;
      }
      if (subGhzFileSelected_ == 0) subGhzFileScroll_ = 0;
    }
    drawSubGhzSavedFilesScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Home) {
    ghz24HomeSelected_ = static_cast<uint8_t>(
        (ghz24HomeSelected_ + 1U) % kGhz24HomeItemCount);
    drawGhz24HomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Sniffers) {
    ghz24SnifferSelected_ = static_cast<uint8_t>(
        (ghz24SnifferSelected_ + 1U) % kGhz24SnifferCount);
    if (ghz24SnifferSelected_ >= ghz24SnifferScroll_ + kGhz24VisibleRows) {
      ghz24SnifferScroll_ = static_cast<uint8_t>(
          ghz24SnifferSelected_ - kGhz24VisibleRows + 1U);
    }
    if (ghz24SnifferSelected_ == 0U) ghz24SnifferScroll_ = 0U;
    drawGhz24SnifferMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Attacks) {
    ghz24AttackSelected_ = static_cast<uint8_t>(
        (ghz24AttackSelected_ + 1U) % kGhz24AttackCount);
    drawGhz24AttackMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Jammer && !jammerSnapshot_.running) {
    constexpr uint8_t kJammerSettingCount = 2;
    jammerSettingSelected_ = static_cast<uint8_t>(
        (jammerSettingSelected_ + 1U) % kJammerSettingCount);
    drawGhz24JammerBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24ProtoKill && !protoKillSnapshot_.running) {
    constexpr uint8_t kProtoKillSettingCount = 3;
    protoKillSelected_ = static_cast<uint8_t>(
        (protoKillSelected_ + 1U) % kProtoKillSettingCount);
    drawProtoKillBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BluetoothHome) {
    bluetoothHomeSelected_ = static_cast<uint8_t>((bluetoothHomeSelected_ + 1U) % kBluetoothHomeItemCount);
    drawBluetoothHomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BluetoothSniffers) {
    if (bluetoothSnifferSelected_ + 1U < kBluetoothSnifferCount) ++bluetoothSnifferSelected_;
    if (bluetoothSnifferSelected_ >= bluetoothSnifferScroll_ + kBluetoothVisibleRows) {
      bluetoothSnifferScroll_ = static_cast<uint8_t>(bluetoothSnifferSelected_ - kBluetoothVisibleRows + 1U);
    }
    drawBluetoothSnifferMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BluetoothAttacks) {
    bluetoothAttackSelected_ = static_cast<uint8_t>(
        (bluetoothAttackSelected_ + 1U) % kBluetoothAttackCount);
    if (bluetoothAttackSelected_ >= bluetoothAttackScroll_ + kBluetoothAttackVisibleRows) {
      bluetoothAttackScroll_ = static_cast<uint8_t>(
          bluetoothAttackSelected_ - kBluetoothAttackVisibleRows + 1U);
    }
    if (bluetoothAttackSelected_ == 0) bluetoothAttackScroll_ = 0;
    drawBluetoothAttackMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BLESpooferMenu) {
    const int total = getBLESpooferDeviceCount();
    bleSpooferSelected_ = static_cast<uint8_t>(
        (bleSpooferSelected_ + 1U) % static_cast<uint8_t>(total));
    constexpr uint8_t kSpooferVis = 7;
    if (bleSpooferSelected_ == 0) {
      bleSpooferScroll_ = 0;  // wrapped to top
    } else if (bleSpooferSelected_ >= bleSpooferScroll_ + kSpooferVis) {
      bleSpooferScroll_ = static_cast<uint8_t>(bleSpooferSelected_ - kSpooferVis + 1U);
    }
    drawBLESpooferMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BluetoothManufacturers) {
    const uint8_t count = bluetoothManufacturerFilterCount();
    if (bluetoothManufacturerSelected_ + 1U < count) ++bluetoothManufacturerSelected_;
    if (bluetoothManufacturerSelected_ >= bluetoothManufacturerScroll_ + kBluetoothVisibleRows) {
      bluetoothManufacturerScroll_ = static_cast<uint8_t>(
          bluetoothManufacturerSelected_ - kBluetoothVisibleRows + 1U);
    }
    drawBluetoothManufacturerMenu();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::BluetoothTool && bluetoothSnapshot_.entryCount > 0) {
    if (bluetoothSnapshot_.tool == BluetoothToolId::Radar) {
      bluetoothToolSelected_ = static_cast<uint8_t>(
          (bluetoothToolSelected_ + 1U) % bluetoothSnapshot_.entryCount);
    } else if (bluetoothToolSelected_ + 1U < bluetoothSnapshot_.entryCount) {
      ++bluetoothToolSelected_;
    }
    const uint8_t visibleRows = bluetoothVisibleEntryRows();
    if (bluetoothToolSelected_ >= bluetoothToolScroll_ + visibleRows) {
      bluetoothToolScroll_ = static_cast<uint8_t>(bluetoothToolSelected_ - visibleRows + 1U);
    }
    bluetoothToolAnchorRow_ = static_cast<uint8_t>(bluetoothToolSelected_ - bluetoothToolScroll_);
    if (bluetoothToolAnchorRow_ >= visibleRows) bluetoothToolAnchorRow_ = visibleRows - 1U;
    rememberBluetoothToolSelection();
    drawBluetoothToolBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiTool && wifiToolUsesEntryList() && wifiSnapshot_.entryCount > 0) {
    wifiListFocusActive_ = true;
    if (wifiToolSelected_ + 1U < wifiSnapshot_.entryCount) ++wifiToolSelected_;
    const uint8_t visibleRows = wifiVisibleEntryRows();
    if (wifiToolSelected_ >= wifiToolScroll_ + visibleRows) {
      wifiToolScroll_ = static_cast<uint8_t>(wifiToolSelected_ - visibleRows + 1U);
    }
    wifiToolAnchorRow_ = static_cast<uint8_t>(wifiToolSelected_ - wifiToolScroll_);
    if (wifiToolAnchorRow_ >= visibleRows) wifiToolAnchorRow_ = visibleRows - 1U;
    rememberWifiToolSelection();
    drawWifiToolBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Tools) {
    toolsSelected_ = static_cast<uint8_t>((toolsSelected_ + 1U) % kToolCount);
    drawToolsScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::GpsHome) {
    gpsHomeSelected_ = static_cast<uint8_t>(
        (gpsHomeSelected_ + 1U) % kGpsHomeItemCount);
    drawGpsHomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::GpsWardriveMenu) {
    gpsWardriveSelected_ = static_cast<uint8_t>(
        (gpsWardriveSelected_ + 1U) % kGpsWardriveItemCount);
    drawGpsWardriveMenuScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::GpsSettings) {
    gpsSettingsSelected_ = static_cast<uint8_t>(
        (gpsSettingsSelected_ + 1U) % kGpsSettingCount);
    if (gpsSettingsSelected_ < gpsSettingsScroll_) {
      gpsSettingsScroll_ = gpsSettingsSelected_;
    }
    if (gpsSettingsSelected_ >= gpsSettingsScroll_ + kGpsSettingVisible) {
      gpsSettingsScroll_ = static_cast<uint8_t>(
          gpsSettingsSelected_ + 1U - kGpsSettingVisible);
    }
    drawGpsSettingsScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::RubberDuckyHome) {
    rubberDuckyHomeSelected_ = static_cast<uint8_t>(
        (rubberDuckyHomeSelected_ + 1U) % kRubberDuckyHomeItemCount);
    drawRubberDuckyHomeScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::RubberDuckyPayloads) {
    uint8_t next = rubberDuckyPayloadsSelected_;
    if (rubberDuckyFindAdjacentPayload(fileManager_, rubberDuckyPayloadsSelected_, 1, next)) {
      rubberDuckyPayloadsSelected_ = next;
      const int16_t ordinal = rubberDuckyPayloadOrdinal(fileManager_, next);
      if (ordinal >= 0 && ordinal < rubberDuckyPayloadsScroll_) {
        rubberDuckyPayloadsScroll_ = static_cast<uint8_t>(ordinal);
      } else if (ordinal >= 0 && ordinal >=
                 static_cast<int16_t>(rubberDuckyPayloadsScroll_ + kRubberDuckyPayloadVisibleRows)) {
        rubberDuckyPayloadsScroll_ = static_cast<uint8_t>(
            ordinal - kRubberDuckyPayloadVisibleRows + 1);
      }
      drawRubberDuckyPayloadsScreen();
      playSoundEvent(SoundEvent::Selection, selectionChime_);
    }
    return;
  }
  if (screen_ == Screen::FindMyLab) {
    findMyLabSelected_ = static_cast<uint8_t>(
        (findMyLabSelected_ + 1U) % kFindMyLabActionCount);
    drawFindMyLabBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::IrTools) {
    irSelected_ = static_cast<uint8_t>((irSelected_ + 1U) % kIrActionCount);
    drawIrToolsBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::IrRawView) {
    handleIrMoveDown();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Storage) {
    const uint8_t previous = storageSelected_;
    storageSelected_ = static_cast<uint8_t>((storageSelected_ + 1U) % kStorageActionCount);
    drawStorageActionRow(previous, false); drawStorageActionRow(storageSelected_, true);
    presentRegion(9, static_cast<int16_t>(163 + previous * 27), 222, 27);
    presentRegion(9, static_cast<int16_t>(163 + storageSelected_ * 27), 222, 27);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::About) {
    const uint8_t previous=aboutSelected_;
    aboutSelected_=static_cast<uint8_t>((aboutSelected_+1U)%kAboutActionCount);
    drawAboutActionRow(previous,false); drawAboutActionRow(aboutSelected_,true);
    presentRegion(9, static_cast<int16_t>(257 + previous * 30), 222, 29);
    presentRegion(9, static_cast<int16_t>(257 + aboutSelected_ * 30), 222, 29);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::FormatConfirm) {
    const uint8_t previous = formatSelected_;
    formatSelected_ ^= 1U;
    redrawFormatChoice(previous, formatSelected_);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::RebootConfirm) {
    const uint8_t previous = rebootSelected_;
    rebootSelected_ ^= 1U;
    redrawRebootChoice(previous, rebootSelected_);
    return;
  }
  if (screen_ == Screen::ResetConfirm) {
    const uint8_t previous = resetSelected_;
    resetSelected_ = 1;
    redrawResetChoice(previous, resetSelected_);
  }
}



void MainMenu::moveLeft() {
  if (launchActive_) return;
  if (wakeIfScreenSaverActive()) return;
  recordActivity();
  if (screen_ == Screen::Main) { if (selected_ < 6) setSelection(selected_^1U); return; }
  if (screen_ == Screen::FileRenameKeyboard ||
      screen_ == Screen::WifiSSIDKeyboard ||
      screen_ == Screen::WifiPasswordKeyboard ||
      screen_ == Screen::SwiftPairMessageKeyboard) {
    moveKeyboard(-1, 0);
    return;
  }
  if (screen_ == Screen::FileViewer) {
    fileTextScrollLine_ = fileTextScrollLine_ > 12U ? static_cast<uint16_t>(fileTextScrollLine_ - 12U) : 0U;
    drawFileViewerBody();
    return;
  }
  if (screen_ == Screen::FileDeleteConfirm) {
    const uint8_t previous = fileDeleteSelected_;
    fileDeleteSelected_ = 0;
    redrawFileDeleteChoice(previous, fileDeleteSelected_);
    return;
  }
  if (screen_ == Screen::ResetConfirm) {
    const uint8_t previous = resetSelected_;
    resetSelected_ = 0;
    redrawResetChoice(previous, resetSelected_);
    return;
  }
  if (screen_ == Screen::DisplaySettings) { changeDisplaySetting(-1,false); return; }
  if (screen_ == Screen::GpsSettings) { changeGpsSetting(-1, false); return; }
  if (screen_ == Screen::SoundSettings) { changeSoundSetting(-1,false); return; }
  if (screen_ == Screen::LedSettings) { changeLedSetting(-1,false); return; }
  if (screen_ == Screen::SubGhzTool && subGhzSnapshot_.pageCount > 1U) {
    refreshSubGhzSnapshot(SubGhzCommand::PreviousBand);
    resetSubGhzWaterfall();
    drawSubGhzToolBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Tool && ghz24Snapshot_.pageCount > 1U) {
    refreshGhz24Snapshot(Ghz24Command::PreviousPage);
    drawGhz24ToolBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Jammer && !jammerSnapshot_.running && jammerProvider_ != nullptr) {
    switch (jammerSettingSelected_) {
      case 0: refreshJammerSnapshot(JammerCommand::ModeNext); break;
      case 1: refreshJammerSnapshot(JammerCommand::SweepToggle); break;
      default: break;
    }
    lastJammerDrawVersion_ = 0;
    drawGhz24JammerBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24ProtoKill &&
      !protoKillSnapshot_.running && protoKillProvider_ != nullptr) {
    switch (protoKillSelected_) {
      case 0:
        refreshProtoKillSnapshot(ProtoKillCommand::PreviousProtocol);
        break;
      case 1:
        refreshProtoKillSnapshot(ProtoKillCommand::PreviousHopPattern);
        break;
      case 2:
        if (protoKillSnapshot_.protocol == ProtoKillProtocol::Custom) {
          protoKillSnapshot_.customChannel =
              protoKillSnapshot_.customChannel == 0
                  ? 125
                  : static_cast<uint8_t>(protoKillSnapshot_.customChannel - 1U);
          refreshProtoKillSnapshot(ProtoKillCommand::SetCustomChannel);
        }
        break;
      default:
        break;
    }
    lastProtoKillDrawVersion_ = 0;
    drawProtoKillBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzJammer && !subGhzJammerSnapshot_.running && subGhzJammerProvider_ != nullptr) {
    switch (subGhzJammerSelected_) {
      case 0: refreshSubGhzJammerSnapshot(cc1101jammer::JammerCommand::PreviousFreqPreset); break;
      case 1: refreshSubGhzJammerSnapshot(cc1101jammer::JammerCommand::PreviousModulation); break;
      case 2:
        subGhzJammerSnapshot_.powerLevel = (subGhzJammerSnapshot_.powerLevel == 0) ? 7 : subGhzJammerSnapshot_.powerLevel - 1;
        refreshSubGhzJammerSnapshot(cc1101jammer::JammerCommand::SetPower);
        break;
      default: break;
    }
    lastSubGhzJammerDrawVersion_ = 0;
    drawSubGhzJammerBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzReplay && subGhzReplayProvider_ != nullptr) {
    const bool configuring =
        subGhzReplaySnapshot_.state != cc1101replay::ReplayState::Listening &&
        subGhzReplaySnapshot_.state != cc1101replay::ReplayState::Capturing &&
        subGhzReplaySnapshot_.state != cc1101replay::ReplayState::Replaying;
    if (configuring && subGhzReplaySelected_ == 0U) {
      subGhzReplaySnapshot_.frequencyHz = adjacentSubGhzUiFrequency(
          subGhzReplaySnapshot_.frequencyHz, false);
      refreshSubGhzReplaySnapshot(cc1101replay::ReplayCommand::SetFrequency);
    } else if (configuring && subGhzReplaySelected_ == 1U) {
      constexpr uint8_t kEditablePresetCount =
          static_cast<uint8_t>(subghzpreset::Preset::Custom);
      const uint8_t current = static_cast<uint8_t>(subGhzReplaySnapshot_.preset);
      subGhzReplaySnapshot_.preset = static_cast<subghzpreset::Preset>(
          current == 0U ? kEditablePresetCount - 1U
                        : static_cast<uint8_t>(current - 1U));
      refreshSubGhzReplaySnapshot(cc1101replay::ReplayCommand::SetModulation);
    }
    lastSubGhzReplayDrawVersion_ = 0;
    drawSubGhzReplayBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzTransmit && subGhzTransmitProvider_ != nullptr) {
    switch (subGhzTransmitSelected_) {
      case 0:
        subGhzTransmitSnapshot_.frequencyHz = (subGhzTransmitSnapshot_.frequencyHz <= 300000000) ? 928000000 : subGhzTransmitSnapshot_.frequencyHz - 1000000;
        refreshSubGhzTransmitSnapshot(cc1101transmit::TransmitCommand::SetFrequency);
        break;
      case 2:
        subGhzTransmitSnapshot_.repeats = (subGhzTransmitSnapshot_.repeats == 1) ? 10 : subGhzTransmitSnapshot_.repeats - 1;
        refreshSubGhzTransmitSnapshot(cc1101transmit::TransmitCommand::SetRepeats);
        break;
      default: break;
    }
    lastSubGhzTransmitDrawVersion_ = 0;
    drawSubGhzTransmitBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiTool && wifiSnapshot_.tool == WifiToolId::PacketSniffer) {
    if (!wifiSnapshot_.automaticChannel) {
      refreshWifiSnapshot(WifiCommand::PreviousChannel);
      drawWifiToolBody();
      playSoundEvent(SoundEvent::Selection, selectionChime_);
    }
    return;
  }
  if (screen_ == Screen::WifiTool && wifiSnapshot_.tool == WifiToolId::ScanAll) {
    refreshWifiSnapshot(WifiCommand::PreviousView);
    wifiToolSelected_ = wifiToolScroll_ = 0;
    wifiSelectedPrimary_[0] = '\0';
    wifiSelectedMac_[0] = '\0';
    wifiListFocusActive_ = wifiToolUsesEntryList();
    drawWifiToolScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::GpsWardriveMenu) {
    changeGpsWardriveSetting(-1);
    return;
  }
  if (screen_ == Screen::IrRawView) {
    handleIrMoveLeft();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::FindMyLab) { changeFindMyLabSetting(-1, false); return; }
  if (screen_ == Screen::FormatConfirm) { if (formatSelected_ != 0) { const uint8_t p=formatSelected_; formatSelected_=0; redrawFormatChoice(p,formatSelected_); } return; }
  if (screen_ == Screen::RebootConfirm) {
    if (rebootSelected_ != 0) {
      const uint8_t previous = rebootSelected_;
      rebootSelected_ = 0;
      redrawRebootChoice(previous, rebootSelected_);
    }
    return;
  }
  // LEFT never navigates backward. The physical BOOT key is the sole Back key.
}



void MainMenu::moveRight() {
  if (launchActive_) return;
  if (wakeIfScreenSaverActive()) return;
  recordActivity();
  if (screen_ == Screen::Main) { if (selected_ < 6) setSelection(selected_^1U); return; }
  if (screen_ == Screen::FileManager) {
    if (assetPickerMode_ == AssetPickerMode::None && fileMarkedCount_ == 0U) {
      openFileActions();
    }
    return;
  }
  if (screen_ == Screen::FileRenameKeyboard ||
      screen_ == Screen::WifiSSIDKeyboard ||
      screen_ == Screen::WifiPasswordKeyboard ||
      screen_ == Screen::SwiftPairMessageKeyboard) {
    moveKeyboard(1, 0);
    return;
  }
  if (screen_ == Screen::FileViewer) {
    constexpr uint16_t kViewerRows = 15;
    if (fileTextLineCount_ > kViewerRows) {
      const uint16_t maximum = static_cast<uint16_t>(fileTextLineCount_ - kViewerRows);
      fileTextScrollLine_ = static_cast<uint16_t>(std::min<uint16_t>(maximum, fileTextScrollLine_ + 12U));
    }
    drawFileViewerBody();
    return;
  }
  if (screen_ == Screen::FileDeleteConfirm) {
    const uint8_t previous = fileDeleteSelected_;
    fileDeleteSelected_ = 1;
    redrawFileDeleteChoice(previous, fileDeleteSelected_);
    return;
  }
  if (screen_ == Screen::ResetConfirm) {
    const uint8_t previous = resetSelected_;
    resetSelected_ = 1;
    redrawResetChoice(previous, resetSelected_);
    return;
  }
  if (screen_ == Screen::DisplaySettings) { changeDisplaySetting(1,false); return; }
  if (screen_ == Screen::GpsSettings) { changeGpsSetting(1, false); return; }
  if (screen_ == Screen::SoundSettings) { changeSoundSetting(1,false); return; }
  if (screen_ == Screen::LedSettings) { changeLedSetting(1,false); return; }
  if (screen_ == Screen::SubGhzTool && subGhzSnapshot_.pageCount > 1U) {
    refreshSubGhzSnapshot(SubGhzCommand::NextBand);
    resetSubGhzWaterfall();
    drawSubGhzToolBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Tool && ghz24Snapshot_.pageCount > 1U) {
    refreshGhz24Snapshot(Ghz24Command::NextPage);
    drawGhz24ToolBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24Jammer && !jammerSnapshot_.running && jammerProvider_ != nullptr) {
    switch (jammerSettingSelected_) {
      case 0: refreshJammerSnapshot(JammerCommand::ModeNext); break;
      case 1: refreshJammerSnapshot(JammerCommand::SweepToggle); break;
      default: break;
    }
    lastJammerDrawVersion_ = 0;
    drawGhz24JammerBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzJammer && !subGhzJammerSnapshot_.running && subGhzJammerProvider_ != nullptr) {
    switch (subGhzJammerSelected_) {
      case 0: refreshSubGhzJammerSnapshot(cc1101jammer::JammerCommand::NextFreqPreset); break;
      case 1: refreshSubGhzJammerSnapshot(cc1101jammer::JammerCommand::NextModulation); break;
      case 2:
        subGhzJammerSnapshot_.powerLevel = (subGhzJammerSnapshot_.powerLevel + 1) % 8;
        refreshSubGhzJammerSnapshot(cc1101jammer::JammerCommand::SetPower);
        break;
      default: break;
    }
    lastSubGhzJammerDrawVersion_ = 0;
    drawSubGhzJammerBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzReplay && subGhzReplayProvider_ != nullptr) {
    const bool configuring =
        subGhzReplaySnapshot_.state != cc1101replay::ReplayState::Listening &&
        subGhzReplaySnapshot_.state != cc1101replay::ReplayState::Capturing &&
        subGhzReplaySnapshot_.state != cc1101replay::ReplayState::Replaying;
    if (configuring && subGhzReplaySelected_ == 0U) {
      subGhzReplaySnapshot_.frequencyHz = adjacentSubGhzUiFrequency(
          subGhzReplaySnapshot_.frequencyHz, true);
      refreshSubGhzReplaySnapshot(cc1101replay::ReplayCommand::SetFrequency);
    } else if (configuring && subGhzReplaySelected_ == 1U) {
      constexpr uint8_t kEditablePresetCount =
          static_cast<uint8_t>(subghzpreset::Preset::Custom);
      const uint8_t current = static_cast<uint8_t>(subGhzReplaySnapshot_.preset);
      subGhzReplaySnapshot_.preset = static_cast<subghzpreset::Preset>(
          (current + 1U) % kEditablePresetCount);
      refreshSubGhzReplaySnapshot(cc1101replay::ReplayCommand::SetModulation);
    }
    lastSubGhzReplayDrawVersion_ = 0;
    drawSubGhzReplayBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SubGhzTransmit && subGhzTransmitProvider_ != nullptr) {
    switch (subGhzTransmitSelected_) {
      case 0:
        subGhzTransmitSnapshot_.frequencyHz = (subGhzTransmitSnapshot_.frequencyHz >= 928000000) ? 300000000 : subGhzTransmitSnapshot_.frequencyHz + 1000000;
        refreshSubGhzTransmitSnapshot(cc1101transmit::TransmitCommand::SetFrequency);
        break;
      case 2:
        subGhzTransmitSnapshot_.repeats = (subGhzTransmitSnapshot_.repeats % 10) + 1;
        refreshSubGhzTransmitSnapshot(cc1101transmit::TransmitCommand::SetRepeats);
        break;
      default: break;
    }
    lastSubGhzTransmitDrawVersion_ = 0;
    drawSubGhzTransmitBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::Ghz24ProtoKill &&
      !protoKillSnapshot_.running && protoKillProvider_ != nullptr) {
    switch (protoKillSelected_) {
      case 0:
        refreshProtoKillSnapshot(ProtoKillCommand::NextProtocol);
        break;
      case 1:
        refreshProtoKillSnapshot(ProtoKillCommand::NextHopPattern);
        break;
      case 2:
        if (protoKillSnapshot_.protocol == ProtoKillProtocol::Custom) {
          protoKillSnapshot_.customChannel =
              static_cast<uint8_t>((protoKillSnapshot_.customChannel + 1U) % 126U);
          refreshProtoKillSnapshot(ProtoKillCommand::SetCustomChannel);
        }
        break;
      default:
        break;
    }
    lastProtoKillDrawVersion_ = 0;
    drawProtoKillBody();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiTool && wifiSnapshot_.tool == WifiToolId::PacketSniffer) {
    if (!wifiSnapshot_.automaticChannel) {
      refreshWifiSnapshot(WifiCommand::NextChannel);
      drawWifiToolBody();
      playSoundEvent(SoundEvent::Selection, selectionChime_);
    }
    return;
  }
  if (screen_ == Screen::WifiTool && wifiSnapshot_.tool == WifiToolId::ScanAll) {
    // Normal ScanAll behavior (cycle views) - not used in target selection mode
    if (!attackTargetSelectionMode_) {
      refreshWifiSnapshot(WifiCommand::NextView);
      wifiToolSelected_ = wifiToolScroll_ = 0;
      wifiSelectedPrimary_[0] = '\0';
      wifiSelectedMac_[0] = '\0';
      wifiListFocusActive_ = wifiToolUsesEntryList();
      drawWifiToolScreen();
      playSoundEvent(SoundEvent::Selection, selectionChime_);
    }
    return;
  }
  if (screen_ == Screen::WifiTool && wifiSnapshot_.tool == WifiToolId::ScanAps) {
    // ScanAps doesn't have view cycling, just return
    return;
  }
  if (screen_ == Screen::GpsWardriveMenu) {
    changeGpsWardriveSetting(1);
    return;
  }
  if (screen_ == Screen::IrRawView) {
    handleIrMoveRight();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::FindMyLab) { changeFindMyLabSetting(1, false); return; }
  if (screen_ == Screen::FormatConfirm) { if (formatSelected_ != 1) { const uint8_t p=formatSelected_; formatSelected_=1; redrawFormatChoice(p,formatSelected_); } return; }
  if (screen_ == Screen::RebootConfirm) {
    if (rebootSelected_ != 1) {
      const uint8_t previous = rebootSelected_;
      rebootSelected_ = 1;
      redrawRebootChoice(previous, rebootSelected_);
    }
    return;
  }
}



bool MainMenu::startFlockHybridSession(uint8_t manufacturerFilter) {
  // Flock is the only intentional coexistence mode. Bring up the low-duty BLE
  // observer first, then start WiFi promiscuous receive with modem sleep. This
  // avoids briefly starting WiFi against a high-duty BLE scan from a previous
  // manufacturer filter.
  if (flockHybridActive_) stopFlockHybridSession("RESTART");

  bluetoothSnapshot_ = BluetoothSnapshot{};
  bluetoothSnapshot_.tool = BluetoothToolId::ManufacturerSniff;
  bluetoothSnapshot_.manufacturerFilter = manufacturerFilter;
  const bool bleStarted = bluetoothProvider_ != nullptr &&
      bluetoothProvider_(BluetoothCommand::Start, bluetoothSnapshot_.tool,
                         bluetoothSnapshot_.manufacturerFilter, bluetoothSnapshot_);

  wifiSnapshot_ = WifiSnapshot{};
  wifiSnapshot_.tool = WifiToolId::FlockDetector;
  const bool wifiStarted = bleStarted && wifiProvider_ != nullptr &&
      wifiProvider_(WifiCommand::Start, wifiSnapshot_.tool, wifiSnapshot_);

  flockHybridActive_ = bleStarted && wifiStarted;
  if (!flockHybridActive_) {
    if (wifiProvider_ != nullptr && wifiSnapshot_.running) {
      wifiProvider_(WifiCommand::Stop, wifiSnapshot_.tool, wifiSnapshot_);
    }
    if (bluetoothProvider_ != nullptr && bluetoothSnapshot_.running) {
      bluetoothProvider_(BluetoothCommand::Shutdown, bluetoothSnapshot_.tool,
                         bluetoothSnapshot_.manufacturerFilter, bluetoothSnapshot_);
    }
  }

  Serial.printf("[RADIO] FLOCK HYBRID START // BLE=%s WIFI=%s // %s\n",
                bleStarted ? "READY" : "FAILED",
                wifiStarted ? "READY" : "FAILED",
                flockHybridActive_ ? "COEX ACTIVE" : "DEGRADED");
  return flockHybridActive_;
}

void MainMenu::stopFlockHybridSession(const char* reason) {
  const bool wasHybrid = flockHybridActive_ ||
      wifiSnapshot_.tool == WifiToolId::FlockDetector ||
      wifiFlockHybridActive();
  if (!wasHybrid) return;

  // Remove WiFi promiscuous/coexistence ownership first, then stop and
  // deinitialize the NimBLE observer. Both providers are synchronous and
  // clear callbacks before returning.
  if (wifiProvider_ != nullptr && (wifiSnapshot_.running || wifiRadioActive())) {
    wifiProvider_(WifiCommand::Stop, WifiToolId::FlockDetector, wifiSnapshot_);
  }
  if (bluetoothProvider_ != nullptr &&
      (bluetoothSnapshot_.running || bluetoothRadioActive())) {
    bluetoothProvider_(BluetoothCommand::Shutdown, bluetoothSnapshot_.tool,
                       bluetoothSnapshot_.manufacturerFilter, bluetoothSnapshot_);
  }
  flockHybridActive_ = false;
  wifiSetFlockBleActive(false);
  Serial.printf("[RADIO] FLOCK HYBRID STOP // %s // WIFI=%s BLE=%s\n",
                reason != nullptr ? reason : "EXIT",
                wifiRadioActive() ? "ACTIVE" : "OFF",
                bluetoothRadioActive() ? "ACTIVE" : "OFF");
}

void MainMenu::resetSelection() {
  screen_ = Screen::Main;
  selected_ = 0;
  animationFrame_ = 0;
  lastAnimationAt_ = millis();
  applyBrightness(brightnessPercent_);
  recordActivity();
  redrawCurrentScreen();
}

void MainMenu::goHome() {
  if (launchActive_) {
    cancelLaunchJob();
    recordActivity();
    return;
  }
  if (suppressNextBootAction_) {
    suppressNextBootAction_ = false;
    recordActivity();
    return;
  }
  if (screen_ == Screen::FormatProgress && storage_.formatActive) {
    Serial.println("[INPUT] HOLD BOOT ignored while SD format/erase is active");
    return;
  }
  // HOLD BOOT is a global escape. It also guarantees that no scanner or
  // coexistence session survives behind the main menu.
  if ((gpsSuite_.armed || gpsSuite_.running) && gpsSuiteProvider_ != nullptr) {
    refreshGpsSuiteSnapshot(GpsSuiteCommand::StopWardrive);
  }
  if (isBLEAttackRunning()) {
    shutdownBLEAttacks();
    markBluetoothAttackHandoff(500U);
  }
  if (flockHybridActive_ || wifiFlockHybridActive()) {
    stopFlockHybridSession("HOLD BOOT");
  } else {
    if (wifiProvider_ != nullptr && (wifiSnapshot_.running || wifiRadioActive())) {
      wifiProvider_(WifiCommand::Stop, wifiSnapshot_.tool, wifiSnapshot_);
    }
    if (bluetoothProvider_ != nullptr &&
        (bluetoothSnapshot_.running || bluetoothRadioActive())) {
      bluetoothProvider_(BluetoothCommand::Shutdown, bluetoothSnapshot_.tool,
                         bluetoothSnapshot_.manufacturerFilter, bluetoothSnapshot_);
    }
  }
  // Stop the jammer first — it holds the onboard-radio quiet-mode lease.
  // Stopping the spectrum tool before the jammer would double-release the
  // lease and could prematurely resume background BLE while RF is still live.
  if (jammerProvider_ != nullptr && jammerSnapshot_.running) {
    jammerProvider_(JammerCommand::Stop, jammerSnapshot_);
  }
  if (protoKillProvider_ != nullptr && protoKillSnapshot_.running) {
    protoKillProvider_(ProtoKillCommand::Stop, protoKillSnapshot_);
  }
  if (ghz24Provider_ != nullptr &&
      (ghz24Snapshot_.running || ghz24ToolsRunning())) {
    ghz24Provider_(Ghz24Command::Stop, ghz24Snapshot_.tool, ghz24Snapshot_);
    resetGhz24Waterfall();
  }
  if (subGhzProvider_ != nullptr &&
      (subGhzSnapshot_.running || subGhzToolsRunning())) {
    subGhzProvider_(SubGhzCommand::Stop,
                    subGhzSnapshot_.tool,
                    subGhzSnapshot_);
    resetSubGhzWaterfall();
  }
  if (findMyLabProvider_ != nullptr &&
      (findMyLabSnapshot_.running || findMyLabSnapshot_.radioReady)) {
    findMyLabProvider_(FindMyLabCommand::Shutdown, findMyLabSnapshot_);
  }
  if (irProvider_ != nullptr &&
      (screen_ == Screen::IrTools || screen_ == Screen::IrRawView ||
       irSnapshot_.receiverRunning || irSnapshot_.generatorRunning ||
       irSnapshot_.noiseGeneratorRunning)) {
    const bool customIrWasActive = irSnapshot_.generatorRunning ||
                                   irSnapshot_.noiseGeneratorRunning;
    irProvider_(IrCommand::Shutdown, irSnapshot_);
    if (customIrWasActive) restoreBacklightPwmAfterIr();
  }
  if (screen_ == Screen::BeaconSpam || isBeaconSpamActive()) {
    stopBeaconSpam();
  }
  if (screen_ == Screen::RickRollBeacon || isRickRollBeaconActive()) {
    stopRickRollBeacon();
  }
  if (screen_ == Screen::EvilPortal || isEvilPortalActive()) {
    stopEvilPortal();
  }
  if (screen_ == Screen::ProbeFlood || isProbeFloodActive()) {
    stopProbeFlood();
  }
  if (screen_ == Screen::DeauthFlood || isDeauthFloodActive()) {
    stopDeauthFlood();
  }
  if (screen_ == Screen::APCloneSpam || isAPCloneSpamActive()) {
    stopAPCloneSpam();
  }
  if (screen_ == Screen::BadMsg || isBadMsgActive()) {
    stopBadMsg();
  }
  if (screen_ == Screen::ChannelSwitch || isChannelSwitchActive()) {
    stopChannelSwitch();
  }
  if (screen_ == Screen::QuietAttack || isQuietAttackActive()) {
    stopQuietAttack();
  }
  if (screen_ == Screen::AssocSleep || isAssocSleepActive()) {
    stopAssocSleep();
  }
  if (screen_ == Screen::SAECommitFlood || isSAECommitFloodActive()) {
    stopSAECommitFlood();
  }
  screenSaverPreview_ = false;
  saverAsciiFrameValid_ = false;
  applyBrightness(brightnessPercent_);
  screen_ = Screen::Main;
  selected_ = 0;
  animationFrame_ = 0;
  lastAnimationAt_ = millis();
  wifiListFocusActive_ = false;
  recordActivity();
  setStatusLedContext(StatusLedContext::Idle);
  redrawCurrentScreen();
  Serial.println("[INPUT] HOLD BOOT -> MAIN MENU");
}

void MainMenu::back() {
  if (launchActive_) {
    cancelLaunchJob();
    recordActivity();
    return;
  }
  if (suppressNextBootAction_) {
    suppressNextBootAction_ = false;
    recordActivity();
    return;
  }
  if (wakeIfScreenSaverActive()) return;
  if (screen_ == Screen::FormatProgress && storage_.formatActive) return;
  recordActivity();
  navigateBack();
}



void MainMenu::navigateBack() {
  Screen target = screen_;
  switch (screen_) {
    case Screen::Settings: target = Screen::Main; break;
    case Screen::WifiSettings:
      if (wifiProvider_ != nullptr && wifiRadioActive()) {
        wifiProvider_(WifiCommand::Stop, wifiSnapshot_.tool, wifiSnapshot_);
      }
      target = wifiReturnScreen_;
      break;
    case Screen::WifiConfigSettings: target = Screen::Settings; break;
    case Screen::WifiDiagnostics: target = Screen::Settings; break;
    case Screen::WifiSniffers:
    case Screen::WifiAttacks: target = Screen::WifiSettings; break;
    case Screen::WifiDetail:
      if (wifiProvider_ != nullptr) wifiProvider_(WifiCommand::ClearFocus, wifiSnapshot_.tool, wifiSnapshot_);
      wifiListFocusActive_ = false;
      target = Screen::WifiTool;
      break;
    case Screen::WifiTool:
      if ((flockHybridActive_ || wifiFlockHybridActive()) &&
          wifiSnapshot_.tool == WifiToolId::FlockDetector) {
        stopFlockHybridSession("BACK");
        target = Screen::BluetoothManufacturers;
      } else {
        if (wifiProvider_ != nullptr) wifiProvider_(WifiCommand::Stop, wifiSnapshot_.tool, wifiSnapshot_);
        
        // If in target selection mode, go back to attack menu
        if (attackTargetSelectionMode_) {
          attackTargetSelectionMode_ = false;
          clearAttackTargets();
          target = Screen::WifiAttacks;
        } else {
          target = wifiSnapshot_.tool == WifiToolId::FlockDetector
              ? Screen::BluetoothManufacturers : Screen::WifiSniffers;
        }
      }
      break;
    case Screen::RubberDuckyHome:
      target = Screen::Tools;
      break;
    case Screen::RubberDuckyPayloads:
      target = Screen::RubberDuckyHome;
      break;
    case Screen::RubberDuckyExecute:
      // Request stop of execution and return to payload list
      if (rubberDuckyProvider_ != nullptr) {
        rubberDuckyProvider_(RubberDuckyCommand::StopExecution, rubberDuckySnapshot, nullptr);
      }
      target = Screen::RubberDuckyPayloads;
      break;
    case Screen::BeaconSpam:
      stopBeaconSpam();
      triggerStatusLedEvent(StatusLedEvent::Success);
      target = Screen::WifiAttacks;
      break;
    case Screen::RickRollBeacon:
      stopRickRollBeacon();
      triggerStatusLedEvent(StatusLedEvent::Success);
      target = Screen::WifiAttacks;
      break;
    case Screen::EvilPortal:
      stopEvilPortal();
      triggerStatusLedEvent(StatusLedEvent::Success);
      target = Screen::WifiAttacks;
      break;
    case Screen::ProbeFlood:
      stopProbeFlood();
      triggerStatusLedEvent(StatusLedEvent::Success);
      target = Screen::WifiAttacks;
      break;
    case Screen::DeauthFlood:
      stopDeauthFlood();
      triggerStatusLedEvent(StatusLedEvent::Success);
      target = Screen::WifiAttacks;
      break;
    case Screen::APCloneSpam:
      stopAPCloneSpam();
      triggerStatusLedEvent(StatusLedEvent::Success);
      target = Screen::WifiAttacks;
      break;
    case Screen::BadMsg:
      stopBadMsg();
      triggerStatusLedEvent(StatusLedEvent::Success);
      target = Screen::WifiAttacks;
      break;
    case Screen::ChannelSwitch:
      stopChannelSwitch();
      triggerStatusLedEvent(StatusLedEvent::Success);
      target = Screen::WifiAttacks;
      break;
    case Screen::QuietAttack:
      stopQuietAttack();
      triggerStatusLedEvent(StatusLedEvent::Success);
      target = Screen::WifiAttacks;
      break;
    case Screen::AssocSleep:
      stopAssocSleep();
      triggerStatusLedEvent(StatusLedEvent::Success);
      target = Screen::WifiAttacks;
      break;
    case Screen::SAECommitFlood:
      stopSAECommitFlood();
      triggerStatusLedEvent(StatusLedEvent::Success);
      target = Screen::WifiAttacks;
      break;
    case Screen::SubGhzHome: target = Screen::Main; break;
    case Screen::SubGhzJammer:
      if (subGhzJammerProvider_ != nullptr && subGhzJammerSnapshot_.running) {
        subGhzJammerProvider_(cc1101jammer::JammerCommand::Stop, subGhzJammerSnapshot_);
        triggerStatusLedEvent(StatusLedEvent::Success);
      }
      target = Screen::SubGhzTransmitters;
      break;
    case Screen::SubGhzReplay:
      if (subGhzReplayProvider_ != nullptr &&
          (subGhzReplaySnapshot_.state == cc1101replay::ReplayState::Listening ||
           subGhzReplaySnapshot_.state == cc1101replay::ReplayState::Capturing)) {
        subGhzReplayProvider_(cc1101replay::ReplayCommand::StopListening, subGhzReplaySnapshot_);
        triggerStatusLedEvent(StatusLedEvent::Success);
      }
      target = Screen::SubGhzTransmitters;
      break;
    case Screen::SubGhzSavedFiles:
    case Screen::SubGhzTransmit:
      target = Screen::SubGhzTransmitters;
      break;
    case Screen::SubGhzSniffers: target = Screen::SubGhzHome; break;
    case Screen::SubGhzTransmitters: target = Screen::SubGhzHome; break;
    case Screen::SubGhzTool:
      if (subGhzProvider_ != nullptr) {
        subGhzProvider_(SubGhzCommand::Stop,
                        subGhzSnapshot_.tool,
                        subGhzSnapshot_);
      }
      resetSubGhzWaterfall();
      target = Screen::SubGhzSniffers;
      break;
    case Screen::Ghz24Home: target = Screen::Main; break;
    case Screen::Ghz24Sniffers:
    case Screen::Ghz24Attacks: target = Screen::Ghz24Home; break;
    case Screen::Ghz24Jammer:
      // Stop jammer before leaving
      if (jammerProvider_ != nullptr && jammerSnapshot_.running) {
        jammerProvider_(JammerCommand::Stop, jammerSnapshot_);
        triggerStatusLedEvent(StatusLedEvent::Success);
      }
      target = Screen::Ghz24Attacks;
      break;
    case Screen::Ghz24ProtoKill:
      if (protoKillProvider_ != nullptr && protoKillSnapshot_.running) {
        protoKillProvider_(ProtoKillCommand::Stop, protoKillSnapshot_);
        triggerStatusLedEvent(StatusLedEvent::Success);
      }
      target = Screen::Ghz24Attacks;
      break;
    case Screen::Ghz24Tool:
      if (ghz24Provider_ != nullptr) {
        ghz24Provider_(Ghz24Command::Stop, ghz24Snapshot_.tool, ghz24Snapshot_);
      }
      resetGhz24Waterfall();
      target = Screen::Ghz24Sniffers;
      break;
    case Screen::BluetoothHome:
      if (bluetoothProvider_ != nullptr && bluetoothRadioActive()) {
        bluetoothProvider_(BluetoothCommand::Shutdown, bluetoothSnapshot_.tool,
                           bluetoothSnapshot_.manufacturerFilter,
                           bluetoothSnapshot_);
      }
      target = Screen::Main;
      break;
    case Screen::Tools: target = Screen::Main; break;
    case Screen::FindMyLab:
      if (findMyLabProvider_ != nullptr) {
        // A running foreground broadcast becomes a background service when
        // BOOT leaves the app. If it is already background-paused for another
        // radio owner, leaving the screen must not clear that resume intent.
        if (findMyLabSnapshot_.running && !findMyLabSnapshot_.backgroundMode) {
          findMyLabProvider_(FindMyLabCommand::EnterBackground, findMyLabSnapshot_);
        } else if (!findMyLabSnapshot_.backgroundMode &&
                   !findMyLabSnapshot_.suspendedForRadio) {
          findMyLabProvider_(FindMyLabCommand::Shutdown, findMyLabSnapshot_);
        }
        lastFindMyLabDrawVersion_ = findMyLabSnapshot_.stateVersion;
      }
      target = Screen::Tools;
      break;
    case Screen::IrRawView:
      if (handleIrBack()) return;
      target = Screen::IrTools;
      break;
    case Screen::IrTools:
      if (irProvider_ != nullptr) irProvider_(IrCommand::Shutdown, irSnapshot_);
      target = Screen::Tools;
      break;
    case Screen::AppPlaceholder: target = placeholderReturnScreen_; break;
    case Screen::BluetoothSniffers:
    case Screen::BluetoothAttacks: target = Screen::BluetoothHome; break;
    case Screen::BLEAttackSourApple:
      stopSourApple();
      triggerStatusLedEvent(StatusLedEvent::Success);
      markBluetoothAttackHandoff(500U);
      target = Screen::BluetoothAttacks;
      break;
    case Screen::BLEAttackSwiftPair:
      stopSwiftPairSpam();
      triggerStatusLedEvent(StatusLedEvent::Success);
      markBluetoothAttackHandoff(500U);
      target = Screen::BluetoothAttacks;
      break;
    case Screen::BLEAttackSwiftPairMessage:
      stopSwiftPairMessage();
      triggerStatusLedEvent(StatusLedEvent::Success);
      markBluetoothAttackHandoff(500U);
      target = Screen::BluetoothAttacks;
      break;
    case Screen::BLEAttackSamsung:
      stopSamsungSpam();
      triggerStatusLedEvent(StatusLedEvent::Success);
      markBluetoothAttackHandoff(500U);
      target = Screen::BluetoothAttacks;
      break;
    case Screen::BLEAttackBeaconSpam:
      stopBLEBeaconSpam();
      triggerStatusLedEvent(StatusLedEvent::Success);
      markBluetoothAttackHandoff(500U);
      target = Screen::BluetoothAttacks;
      break;
    case Screen::BLEAttackSpamAll:
      stopBTSpamAll();
      triggerStatusLedEvent(StatusLedEvent::Success);
      markBluetoothAttackHandoff(500U);
      target = Screen::BluetoothAttacks;
      break;
    case Screen::BLESpooferMenu:
      stopBLESpoofer();
      triggerStatusLedEvent(StatusLedEvent::Success);
      markBluetoothAttackHandoff(500U);
      target = Screen::BluetoothAttacks;
      break;
    case Screen::BluetoothManufacturers:
      // The manufacturer picker is the one place where users rapidly switch
      // filters. Stop the scanner only when leaving this picker entirely.
      // While moving between manufacturer filters the same NimBLE host and
      // continuous scan are retained, preventing host-task teardown races.
      if (bluetoothProvider_ != nullptr) {
        bluetoothProvider_(BluetoothCommand::Shutdown, bluetoothSnapshot_.tool,
                           bluetoothSnapshot_.manufacturerFilter, bluetoothSnapshot_);
      }
      target = Screen::BluetoothSniffers;
      break;
    case Screen::BluetoothDetail: target = Screen::BluetoothTool; break;
    case Screen::BluetoothTool:
      if (bluetoothSnapshot_.tool == BluetoothToolId::ManufacturerSniff) {
        // Keep the scanner alive while returning to the manufacturer picker.
        // Selecting another filter retargets the active scanner in place.
        target = Screen::BluetoothManufacturers;
      } else {
        if (bluetoothProvider_ != nullptr) {
          bluetoothProvider_(BluetoothCommand::Stop, bluetoothSnapshot_.tool,
                             bluetoothSnapshot_.manufacturerFilter, bluetoothSnapshot_);
        }
        target = Screen::BluetoothSniffers;
      }
      break;
    case Screen::FileManager: {
      const char* pickerRoot = assetPickerFolder();
      const bool atPickerRoot = assetPickerMode_ != AssetPickerMode::None &&
          std::strcmp(fileCurrentPath_, pickerRoot) == 0;
      if (atPickerRoot) {
        target = assetPickerReturnScreen_;
        assetPickerMode_ = AssetPickerMode::None;
      } else if (assetPickerMode_ == AssetPickerMode::None &&
                 std::strcmp(fileCurrentPath_, "/") == 0) {
        target = Screen::Main;
      } else {
        char exitedPath[241] = {0};
        char parent[241] = {0};
        std::snprintf(exitedPath, sizeof(exitedPath), "%s", fileCurrentPath_);
        std::snprintf(parent, sizeof(parent), "%s", fileCurrentPath_);
        char* slash = std::strrchr(parent, '/');
        if (slash == nullptr || slash == parent) std::snprintf(parent, sizeof(parent), "%s", "/");
        else *slash = '\0';
        if (assetPickerMode_ != AssetPickerMode::None &&
            std::strlen(parent) < std::strlen(pickerRoot)) {
          std::snprintf(parent, sizeof(parent), "%s", pickerRoot);
        }
        refreshFileDirectory(parent, true, exitedPath);
        drawFileManagerScreen();
        recordActivity();
        return;
      }
      break;
    }
    case Screen::FileViewer:
      refreshFileDirectory(fileCurrentPath_, true);
      target = Screen::FileManager;
      break;
    case Screen::FileActions:
      target = Screen::FileManager;
      break;
    case Screen::FileDeleteConfirm:
      target = fileDeleteReturnScreen_;
      break;
    case Screen::FileRenameKeyboard:
      target = Screen::FileActions;
      break;
    case Screen::WifiSSIDKeyboard:
      target = Screen::WifiConfigSettings;
      break;
    case Screen::WifiPasswordKeyboard:
      target = Screen::WifiConfigSettings;
      break;
    case Screen::SwiftPairMessageKeyboard:
      stopSwiftPairMessage();
      markBluetoothAttackHandoff(500U);
      target = Screen::BluetoothAttacks;
      break;
    case Screen::DisplaySettings:
    case Screen::SoundSettings:
    case Screen::LedSettings:
    case Screen::BatterySettings:
    case Screen::BluetoothSettings:
    case Screen::SubGhzSettings:
    case Screen::Ghz24Settings:
    case Screen::About: target = Screen::Settings; break;
    case Screen::GpsSettings: target = gpsReturnScreen_; break;
    case Screen::GpsHome: target = Screen::Tools; break;
    case Screen::GpsDiagnostics:
      target = gpsReturnScreen_ == Screen::Settings
          ? Screen::GpsSettings : Screen::GpsHome;
      break;
    case Screen::GpsLive:
    case Screen::GpsRadar:
    case Screen::GpsTime:
    case Screen::GpsTrackLogger:
      target = Screen::GpsHome;
      break;
    case Screen::GpsWardriveMenu:
      if ((gpsSuite_.armed || gpsSuite_.running) &&
          gpsSuiteProvider_ != nullptr) {
        refreshGpsSuiteSnapshot(GpsSuiteCommand::StopWardrive);
      }
      target = Screen::GpsHome;
      break;
    case Screen::GpsWifiWardrive:
    case Screen::GpsBleWardrive:
      if ((gpsSuite_.armed || gpsSuite_.running) &&
          gpsSuiteProvider_ != nullptr) {
        refreshGpsSuiteSnapshot(GpsSuiteCommand::StopWardrive);
      }
      target = Screen::GpsWardriveMenu;
      break;
    case Screen::Storage: target = storageReturnScreen_; break;
    case Screen::FormatConfirm: target = Screen::Storage; break;
    case Screen::FormatProgress: return;
    case Screen::RebootConfirm: target = Screen::About; break;
    case Screen::ResetConfirm: target = resetReturnScreen_; break;
    case Screen::ScreenSaverActive:
      screen_ = screenBeforeSaver_;
      screenSaverPreview_ = false;
      applyBrightness(brightnessPercent_);
      redrawCurrentScreen();
      return;
    case Screen::Main:
    default: return;
  }
  transitionTo(target, false);
}



void MainMenu::activateSelection() {
  if (launchActive_) return;
  if (wakeIfScreenSaverActive()) return;
  recordActivity();
  if (screen_ != Screen::SoundSettings && screen_ != Screen::FormatConfirm) {
    playSoundEvent(SoundEvent::Selection, selectionChime_);
  }
  switch (screen_) {
    case Screen::Main:
      if (selected_ == 0) {
        wifiReturnScreen_ = Screen::Main;
        wifiHomeSelected_ = 0;
        transitionTo(Screen::WifiSettings, true);
        Serial.println("[MENU] Opened WiFi application hub");
      } else if (selected_ == 1) {
        bluetoothHomeSelected_ = 0;
        transitionTo(Screen::BluetoothHome, true);
        Serial.println("[MENU] Opened Bluetooth application hub");
      } else if (selected_ == 2) {
        subGhzHomeSelected_ = 0;
        transitionTo(Screen::SubGhzHome, true);
        Serial.println("[MENU] Opened Sub-GHz application hub");
      } else if (selected_ == 3) {
        ghz24HomeSelected_ = 0;
        transitionTo(Screen::Ghz24Home, true);
        Serial.println("[MENU] Opened 2.4GHz application hub");
      } else if (selected_ == 4) {
        toolsSelected_ = 0;
        transitionTo(Screen::Tools, true);
        Serial.println("[MENU] Opened Tools application hub");
      } else if (selected_ == 5) {
        openFileManager();
        Serial.println("[MENU] Opened File Manager");
      } else if (selected_==6) {
        settingsSelected_=0; transitionTo(Screen::Settings, true); Serial.println("[MENU] Opened Settings");
      } else {
        Serial.printf("[MENU] Selected %s (module apps are not added in this phase)\n",kLabels[selected_]);
      }
      return;
    case Screen::Settings:
      switch(settingsSelected_) {
        case 0: displaySelected_=0; transitionTo(Screen::DisplaySettings, true); break;
        case 1: soundSelected_=0; transitionTo(Screen::SoundSettings, true); break;
        case 2: ledSelected_=0; transitionTo(Screen::LedSettings, true); break;
        case 3: transitionTo(Screen::BatterySettings, true); break;
        case 4: storageReturnScreen_=Screen::Settings; storageSelected_=0; refreshStorageSnapshot(StorageCommand::Snapshot); transitionTo(Screen::Storage, true); break;
        case 5: wifiSettingsSelected_=0; transitionTo(Screen::WifiConfigSettings, true); break;
        case 6: transitionTo(Screen::WifiDiagnostics, true); break;
        case 7: transitionTo(Screen::SubGhzSettings, true); break;
        case 8: transitionTo(Screen::Ghz24Settings, true); break;
        case 9: gpsReturnScreen_ = Screen::Settings; transitionTo(Screen::GpsSettings, true); break;
        case 10: aboutSelected_=0; transitionTo(Screen::About, true); break;
      }
      return;
    case Screen::DisplaySettings: changeDisplaySetting(1,true); return;
    case Screen::SoundSettings: changeSoundSetting(1,true); return;
    case Screen::LedSettings: changeLedSetting(1,true); return;
    case Screen::WifiConfigSettings: changeWifiConfigSetting(1,true); return;
    case Screen::FileManager:
      if (fileMarkedCount_ > 0U) {
        fileDeleteMarkedMode_ = true;
        fileDeleteReturnScreen_ = Screen::FileManager;
        fileDeleteSelected_ = 0;
        transitionTo(Screen::FileDeleteConfirm, true);
      } else {
        openSelectedFileEntry();
      }
      return;
    case Screen::FileActions:
      if (fileActionSelected_ == 0) beginFileRename();
      else {
        fileDeleteMarkedMode_ = false;
        fileDeleteReturnScreen_ = Screen::FileActions;
        fileDeleteSelected_ = 0;
        transitionTo(Screen::FileDeleteConfirm, true);
      }
      return;
    case Screen::FileRenameKeyboard: activateKeyboardKey(); return;
    case Screen::WifiSSIDKeyboard: activateSSIDKeyboardKey(); return;
    case Screen::WifiPasswordKeyboard: activatePasswordKeyboardKey(); return;
    case Screen::SwiftPairMessageKeyboard: activateSwiftPairMessageKeyboardKey(); return;
    case Screen::FileViewer: return;
    case Screen::FileDeleteConfirm:
      if (fileDeleteSelected_ == 0) {
        transitionTo(fileDeleteReturnScreen_, false);
        return;
      }
      if (fileDeleteMarkedMode_) {
        const bool ok = deleteMarkedFileEntries();
        playSoundEvent(ok ? SoundEvent::Selection : SoundEvent::Error,
                       ok ? selectionChime_ : errorChime_);
        returnToFileManager(true);
        return;
      }
      if (fileManagerProvider_ != nullptr) {
        const bool ok = fileManagerProvider_(FileManagerCommand::DeleteEntry,
                                             fileSelectedPath_, nullptr, fileManager_);
        playSoundEvent(ok ? SoundEvent::Selection : SoundEvent::Error,
                       ok ? selectionChime_ : errorChime_);
        if (fileDeleteReturnScreen_ == Screen::RubberDuckyPayloads) {
          refreshRubberDuckyPayloads(true);
          transitionTo(Screen::RubberDuckyPayloads, false);
        } else {
          returnToFileManager(true);
        }
      }
      return;
    case Screen::Storage: executeStorageAction(); return;
    case Screen::FormatConfirm:
      if (formatSelected_ == 0) { transitionTo(Screen::Storage, false); return; }
      {
        Serial.println("[FORMAT-UI] FORMAT confirmed; building progress framebuffer");
        // Commit the complete progress page to the TFT before the SD worker is
        // allowed to touch the shared SPI bus. Starting the worker first could
        // starve the initial display transfer, leaving the confirmation page
        // frozen even though the background erase had begun.
        storage_.formatActive = true;
        storage_.formatFinished = false;
        storage_.formatSuccess = false;
        storage_.formatProgressPercent = 0;
        storage_.formatProcessedEntries = 0;
        storage_.formatTotalEntries = 0;
        storage_.formatIndexedEntries = 0;
        storage_.formatCreatedDirectories = 0;
        storage_.formatFailedEntries = 0;
        storage_.formatElapsedMs = 0;
        storage_.formatEtaSeconds = 0;
        std::snprintf(storage_.formatStage, sizeof(storage_.formatStage), "%s", "PREPARING");
        std::snprintf(storage_.formatCurrentItem, sizeof(storage_.formatCurrentItem), "%s",
                      "STARTING WORKER");
        formatSpinnerFrame_ = 0;
        formatFinishedAt_ = 0;
        lastFormatPollAt_ = 0;
        formatStartPending_ = true;
        formatProgressShownAt_ = 0;
        formatPreparingFrameAt_ = 0;
        formatTraceAt_ = millis();
        transitionTo(Screen::FormatProgress, true);
        Serial.println("[FORMAT-UI] First progress frame commit returned");
        // Make the destructive-operation boundary independent of the normal
        // page-transition presenter. A second explicit full-frame transfer is
        // completed while no format task exists and no SD formatter can own
        // the bus. This guarantees the ILI9341 has the progress page before
        // the one-second staging timer or worker is started.
        presentFull();
        delay(80);
        presentFull();
        Serial.println("[FORMAT-UI] Progress page physically committed twice");
        // transitionTo() does not return until the full PSRAM frame has been
        // transferred to the ILI9341. Start the one-second dwell from this
        // acknowledgement point, never from before the display transaction.
        formatProgressShownAt_ = millis();
        formatPreparingFrameAt_ = formatProgressShownAt_;
      }
      return;
    case Screen::FormatProgress: return;
    case Screen::About:
      if (aboutSelected_ == 0U) {
        rebootSelected_=0;
        transitionTo(Screen::RebootConfirm, true);
      } else {
        resetAction_ = ResetAction::AllSettings;
        resetReturnScreen_ = Screen::About;
        resetSelected_ = 0;
        transitionTo(Screen::ResetConfirm, true);
      }
      return;
    case Screen::RebootConfirm:
      if (rebootSelected_==0) { navigateBack(); return; }
      display_.fillScreen(kBlack);
      drawCenteredTechText(120,135,"REBOOTING",kWhite,2,2);
      drawCenteredTechText(120,168,"SYSTEM RESTART REQUESTED",kSoft,1,1);
      presentFull();
      Serial.println("[SYSTEM] Reboot confirmed by user"); delay(650); ESP.restart(); return;
    case Screen::ResetConfirm:
      if (resetSelected_ == 0U) { navigateBack(); return; }
      if (resetAction_ == ResetAction::PortalHtml) {
        resetPortalHTMLToDefault();
        std::snprintf(storageMessage_, sizeof(storageMessage_), "%s",
                      "EVIL PORTAL HTML RESET");
        storageMessageUntil_ = millis() + 3000U;
        transitionTo(resetReturnScreen_, false);
        return;
      }
      display_.fillScreen(kBlack);
      drawCenteredTechText(120,135,"RESETTING",kSignalRed,2,2);
      drawCenteredTechText(120,168,"ALL SETTINGS WILL BE DEFAULT",kSoft,1,1);
      presentFull();
      Serial.println("[SYSTEM] All NVS settings reset confirmed by user");
      delay(450);
      nvs_flash_erase();
      ESP.restart();
      return;
    case Screen::WifiDiagnostics:
      return;
    case Screen::WifiSettings:
      if (wifiHomeSelected_ == 0) {
        wifiSnifferSelected_ = 0;
        wifiSnifferScroll_ = 0;
        transitionTo(Screen::WifiSniffers, true);
      } else {
        wifiAttackSelected_ = 0;
        wifiAttackScroll_ = 0;
        transitionTo(Screen::WifiAttacks, true);
      }
      return;
    case Screen::WifiSniffers:
      startSelectedWifiTool();
      return;
    case Screen::SubGhzHome:
      if (subGhzHomeSelected_ == 0U) {
        subGhzSnifferSelected_ = 0;
        subGhzSnifferScroll_ = 0;
        transitionTo(Screen::SubGhzSniffers, true);
      } else {
        subGhzTransmitterSelected_ = 0;
        transitionTo(Screen::SubGhzTransmitters, true);
      }
      return;
    case Screen::SubGhzSniffers:
      startSelectedSubGhzTool();
      return;
    case Screen::SubGhzTransmitters:
      if (subGhzTransmitterSelected_ == 0U) {
        startLaunchJob(LaunchJob::SubGhzJammer, 0, "SUBGHZ JAMMER");
      } else if (subGhzTransmitterSelected_ == 1U) {
        subGhzReplaySelected_ = 0;
        refreshSubGhzReplaySnapshot(cc1101replay::ReplayCommand::Snapshot);
        lastSubGhzReplayRefreshAt_ = millis();
        lastSubGhzReplayDrawVersion_ = 0;
        transitionTo(Screen::SubGhzReplay, true);
      } else {
        subGhzTransmitSnapshot_ = cc1101transmit::TransmitSnapshot{};
        refreshSubGhzTransmitSnapshot(cc1101transmit::TransmitCommand::Snapshot);
        subGhzFileSelected_ = 0;
        subGhzFileScroll_ = 0;
        subGhzFileCount_ = 0;
        subghzfile::listSubFiles(storage_paths::kSubGhzCaptures,
                                subGhzFileNames,
                                static_cast<uint8_t>(sizeof(subGhzFileNames) /
                                                     sizeof(subGhzFileNames[0])),
                                subGhzFileCount_);
        lastSubGhzTransmitRefreshAt_ = millis();
        lastSubGhzTransmitDrawVersion_ = 0;
        transitionTo(Screen::SubGhzSavedFiles, true);
      }
      return;
    case Screen::SubGhzTool:
      if (subGhzSnapshot_.tool == SubGhzToolId::OokMonitor) {
        subGhzOokZoom_ = 1U;
      }
      refreshSubGhzSnapshot(
          subGhzSnapshot_.tool == SubGhzToolId::OokMonitor
              ? SubGhzCommand::ArmCapture
              : SubGhzCommand::Reset);
      resetSubGhzWaterfall();
      drawSubGhzToolBody();
      playSoundEvent(SoundEvent::Selection, selectionChime_);
      return;
    case Screen::Ghz24Home:
      if (ghz24HomeSelected_ == 0) {
        ghz24SnifferSelected_ = 0;
        ghz24SnifferScroll_ = 0;
        transitionTo(Screen::Ghz24Sniffers, true);
      } else {
        ghz24AttackSelected_ = 0;
        transitionTo(Screen::Ghz24Attacks, true);
      }
      return;
    case Screen::Ghz24Sniffers:
      startSelectedGhz24Tool();
      return;
    case Screen::Ghz24Attacks:
      if (ghz24AttackSelected_ < kGhz24AttackCount) {
        if (ghz24AttackSelected_ == 0) {
          // 2.4GHz Jammer — real implementation
          jammerSnapshot_ = JammerSnapshot{};
          refreshJammerSnapshot(JammerCommand::Snapshot);
          lastJammerRefreshAt_ = millis();
          lastJammerDrawVersion_ = 0;
          transitionTo(Screen::Ghz24Jammer, true);
          playSoundEvent(SoundEvent::Selection, selectionChime_);
        } else if (ghz24AttackSelected_ == 1) {
          protoKillSnapshot_ = ProtoKillSnapshot{};
          protoKillSelected_ = 0;
          refreshProtoKillSnapshot(ProtoKillCommand::Snapshot);
          lastProtoKillRefreshAt_ = millis();
          lastProtoKillDrawVersion_ = 0;
          transitionTo(Screen::Ghz24ProtoKill, true);
          playSoundEvent(SoundEvent::Selection, selectionChime_);
        }
      }
      return;
    case Screen::Ghz24Tool:
      refreshGhz24Snapshot(Ghz24Command::Reset);
      resetGhz24Waterfall();
      drawGhz24ToolBody();
      playSoundEvent(SoundEvent::Selection, selectionChime_);
      return;
    case Screen::Ghz24Jammer:
      // SELECT toggles start / stop regardless of which row is highlighted.
      if (jammerProvider_ != nullptr) {
        const bool wasRunning = jammerSnapshot_.running;
        if (wasRunning) {
          refreshJammerSnapshot(JammerCommand::Stop);
        } else {
          if (protoKillProvider_ != nullptr && protoKillSnapshot_.running) {
            protoKillProvider_(ProtoKillCommand::Stop, protoKillSnapshot_);
          }
          refreshJammerSnapshot(JammerCommand::Start);
        }
        lastJammerDrawVersion_ = 0;
        drawGhz24JammerBody();
        updateLedForCurrentScreen();
        const bool succeeded = wasRunning || jammerSnapshot_.running;
        triggerStatusLedEvent(succeeded ? StatusLedEvent::Success
                                        : StatusLedEvent::Error);
        playSoundEvent(succeeded ? SoundEvent::Selection : SoundEvent::Error,
                       succeeded ? selectionChime_ : errorChime_);
      }
      return;
    case Screen::Ghz24ProtoKill:
      if (protoKillProvider_ != nullptr) {
        const bool wasRunning = protoKillSnapshot_.running;
        if (wasRunning) {
          refreshProtoKillSnapshot(ProtoKillCommand::Stop);
        } else {
          if (jammerProvider_ != nullptr && jammerSnapshot_.running) {
            jammerProvider_(JammerCommand::Stop, jammerSnapshot_);
          }
          refreshProtoKillSnapshot(ProtoKillCommand::Start);
        }
        lastProtoKillDrawVersion_ = 0;
        drawProtoKillBody();
        updateLedForCurrentScreen();
        const bool succeeded = wasRunning || protoKillSnapshot_.running;
        triggerStatusLedEvent(succeeded ? StatusLedEvent::Success
                                        : StatusLedEvent::Error);
        playSoundEvent(succeeded ? SoundEvent::Selection : SoundEvent::Error,
                       succeeded ? selectionChime_ : errorChime_);
      }
      return;
    case Screen::SubGhzJammer:
      // SELECT toggles start / stop regardless of which row is highlighted.
      if (subGhzJammerProvider_ != nullptr) {
        const bool wasRunning = subGhzJammerSnapshot_.running;
        bool commandSucceeded = false;
        if (wasRunning) {
          commandSucceeded = refreshSubGhzJammerSnapshot(
              cc1101jammer::JammerCommand::Stop);
        } else {
          commandSucceeded = refreshSubGhzJammerSnapshot(
              cc1101jammer::JammerCommand::Start);
        }
        lastSubGhzJammerDrawVersion_ = 0;
        drawSubGhzJammerBody();
        updateLedForCurrentScreen();
        const bool succeeded = commandSucceeded &&
            (wasRunning || subGhzJammerSnapshot_.running);
        triggerStatusLedEvent(succeeded ? StatusLedEvent::Success : StatusLedEvent::Error);
        playSoundEvent(succeeded ? SoundEvent::Selection : SoundEvent::Error,
                       succeeded ? selectionChime_ : errorChime_);
      }
      return;
    case Screen::SubGhzReplay:
      // SELECT toggles listen/stop or replay or save
      if (subGhzReplayProvider_ != nullptr) {
        bool commandSucceeded = false;
        if (subGhzReplaySelected_ == 3 &&
            (subGhzReplaySnapshot_.state == cc1101replay::ReplayState::Decoded ||
             subGhzReplaySnapshot_.state == cc1101replay::ReplayState::RawCaptured)) {
          // Save to SD
          commandSucceeded = refreshSubGhzReplaySnapshot(
              cc1101replay::ReplayCommand::Save);
        } else if (subGhzReplaySnapshot_.state == cc1101replay::ReplayState::Listening ||
                   subGhzReplaySnapshot_.state == cc1101replay::ReplayState::Capturing) {
          commandSucceeded = refreshSubGhzReplaySnapshot(
              cc1101replay::ReplayCommand::StopListening);
        } else if (subGhzReplaySnapshot_.state == cc1101replay::ReplayState::Decoded ||
                   subGhzReplaySnapshot_.state == cc1101replay::ReplayState::RawCaptured) {
          commandSucceeded = refreshSubGhzReplaySnapshot(
              cc1101replay::ReplayCommand::Replay);
        } else {
          commandSucceeded = refreshSubGhzReplaySnapshot(
              cc1101replay::ReplayCommand::StartListening);
        }
        lastSubGhzReplayDrawVersion_ = 0;
        drawSubGhzReplayBody();
        updateLedForCurrentScreen();
        triggerStatusLedEvent(commandSucceeded ? StatusLedEvent::Success
                                               : StatusLedEvent::Error);
        playSoundEvent(commandSucceeded ? SoundEvent::Selection
                                        : SoundEvent::Error,
                       commandSucceeded ? selectionChime_ : errorChime_);
      }
      return;
    case Screen::SubGhzSavedFiles:
      // SELECT loads selected file
      if (subGhzTransmitProvider_ != nullptr && subGhzFileCount_ > 0 && subGhzFileSelected_ < subGhzFileCount_) {
        // Build full file path
        char fullPath[128];
        snprintf(fullPath, sizeof(fullPath), "%s/%s", storage_paths::kSubGhzCaptures, subGhzFileNames[subGhzFileSelected_]);
        
        // Copy to snapshot for LoadFile command
        strncpy(subGhzTransmitSnapshot_.filePath, fullPath, sizeof(subGhzTransmitSnapshot_.filePath) - 1);
        subGhzTransmitSnapshot_.filePath[sizeof(subGhzTransmitSnapshot_.filePath) - 1] = '\0';
        
        // Load the file
        refreshSubGhzTransmitSnapshot(cc1101transmit::TransmitCommand::LoadFile);
        
        if (subGhzTransmitSnapshot_.fileLoaded) {
          // Transition to Transmit screen
          subGhzTransmitSelected_ = 0;
          lastSubGhzTransmitRefreshAt_ = millis();
          lastSubGhzTransmitDrawVersion_ = 0;
          transitionTo(Screen::SubGhzTransmit, true);
          updateLedForCurrentScreen();
          triggerStatusLedEvent(StatusLedEvent::Success);
          playSoundEvent(SoundEvent::Selection, selectionChime_);
        } else {
          // Load failed, redraw saved files screen
          drawSubGhzSavedFilesScreen();
          updateLedForCurrentScreen();
          triggerStatusLedEvent(StatusLedEvent::Error);
          playSoundEvent(SoundEvent::Error, errorChime_);
        }
      }
      return;
    case Screen::SubGhzTransmit:
      // SELECT transmits loaded file
      if (subGhzTransmitProvider_ != nullptr) {
        bool commandSucceeded = false;
        if (subGhzTransmitSnapshot_.fileLoaded) {
          commandSucceeded = refreshSubGhzTransmitSnapshot(
              cc1101transmit::TransmitCommand::Transmit);
        }
        lastSubGhzTransmitDrawVersion_ = 0;
        drawSubGhzTransmitBody();
        updateLedForCurrentScreen();
        triggerStatusLedEvent(commandSucceeded ? StatusLedEvent::Success
                                               : StatusLedEvent::Error);
        playSoundEvent(commandSucceeded ? SoundEvent::Selection
                                        : SoundEvent::Error,
                       commandSucceeded ? selectionChime_ : errorChime_);
      }
      return;
    case Screen::WifiAttacks:
      if (wifiAttackSelected_ == 0) {
        startLaunchJob(LaunchJob::BeaconSpam, 0, "BEACON SPAM");
      } else if (wifiAttackSelected_ == 1) {
        startLaunchJob(LaunchJob::EvilPortal, 0, "EVIL PORTAL");
      } else if (wifiAttackSelected_ == 2) {
        startLaunchJob(LaunchJob::RickRollBeacon, 0, "RICK ROLL");
      } else if (wifiAttackSelected_ >= 3U && wifiAttackSelected_ <= 10U) {
        attackTargetSelectionMode_ = true;
        clearAttackTargets();
        pendingAttackIndex_ = wifiAttackSelected_;
        startLaunchJob(LaunchJob::WifiTargetScan, wifiAttackSelected_,
                       "TARGET SCAN");
      } else {
        triggerStatusLedEvent(StatusLedEvent::Error);
        playSoundEvent(SoundEvent::Error, errorChime_);
      }
      return;
    case Screen::BluetoothHome:
      if (bluetoothHomeSelected_ == 0) {
        bluetoothSnifferSelected_ = 0;
        bluetoothSnifferScroll_ = 0;
        transitionTo(Screen::BluetoothSniffers, true);
      } else {
        bluetoothAttackSelected_ = 0;
        bluetoothAttackScroll_ = 0;
        transitionTo(Screen::BluetoothAttacks, true);
      }
      return;
    case Screen::BluetoothSniffers:
      if (kBluetoothMenuTools[bluetoothSnifferSelected_] == BluetoothToolId::ManufacturerSniff) {
        bluetoothManufacturerSelected_ = 0;
        bluetoothManufacturerScroll_ = 0;
        transitionTo(Screen::BluetoothManufacturers, true);
      } else {
        startSelectedBluetoothTool();
      }
      return;
    case Screen::BluetoothManufacturers:
      if (bluetoothManufacturerFilterUsesWifi(bluetoothManufacturerSelected_)) {
        wifiReturnScreen_ = Screen::BluetoothManufacturers;
        startLaunchJob(LaunchJob::FlockHybrid, bluetoothManufacturerSelected_,
                       "FLOCK HYBRID");
      } else {
        startSelectedBluetoothTool();
      }
      return;
    case Screen::BluetoothAttacks: {
      if (bluetoothAttackSelected_ == 2) {
        beginSwiftPairMessageKeyboard();
      } else {
        startLaunchJob(LaunchJob::BluetoothAttack, bluetoothAttackSelected_,
                       kBluetoothAttackLabels[bluetoothAttackSelected_]);
      }
      return;
    }
    case Screen::BLESpooferMenu:
      // v1 style: SELECT sends one packet immediately, stays on same screen
      bleSendSpooferDevice();
      return;
    case Screen::Tools:
      if (toolsSelected_ == 0) {
        gpsHomeSelected_ = 0;
        refreshGpsSuiteSnapshot(GpsSuiteCommand::Snapshot);
        transitionTo(Screen::GpsHome, true);
      } else if (toolsSelected_ == 1) {
        startLaunchJob(LaunchJob::FindMyLab, 0, "FIND MY");
      } else if (toolsSelected_ == 2) {
        irSelected_ = 0;
        irRawPage_ = 0;
        refreshIrSnapshot(IrCommand::Snapshot);
        lastIrDrawVersion_ = 0;
        transitionTo(Screen::IrTools, true);
      } else if (toolsSelected_ == 3) {
        transitionTo(Screen::RubberDuckyHome, true);
        Serial.println("[MENU] Opened Rubber Ducky application hub");
      } else {
        openPlaceholderApp(kToolLabels[toolsSelected_], "FEATURE", Screen::Tools);
      }
      return;
    case Screen::GpsHome:
      switch (gpsHomeSelected_) {
        case 0: transitionTo(Screen::GpsLive, true); break;
        case 1: transitionTo(Screen::GpsRadar, true); break;
        case 2:
          gpsWardriveSelected_ = 0;
          refreshGpsSuiteSnapshot(GpsSuiteCommand::Snapshot);
          transitionTo(Screen::GpsWardriveMenu, true);
          break;
      }
      return;
    case Screen::GpsTrackLogger:
      // Track logger was removed from the visible GPS suite.
      transitionTo(Screen::GpsHome, false);
      return;
    case Screen::GpsWardriveMenu:
      if (gpsWardriveSelected_ == 0U) {
        if (!gpsSuite_.armed && !gpsSuite_.running) {
          refreshGpsSuiteSnapshot(GpsSuiteCommand::NextWardriveMode);
        }
      } else if (gpsWardriveSelected_ == 1U) {
        if (!gpsSuite_.armed && !gpsSuite_.running) {
          refreshGpsSuiteSnapshot(GpsSuiteCommand::ToggleFilePolicy);
        }
      } else {
        toggleGpsWardrive();
      }
      drawGpsWardriveMenuScreen();
      return;
    case Screen::GpsWifiWardrive:
    case Screen::GpsBleWardrive:
      toggleGpsWardrive();
      return;
    case Screen::FindMyLab:
      changeFindMyLabSetting(0, true);
      return;
    case Screen::IrTools:
      executeIrAction();
      return;
    case Screen::IrRawView:
      handleIrSelect();
      return;
    case Screen::RubberDuckyHome:
      if (rubberDuckyHomeSelected_ == 0) {
        // Start BLE HID and open payloads
        if (rubberDuckyProvider_ != nullptr) {
          rubberDuckyProvider_(RubberDuckyCommand::StartBleHid, rubberDuckySnapshot, nullptr);
        }
        // Transition to the payloads screen first so the UI renders promptly.
        transitionTo(Screen::RubberDuckyPayloads, true);
        // Refresh payload list (may block on SD); update the screen afterward.
        refreshRubberDuckyPayloads(false);
        drawRubberDuckyPayloadsScreen();
      } else {
        // Start USB HID and open payloads
        if (rubberDuckyProvider_ != nullptr) {
          rubberDuckyProvider_(RubberDuckyCommand::StartUsbHid, rubberDuckySnapshot, nullptr);
        }
        transitionTo(Screen::RubberDuckyPayloads, true);
        refreshRubberDuckyPayloads(false);
        drawRubberDuckyPayloadsScreen();
      }
      return;
    case Screen::RubberDuckyPayloads:
      // Open only a payload row that is currently visible in this UI.
      if (rubberDuckyPayloadsSelected_ < fileManager_.entryCount &&
          rubberDuckyEntryIsPayload(fileManager_.entries[rubberDuckyPayloadsSelected_])) {
        // Build full path
        char fullPath[300] = {0};
        std::snprintf(fullPath, sizeof(fullPath), "%s/%s", storage_paths::kRubberDuckyPayloads, fileManager_.entries[rubberDuckyPayloadsSelected_].name);
        std::snprintf(rubberDuckySnapshot.currentPayloadName, sizeof(rubberDuckySnapshot.currentPayloadName), "%s", fileManager_.entries[rubberDuckyPayloadsSelected_].name);
        std::snprintf(rubberDuckySnapshot.currentPayloadPath, sizeof(rubberDuckySnapshot.currentPayloadPath), "%s", fullPath);
        if (rubberDuckyProvider_ != nullptr) {
          rubberDuckyProvider_(RubberDuckyCommand::LoadPayload, rubberDuckySnapshot, fullPath);
        }
        transitionTo(Screen::RubberDuckyExecute, true);
      }
      return;
    case Screen::RubberDuckyExecute:
      // Execute if HID connected
      if (!rubberDuckySnapshot.isConnected) {
        playSoundEvent(SoundEvent::Error, errorChime_);
        return;
      }
      if (rubberDuckyProvider_ != nullptr) {
        rubberDuckyProvider_(RubberDuckyCommand::ExecutePayload, rubberDuckySnapshot, rubberDuckySnapshot.currentPayloadPath);
      }
      return;
    case Screen::AppPlaceholder:
      return;
    case Screen::BluetoothTool:
      if (bluetoothSnapshot_.tool == BluetoothToolId::Analyzer ||
          bluetoothSnapshot_.entryCount == 0) {
        refreshBluetoothSnapshot(BluetoothCommand::Reset);
        drawBluetoothToolScreen();
      } else openBluetoothSelectedDetail();
      return;
    case Screen::BluetoothDetail:
      return;
    case Screen::WifiTool:
      if (attackTargetSelectionMode_ && wifiSnapshot_.tool == WifiToolId::ScanAps) {
        // In target selection mode - pick ONE target and launch attack immediately
        if (wifiSnapshot_.entryCount > 0 && wifiToolSelected_ < wifiSnapshot_.entryCount) {
          const WifiListEntry& entry = wifiSnapshot_.entries[wifiToolSelected_];
          
          // Parse BSSID from mac field
          uint8_t bssid[6] = {0};
          if (sscanf(entry.mac, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
                     &bssid[0], &bssid[1], &bssid[2], &bssid[3], &bssid[4], &bssid[5]) == 6) {
            
            // Get first channel from channelMask
            uint8_t channel = 1;
            for (uint8_t ch = 1; ch <= 13; ch++) {
              if (entry.channelMask & (1 << (ch - 1))) {
                channel = ch;
                break;
              }
            }
            
            // Add the single target
            clearAttackTargets();
            addAttackTarget(bssid, entry.primary, channel);
            
            // The scan shutdown and attack initializer run in the shared
            // adaptive launch worker. Fast starts transition immediately;
            // slower starts show the cancellable hourglass after 200 ms.
            attackTargetSelectionMode_ = false;
            Serial.printf("[ATTACK] Target selected: %s (CH %u) - launching attack %u\n",
                          entry.primary, channel, pendingAttackIndex_);
            startLaunchJob(LaunchJob::WifiTargetAttack, pendingAttackIndex_,
                           kWifiAttackLabels[pendingAttackIndex_]);

            playSoundEvent(SoundEvent::Selection, selectionChime_);
          }
        }
      } else if (wifiSnapshot_.tool == WifiToolId::PacketSniffer) {
        refreshWifiSnapshot(WifiCommand::ToggleChannelMode);
        drawWifiToolScreen();
      } else if (wifiSnapshot_.tool == WifiToolId::ChannelAnalyzer) {
        refreshWifiSnapshot(WifiCommand::NextView);
        drawWifiToolScreen();
      } else if (wifiSnapshot_.tool == WifiToolId::ScanAll || wifiSnapshot_.tool == WifiToolId::ScanAps) {
        if (wifiToolUsesEntryList() && wifiSnapshot_.entryCount > 0) openWifiSelectedDetail();
      } else if (wifiToolUsesEntryList() && wifiSnapshot_.entryCount > 0) {
        openWifiSelectedDetail();
      } else {
        refreshWifiSnapshot(WifiCommand::Rescan);
        wifiToolSelected_ = 0;
        wifiToolScroll_ = 0;
        drawWifiToolScreen();
      }
      return;
    case Screen::WifiDetail:
      if (wifiSnapshot_.bssidDetailCount > 1) {
        wifiDetailBssidIndex_ = static_cast<uint8_t>(
            (wifiDetailBssidIndex_ + 1U) % wifiSnapshot_.bssidDetailCount);
        drawWifiDetailBody();
      }
      return;
    case Screen::GpsSettings:
      changeGpsSetting(1, true);
      return;
    case Screen::BluetoothSettings:
    case Screen::SubGhzSettings:
    case Screen::Ghz24Settings:
    case Screen::GpsLive:
    case Screen::GpsRadar:
    case Screen::GpsTime:
    case Screen::GpsDiagnostics:
    case Screen::ScreenSaverActive: return;
  }
}



void MainMenu::activateLongSelection() {
  if (launchActive_) return;
  if (wakeIfScreenSaverActive()) return;
  recordActivity();
  if (screen_ == Screen::SubGhzReplay &&
      subGhzReplayProvider_ != nullptr) {
    if (subGhzReplaySnapshot_.state ==
            cc1101replay::ReplayState::Listening ||
        subGhzReplaySnapshot_.state ==
            cc1101replay::ReplayState::Capturing) {
      refreshSubGhzReplaySnapshot(
          cc1101replay::ReplayCommand::StopListening);
    }
    const bool started = refreshSubGhzReplaySnapshot(
        cc1101replay::ReplayCommand::StartListening);
    lastSubGhzReplayDrawVersion_ = 0;
    drawSubGhzReplayBody();
    updateLedForCurrentScreen();
    triggerStatusLedEvent(started ? StatusLedEvent::Action
                                  : StatusLedEvent::Error);
    playSoundEvent(started ? SoundEvent::Selection : SoundEvent::Error,
                   started ? selectionChime_ : errorChime_);
    return;
  }
  if (screen_ == Screen::IrRawView) {
    handleIrLongSelect();
    return;
  }
  if (screen_ == Screen::RubberDuckyPayloads) {
    if (fileManager_.entryCount > 0 && rubberDuckyPayloadsSelected_ < fileManager_.entryCount) {
      const FileManagerEntry& selected = fileManager_.entries[rubberDuckyPayloadsSelected_];
      std::snprintf(fileSelectedPath_, sizeof(fileSelectedPath_), "%s", selected.path);
      std::snprintf(fileSelectedName_, sizeof(fileSelectedName_), "%s", selected.name);
      fileDeleteMarkedMode_ = false;
      fileDeleteReturnScreen_ = Screen::RubberDuckyPayloads;
      fileDeleteSelected_ = 0;
      transitionTo(Screen::FileDeleteConfirm, true);
    }
    return;
  }
  if (screen_ == Screen::FileManager) {
    if (assetPickerMode_ == AssetPickerMode::None) toggleCurrentFileMark();
    return;
  }
  if (screen_ == Screen::FileRenameKeyboard) {
    fileRenameLowercase_ = !fileRenameLowercase_;
    drawFileRenameKeyboard();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiSSIDKeyboard) {
    ssidKeyboardLowercase_ = !ssidKeyboardLowercase_;
    drawSSIDKeyboard();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiPasswordKeyboard) {
    passwordKeyboardLowercase_ = !passwordKeyboardLowercase_;
    drawPasswordKeyboard();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::SwiftPairMessageKeyboard) {
    swiftPairMessageLowercase_ = !swiftPairMessageLowercase_;
    drawSwiftPairMessageKeyboard();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (screen_ == Screen::WifiTool || screen_ == Screen::WifiDetail) {
    const WifiToolId tool = wifiSnapshot_.tool;
    if (static_cast<uint8_t>(tool) < static_cast<uint8_t>(WifiToolId::Count)) {
      if (screen_ == Screen::WifiDetail && wifiProvider_ != nullptr) {
        wifiProvider_(WifiCommand::ClearFocus, tool, wifiSnapshot_);
        screen_ = Screen::WifiTool;
      }
      wifiToolSelected_ = 0;
      wifiToolScroll_ = 0;
      wifiToolAnchorRow_ = 0;
      if ((flockHybridActive_ || wifiFlockHybridActive()) &&
          tool == WifiToolId::FlockDetector) {
        const uint8_t filter = bluetoothSnapshot_.manufacturerFilter;
        stopFlockHybridSession("RESNIFF");
        startFlockHybridSession(filter);
      } else {
        refreshWifiSnapshot(WifiCommand::Rescan);
      }
      wifiListFocusActive_ = false;
      drawWifiToolScreen();
      playSoundEvent(SoundEvent::Selection, selectionChime_);
      Serial.printf("[WIFI] Long SELECT resniffed %s\n", wifiToolName(tool));
    }
  }
  if (screen_ == Screen::BluetoothTool || screen_ == Screen::BluetoothDetail) {
    const BluetoothToolId tool = bluetoothSnapshot_.tool;
    if (screen_ == Screen::BluetoothDetail) screen_ = Screen::BluetoothTool;
    bluetoothToolSelected_ = 0;
    bluetoothToolScroll_ = 0;
    bluetoothToolAnchorRow_ = 0;
    refreshBluetoothSnapshot(BluetoothCommand::Reset);
    drawBluetoothToolScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    Serial.printf("[BLE] Long SELECT resniffed %s\n", bluetoothToolName(tool));
  }
}

uint8_t MainMenu::selectedIndex() const {
  return selected_;
}

bool MainMenu::packetSnifferManualInputActive() const {
  return screen_ == Screen::WifiTool &&
         wifiSnapshot_.tool == WifiToolId::PacketSniffer &&
         !wifiSnapshot_.automaticChannel;
}

void MainMenu::setSelection(uint8_t index) {
  if (index >= kItemCount || index == selected_) {
    return;
  }

  const uint8_t previous = selected_;
  selected_ = index;
  animationFrame_ = 0;
  lastAnimationAt_ = millis();

  drawItem(previous, false);
  drawItem(selected_, true);

  int16_t previousX, previousY, previousWidth, previousHeight;
  int16_t currentX, currentY, currentWidth, currentHeight;
  itemBounds(previous, previousX, previousY, previousWidth, previousHeight);
  itemBounds(selected_, currentX, currentY, currentWidth, currentHeight);
  presentRegion(previousX, previousY, previousWidth, previousHeight);
  presentRegion(currentX, currentY, currentWidth, currentHeight);

  Serial.printf("[MENU] Highlight %u: %s\n", static_cast<unsigned>(selected_), kLabels[selected_]);
  playSoundEvent(SoundEvent::Selection, selectionChime_);
}

void MainMenu::playDirectionalTransition(bool forward) {
  if (framePresenter_ == nullptr) {
    presentFull();
    return;
  }

  // The new page is already complete in the framebuffer. Reveal it in narrow
  // vertical strips while the previous page remains on the physical panel.
  // No black clear is ever sent, so the transition cannot flash or flicker.
  constexpr int16_t kStripWidth = 16;
  constexpr uint16_t kStripDelayMs = 7;
  transitionActive_ = true;

  if (forward) {
    for (int16_t right = display_.width(); right > 0; right -= kStripWidth) {
      const int16_t x = right > kStripWidth ? right - kStripWidth : 0;
      const int16_t width = right - x;
      framePresenter_(x, 0, width, display_.height());
      delay(kStripDelayMs);
    }
  } else {
    for (int16_t x = 0; x < display_.width(); x += kStripWidth) {
      const int16_t remaining = static_cast<int16_t>(display_.width() - x);
      const int16_t width = remaining < kStripWidth ? remaining : kStripWidth;
      framePresenter_(x, 0, width, display_.height());
      delay(kStripDelayMs);
    }
  }

  transitionActive_ = false;
}

void MainMenu::updateLedForCurrentScreen() {
  switch (screen_) {
    case Screen::WifiSettings:
    case Screen::WifiSniffers:
    case Screen::WifiAttacks:
    case Screen::WifiConfigSettings:
    case Screen::WifiDiagnostics:
      setStatusLedProfile(StatusLedProfile::WifiPassive);
      setStatusLedContext(StatusLedContext::WifiNavigation);
      return;
    case Screen::BluetoothHome:
    case Screen::BluetoothSniffers:
    case Screen::BluetoothAttacks:
    case Screen::BluetoothManufacturers:
    case Screen::BluetoothSettings:
      setStatusLedProfile(StatusLedProfile::BluetoothPassive);
      setStatusLedContext(StatusLedContext::BluetoothNavigation);
      return;
    case Screen::BLEAttackSourApple:
      setStatusLedProfile(StatusLedProfile::BluetoothSourApple);
      setStatusLedContext(isBLEAttackRunning()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::BLEAttackSwiftPair:
      setStatusLedProfile(StatusLedProfile::BluetoothSwiftPair);
      setStatusLedContext(isBLEAttackRunning()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::BLEAttackSwiftPairMessage:
      setStatusLedProfile(StatusLedProfile::BluetoothSwiftPairMessage);
      setStatusLedContext(isBLEAttackRunning()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::BLEAttackSamsung:
      setStatusLedProfile(StatusLedProfile::BluetoothSamsung);
      setStatusLedContext(isBLEAttackRunning()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::BLEAttackBeaconSpam:
      setStatusLedProfile(StatusLedProfile::BluetoothBeacon);
      setStatusLedContext(isBLEAttackRunning()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::BLEAttackSpamAll:
      setStatusLedProfile(StatusLedProfile::BluetoothSpamAll);
      setStatusLedContext(isBLEAttackRunning()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::BLESpooferMenu:
      setStatusLedProfile(StatusLedProfile::BluetoothSpoofer);
      setStatusLedContext(StatusLedContext::Paused);
      return;
    case Screen::Tools:
      setStatusLedProfile(StatusLedProfile::Default);
      setStatusLedContext(StatusLedContext::Tools);
      return;
    case Screen::FindMyLab:
      setStatusLedProfile(StatusLedProfile::FindMy);
      setStatusLedContext(findMyLabSnapshot_.running &&
                          !findMyLabSnapshot_.suspendedForRadio
          ? StatusLedContext::FindMy : StatusLedContext::Paused);
      return;
    case Screen::FileManager:
    case Screen::FileViewer:
    case Screen::FileActions:
    case Screen::FileRenameKeyboard:
    case Screen::FileDeleteConfirm:
      setStatusLedProfile(StatusLedProfile::FileManager);
      setStatusLedContext(StatusLedContext::FileManager);
      return;
    case Screen::Storage:
    case Screen::FormatConfirm:
    case Screen::FormatProgress:
      setStatusLedProfile(StatusLedProfile::Storage);
      setStatusLedContext(StatusLedContext::Storage);
      return;
    case Screen::GpsSettings:
    case Screen::GpsHome:
    case Screen::GpsLive:
    case Screen::GpsRadar:
    case Screen::GpsTime:
    case Screen::GpsDiagnostics:
    case Screen::GpsTrackLogger:
    case Screen::GpsWardriveMenu:
    case Screen::GpsWifiWardrive:
    case Screen::GpsBleWardrive:
      setStatusLedProfile(StatusLedProfile::Gps);
      setStatusLedContext(
          gpsSuite_.running ? StatusLedContext::AppActive
                            : StatusLedContext::Gps);
      return;
    case Screen::RubberDuckyHome:
    case Screen::RubberDuckyPayloads:
    case Screen::RubberDuckyExecute:
      setStatusLedProfile(StatusLedProfile::RubberDucky);
      setStatusLedContext(StatusLedContext::RubberDucky);
      return;
    case Screen::WifiTool:
    case Screen::WifiDetail:
      setStatusLedProfile(wifiToolLedProfile(wifiSnapshot_.tool));
      // The scanner updates its own phase in real time.
      return;
    case Screen::BluetoothTool:
    case Screen::BluetoothDetail:
      setStatusLedProfile(bluetoothToolLedProfile(bluetoothSnapshot_.tool));
      // The scanner updates its own phase in real time.
      return;
    case Screen::IrTools:
    case Screen::IrRawView:
      if (irViewMode_ == IrViewMode::NoiseGenerator) {
        setStatusLedProfile(StatusLedProfile::IrNoiseGenerator);
      } else if (irViewMode_ == IrViewMode::SignalGenerator ||
                 irViewMode_ == IrViewMode::SignalSearcher) {
        setStatusLedProfile(StatusLedProfile::IrSignalGenerator);
      } else if (irViewMode_ == IrViewMode::SavedBrowser ||
                 irViewMode_ == IrViewMode::RemoteButtons ||
                 irViewMode_ == IrViewMode::RemoteDetails) {
        setStatusLedProfile(StatusLedProfile::IrSavedRemote);
      } else {
        setStatusLedProfile(StatusLedProfile::IrReceive);
      }
      setStatusLedContext(StatusLedContext::IrMonitor);
      return;
    case Screen::Ghz24Home:
    case Screen::Ghz24Sniffers:
    case Screen::Ghz24Attacks:
      setStatusLedProfile(StatusLedProfile::Ghz24Passive);
      setStatusLedContext(StatusLedContext::AppActive);
      return;
    case Screen::Ghz24Tool:
      setStatusLedProfile(ghz24ToolLedProfile(ghz24Snapshot_.tool));
      setStatusLedContext(StatusLedContext::PassiveSniffing);
      return;
    case Screen::SubGhzHome:
    case Screen::SubGhzSniffers:
    case Screen::SubGhzTransmitters:
      setStatusLedProfile(StatusLedProfile::SubGhzPassive);
      setStatusLedContext(StatusLedContext::AppActive);
      return;
    case Screen::SubGhzTool:
      setStatusLedProfile(subGhzToolLedProfile(subGhzSnapshot_.tool));
      setStatusLedContext(StatusLedContext::PassiveSniffing);
      return;
    case Screen::SubGhzJammer:
      setStatusLedProfile(StatusLedProfile::SubGhzJammer);
      setStatusLedContext(subGhzJammerSnapshot_.running
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::SubGhzReplay: {
      setStatusLedProfile(StatusLedProfile::SubGhzReplay);
      const auto state = subGhzReplaySnapshot_.state;
      const bool active = state == cc1101replay::ReplayState::Listening ||
          state == cc1101replay::ReplayState::Capturing ||
          state == cc1101replay::ReplayState::Replaying;
      setStatusLedContext(active ? StatusLedContext::AppActive
                                 : StatusLedContext::Paused);
      return;
    }
    case Screen::SubGhzSavedFiles:
    case Screen::SubGhzTransmit:
      setStatusLedProfile(StatusLedProfile::SubGhzFileTransmit);
      setStatusLedContext(StatusLedContext::Paused);
      return;
    case Screen::Ghz24Jammer:
      setStatusLedProfile(StatusLedProfile::Ghz24Jammer);
      setStatusLedContext(jammerSnapshot_.running
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::Ghz24ProtoKill:
      setStatusLedProfile(StatusLedProfile::Ghz24ProtoKill);
      setStatusLedContext(protoKillSnapshot_.running
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::BeaconSpam:
      setStatusLedProfile(StatusLedProfile::WifiBeacon);
      setStatusLedContext(isBeaconSpamActive()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::RickRollBeacon:
      setStatusLedProfile(StatusLedProfile::WifiRickRoll);
      setStatusLedContext(isRickRollBeaconActive()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::EvilPortal:
      setStatusLedProfile(StatusLedProfile::WifiPortal);
      setStatusLedContext(isEvilPortalActive()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::ProbeFlood:
      setStatusLedProfile(StatusLedProfile::WifiProbeFlood);
      setStatusLedContext(isProbeFloodActive()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::DeauthFlood:
      setStatusLedProfile(StatusLedProfile::WifiDeauth);
      setStatusLedContext(isDeauthFloodActive()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::APCloneSpam:
      setStatusLedProfile(StatusLedProfile::WifiApClone);
      setStatusLedContext(isAPCloneSpamActive()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::BadMsg:
      setStatusLedProfile(StatusLedProfile::WifiBadMsg);
      setStatusLedContext(isBadMsgActive()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::ChannelSwitch:
      setStatusLedProfile(StatusLedProfile::WifiChannelSwitch);
      setStatusLedContext(isChannelSwitchActive()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::QuietAttack:
      setStatusLedProfile(StatusLedProfile::WifiQuiet);
      setStatusLedContext(isQuietAttackActive()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::AssocSleep:
      setStatusLedProfile(StatusLedProfile::WifiAssocSleep);
      setStatusLedContext(isAssocSleepActive()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::SAECommitFlood:
      setStatusLedProfile(StatusLedProfile::WifiSae);
      setStatusLedContext(isSAECommitFloodActive()
          ? StatusLedContext::AppActive : StatusLedContext::Paused);
      return;
    case Screen::AppPlaceholder:
      setStatusLedProfile(StatusLedProfile::Default);
      setStatusLedContext(StatusLedContext::AppActive);
      return;
    case Screen::Main:
    case Screen::Settings:
    case Screen::DisplaySettings:
    case Screen::SoundSettings:
    case Screen::LedSettings:
    case Screen::BatterySettings:
    case Screen::SubGhzSettings:
    case Screen::Ghz24Settings:
    case Screen::About:
    case Screen::RebootConfirm:
    case Screen::ResetConfirm:
    case Screen::ScreenSaverActive:
    default:
      setStatusLedProfile(StatusLedProfile::Default);
      setStatusLedContext(StatusLedContext::Idle);
      return;
  }
}

void MainMenu::transitionTo(Screen target, bool forward) {
  if (target == screen_) return;

  if (transitionCapture_ != nullptr) {
    transitionCapture_();
  }

  screen_ = target;
  updateLedForCurrentScreen();
  presentationSuppressed_ = true;
  redrawCurrentScreen();
  presentationSuppressed_ = false;

  if (transitionPresenter_ != nullptr) {
    transitionPresenter_(forward);
  } else {
    playDirectionalTransition(forward);
  }
  recordActivity();
}

void MainMenu::redrawCurrentScreen() {
  switch(screen_) {
    case Screen::Main:
      beginAtomicRender();
      drawStaticChrome();
      for(uint8_t i=0;i<kItemCount;++i) drawItem(i,i==selected_);
      endAtomicRender();
      break;
    case Screen::Settings: drawSettingsScreen(); break;
    case Screen::DisplaySettings: drawDisplaySettingsScreen(); break;
    case Screen::SoundSettings: drawSoundSettingsScreen(); break;
    case Screen::LedSettings: drawLedSettingsScreen(); break;
    case Screen::BatterySettings: drawBatterySettingsScreen(); break;
    case Screen::WifiConfigSettings: drawWifiConfigSettingsScreen(); break;
    case Screen::WifiSettings: drawWifiHomeScreen(); break;
    case Screen::WifiDiagnostics: drawWifiDiagnosticsScreen(); break;
    case Screen::WifiSniffers: drawWifiSnifferMenu(); break;
    case Screen::WifiAttacks: drawWifiAttackMenu(); break;
    case Screen::WifiTool: drawWifiToolScreen(); break;
    case Screen::WifiDetail: drawWifiDetailScreen(); break;
    case Screen::BeaconSpam: drawBeaconSpamScreen(); break;
    case Screen::RickRollBeacon: drawRickRollBeaconScreen(); break;
    case Screen::EvilPortal: drawEvilPortalScreen(); break;
    case Screen::ProbeFlood: drawProbeFloodScreen(); break;
    case Screen::DeauthFlood: drawDeauthFloodScreen(); break;
    case Screen::APCloneSpam: drawAPCloneSpamScreen(); break;
    case Screen::BadMsg: drawBadMsgScreen(); break;
    case Screen::ChannelSwitch: drawChannelSwitchScreen(); break;
    case Screen::QuietAttack: drawQuietAttackScreen(); break;
    case Screen::AssocSleep: drawAssocSleepScreen(); break;
    case Screen::SAECommitFlood: drawSAECommitFloodScreen(); break;
    case Screen::BluetoothHome: drawBluetoothHomeScreen(); break;
    case Screen::BluetoothSniffers: drawBluetoothSnifferMenu(); break;
    case Screen::BluetoothAttacks: drawBluetoothAttackMenu(); break;
    case Screen::BluetoothManufacturers: drawBluetoothManufacturerMenu(); break;
    case Screen::BluetoothTool: drawBluetoothToolScreen(); break;
    case Screen::BluetoothDetail: drawBluetoothDetailScreen(); break;
    case Screen::BLEAttackSourApple: drawBLEAttackSourApple(); break;
    case Screen::BLEAttackSwiftPair: drawBLEAttackSwiftPair(); break;
    case Screen::BLEAttackSwiftPairMessage: drawBLEAttackSwiftPairMessage(); break;
    case Screen::BLEAttackSamsung: drawBLEAttackSamsung(); break;
    case Screen::BLEAttackBeaconSpam: drawBLEAttackBeaconSpam(); break;
    case Screen::BLEAttackSpamAll: drawBLEAttackSpamAll(); break;
    case Screen::BLESpooferMenu: drawBLESpooferMenu(); break;
    case Screen::SubGhzHome: drawSubGhzHomeScreen(); break;
    case Screen::SubGhzJammer: drawSubGhzJammerScreen(); break;
    case Screen::SubGhzReplay: drawSubGhzReplayScreen(); break;
    case Screen::SubGhzSavedFiles: drawSubGhzSavedFilesScreen(); break;
    case Screen::SubGhzTransmit: drawSubGhzTransmitScreen(); break;
    case Screen::SubGhzSniffers: drawSubGhzSnifferMenu(); break;
    case Screen::SubGhzTransmitters: drawSubGhzTransmitterMenu(); break;
    case Screen::SubGhzTool: drawSubGhzToolScreen(); break;
    case Screen::BluetoothSettings:
    case Screen::SubGhzSettings:
    case Screen::Ghz24Settings:
      drawModuleSettingsScreen(screen_);
      break;
    case Screen::GpsSettings: drawGpsSettingsScreen(); break;
    case Screen::GpsHome: drawGpsHomeScreen(); break;
    case Screen::GpsLive: drawGpsLiveScreen(); break;
    case Screen::GpsRadar: drawGpsRadarScreen(); break;
    case Screen::GpsTime: drawGpsTimeScreen(); break;
    case Screen::GpsDiagnostics: drawGpsDiagnosticsScreen(); break;
    case Screen::GpsTrackLogger: drawGpsTrackLoggerScreen(); break;
    case Screen::GpsWardriveMenu: drawGpsWardriveMenuScreen(); break;
    case Screen::GpsWifiWardrive: drawGpsWardriveStatusScreen(true); break;
    case Screen::GpsBleWardrive: drawGpsWardriveStatusScreen(false); break;
    case Screen::Ghz24Home: drawGhz24HomeScreen(); break;
    case Screen::Ghz24Sniffers: drawGhz24SnifferMenu(); break;
    case Screen::Ghz24Attacks: drawGhz24AttackMenu(); break;
    case Screen::Ghz24Jammer: drawGhz24JammerScreen(); break;
    case Screen::Ghz24Tool: drawGhz24ToolScreen(); break;
    case Screen::Tools: drawToolsScreen(); break;
    case Screen::RubberDuckyHome: drawRubberDuckyHomeScreen(); break;
    case Screen::RubberDuckyPayloads: drawRubberDuckyPayloadsScreen(); break;
    case Screen::RubberDuckyExecute: drawRubberDuckyExecuteScreen(); break;
    case Screen::FindMyLab: drawFindMyLabScreen(); break;
    case Screen::IrTools: drawIrToolsScreen(); break;
    case Screen::IrRawView: drawIrRawView(); break;
    case Screen::AppPlaceholder: drawAppPlaceholderScreen(); break;
    case Screen::FileManager: drawFileManagerScreen(); break;
    case Screen::FileViewer: drawFileViewerScreen(); break;
    case Screen::FileActions: drawFileActionsScreen(); break;
    case Screen::FileRenameKeyboard: drawFileRenameKeyboard(); break;
    case Screen::WifiSSIDKeyboard: drawSSIDKeyboard(); break;
    case Screen::WifiPasswordKeyboard: drawPasswordKeyboard(); break;
    case Screen::SwiftPairMessageKeyboard: drawSwiftPairMessageKeyboard(); break;
    case Screen::FileDeleteConfirm: drawFileDeleteConfirmScreen(); break;
    case Screen::Storage: drawStorageScreen(); break;
    case Screen::FormatConfirm: drawFormatConfirmScreen(); break;
    case Screen::FormatProgress: drawFormatProgressScreen(); break;
    case Screen::About: drawAboutScreen(); break;
    case Screen::RebootConfirm: drawRebootConfirmScreen(); break;
    case Screen::ResetConfirm: drawResetConfirmScreen(); break;
    case Screen::ScreenSaverActive: drawScreenSaverInitial(); break;
  }
}



void MainMenu::drawPageChrome(const char* title, const char* subtitle) {
  display_.fillScreen(kBlack);
  drawStatusBar();
  drawTechText(10, 28, title, kWhite, 2, 2);
  if (subtitle != nullptr && subtitle[0] != '\0') {
    drawTechText(11, 50, subtitle, kSoft, 1, 1);
  }
  display_.drawFastHLine(10, 62, 220, kStatusLine);
}

void MainMenu::drawCompactPageChrome(const char* title) {
  display_.fillScreen(kBlack);
  drawStatusBar();
  drawTechText(10, 28, title, kWhite, 1, 1);
  display_.drawFastHLine(10, 44, 220, kStatusLine);
}

void MainMenu::drawFooterHints(const char* leftText, const char* rightText) {
  display_.fillRect(0, 292, 240, 28, kBlack);
  display_.drawFastHLine(10, 298, 220, kStatusLine);

  constexpr int16_t kLeftX = 12;
  constexpr int16_t kRightEdge = 228;
  constexpr int16_t kGap = 8;
  constexpr int16_t kUsable = kRightEdge - kLeftX;

  char left[40] = {0};
  char right[28] = {0};
  const bool hasRight = rightText != nullptr && rightText[0] != '\0';
  const int16_t leftNatural = measureTechText(leftText, 1, 1);
  const int16_t rightNatural = hasRight ? measureTechText(rightText, 1, 1) : 0;
  int16_t leftBudget = leftNatural;
  int16_t rightBudget = rightNatural;
  if (!hasRight) {
    leftBudget = kUsable;
  } else if (leftNatural + rightNatural + kGap > kUsable) {
    const int16_t usable = kUsable - kGap;
    if (leftNatural <= usable / 2) {
      leftBudget = leftNatural;
      rightBudget = usable - leftBudget;
    } else if (rightNatural <= usable / 2) {
      rightBudget = rightNatural;
      leftBudget = usable - rightBudget;
    } else {
      rightBudget = usable / 2;
      leftBudget = usable - rightBudget;
    }
  }
  copyFittedTechText(left, sizeof(left), leftText, leftBudget, 1, 1);
  if (hasRight) copyFittedTechText(right, sizeof(right), rightText, rightBudget, 1, 1);
  if (left[0] != '\0') drawTechText(kLeftX, 305, left, kSoft, 1, 1);
  if (right[0] == '\0') return;
  const int16_t rightWidth = measureTechText(right, 1, 1);
  drawTechText(static_cast<int16_t>(kRightEdge - rightWidth), 305, right, kSoft, 1, 1);
}

void MainMenu::drawSettingsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("SETTINGS");
  for (uint8_t index=0; index<kSettingsItemCount; ++index) drawSettingsRow(index,index==settingsSelected_);
  endAtomicRender();
}

void MainMenu::drawSettingsRow(uint8_t index, bool selected) {
  if (index>=kSettingsItemCount) return;
  constexpr int16_t x=10, w=220, h=21;
  const int16_t y=49+index*24;
  display_.fillRect(x-1,y-1,w+2,h+2,kBlack);
  if (selected) {
    display_.fillRoundRect(x,y,w,h,4,kPanelSelected);
    display_.drawRoundRect(x,y,w,h,4,kBorderSelected);
  } else {
    display_.drawFastHLine(x+4,y+h-1,w-8,kStatusLine);
  }
  drawTechText(16,y+7,kSettingsLabels[index],selected?kWhite:kLabel,1,1);
  const uint16_t arrow=selected?kWhite:kDim;
  display_.drawLine(216,y+5,222,y+10,arrow);
  display_.drawLine(222,y+10,216,y+15,arrow);
}

void MainMenu::drawDisplaySettingsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("DISPLAY");
  for (uint8_t i = 0; i < kDisplaySettingCount; ++i) {
    drawDisplaySettingRow(i, i == displaySelected_);
  }
  endAtomicRender();
}

bool MainMenu::displaySettingEnabled(uint8_t index) const {
  if (index >= kDisplaySettingCount) return false;
  if (index >= 6U || index <= 1U) return true;
  if (!screenSaverEnabled_) return false;
  if (index == 4U) {
    return screenSaverStyleIndex_ == kScreenSaverStyleCount - 1U && sdMounted_;
  }
  if (index == 5U &&
      screenSaverStyleIndex_ == kScreenSaverStyleCount - 1U) {
    return sdMounted_ && SD.exists(kCustomSaverTarget);
  }
  return true;
}

bool MainMenu::soundSettingEnabled(uint8_t index) const {
  if (index >= kSoundSettingCount) return false;
  if (index == 0U) return true;
  if (!soundEnabled_) return false;
  const bool customSelected = startupChime_ == kChimeProfileCount - 1U ||
      selectionChime_ == kChimeProfileCount - 1U ||
      errorChime_ == kChimeProfileCount - 1U;
  if (index == 5U) return customSelected && sdMounted_;
  if (index == 9U) {
    return customSelected && sdMounted_ && SD.exists(kCustomSoundTarget);
  }
  return true;
}

bool MainMenu::ledSettingEnabled(uint8_t index) const {
  if (index >= kLedSettingCount) return false;
  if (index == 0U) return true;
  if (index == 1U) return false;  // GPIO38 is dedicated to charger detection.
  if (!ledEnabled_) return false;
  const bool customSelected = ledIdleEffect_ == 4U || ledSniffEffect_ == 4U ||
      ledStartupEffect_ == 5U || ledErrorEffect_ == 4U;
  if (index == 8U) return customSelected && sdMounted_;
  return true;
}

bool MainMenu::wifiConfigSettingEnabled(uint8_t index) const {
  if (index >= kWifiSettingCount) return false;
  return index != 2U || isEvilPortalPasswordEnabled();
}

uint8_t MainMenu::adjacentEnabledSetting(
    uint8_t current, int8_t direction, uint8_t count,
    bool (MainMenu::*enabled)(uint8_t) const) const {
  if (count == 0U || enabled == nullptr) return current;
  uint8_t candidate = current;
  for (uint8_t attempt = 0; attempt < count; ++attempt) {
    candidate = direction < 0
        ? static_cast<uint8_t>(candidate == 0U ? count - 1U : candidate - 1U)
        : static_cast<uint8_t>((candidate + 1U) % count);
    if ((this->*enabled)(candidate)) return candidate;
  }
  return current;
}

void MainMenu::drawDisplaySettingRow(uint8_t index, bool selected) {
  if (index >= kDisplaySettingCount) return;
  const bool enabled = displaySettingEnabled(index);
  char value[22] = "OPEN";
  if (index == 0) std::snprintf(value, sizeof(value), "%u%%", static_cast<unsigned>(brightnessPercent_));
  else if (index == 1) std::snprintf(value, sizeof(value), "%s", screenSaverEnabled_ ? "ON" : "OFF");
  else if (index == 2) std::snprintf(value, sizeof(value), "%s", kScreenSaverTimeoutLabels[screenSaverTimeoutIndex_]);
  else if (index == 3) std::snprintf(value, sizeof(value), "%s", kScreenSaverStyleLabels[screenSaverStyleIndex_]);
  else if (index == 4) {
    std::snprintf(value, sizeof(value), "%s",
                  !screenSaverEnabled_ ? "DISABLED" :
                  (screenSaverStyleIndex_ != kScreenSaverStyleCount - 1U
                      ? "SET STYLE" :
                      (!sdMounted_ ? "SD OFFLINE" :
                       (SD.exists(kCustomSaverTarget) ? "CHOOSE" : "MISSING"))));
  } else if (index == 5) {
    std::snprintf(value, sizeof(value), "%s", enabled ? "RUN" : "DISABLED");
  } else if (index == 6) {
    std::snprintf(value, sizeof(value), "%s", lightTheme_ ? "LIGHT" : "DARK");
  } else if (index == 7) {
    std::snprintf(value, sizeof(value), "%s", showStatusClock_ ? "SHOWN" : "HIDDEN");
  }

  constexpr int16_t x = 10;
  constexpr int16_t width = 220;
  constexpr int16_t height = 26;
  constexpr int16_t step = 30;
  const int16_t y = static_cast<int16_t>(48 + index * step);
  display_.fillRect(x - 1, y - 1, width + 2, height + 2, kBlack);
  if (selected && enabled) {
    display_.fillRoundRect(x, y, width, height, 5, kPanelSelected);
    display_.drawRoundRect(x, y, width, height, 5, kBorderSelected);
  } else {
    display_.drawFastHLine(x + 4, y + height - 1, width - 8, kStatusLine);
  }

  drawTechText(16, y + 8, kDisplaySettingLabels[index],
               !enabled ? kDim : (selected ? kWhite : kLabel), 1, 1);
  const int16_t valueWidth = measureTechText(value, 1, 1);
  const uint16_t valueColor = !enabled ? kDim :
      (index == 4
          ? (SD.exists(kCustomSaverTarget) ? kSignalGreen : kSignalYellow)
          : (selected ? kWhite : kSoft));
  drawTechText(222 - valueWidth, y + 8, value, valueColor, 1, 1);

  if (index == 0) {
    constexpr int16_t barX = 16;
    constexpr int16_t barWidth = 206;
    const int16_t barY = static_cast<int16_t>(y + 17);
    display_.fillRoundRect(barX, barY, barWidth, 6, 2, kBlack);
    display_.drawRoundRect(barX, barY, barWidth, 6, 2, selected ? kWhite : kBorder);
    const int16_t fill = static_cast<int16_t>((barWidth - 4) * brightnessPercent_ / 100U);
    if (fill > 0) {
      display_.fillRoundRect(barX + 2, barY + 2, fill, 2, 1,
                             brightnessPercent_ >= 70 ? kSignalGreen : kWifiBlue);
    }
  }
}

void MainMenu::changeDisplaySetting(int8_t direction, bool activate) {
  if (!displaySettingEnabled(displaySelected_)) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    return;
  }
  if (direction == 0) direction = 1;
  switch (displaySelected_) {
    case 0: {
      int value = static_cast<int>(brightnessPercent_) + direction * 10;
      if (value > 100) value = 10;
      if (value < 10) value = 100;
      brightnessPercent_ = static_cast<uint8_t>(value);
      applyBrightness(brightnessPercent_);
      saveUiPreferences();
      break;
    }
    case 1:
      if (activate || direction != 0) {
        screenSaverEnabled_ = !screenSaverEnabled_;
        saveUiPreferences();
      }
      break;
    case 2: {
      int value = static_cast<int>(screenSaverTimeoutIndex_) + direction;
      if (value >= kScreenSaverTimeoutCount) value = 0;
      if (value < 0) value = kScreenSaverTimeoutCount - 1;
      screenSaverTimeoutIndex_ = static_cast<uint8_t>(value);
      saveUiPreferences();
      break;
    }
    case 3: {
      int value = static_cast<int>(screenSaverStyleIndex_) + direction;
      if (value >= kScreenSaverStyleCount) value = 0;
      if (value < 0) value = kScreenSaverStyleCount - 1;
      screenSaverStyleIndex_ = static_cast<uint8_t>(value);
      saveUiPreferences();
      break;
    }
    case 4:
      if (activate) {
        openAssetPicker(AssetPickerMode::ScreenSaver);
        return;
      }
      break;
    case 5:
      if (activate) {
        enterScreenSaver(true);
        return;
      }
      break;
    case 6:
      lightTheme_ = !lightTheme_;
      applyTheme();
      saveUiPreferences();
      break;
    case 7:
      showStatusClock_ = !showStatusClock_;
      drawnClockMinute_ = 0xFF;
      saveUiPreferences();
      break;
  }
  if (screen_ == Screen::DisplaySettings) drawDisplaySettingsScreen();
}

void MainMenu::drawSoundSettingsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("SOUND");
  for (uint8_t i = 0; i < kSoundSettingCount; ++i) drawSoundSettingRow(i, i == soundSelected_);
  endAtomicRender();
}

void MainMenu::drawSoundSettingRow(uint8_t index, bool selected) {
  if (index >= kSoundSettingCount) return;
  const bool enabled = soundSettingEnabled(index);
  char value[20] = "RUN";
  if (index == 0) std::snprintf(value, sizeof(value), "%s", soundEnabled_ ? "ON" : "OFF");
  else if (index == 1) std::snprintf(value, sizeof(value), "%u%%", static_cast<unsigned>(soundVolumePercent_));
  else if (index == 2) std::snprintf(value, sizeof(value), "%s", kStartupChimeLabels[startupChime_]);
  else if (index == 3) std::snprintf(value, sizeof(value), "%s", kSelectionChimeLabels[selectionChime_]);
  else if (index == 4) std::snprintf(value, sizeof(value), "%s", kErrorChimeLabels[errorChime_]);
  else if (index == 5) std::snprintf(value, sizeof(value), "%s",
      SD.exists(kCustomSoundTarget) ? "CHOOSE" : "MISSING");

  constexpr int16_t x = 10, w = 220, h = 21;
  const int16_t y = 49 + index * 24;
  display_.fillRect(x - 1, y - 1, w + 2, h + 2, kBlack);
  if (selected && enabled) {
    display_.fillRoundRect(x, y, w, h, 4, kPanelSelected);
    display_.drawRoundRect(x, y, w, h, 4, kBorderSelected);
  } else {
    display_.drawFastHLine(x + 4, y + h - 1, w - 8, kStatusLine);
  }
  drawTechText(16, y + 7, kSoundSettingLabels[index],
               !enabled ? kDim : (selected ? kWhite : kLabel), 1, 1);
  const int16_t valueWidth = measureTechText(value, 1, 1);
  const uint16_t valueColor = !enabled ? kDim :
      (index == 5
          ? (SD.exists(kCustomSoundTarget) ? kSignalGreen : kSignalYellow)
          : (selected ? kWhite : kSoft));
  drawTechText(222 - valueWidth, y + 7, value, valueColor, 1, 1);
}

void MainMenu::changeSoundSetting(int8_t direction, bool activate) {
  if (!soundSettingEnabled(soundSelected_)) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    return;
  }
  if (direction == 0) direction = 1;
  if (soundSelected_ == 0) {
    soundEnabled_ = !soundEnabled_;
    saveUiPreferences();
  } else if (soundSelected_ == 1) {
    int value = static_cast<int>(soundVolumePercent_) + direction * 10;
    if (value > 100) value = 0;
    if (value < 0) value = 100;
    soundVolumePercent_ = static_cast<uint8_t>(value);
    saveUiPreferences();
  } else if (soundSelected_ >= 2 && soundSelected_ <= 4) {
    uint8_t* profile = soundSelected_ == 2 ? &startupChime_ :
                       (soundSelected_ == 3 ? &selectionChime_ : &errorChime_);
    int value = static_cast<int>(*profile) + direction;
    if (value >= kChimeProfileCount) value = 0;
    if (value < 0) value = kChimeProfileCount - 1;
    *profile = static_cast<uint8_t>(value);
    saveUiPreferences();
    if (activate && *profile != 0) {
      const SoundEvent event = soundSelected_ == 2 ? SoundEvent::Startup :
                               (soundSelected_ == 3 ? SoundEvent::Selection : SoundEvent::Error);
      playSoundEvent(event, *profile);
    }
  } else if (activate) {
    if (soundSelected_ == 5) {
      openAssetPicker(AssetPickerMode::Sound);
      return;
    } else if (soundSelected_ == 6) {
      playSoundEvent(SoundEvent::Startup, startupChime_);
    } else if (soundSelected_ == 7) {
      playSoundEvent(SoundEvent::Selection, selectionChime_);
    } else if (soundSelected_ == 8) {
      playSoundEvent(SoundEvent::Error, errorChime_);
    } else if (soundSelected_ == 9) {
      playSoundEvent(SoundEvent::Selection, 7);
    }
  }

  if (screen_ == Screen::SoundSettings) drawSoundSettingsScreen();
}

void MainMenu::drawLedSettingsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("LED");
  for (uint8_t index = 0; index < kLedSettingCount; ++index) {
    drawLedSettingRow(index, index == ledSelected_);
  }
  endAtomicRender();
}

void MainMenu::drawLedSettingRow(uint8_t index, bool selected) {
  if (index >= kLedSettingCount) return;
  const bool enabled = ledSettingEnabled(index);
  char value[22] = "RUN";
  if (index == 0) std::snprintf(value, sizeof(value), "%s", ledEnabled_ ? "ON" : "OFF");
  else if (index == 1) std::snprintf(value, sizeof(value), "%s", kLedPinLabels[0]);
  else if (index == 2) std::snprintf(value, sizeof(value), "%u%%", static_cast<unsigned>(ledBrightnessPercent_));
  else if (index == 3) std::snprintf(value, sizeof(value), "%s", kLedIdleLabels[ledIdleEffect_]);
  else if (index == 4) std::snprintf(value, sizeof(value), "%s", kLedSniffLabels[ledSniffEffect_]);
  else if (index == 5) std::snprintf(value, sizeof(value), "%s", ledEventFlashes_ ? "ON" : "OFF");
  else if (index == 6) std::snprintf(value, sizeof(value), "%s", kLedStartupLabels[ledStartupEffect_]);
  else if (index == 7) std::snprintf(value, sizeof(value), "%s", kLedErrorLabels[ledErrorEffect_]);
  else if (index == 8) std::snprintf(value, sizeof(value), "%s",
      SD.exists(kCustomLedTarget) ? "CHOOSE" : "MISSING");

  constexpr int16_t x = 10, width = 220, height = 21;
  const int16_t y = static_cast<int16_t>(49 + index * 24);
  display_.fillRect(x - 1, y - 1, width + 2, height + 2, kBlack);
  if (selected && enabled) {
    display_.fillRoundRect(x, y, width, height, 4, kPanelSelected);
    display_.drawRoundRect(x, y, width, height, 4, kBorderSelected);
  } else {
    display_.drawFastHLine(x + 4, y + height - 1, width - 8, kStatusLine);
  }
  drawTechText(16, y + 7, kLedSettingLabels[index],
               !enabled ? kDim : (selected ? kWhite : kLabel), 1, 1);
  const int16_t valueWidth = measureTechText(value, 1, 1);
  const uint16_t valueColor = !enabled ? kDim :
      (index == 8
          ? (SD.exists(kCustomLedTarget) ? kSignalGreen : kSignalYellow)
          : (selected ? kWhite : kSoft));
  drawTechText(222 - valueWidth, y + 7, value, valueColor, 1, 1);
}

void MainMenu::changeLedSetting(int8_t direction, bool activate) {
  if (!ledSettingEnabled(ledSelected_)) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    return;
  }
  if (direction == 0) direction = 1;
  if (ledSelected_ == 0) ledEnabled_ = !ledEnabled_;
  else if (ledSelected_ == 1) {
    ledPinMode_ = 0;  // Fixed GPIO48; row is non-selectable.
  } else if (ledSelected_ == 2) {
    int value = static_cast<int>(ledBrightnessPercent_) + direction * 10;
    if (value > 100) value = 0;
    if (value < 0) value = 100;
    ledBrightnessPercent_ = static_cast<uint8_t>(value);
  } else if (ledSelected_ == 3) {
    int value = static_cast<int>(ledIdleEffect_) + direction;
    if (value > 4) value = 0;
    if (value < 0) value = 4;
    ledIdleEffect_ = static_cast<uint8_t>(value);
  } else if (ledSelected_ == 4) {
    int value = static_cast<int>(ledSniffEffect_) + direction;
    if (value > 4) value = 0;
    if (value < 0) value = 4;
    ledSniffEffect_ = static_cast<uint8_t>(value);
  } else if (ledSelected_ == 5) ledEventFlashes_ = !ledEventFlashes_;
  else if (ledSelected_ == 6) {
    int value = static_cast<int>(ledStartupEffect_) + direction;
    if (value > 5) value = 0;
    if (value < 0) value = 5;
    ledStartupEffect_ = static_cast<uint8_t>(value);
  } else if (ledSelected_ == 7) {
    int value = static_cast<int>(ledErrorEffect_) + direction;
    if (value > 4) value = 0;
    if (value < 0) value = 4;
    ledErrorEffect_ = static_cast<uint8_t>(value);
  } else if (ledSelected_ == 8 && activate) {
    openAssetPicker(AssetPickerMode::Led);
    return;
  } else if (ledSelected_ == 9 && activate) {
    applyLedController(true);
    drawLedSettingRow(ledSelected_, true);
    presentRegion(9, static_cast<int16_t>(48 + ledSelected_ * 24), 222, 24);
    return;
  } else if (ledSelected_ == 10 && activate) {
    applyLedController();
    testStatusLedErrorEffect();
    drawLedSettingRow(ledSelected_, true);
    presentRegion(9, static_cast<int16_t>(48 + ledSelected_ * 24), 222, 24);
    return;
  }
  saveUiPreferences();
  applyLedController();
  drawLedSettingsScreen();
}

uint16_t MainMenu::batteryLevelColor(uint8_t percent) const {
  const uint8_t clean = std::min<uint8_t>(100U, percent);
  if (clean >= 50U) {
    const uint8_t towardWhite = static_cast<uint8_t>((clean - 50U) * 2U);
    return blendRgb565(kSignalYellow, kWhite, towardWhite);
  }
  const uint8_t towardYellow = static_cast<uint8_t>(clean * 2U);
  return blendRgb565(kSignalRed, kSignalYellow, towardYellow);
}

void MainMenu::drawBatterySettingsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("BATTERY");

  const uint16_t normalLevelColor =
      (battery_.valid && battery_.percentValid)
          ? batteryLevelColor(battery_.percent) : kDim;
  const uint16_t levelColor = battery_.externalPower
      ? kSignalGreen : normalLevelColor;

  char level[24] = "NOT READY";
  char voltage[20] = "NO READING";
  char remaining[24] = "UNKNOWN";
  char chargeState[28] = "NO BATTERY DATA";
  char trend[24] = "TREND --";
  char sampleStatus[28] = "WAITING FOR ADC";

  if (battery_.valid) {
    std::snprintf(voltage, sizeof(voltage), "%u.%03u V",
                  static_cast<unsigned>(battery_.batteryMv / 1000U),
                  static_cast<unsigned>(battery_.batteryMv % 1000U));
    if (battery_.percentValid) {
      std::snprintf(level, sizeof(level), "%u%%",
                    static_cast<unsigned>(battery_.percent));
      std::snprintf(remaining, sizeof(remaining), "%u MAH EST.",
                    static_cast<unsigned>(battery_.estimatedRemainingMah));
    } else {
      std::snprintf(level, sizeof(level), "%s", "--% / UNPLUG ONCE");
      std::snprintf(remaining, sizeof(remaining), "%s", "BASELINE NEEDED");
    }

    if (battery_.fullEstimate) {
      std::snprintf(chargeState, sizeof(chargeState), "%s", "FULL / TOP-OFF EST.");
    } else if (battery_.externalPower && !battery_.percentValid) {
      std::snprintf(chargeState, sizeof(chargeState), "%s", "CHARGING / NO BASE");
    } else if (battery_.chargingEstimate) {
      std::snprintf(chargeState, sizeof(chargeState), "%s", "CHARGING EST.");
    } else if (battery_.percentHeld) {
      std::snprintf(chargeState, sizeof(chargeState), "%s", "RELAXING / HELD");
    } else {
      std::snprintf(chargeState, sizeof(chargeState), "%s", "DISCHARGING");
    }
    std::snprintf(trend, sizeof(trend), "TREND %+d MV/MIN",
                  static_cast<int>(battery_.trendMvPerMinute));

    const uint32_t ageSeconds =
        (millis() - battery_.sampledAtMs) / 1000U;
    if (ageSeconds <= 10U) {
      std::snprintf(sampleStatus, sizeof(sampleStatus), "%s",
                    battery_.percentHeld ? "SOC HELD / ADC2 LIVE"
                                         : "SOC LIVE / ADC2 LIVE");
    } else {
      std::snprintf(sampleStatus, sizeof(sampleStatus), "ADC2 HELD %lus",
                    static_cast<unsigned long>(ageSeconds));
    }
  }

  // Five compact rows fill the usable page without the oversized spacing of
  // the old six-row layout. The unsupported current sensor row is removed.
  drawInfoRowColored(48, "LEVEL", level, levelColor);
  drawInfoRowColored(84, "CELL VOLTAGE", voltage, levelColor);
  drawInfoRowColored(120, "POWER SOURCE",
                     battery_.externalPower ? "CHARGER / USB" : "BATTERY",
                     battery_.externalPower ? kSignalGreen : kSoft);
  drawInfoRowColored(156, "CHARGE STATE", chargeState,
                     battery_.externalPower ? kSignalGreen : levelColor);
  drawInfoRowColored(192, "REMAINING", remaining, levelColor);

  display_.drawRoundRect(12, 234, 216, 47, 4, kStatusLine);
  drawTechText(18, 244, sampleStatus,
               battery_.valid ? kSoft : kSignalYellow, 1, 1);
  drawTechText(18, 260, trend, kDim, 1, 1);

  drawTechText(12, 291, "ADC19 + DET38 / 3000MAH", kDim, 1, 1);
  drawTechText(154, 291, "BOOT: BACK", kDim, 1, 1);
  endAtomicRender();
}

void MainMenu::drawInfoRow(int16_t y, const char* label, const char* value) {
  drawInfoRowColored(y, label, value, kSoft);
}

void MainMenu::drawInfoRowColored(int16_t y, const char* label,
                                  const char* value, uint16_t valueColor) {
  display_.drawFastHLine(14, y + 28, 212, kStatusLine);
  drawTechText(16, y + 9, label, kLabel, 1, 1);

  char safeValue[48];
  std::snprintf(safeValue, sizeof(safeValue), "%s", value != nullptr ? value : "");
  const int16_t labelRight = static_cast<int16_t>(16 + measureTechText(label, 1, 1) + 10);
  const int16_t availableWidth = static_cast<int16_t>(222 - labelRight);
  size_t length = std::strlen(safeValue);
  while (length > 3 && measureTechText(safeValue, 1, 1) > availableWidth) {
    safeValue[--length] = '\0';
  }
  if (value != nullptr && std::strlen(value) > length && length >= 3) {
    safeValue[length - 3] = '.';
    safeValue[length - 2] = '.';
    safeValue[length - 1] = '.';
  }
  const int16_t width = measureTechText(safeValue, 1, 1);
  drawTechText(static_cast<int16_t>(222 - width), y + 9, safeValue, valueColor, 1, 1);
}

void MainMenu::drawWifiConfigSettingsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("EVIL PORTAL");
  for (uint8_t i=0;i<kWifiSettingCount;++i) drawWifiConfigSettingRow(i,i==wifiSettingsSelected_);
  endAtomicRender();
}

void MainMenu::drawWifiConfigSettingRow(uint8_t index, bool selected) {
  if (index >= kWifiSettingCount) return;
  char value[30] = "EDIT";
  if (index == 0) {
    const char* ssid = getEvilPortalSSID();
    std::snprintf(value, sizeof(value), "%.20s", ssid != nullptr ? ssid : "N/A");
  } else if (index == 1) {
    std::snprintf(value, sizeof(value), "%s",
                  isEvilPortalPasswordEnabled() ? "ENABLED" : "DISABLED");
  } else if (index == 2) {
    const char* password = getEvilPortalPassword();
    const size_t length = password != nullptr ? std::strlen(password) : 0U;
    std::snprintf(value, sizeof(value), length > 0 ? "%u CHARS" : "NOT SET",
                  static_cast<unsigned>(length));
  } else if (index == 3) {
    std::snprintf(value, sizeof(value), "%s",
                  isCustomPortalHTMLActive() ? "ACTIVE" : "LOAD");
  } else if (index == 4) {
    std::snprintf(value, sizeof(value), "%s", "RESET");
  }

  static constexpr uint16_t rowColors[kWifiSettingCount] = {
      RGB565(62, 205, 255), RGB565(95, 240, 145), RGB565(255, 194, 70),
      RGB565(193, 106, 255), RGB565(255, 88, 102)};
  const uint16_t accent = rowColors[index];
  constexpr int16_t x = 10, w = 220, h = 36;
  const int16_t y = static_cast<int16_t>(54 + index * 40);
  const bool grayed = index == 2 && !isEvilPortalPasswordEnabled();

  display_.fillRect(x - 1, y - 1, w + 2, h + 2, kBlack);
  if (selected) {
    display_.fillRoundRect(x, y, w, h, 5, grayed ? kPanel : kPanelSelected);
    display_.drawRoundRect(x, y, w, h, 5, grayed ? kBorder : accent);
    if (!grayed) display_.fillRect(x + 3, y + 7, 2, h - 14, accent);
  } else {
    display_.drawFastHLine(x + 4, y + h - 1, w - 8, kStatusLine);
    display_.fillRect(x + 3, y + 12, 2, h - 24, grayed ? kDim : scaleRgb565(accent, 70));
  }

  const uint16_t labelColor = grayed ? kDim : (selected ? kWhite : kLabel);
  const uint16_t valueColor = grayed ? kDim : accent;
  drawTechText(16, y + 14, kWifiSettingLabels[index], labelColor, 1, 1);
  const int16_t width = measureTechText(value, 1, 1);
  drawTechText(222 - width, y + 14, value, valueColor, 1, 1);
}

void MainMenu::changeWifiConfigSetting(int8_t direction, bool activate) {
  if (!wifiConfigSettingEnabled(wifiSettingsSelected_)) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    return;
  }
  if(!activate) {
    // Only password protection toggle accepts direction changes
    if(wifiSettingsSelected_ == 1 && direction != 0) {
      bool current = isEvilPortalPasswordEnabled();
      setEvilPortalPasswordEnabled(!current);
      drawWifiConfigSettingRow(1, true);
      drawWifiConfigSettingRow(2, false); // Update password field grayout
      presentRegion(9, static_cast<int16_t>(53 + 1 * 40), 222, 38);
      presentRegion(9, static_cast<int16_t>(53 + 2 * 40), 222, 38);
    }
    return;
  }
  
  switch(wifiSettingsSelected_) {
    case 0: {
      // Evil Portal SSID - Open keyboard
      beginSSIDKeyboard();
      break;
    }
    case 1: {
      // Password Protection Toggle - handled above in direction
      bool current = isEvilPortalPasswordEnabled();
      setEvilPortalPasswordEnabled(!current);
      drawWifiConfigSettingRow(1, true);
      drawWifiConfigSettingRow(2, false); // Update password field grayout
      presentRegion(9, static_cast<int16_t>(53 + 1 * 40), 222, 38);
      presentRegion(9, static_cast<int16_t>(53 + 2 * 40), 222, 38);
      break;
    }
    case 2: {
      // Set Password - Only open keyboard if password protection is enabled
      if (!isEvilPortalPasswordEnabled()) {
        std::snprintf(storageMessage_, sizeof(storageMessage_), "ENABLE PASSWORD PROTECTION FIRST");
        storageMessageUntil_ = millis() + 3000;
        beginAtomicRender();
        display_.fillRect(10, 298, 220, 22, kBlack);
        drawCenteredTechText(120, 305, storageMessage_, 0xF800, 1, 1); // Red
        endAtomicRender();
        Serial.println("[UI] Cannot set password - protection disabled");
        return;
      }
      beginPasswordKeyboard();
      break;
    }
    case 3: {
      // Load Custom HTML
      // Check if file exists first
      bool fileExists = SD.exists("/wifi/html/evil.html");
      
      if (!fileExists) {
        // No HTML file found - create template
        bool loaded = loadCustomPortalHTML(); // This will create the default template
        std::snprintf(storageMessage_, sizeof(storageMessage_), "NO HTML FOUND - TEMPLATE CREATED");
        storageMessageUntil_ = millis() + 3000;
        Serial.println("[UI] No HTML found - created template at /wifi/html/evil.html");
      } else {
        // File exists - try to load it
        bool loaded = loadCustomPortalHTML();
        if (loaded) {
          std::snprintf(storageMessage_, sizeof(storageMessage_), "HTML LOADED");
          storageMessageUntil_ = millis() + 3000;
          Serial.println("[UI] Custom HTML loaded successfully from /wifi/html/evil.html");
        } else {
          // File exists but failed to load - HTML error
          std::snprintf(storageMessage_, sizeof(storageMessage_), "HTML ERROR");
          storageMessageUntil_ = millis() + 3000;
          Serial.println("[UI] HTML file exists but failed to load - may be corrupted");
        }
      }
      
      drawWifiConfigSettingRow(3, true);
      presentRegion(9, static_cast<int16_t>(53 + 3 * 40), 222, 38);
      
      // Draw footer message
      beginAtomicRender();
      display_.fillRect(10, 298, 220, 22, kBlack);
      uint16_t color = kSoft;
      if (std::strstr(storageMessage_, "LOADED") != nullptr) color = 0x07E0; // Green
      else if (std::strstr(storageMessage_, "ERROR") != nullptr) color = 0xF800; // Red
      drawCenteredTechText(120, 305, storageMessage_, color, 1, 1);
      endAtomicRender();
      break;
    }
    case 4: {
      resetAction_ = ResetAction::PortalHtml;
      resetReturnScreen_ = Screen::WifiConfigSettings;
      resetSelected_ = 0;
      transitionTo(Screen::ResetConfirm, true);
      break;
    }
  }
}


void MainMenu::refreshSubGhzSnapshot(SubGhzCommand command) {
  if (subGhzProvider_ == nullptr) return;
  setSubGhzAudioVolume(
      soundEnabled_ ? soundVolumePercent_ : static_cast<uint8_t>(0U));
  subGhzProvider_(command, subGhzSnapshot_.tool, subGhzSnapshot_);
}

void MainMenu::resetSubGhzWaterfall() {
  if (subGhzWaterfallHistory_ != nullptr) {
    constexpr size_t kBytes =
        static_cast<size_t>(kSubGhzSpectrumBinCount) *
        kSubGhzWaterfallHistoryRows;
    std::memset(subGhzWaterfallHistory_, 0, kBytes);
  }
  subGhzWaterfallHead_ = 0;
  subGhzWaterfallRows_ = 0;
  lastSubGhzWaterfallSequence_ = 0;
}

void MainMenu::startSelectedSubGhzTool() {
  if (subGhzSnifferSelected_ >= kSubGhzSnifferCount) return;
  subGhzSnapshot_ = SubGhzSnapshot{};
  subGhzSnapshot_.tool = kSubGhzMenuTools[subGhzSnifferSelected_];
  subGhzOokZoom_ = 1U;
  resetSubGhzWaterfall();
  const bool ready = subGhzProvider_ != nullptr &&
      subGhzProvider_(SubGhzCommand::Start,
                      subGhzSnapshot_.tool,
                      subGhzSnapshot_);
  lastSubGhzRefreshAt_ = millis();
  lastSubGhzDrawVersion_ = 0;
  transitionTo(Screen::SubGhzTool, true);
  playSoundEvent(ready ? SoundEvent::Selection : SoundEvent::Error,
                 ready ? selectionChime_ : errorChime_);
}

void MainMenu::drawSubGhzHomeRow(uint8_t index, bool selected) {
  if (index >= kSubGhzHomeItemCount) return;
  const int16_t y = static_cast<int16_t>(70 + index * 58);
  display_.fillRect(10, y, 220, 44, selected ? kPanelSelected : kBlack);
  display_.drawRoundRect(10, y, 220, 44, 3,
                         selected ? kBorderSelected : kBorder);
  display_.fillRect(16, y + 12, 2, 20,
                    selected ? RGB565(220, 45, 180) : kDim);
  drawTechText(26, y + 8, kSubGhzHomeLabels[index],
               selected ? kWhite : kLabel, 1, 1);
  drawTechText(26, y + 25, kSubGhzHomeSubLabels[index],
               selected ? kSoft : kDim, 1, 0);
  drawTechText(214, y + 18, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawSubGhzHomeScreen() {
  refreshSubGhzSnapshot(SubGhzCommand::Snapshot);
  beginAtomicRender();
  drawCompactPageChrome("SUB-GHZ");
  display_.fillCircle(18, 51, 2, RGB565(215, 40, 175));
  drawTechText(28, 48, "DUAL CC1101 RADIO LAB", kSoft, 1, 1);
  for (uint8_t index = 0; index < kSubGhzHomeItemCount; ++index) {
    drawSubGhzHomeRow(index, index == subGhzHomeSelected_);
  }

  char radios[48];
  std::snprintf(radios, sizeof(radios), "CC-A %s // CC-B %s",
                subGhzSnapshot_.radio1Present ? "READY" : "MISSING",
                subGhzSnapshot_.radio2Present ? "READY" : "MISSING");
  drawTechText(14, 218, radios,
               subGhzSnapshot_.radio1Present ||
                       subGhzSnapshot_.radio2Present
                   ? kSignalGreen : kSignalRed,
               1, 1);
  drawTechText(14, 239, "PASSIVE RX // CONTROLLED TX TOOLS", kDim, 1, 1);
  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(142, 298, "SELECT: OPEN", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawSubGhzSnifferRow(uint8_t visibleRow,
                                    uint8_t itemIndex,
                                    bool selected) {
  if (itemIndex >= kSubGhzSnifferCount) return;
  const int16_t y = static_cast<int16_t>(61 + visibleRow * 37);
  display_.fillRect(10, y, 216, 36, selected ? kPanelSelected : kBlack);
  if (selected) {
    display_.drawRoundRect(10, y, 216, 36, 3, kBorderSelected);
  } else {
    display_.drawFastHLine(14, y + 35, 208, kStatusLine);
  }
  char number[4];
  std::snprintf(number, sizeof(number), "%02u",
                static_cast<unsigned>(itemIndex + 1U));
  drawTechText(18, y + 6, number, selected ? kWhite : kDim, 1, 1);
  drawTechText(44, y + 5, subGhzToolName(kSubGhzMenuTools[itemIndex]),
               selected ? kWhite : kLabel, 1, 1);
  drawTechText(44, y + 20,
               subGhzToolSubtitle(kSubGhzMenuTools[itemIndex]),
               selected ? kSoft : kDim, 1, 0);
  drawTechText(214, y + 13, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawSubGhzSnifferMenu() {
  beginAtomicRender();
  drawCompactPageChrome("SUB-GHZ SNIFFERS");
  for (uint8_t row = 0; row < kSubGhzVisibleRows; ++row) {
    const uint8_t item = static_cast<uint8_t>(subGhzSnifferScroll_ + row);
    if (item < kSubGhzSnifferCount) {
      drawSubGhzSnifferRow(row, item, item == subGhzSnifferSelected_);
    }
  }
  drawTechText(12, 258, "ALL TOOLS PASSIVE // NO RF OUTPUT", kDim, 1, 1);
  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(142, 298, "SELECT: START", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawSubGhzTransmitterRow(uint8_t index, bool selected) {
  if (index >= kSubGhzTransmissionCount) return;
  const int16_t y = static_cast<int16_t>(67 + index * 55);
  display_.fillRect(10, y, 220, 44, selected ? kPanelSelected : kBlack);
  display_.drawRoundRect(10, y, 220, 44, 3,
                         selected ? kBorderSelected : kBorder);
  display_.fillRect(16, y + 12, 2, 20,
                    selected ? RGB565(220, 45, 180) : kDim);
  drawTechText(26, y + 8, kSubGhzTransmissionLabels[index],
               selected ? kWhite : kLabel, 1, 1);
  drawTechText(26, y + 25, kSubGhzTransmissionSubLabels[index],
               selected ? kSoft : kDim, 1, 0);
  drawTechText(214, y + 18, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawSubGhzTransmitterMenu() {
  beginAtomicRender();
  drawCompactPageChrome("SUB-GHZ TRANSMISSIONS");
  for (uint8_t index = 0; index < kSubGhzTransmissionCount; ++index) {
    drawSubGhzTransmitterRow(index, index == subGhzTransmitterSelected_);
  }
  drawTechText(14, 246, "SELECT A CC1101 TRANSMISSION TOOL", kDim, 1, 1);
  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(142, 298, "SELECT: OPEN", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawSubGhzSpectrumPane(
    int16_t x, int16_t y, int16_t width, int16_t height) {
  display_.fillRect(x, y, width, height, kBlack);
  display_.drawRoundRect(x, y, width, height, 3, kBorder);
  if (width < 40 || height < 24) return;

  const int16_t graphLeft = x + 25;
  const int16_t graphRight = x + width - 3;
  const int16_t graphTop = y + 3;
  const int16_t graphBottom = y + height - 4;
  const int16_t graphWidth = graphRight - graphLeft;
  const int16_t graphHeight = graphBottom - graphTop;

  for (uint8_t grid = 0; grid <= 4U; ++grid) {
    const int16_t gridY = static_cast<int16_t>(
        graphTop + static_cast<int32_t>(graphHeight) * grid / 4);
    display_.drawFastHLine(graphLeft, gridY, graphWidth, kStatusLine);
  }
  for (uint8_t grid = 0; grid <= 4U; ++grid) {
    const int16_t gridX = static_cast<int16_t>(
        graphLeft + static_cast<int32_t>(graphWidth) * grid / 4);
    display_.drawFastVLine(gridX, graphTop, graphHeight, kStatusLine);
  }
  char scaleText[8];
  std::snprintf(scaleText, sizeof(scaleText), "%d",
                static_cast<int>(subGhzSnapshot_.peakDbm));
  drawTechText(x + 3, graphTop, scaleText, kDim, 1, 0);
  std::snprintf(
      scaleText, sizeof(scaleText), "%d",
      static_cast<int>((subGhzSnapshot_.peakDbm +
                        subGhzSnapshot_.noiseDbm) /
                       2));
  drawTechText(x + 3, graphTop + graphHeight / 2 - 3,
               scaleText, kDim, 1, 0);
  std::snprintf(scaleText, sizeof(scaleText), "%d",
                static_cast<int>(subGhzSnapshot_.noiseDbm));
  drawTechText(x + 3, graphBottom - 6, scaleText, kDim, 1, 0);

  const uint16_t fillColor = RGB565(15, 35, 45);
  const uint16_t traceGlow = RGB565(20, 92, 75);
  const uint16_t traceColor = RGB565(55, 235, 170);
  int16_t previousX = graphLeft;
  int16_t previousY = graphBottom;
  // Rasterize every display column and interpolate between RF bins. Drawing
  // one vertical bar per bin left alternating blank columns on the 240 px
  // panel and made both the fill and trace look like a comb.
  for (int16_t column = 0; column < graphWidth; ++column) {
    const uint32_t position =
        static_cast<uint32_t>(column) *
        (kSubGhzSpectrumBinCount - 1U) * 256UL /
        std::max<int16_t>(1, graphWidth - 1);
    const uint8_t leftBin = static_cast<uint8_t>(position >> 8U);
    const uint8_t rightBin = std::min<uint8_t>(
        kSubGhzSpectrumBinCount - 1U,
        static_cast<uint8_t>(leftBin + 1U));
    const uint8_t fraction = static_cast<uint8_t>(position & 0xFFU);
    const uint8_t intensity = static_cast<uint8_t>(
        (static_cast<uint16_t>(subGhzSnapshot_.spectrum[leftBin]) *
             (256U - fraction) +
         static_cast<uint16_t>(subGhzSnapshot_.spectrum[rightBin]) *
             fraction) >>
        8U);
    const int16_t drawX = static_cast<int16_t>(graphLeft + column);
    const int16_t drawY = static_cast<int16_t>(
        graphBottom -
        static_cast<int32_t>(intensity) *
            (graphHeight - 1) / 255);
    display_.drawFastVLine(drawX, drawY,
                           std::max<int16_t>(1, graphBottom - drawY),
                           fillColor);
    if (column > 0) {
      display_.drawLine(previousX, std::min<int16_t>(graphBottom, previousY + 1),
                        drawX, std::min<int16_t>(graphBottom, drawY + 1),
                        traceGlow);
      display_.drawLine(previousX, previousY, drawX, drawY, traceColor);
    }
    previousX = drawX;
    previousY = drawY;
  }

  const uint32_t spanKhz =
      std::max<uint32_t>(1U, subGhzSnapshot_.stopKhz -
                              subGhzSnapshot_.startKhz);
  if (subGhzSnapshot_.signalDetected &&
      subGhzSnapshot_.peakKhz >= subGhzSnapshot_.startKhz &&
      subGhzSnapshot_.peakKhz <= subGhzSnapshot_.stopKhz) {
    const int16_t peakX = static_cast<int16_t>(
        graphLeft +
        static_cast<uint64_t>(subGhzSnapshot_.peakKhz -
                              subGhzSnapshot_.startKhz) *
            (graphWidth - 1) / spanKhz);
    display_.drawFastVLine(peakX, graphTop, graphHeight,
                           RGB565(235, 55, 165));
  }
}

void MainMenu::drawSubGhzWaterfall(
    int16_t x, int16_t y, int16_t width, int16_t height) {
  if (width <= 4 || height <= 18) return;
  if (subGhzWaterfallHistory_ != nullptr &&
      subGhzSnapshot_.sweepSequence != 0U &&
      subGhzSnapshot_.sweepSequence != lastSubGhzWaterfallSequence_) {
    std::memcpy(
        subGhzWaterfallHistory_ +
            static_cast<size_t>(subGhzWaterfallHead_) *
                kSubGhzSpectrumBinCount,
        subGhzSnapshot_.waterfallRow,
        kSubGhzSpectrumBinCount);
    subGhzWaterfallHead_ = static_cast<uint8_t>(
        (subGhzWaterfallHead_ + 1U) % kSubGhzWaterfallHistoryRows);
    if (subGhzWaterfallRows_ < kSubGhzWaterfallHistoryRows) {
      ++subGhzWaterfallRows_;
    }
    lastSubGhzWaterfallSequence_ = subGhzSnapshot_.sweepSequence;
  }

  display_.fillRect(x, y, width, height, kBlack);
  display_.drawRoundRect(x, y, width, height, 3, kBorder);
  const int16_t innerX = x + 2;
  const int16_t innerY = y + 2;
  const int16_t innerWidth = width - 4;
  const int16_t innerHeight = height - 16;

  if (subGhzWaterfallRows_ == 0U || subGhzWaterfallHistory_ == nullptr) {
    drawCenteredTechText(x + width / 2, y + height / 2 - 6,
                         "WAITING FOR RF SWEEP", kDim, 1, 0);
  } else {
    for (int16_t row = 0; row < innerHeight; ++row) {
      const uint16_t age = static_cast<uint16_t>(
          static_cast<int32_t>(row) * kSubGhzWaterfallHistoryRows /
          std::max<int16_t>(1, innerHeight));
      if (age >= subGhzWaterfallRows_) continue;
      const int16_t sourceIndex =
          static_cast<int16_t>(subGhzWaterfallHead_) - 1 -
          static_cast<int16_t>(age);
      const uint8_t sourceRow = static_cast<uint8_t>(
          (sourceIndex + kSubGhzWaterfallHistoryRows) %
          kSubGhzWaterfallHistoryRows);
      const uint8_t* source =
          subGhzWaterfallHistory_ +
          static_cast<size_t>(sourceRow) * kSubGhzSpectrumBinCount;

      uint16_t runColor = wifiWaterfallColor(source[0]);
      int16_t runStart = 0;
      for (int16_t column = 0; column <= innerWidth; ++column) {
        uint16_t nextColor = static_cast<uint16_t>(~runColor);
        if (column < innerWidth) {
          const uint32_t position =
              static_cast<uint32_t>(column) *
              (kSubGhzSpectrumBinCount - 1U) * 256UL /
              std::max<int16_t>(1, innerWidth - 1);
          const uint8_t leftBin = static_cast<uint8_t>(position >> 8U);
          const uint8_t rightBin = std::min<uint8_t>(
              kSubGhzSpectrumBinCount - 1U,
              static_cast<uint8_t>(leftBin + 1U));
          const uint8_t fraction = static_cast<uint8_t>(position & 0xFFU);
          const uint8_t interpolated = static_cast<uint8_t>(
              (static_cast<uint16_t>(source[leftBin]) *
                   (256U - fraction) +
               static_cast<uint16_t>(source[rightBin]) * fraction) >>
              8U);
          nextColor = wifiWaterfallColor(interpolated);
        }
        if (column == innerWidth || nextColor != runColor) {
          display_.drawFastHLine(innerX + runStart, innerY + row,
                                 column - runStart, runColor);
          runStart = column;
          runColor = nextColor;
        }
      }
    }
  }

  char left[12];
  char middle[12];
  char right[12];
  const uint32_t center =
      subGhzSnapshot_.startKhz +
      (subGhzSnapshot_.stopKhz - subGhzSnapshot_.startKhz) / 2UL;
  std::snprintf(left, sizeof(left), "%lu.%03lu",
                static_cast<unsigned long>(subGhzSnapshot_.startKhz / 1000UL),
                static_cast<unsigned long>(subGhzSnapshot_.startKhz % 1000UL));
  std::snprintf(middle, sizeof(middle), "%lu.%03lu",
                static_cast<unsigned long>(center / 1000UL),
                static_cast<unsigned long>(center % 1000UL));
  std::snprintf(right, sizeof(right), "%lu.%03lu",
                static_cast<unsigned long>(subGhzSnapshot_.stopKhz / 1000UL),
                static_cast<unsigned long>(subGhzSnapshot_.stopKhz % 1000UL));
  drawTechText(innerX, y + height - 12, left, kDim, 1, 0);
  drawCenteredTechText(x + width / 2, y + height - 12,
                       middle, kDim, 1, 0);
  drawTechText(x + width - 2 - measureTechText(right, 1, 0),
               y + height - 12, right, kDim, 1, 0);
}

void MainMenu::drawSubGhzScope(
    int16_t x, int16_t y, int16_t width, int16_t height,
    bool digitalThreshold) {
  display_.fillRect(x, y, width, height, kBlack);
  display_.drawRoundRect(x, y, width, height, 3, kBorder);
  if (width < 12 || height < 12) return;
  const int16_t left = x + 3;
  const int16_t top = y + 3;
  const int16_t graphWidth = width - 6;
  const int16_t graphHeight = height - 6;
  for (uint8_t line = 1; line < 4U; ++line) {
    display_.drawFastHLine(
        left, top + static_cast<int32_t>(graphHeight) * line / 4,
        graphWidth, kStatusLine);
  }
  for (uint8_t line = 1; line < 8U; ++line) {
    display_.drawFastVLine(
        left + static_cast<int32_t>(graphWidth) * line / 8,
        top, graphHeight, kStatusLine);
  }
  const uint8_t threshold = static_cast<uint8_t>(
      std::max<int16_t>(
          0, std::min<int16_t>(
                 255,
                 static_cast<int16_t>(
                     (subGhzSnapshot_.thresholdDbm + 112) * 255 / 82))));
  const int16_t thresholdY = static_cast<int16_t>(
      top + graphHeight - 1 -
      static_cast<int32_t>(threshold) * (graphHeight - 1) / 255);
  display_.drawFastHLine(left, thresholdY, graphWidth,
                         RGB565(210, 55, 150));

  int16_t previousX = left;
  int16_t previousY = top + graphHeight - 1;
  for (uint16_t sample = 0; sample < kSubGhzScopeSampleCount; ++sample) {
    const int16_t drawX = static_cast<int16_t>(
        left + static_cast<int32_t>(graphWidth - 1) * sample /
                   (kSubGhzScopeSampleCount - 1U));
    const uint8_t value = digitalThreshold
        ? (subGhzSnapshot_.scope[sample] >= threshold ? 230U : 18U)
        : subGhzSnapshot_.scope[sample];
    const int16_t drawY = static_cast<int16_t>(
        top + graphHeight - 1 -
        static_cast<int32_t>(value) * (graphHeight - 1) / 255);
    if (sample > 0U) {
      display_.drawLine(previousX, previousY, drawX, drawY,
                        digitalThreshold ? kSignalYellow
                                         : RGB565(45, 225, 175));
    }
    previousX = drawX;
    previousY = drawY;
  }
}

void MainMenu::drawSubGhzOokCapture(
    int16_t x, int16_t y, int16_t width, int16_t height) {
  display_.fillRect(x, y, width, height, kBlack);
  display_.drawRoundRect(x, y, width, height, 3, kBorder);
  if (width < 16 || height < 24) return;
  const int16_t left = x + 4;
  const int16_t right = x + width - 5;
  const int16_t highY = y + 19;
  const int16_t lowY = y + height - 19;
  const int16_t middleY = static_cast<int16_t>((highY + lowY) / 2);

  display_.drawFastHLine(left, middleY, right - left + 1, kStatusLine);
  for (uint8_t grid = 1; grid < 8U; ++grid) {
    const int16_t gridX = static_cast<int16_t>(
        left + static_cast<int32_t>(right - left) * grid / 8);
    display_.drawFastVLine(gridX, y + 3, height - 6, kStatusLine);
  }
  drawTechText(left + 2, highY - 8, "1", kDim, 1, 0);
  drawTechText(left + 2, lowY + 2, "0", kDim, 1, 0);
  char zoomText[16];
  std::snprintf(zoomText, sizeof(zoomText), "ZOOM %uX",
                static_cast<unsigned>(subGhzOokZoom_));
  drawTechText(right - measureTechText(zoomText, 1, 0), y + 5,
               zoomText, kSoft, 1, 0);

  if (!subGhzSnapshot_.ookCaptureComplete ||
      subGhzSnapshot_.rawPulseCount == 0U) {
    const char* message = subGhzSnapshot_.ookCapturing
        ? "RECORDING PULSE EDGES"
        : (subGhzSnapshot_.ookArmed
            ? "ARMED // SEND SIGNAL"
            : "SELECT TO ARM");
    drawCenteredTechText(x + width / 2, middleY - 4, message,
                         subGhzSnapshot_.ookArmed
                             ? kSignalYellow : kSoft,
                         1, 1);
    return;
  }

  const uint16_t visiblePulseCount = std::min<uint16_t>(
      subGhzSnapshot_.rawPulseCount,
      std::max<uint16_t>(
          4U, static_cast<uint16_t>(
                  subGhzSnapshot_.rawPulseCount /
                  std::max<uint8_t>(1U, subGhzOokZoom_))));
  uint32_t totalUs = 0;
  for (uint16_t pulse = 0; pulse < visiblePulseCount; ++pulse) {
    totalUs += subGhzSnapshot_.rawPulseDurationsUs[pulse];
  }
  if (totalUs == 0U) return;

  const uint16_t waveColor = kSignalYellow;
  uint32_t elapsedUs = 0;
  int16_t cursorX = left;
  bool high = subGhzSnapshot_.rawPulseStartHigh;
  int16_t currentY = high ? highY : lowY;
  for (uint16_t pulse = 0;
       pulse < visiblePulseCount && cursorX <= right;
       ++pulse) {
    elapsedUs += subGhzSnapshot_.rawPulseDurationsUs[pulse];
    const int16_t nextX = static_cast<int16_t>(
        left + std::min<uint32_t>(
            static_cast<uint32_t>(right - left),
            static_cast<uint32_t>(
                static_cast<uint64_t>(elapsedUs) * (right - left) / totalUs)));
    display_.drawFastHLine(
        cursorX, currentY, std::max<int16_t>(1, nextX - cursorX + 1),
        waveColor);
    if (pulse + 1U < visiblePulseCount && nextX < right) {
      const int16_t nextY = high ? lowY : highY;
      display_.drawFastVLine(
          nextX, std::min<int16_t>(currentY, nextY),
          std::abs(nextY - currentY) + 1, waveColor);
      high = !high;
      currentY = nextY;
    }
    cursorX = nextX;
  }
}

void MainMenu::drawSubGhzToolScreen() {
  drawSubGhzToolBody();
}

void MainMenu::drawSubGhzToolBody() {
  beginAtomicRender();
  drawCompactPageChrome(subGhzToolName(subGhzSnapshot_.tool));
  const bool anyRadio =
      subGhzSnapshot_.radio1Present || subGhzSnapshot_.radio2Present;
  if (!anyRadio) {
    display_.drawRoundRect(10, 68, 220, 140, 5, kSignalRed);
    drawCenteredTechText(120, 86, "NO CC1101 RADIOS DETECTED",
                         kSignalRed, 1, 1);
    drawTechText(20, 110, "A SCK12 MOSI11 MISO13 CS1", kLabel, 1, 0);
    drawTechText(20, 128, "  GDO0 40 // GDO2 NC", kSoft, 1, 0);
    drawTechText(20, 146, "B SCK12 MOSI11 MISO13 CS17", kLabel, 1, 0);
    drawTechText(20, 164, "  GDO0 42 // GDO2 NC", kSoft, 1, 0);
    drawTechText(20, 184, "3.3V // 10K CS UP + GDO DOWN", kDim, 1, 0);
    display_.drawFastHLine(10, 286, 220, kStatusLine);
    drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
    endAtomicRender();
    return;
  }

  char telemetry[52];
  std::snprintf(telemetry, sizeof(telemetry),
                "%s // %s // %u.%u SW/S // %s",
                subGhzBandName(subGhzSnapshot_.bandIndex),
                subGhzModulationName(
                    subGhzSnapshot_.modulationIndex),
                static_cast<unsigned>(
                    subGhzSnapshot_.sweepsPerSecondX10 / 10U),
                static_cast<unsigned>(
                    subGhzSnapshot_.sweepsPerSecondX10 % 10U),
                subGhzSnapshot_.radio1Present &&
                        subGhzSnapshot_.radio2Present
                    ? "DUAL" : "SINGLE");
  drawTechText(12, 47, telemetry, kSoft, 1, 1);

  char stats[52];
  if (subGhzSnapshot_.signalDetected) {
    std::snprintf(stats, sizeof(stats), "SIGNAL %d dBm // FLOOR %d dBm",
                  static_cast<int>(subGhzSnapshot_.peakDbm),
                  static_cast<int>(subGhzSnapshot_.noiseDbm));
  } else {
    std::snprintf(stats, sizeof(stats), "NO CARRIER // FLOOR %d dBm",
                  static_cast<int>(subGhzSnapshot_.noiseDbm));
  }

  switch (subGhzSnapshot_.tool) {
    case SubGhzToolId::FrequencyAnalyzer:
      drawTechText(12, 62, stats, kLabel, 1, 1);
      drawSubGhzSpectrumPane(10, 77, 220, 70);
      drawSubGhzWaterfall(10, 149, 220, 119);
      break;

    case SubGhzToolId::SignalHunter: {
      drawTechText(12, 62, subGhzSnapshot_.status, kLabel, 1, 1);
      drawSubGhzSpectrumPane(10, 78, 220, 82);
      display_.drawRoundRect(10, 164, 220, 104, 3, kBorder);
      drawTechText(16, 169, "RANK   FREQUENCY       LEVEL", kDim, 1, 0);
      if (!subGhzSnapshot_.signalDetected) {
        drawCenteredTechText(
            120, 216, "NO QUALIFIED SIGNAL", kDim, 1, 0);
      }
      for (uint8_t rank = 0;
           subGhzSnapshot_.signalDetected &&
           rank < kSubGhzPeakCount;
           ++rank) {
        const uint8_t bin = subGhzSnapshot_.peakBins[rank];
        const uint32_t frequency =
            subGhzSnapshot_.startKhz +
            static_cast<uint64_t>(
                subGhzSnapshot_.stopKhz - subGhzSnapshot_.startKhz) *
                bin / (kSubGhzSpectrumBinCount - 1U);
        const int16_t dbm = static_cast<int16_t>(
            -112 +
            static_cast<int32_t>(subGhzSnapshot_.rssiRow[bin]) *
                82 / 255);
        char row[40];
        if (dbm >= subGhzSnapshot_.thresholdDbm) {
          std::snprintf(row, sizeof(row), "%u      %lu.%03lu MHz   %d",
                        static_cast<unsigned>(rank + 1U),
                        static_cast<unsigned long>(frequency / 1000UL),
                        static_cast<unsigned long>(frequency % 1000UL),
                        static_cast<int>(dbm));
        } else {
          std::snprintf(row, sizeof(row), "%u      --", 
                        static_cast<unsigned>(rank + 1U));
        }
        drawTechText(17, 184 + rank * 15, row,
                     rank == 0U ? RGB565(235, 70, 170) : kSoft,
                     1, 0);
      }
      break;
    }

    case SubGhzToolId::PulseScope: {
      char scopeInfo[52];
      std::snprintf(scopeInfo, sizeof(scopeInfo),
                    "RSSI ENVELOPE // DUTY %u%% // TRIG %d",
                    static_cast<unsigned>(subGhzSnapshot_.dutyPercent),
                    static_cast<int>(subGhzSnapshot_.thresholdDbm));
      drawTechText(12, 62, scopeInfo, kLabel, 1, 0);
      drawSubGhzScope(10, 80, 220, 148, false);
      display_.drawRoundRect(10, 234, 106, 34, 3, kBorder);
      display_.drawRoundRect(124, 234, 106, 34, 3, kBorder);
      drawTechText(17, 239, "PEAK RSSI", kDim, 1, 0);
      char peakText[20];
      std::snprintf(peakText, sizeof(peakText), "%d dBm",
                    static_cast<int>(subGhzSnapshot_.peakDbm));
      drawTechText(17, 253, peakText, kSignalGreen, 1, 0);
      char pulse[28];
      std::snprintf(pulse, sizeof(pulse), "%u us MAX",
                    static_cast<unsigned>(subGhzSnapshot_.lastPulseUs));
      drawTechText(131, 239, "PULSE WIDTH", kDim, 1, 0);
      drawTechText(131, 253, pulse, kSignalYellow, 1, 0);
      break;
    }

    case SubGhzToolId::BandSurvey:
      drawTechText(12, 62, "COARSE OCCUPANCY // INDEPENDENT BANDS",
                   kLabel, 1, 0);
      for (uint8_t band = 0; band < kSubGhzBandCount; ++band) {
        const int16_t rowY = static_cast<int16_t>(82 + band * 44);
        display_.drawRoundRect(10, rowY, 220, 38, 3, kBorder);
        char bandLabel[12];
        std::snprintf(bandLabel, sizeof(bandLabel), "%s MHz",
                      subGhzBandName(band));
        drawTechText(17, rowY + 6, bandLabel, kWhite, 1, 1);
        display_.drawRect(70, rowY + 7, 112, 10, kStatusLine);
        const uint8_t fill = static_cast<uint8_t>(
            std::min<uint16_t>(
                108U,
                static_cast<uint16_t>(
                    subGhzSnapshot_.bandOccupancy[band]) * 108U / 100U));
        display_.fillRect(72, rowY + 9, fill, 6,
                          wifiWaterfallColor(
                              static_cast<uint8_t>(
                                  subGhzSnapshot_.bandOccupancy[band] *
                                  255U / 100U)));
        char value[30];
        std::snprintf(value, sizeof(value), "%u%%  PK %d dBm",
                      static_cast<unsigned>(
                          subGhzSnapshot_.bandOccupancy[band]),
                      static_cast<int>(
                          subGhzSnapshot_.bandPeakDbm[band]));
        drawTechText(70, rowY + 22, value, kSoft, 1, 0);
      }
      break;

    case SubGhzToolId::OokMonitor: {
      drawFittedTechText(12, 62, 216, subGhzSnapshot_.status,
                         subGhzSnapshot_.ookCaptureComplete
                             ? kSignalGreen
                             : (subGhzSnapshot_.ookArmed
                                 ? kSignalYellow : kLabel),
                         1, 0);
      drawSubGhzOokCapture(10, 80, 220, 112);
      display_.drawRoundRect(10, 198, 220, 70, 3, kBorder);
      char firstRow[48];
      std::snprintf(firstRow, sizeof(firstRow),
                    "FLOOR %d dBm  //  TRIG %d dBm",
                    static_cast<int>(subGhzSnapshot_.noiseDbm),
                    static_cast<int>(subGhzSnapshot_.thresholdDbm));
      drawTechText(17, 205, firstRow, kDim, 1, 0);
      char secondRow[48];
      std::snprintf(secondRow, sizeof(secondRow),
                    "PULSES %u  //  DATA %u ms",
                    static_cast<unsigned>(subGhzSnapshot_.rawPulseCount),
                    static_cast<unsigned>(subGhzSnapshot_.captureDurationMs));
      drawTechText(17, 222, secondRow,
                   subGhzSnapshot_.ookCaptureComplete
                       ? RGB565(235, 65, 170) : kSoft,
                   1, 0);
      char thirdRow[48];
      std::snprintf(thirdRow, sizeof(thirdRow),
                    "DUTY %u%%  //  MAX %u us%s",
                    static_cast<unsigned>(subGhzSnapshot_.dutyPercent),
                    static_cast<unsigned>(subGhzSnapshot_.lastPulseUs),
                    subGhzSnapshot_.ookCaptureOverflow ? " FULL" : "");
      drawTechText(17, 239, thirdRow, kSignalYellow, 1, 0);
      drawTechText(17, 255,
                   subGhzSnapshot_.ookCaptureComplete
                       ? "UP/DOWN ZOOM // SELECT REARM"
                       : "UP/DOWN MOD // AUDIO: BASEBAND",
                   kSoft, 1, 0);
      break;
    }
  }

  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(76, 298,
               subGhzSnapshot_.tool == SubGhzToolId::OokMonitor &&
                       subGhzSnapshot_.ookCaptureComplete
                   ? "^v:ZOOM"
                   : "^v:MOD",
               kSoft, 1, 0);
  if (subGhzSnapshot_.pageCount > 1U) {
    drawTechText(122, 298, "<>:BAND", kSoft, 1, 0);
  }
  const char* selectHint =
      subGhzSnapshot_.tool == SubGhzToolId::OokMonitor
          ? "SEL:ARM" : "SEL:RST";
  drawTechText(228 - measureTechText(selectHint, 1, 0), 298,
               selectHint, kSoft, 1, 0);
  endAtomicRender();
}

void MainMenu::refreshGhz24Snapshot(Ghz24Command command) {
  if (ghz24Provider_ == nullptr) return;
  ghz24Provider_(command, ghz24Snapshot_.tool, ghz24Snapshot_);
}

void MainMenu::resetGhz24Waterfall() {
  if (ghz24WaterfallHistory_ != nullptr) {
    constexpr size_t kBytes =
        static_cast<size_t>(kGhz24SpectrumChannelCount) * kGhz24WaterfallHistoryRows;
    std::memset(ghz24WaterfallHistory_, 0, kBytes);
  }
  ghz24WaterfallHead_ = 0;
  ghz24WaterfallRows_ = 0;
  lastGhz24WaterfallSequence_ = 0;
}

void MainMenu::startSelectedGhz24Tool() {
  if (ghz24SnifferSelected_ >= kGhz24SnifferCount) return;
  // Stop the jammer first — both tools share the nRF24 SPI bus and the
  // constant-carrier mode must end before the spectrum scan can safely
  // write channel registers.
  if (jammerProvider_ != nullptr && jammerSnapshot_.running) {
    jammerProvider_(JammerCommand::Stop, jammerSnapshot_);
  }
  if (protoKillProvider_ != nullptr && protoKillSnapshot_.running) {
    protoKillProvider_(ProtoKillCommand::Stop, protoKillSnapshot_);
  }
  ghz24Snapshot_ = Ghz24Snapshot{};
  ghz24Snapshot_.tool = kGhz24MenuTools[ghz24SnifferSelected_];
  resetGhz24Waterfall();
  const bool ready = ghz24Provider_ != nullptr &&
      ghz24Provider_(Ghz24Command::Start, ghz24Snapshot_.tool, ghz24Snapshot_);
  lastGhz24RefreshAt_ = millis();
  lastGhz24DrawVersion_ = 0;
  transitionTo(Screen::Ghz24Tool, true);
  playSoundEvent(ready ? SoundEvent::Selection : SoundEvent::Error,
                 ready ? selectionChime_ : errorChime_);
}

void MainMenu::drawGhz24HomeRow(uint8_t index, bool selected) {
  if (index >= kGhz24HomeItemCount) return;
  const int16_t y = static_cast<int16_t>(70 + index * 58);
  display_.fillRect(10, y, 220, 44, selected ? kPanelSelected : kBlack);
  display_.drawRoundRect(10, y, 220, 44, 3,
                         selected ? kBorderSelected : kBorder);
  display_.fillRect(16, y + 12, 2, 20, selected ? kWhite : kDim);
  drawTechText(26, y + 8, kGhz24HomeLabels[index],
               selected ? kWhite : kLabel, 1, 1);
  drawTechText(26, y + 25, kGhz24HomeSubLabels[index],
               selected ? kSoft : kDim, 1, 1);
  drawTechText(214, y + 18, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawGhz24HomeScreen() {
  refreshGhz24Snapshot(Ghz24Command::Snapshot);
  beginAtomicRender();
  drawCompactPageChrome("2.4GHZ");
  display_.fillCircle(18, 51, 2, kWifiBlue);
  drawTechText(28, 48, "DUAL NRF24 PASSIVE OPERATIONS", kSoft, 1, 1);
  for (uint8_t index = 0; index < kGhz24HomeItemCount; ++index) {
    drawGhz24HomeRow(index, index == ghz24HomeSelected_);
  }

  char radios[48];
  std::snprintf(radios, sizeof(radios), "NRF-A %s // NRF-B %s",
                ghz24Snapshot_.radio1Present ? "READY" : "MISSING",
                ghz24Snapshot_.radio2Present ? "READY" : "MISSING");
  const uint16_t radioColor =
      ghz24Snapshot_.radio1Present || ghz24Snapshot_.radio2Present
          ? kSignalGreen : kSignalRed;
  drawTechText(14, 218, radios, radioColor, 1, 1);
  drawTechText(14, 239, "RPD ENERGY SURVEY // RECEIVE ONLY", kDim, 1, 1);
  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(142, 298, "SELECT: OPEN", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawGhz24SnifferRow(uint8_t visibleRow,
                                   uint8_t itemIndex,
                                   bool selected) {
  if (itemIndex >= kGhz24SnifferCount) return;
  const int16_t y = static_cast<int16_t>(61 + visibleRow * 37);
  display_.fillRect(10, y, 216, 36, selected ? kPanelSelected : kBlack);
  if (selected) {
    display_.drawRoundRect(10, y, 216, 36, 3, kBorderSelected);
  } else {
    display_.drawFastHLine(14, y + 35, 208, kStatusLine);
  }
  char number[4];
  std::snprintf(number, sizeof(number), "%02u",
                static_cast<unsigned>(itemIndex + 1U));
  drawTechText(18, y + 6, number, selected ? kWhite : kDim, 1, 1);
  drawTechText(44, y + 5, ghz24ToolName(kGhz24MenuTools[itemIndex]),
               selected ? kWhite : kLabel, 1, 1);
  drawTechText(44, y + 20, ghz24ToolSubtitle(kGhz24MenuTools[itemIndex]),
               selected ? kSoft : kDim, 1, 0);
  drawTechText(214, y + 13, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawGhz24SnifferMenu() {
  beginAtomicRender();
  drawCompactPageChrome("2.4GHZ SNIFFERS");
  drawTechText(12, 48, "RX ONLY // TWO-RADIO FAST SWEEP", kSoft, 1, 1);
  for (uint8_t row = 0; row < kGhz24VisibleRows; ++row) {
    const uint8_t item = static_cast<uint8_t>(ghz24SnifferScroll_ + row);
    if (item < kGhz24SnifferCount) {
      drawGhz24SnifferRow(row, item, item == ghz24SnifferSelected_);
    }
  }
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(142, 298, "SELECT: START", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawGhz24AttackMenu() {
  beginAtomicRender();
  drawCompactPageChrome("2.4GHZ ATTACKS");
  drawTechText(12, 48, "ACTIVE DUAL-NRF24 RADIO TOOLS", kSoft, 1, 0);

  for (uint8_t index = 0; index < kGhz24AttackCount; ++index) {
    const bool selected = index == ghz24AttackSelected_;
    const int16_t y = static_cast<int16_t>(70 + index * 58);
    display_.fillRect(10, y, 220, 50, selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(10, y, 220, 50, 4,
                           selected ? kBorderSelected : kBorder);
    display_.fillRect(16, y + 11, 2, 28, selected ? kWhite : kDim);
    drawTechText(27, y + 8, kGhz24AttackLabels[index],
                 selected ? kWhite : kLabel, 1, 1);
    drawTechText(27, y + 27, kGhz24AttackSubLabels[index],
                 selected ? kSoft : kDim, 1, 0);
    drawTechText(214, y + 19, ">", selected ? kWhite : kDim, 1, 1);
  }

  display_.drawRoundRect(10, 197, 220, 66, 4, kBorder);
  drawTechText(20, 209, "SELECTED TOOL", kLabel, 1, 1);
  drawFittedTechText(20, 229, 196,
                     kGhz24AttackLabels[ghz24AttackSelected_],
                     kSignalGreen, 1, 1);
  drawFittedTechText(20, 247, 196,
                     kGhz24AttackSubLabels[ghz24AttackSelected_],
                     kDim, 1, 0);

  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(132, 298, "SELECT: OPEN", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawGhz24SpectrumBars(
    int16_t x, int16_t y, int16_t width, int16_t height,
    const uint8_t values[kGhz24SpectrumChannelCount], uint16_t color) {
  display_.fillRect(x, y, width, height, kBlack);
  display_.drawRoundRect(x, y, width, height, 4, kBorder);
  if (width <= 4 || height <= 24) return;

  const int16_t graphLeft = x + 2;
  const int16_t graphTop = y + 8;
  const int16_t graphBottom = y + height - 20;
  const int16_t graphWidth = width - 4;
  const int16_t graphHeight = graphBottom - graphTop;

  for (uint8_t channel = 0; channel < kGhz24SpectrumChannelCount; ++channel) {
    const int16_t left = static_cast<int16_t>(
        graphLeft + static_cast<int32_t>(graphWidth) * channel /
                        kGhz24SpectrumChannelCount);
    const int16_t right = static_cast<int16_t>(
        graphLeft + static_cast<int32_t>(graphWidth) * (channel + 1U) /
                        kGhz24SpectrumChannelCount);
    const int16_t barWidth = std::max<int16_t>(1, right - left);
    const uint8_t value = std::min<uint8_t>(100U, values[channel]);
    const int16_t barHeight = static_cast<int16_t>(
        static_cast<int32_t>(graphHeight) * value / 100);
    if (barHeight > 0) {
      display_.fillRect(left, graphBottom - barHeight, barWidth, barHeight, color);
    }
  }

  display_.drawFastHLine(graphLeft, graphBottom, graphWidth, kStatusLine);
  drawTechText(graphLeft, graphBottom + 7, "0", kDim, 1, 0);
  drawCenteredTechText(x + width / 4, graphBottom + 7, "31", kDim, 1, 0);
  drawCenteredTechText(x + width / 2, graphBottom + 7, "63", kDim, 1, 0);
  drawCenteredTechText(x + width * 3 / 4, graphBottom + 7, "95", kDim, 1, 0);
  drawTechText(x + width - 3 - measureTechText("125", 1, 0),
               graphBottom + 7, "125", kDim, 1, 0);
}

void MainMenu::drawGhz24SpectrumWaterfall(
    int16_t x, int16_t y, int16_t width, int16_t height) {
  if (width <= 2 || height <= 2) return;

  if (ghz24WaterfallHistory_ != nullptr &&
      ghz24Snapshot_.spectrumSequence != 0U &&
      ghz24Snapshot_.spectrumSequence != lastGhz24WaterfallSequence_) {
    std::memcpy(
        ghz24WaterfallHistory_ +
            static_cast<size_t>(ghz24WaterfallHead_) * kGhz24SpectrumChannelCount,
        ghz24Snapshot_.spectrum,
        kGhz24SpectrumChannelCount);
    ghz24WaterfallHead_ = static_cast<uint8_t>(
        (ghz24WaterfallHead_ + 1U) % kGhz24WaterfallHistoryRows);
    if (ghz24WaterfallRows_ < kGhz24WaterfallHistoryRows) ++ghz24WaterfallRows_;
    lastGhz24WaterfallSequence_ = ghz24Snapshot_.spectrumSequence;
  }

  display_.fillRect(x, y, width, height, kBlack);
  display_.drawRoundRect(x, y, width, height, 4, kBorder);
  const int16_t innerX = x + 2;
  const int16_t innerY = y + 2;
  const int16_t innerWidth = width - 4;
  const int16_t innerHeight = height - 20;

  if (ghz24WaterfallRows_ == 0U || ghz24WaterfallHistory_ == nullptr) {
    drawCenteredTechText(x + width / 2, y + height / 2 - 7,
                         "WAITING FOR FIRST FULL SWEEP", kDim, 1, 0);
  } else {
    // Match the Sub-GHz SDR renderer: resample the circular history across
    // every display row and interpolate RF bins across every display column.
    for (int16_t row = 0; row < innerHeight; ++row) {
      const uint16_t age = static_cast<uint16_t>(
          static_cast<int32_t>(row) * kGhz24WaterfallHistoryRows /
          std::max<int16_t>(1, innerHeight));
      if (age >= ghz24WaterfallRows_) continue;
      const int16_t sourceIndex = static_cast<int16_t>(ghz24WaterfallHead_) -
                                  1 - static_cast<int16_t>(age);
      const uint8_t sourceRow = static_cast<uint8_t>(
          (sourceIndex + kGhz24WaterfallHistoryRows) % kGhz24WaterfallHistoryRows);
      const uint8_t* source = ghz24WaterfallHistory_ +
          static_cast<size_t>(sourceRow) * kGhz24SpectrumChannelCount;

      uint16_t runColor = wifiWaterfallColor(source[0]);
      int16_t runStart = 0;
      for (int16_t column = 0; column <= innerWidth; ++column) {
        uint16_t nextColor = static_cast<uint16_t>(~runColor);
        if (column < innerWidth) {
          const uint32_t position = static_cast<uint32_t>(column) *
              (kGhz24SpectrumChannelCount - 1U) * 256UL /
              std::max<int16_t>(1, innerWidth - 1);
          const uint8_t leftBin = static_cast<uint8_t>(position >> 8U);
          const uint8_t rightBin = std::min<uint8_t>(
              kGhz24SpectrumChannelCount - 1U,
              static_cast<uint8_t>(leftBin + 1U));
          const uint8_t fraction = static_cast<uint8_t>(position & 0xFFU);
          const uint8_t interpolated = static_cast<uint8_t>(
              (static_cast<uint16_t>(source[leftBin]) * (256U - fraction) +
               static_cast<uint16_t>(source[rightBin]) * fraction) >> 8U);
          nextColor = wifiWaterfallColor(interpolated);
        }
        if (column == innerWidth || nextColor != runColor) {
          display_.drawFastHLine(innerX + runStart, innerY + row,
                                 column - runStart, runColor);
          runStart = column;
          runColor = nextColor;
        }
      }
    }
  }

  drawTechText(innerX, y + height - 14, "2400", kDim, 1, 0);
  drawCenteredTechText(x + width / 2, y + height - 14, "2462", kDim, 1, 0);
  const char* right = "2525";
  drawTechText(x + width - 2 - measureTechText(right, 1, 0),
               y + height - 14, right, kDim, 1, 0);
}

void MainMenu::drawGhz24BandLine(
    int16_t x, int16_t y, int16_t width, int16_t height) {
  display_.fillRect(x, y, width, height, kBlack);
  display_.drawRoundRect(x, y, width, height, 4, kBorder);
  if (width < 4 || height < 4) return;

  const int16_t graphX = x + 3;
  const int16_t graphY = y + 3;
  const int16_t graphWidth = width - 6;
  const int16_t graphHeight = height - 20;
  int16_t previousX = graphX;
  int16_t previousY = static_cast<int16_t>(
      graphY + graphHeight - 1 -
      static_cast<int32_t>(ghz24Snapshot_.spectrum[0]) * (graphHeight - 1) / 100);
  for (uint8_t channel = 1; channel < kGhz24SpectrumChannelCount; ++channel) {
    const int16_t nextX = static_cast<int16_t>(
        graphX + static_cast<int32_t>(channel) * (graphWidth - 1) /
                     (kGhz24SpectrumChannelCount - 1));
    const int16_t nextY = static_cast<int16_t>(
        graphY + graphHeight - 1 -
        static_cast<int32_t>(ghz24Snapshot_.spectrum[channel]) *
            (graphHeight - 1) / 100);
    display_.drawLine(previousX, previousY, nextX, nextY, kWifiBlue);
    previousX = nextX;
    previousY = nextY;
  }
  display_.drawFastHLine(graphX, graphY + graphHeight - 1, graphWidth, kStatusLine);
  drawTechText(graphX, y + height - 14, "0", kDim, 1, 0);
  drawCenteredTechText(x + width / 2, y + height - 14, "63", kDim, 1, 0);
  drawTechText(x + width - 3 - measureTechText("125", 1, 0),
               y + height - 14, "125", kDim, 1, 0);
}

void MainMenu::drawGhz24ToolScreen() {
  drawGhz24ToolBody();
}

// ============================================================
// 2.4GHz Jammer screen
// ============================================================

void MainMenu::refreshJammerSnapshot(JammerCommand command) {
  if (jammerProvider_ == nullptr) return;
  jammerProvider_(command, jammerSnapshot_);
}

void MainMenu::refreshProtoKillSnapshot(ProtoKillCommand command) {
  if (protoKillProvider_ == nullptr) return;
  protoKillProvider_(command, protoKillSnapshot_);
}

bool MainMenu::refreshSubGhzJammerSnapshot(cc1101jammer::JammerCommand command) {
  return subGhzJammerProvider_ != nullptr &&
      subGhzJammerProvider_(command, subGhzJammerSnapshot_);
}

bool MainMenu::refreshSubGhzReplaySnapshot(cc1101replay::ReplayCommand command) {
  return subGhzReplayProvider_ != nullptr &&
      subGhzReplayProvider_(command, subGhzReplaySnapshot_);
}

bool MainMenu::refreshSubGhzTransmitSnapshot(cc1101transmit::TransmitCommand command) {
  return subGhzTransmitProvider_ != nullptr &&
      subGhzTransmitProvider_(command, subGhzTransmitSnapshot_);
}

void MainMenu::drawGhz24JammerScreen() {
  drawGhz24JammerBody();
}

void MainMenu::drawGhz24JammerBody() {
  beginAtomicRender();

  const bool running = jammerSnapshot_.running;
  drawCompactPageChrome("2.4GHZ JAMMER");

  const bool anyRadio =
      jammerSnapshot_.radio1Present || jammerSnapshot_.radio2Present;

  drawTechText(12, 48, "DUAL NRF24 // AUTHORIZED LAB USE", kSoft, 1, 0);

  if (!anyRadio) {
    display_.fillRoundRect(10, 70, 220, 116, 5, kPanel);
    display_.drawRoundRect(10, 70, 220, 116, 5, kSignalRed);
    display_.fillCircle(24, 88, 3, kSignalRed);
    drawTechText(36, 84, "RADIO HARDWARE OFFLINE", kSignalRed, 1, 1);
    display_.drawFastHLine(18, 103, 204, kStatusLine);
    drawTechText(18, 116, "NRF-A  SPI2 // CE40 CSN41", kLabel, 1, 0);
    drawTechText(18, 137, "NRF-B  SPI3 // CE42 CSN47", kLabel, 1, 0);
    drawTechText(18, 160, "CHECK 3.3V POWER AND WIRING", kSoft, 1, 0);

    display_.fillRoundRect(10, 199, 220, 54, 4, kBlack);
    display_.drawRoundRect(10, 199, 220, 54, 4, kBorder);
    drawTechText(18, 211, "START BLOCKED", kSignalYellow, 1, 1);
    drawTechText(18, 231, "REBOOT AFTER HARDWARE CHECK", kDim, 1, 0);

    drawFooterHints("BOOT: BACK", "");
    endAtomicRender();
    return;
  }

  const uint16_t sessionColor = running ? kSignalRed : kSignalGreen;
  display_.fillRoundRect(10, 61, 220, 24, 4, kPanel);
  display_.drawRoundRect(10, 61, 220, 24, 4, sessionColor);
  display_.fillCircle(21, 73, 3, sessionColor);
  drawTechText(31, 69, running ? "SESSION ACTIVE" : "SYSTEM READY",
               sessionColor, 1, 1);

  char hopsText[24];
  std::snprintf(hopsText, sizeof(hopsText), "HOPS %lu",
                static_cast<unsigned long>(jammerSnapshot_.hopCount));
  drawTechText(222 - measureTechText(hopsText, 1, 0), 69,
               hopsText, running ? kSignalRed : kDim, 1, 0);

  const char* profileDetail = "BLE ADV 37 / 38 / 39";
  switch (jammerSnapshot_.mode) {
    case JammerMode::Bluetooth:
      profileDetail = "BT CLASSIC AFH CHANNEL SET";
      break;
    case JammerMode::BleData:
      profileDetail = "BLE DATA CHANNEL SET";
      break;
    case JammerMode::Wifi:
      profileDetail = "WIFI 2.4G CH 1 / 6 / 11";
      break;
    case JammerMode::Ble:
    default:
      break;
  }

  auto drawEditableRow = [&](uint8_t selectionIndex,
                             int16_t y,
                             const char* label,
                             const char* value,
                             const char* detail,
                             uint16_t valueColor) {
    constexpr int16_t kRowX = 10;
    constexpr int16_t kRowWidth = 220;
    constexpr int16_t kRowHeight = 36;
    const bool selected = !running && jammerSettingSelected_ == selectionIndex;

    display_.fillRoundRect(kRowX, y, kRowWidth, kRowHeight, 4,
                           selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(kRowX, y, kRowWidth, kRowHeight, 4,
                           selected ? kBorderSelected : kBorder);
    display_.fillRect(15, y + 8, 2, 20,
                      selected ? kWhite : scaleRgb565(valueColor, 55));

    drawTechText(23, y + 5, label, selected ? kWhite : kLabel, 1, 1);
    const int16_t valueWidth = measureTechText(value, 1, 1);
    drawTechText(219 - valueWidth, y + 5, value,
                 running ? kSoft : (selected ? kWhite : valueColor), 1, 1);
    drawTechText(23, y + 21, detail, selected ? kSoft : kDim, 1, 0);
    if (selected) drawTechText(202, y + 21, "<>", kSoft, 1, 0);
  };

  drawEditableRow(0, 91, "TARGET PROFILE",
                  jammerModeName(jammerSnapshot_.mode),
                  profileDetail,
                  kSignalYellow);

  drawEditableRow(1, 137, "HOP PATTERN",
                  jammerSnapshot_.sweepMode ? "SWEEP" : "RANDOM",
                  jammerSnapshot_.sweepMode
                      ? "SEQUENTIAL DUAL-RADIO HOPS"
                      : "INDEPENDENT RANDOM HOPS",
                  kWifiBlue);

  char radioADetail[40];
  char radioBDetail[40];
  const uint16_t radioAFrequency =
      static_cast<uint16_t>(2400U + jammerSnapshot_.radio1Channel);
  const uint16_t radioBFrequency =
      static_cast<uint16_t>(2400U + jammerSnapshot_.radio2Channel);
  std::snprintf(radioADetail, sizeof(radioADetail),
                "SPI2 // CH %03u // %u MHZ",
                static_cast<unsigned>(jammerSnapshot_.radio1Channel),
                static_cast<unsigned>(radioAFrequency));
  std::snprintf(radioBDetail, sizeof(radioBDetail),
                "SPI3 // CH %03u // %u MHZ",
                static_cast<unsigned>(jammerSnapshot_.radio2Channel),
                static_cast<unsigned>(radioBFrequency));

  // Read-only radio footer. These rows are deliberately outside the
  // selectable setting list and only report live hardware state.
  display_.fillRoundRect(10, 185, 220, 103, 4, kPanel);
  display_.drawRoundRect(10, 185, 220, 103, 4, kBorder);
  drawTechText(18, 194, "RADIO STATUS // READ ONLY", kLabel, 1, 1);
  display_.drawFastHLine(18, 210, 204, kStatusLine);

  drawTechText(18, 217, "NRF-A", kLabel, 1, 1);
  const char* radioAState = jammerSnapshot_.radio1Present ? "READY" : "MISSING";
  const uint16_t radioAColor = jammerSnapshot_.radio1Present ? kSignalGreen : kSignalRed;
  drawTechText(220 - measureTechText(radioAState, 1, 1), 217,
               radioAState, radioAColor, 1, 1);
  drawTechText(18, 232, radioADetail, kDim, 1, 0);

  display_.drawFastHLine(18, 246, 204, kStatusLine);

  drawTechText(18, 253, "NRF-B", kLabel, 1, 1);
  const char* radioBState = jammerSnapshot_.radio2Present ? "READY" : "MISSING";
  const uint16_t radioBColor = jammerSnapshot_.radio2Present ? kSignalGreen : kSignalRed;
  drawTechText(220 - measureTechText(radioBState, 1, 1), 253,
               radioBState, radioBColor, 1, 1);
  drawTechText(18, 268, radioBDetail, kDim, 1, 0);

  if (running) {
    drawFooterHints("BOOT: STOP/BACK", "SELECT: STOP");
  } else {
    drawFooterHints("BOOT: BACK", "SELECT: START");
  }

  endAtomicRender();
}

void MainMenu::drawProtoKillScreen() {
  drawProtoKillBody();
}

void MainMenu::drawProtoKillBody() {
  beginAtomicRender();

  const bool running = protoKillSnapshot_.running;
  drawCompactPageChrome("2.4GHZ PROTOKILL");

  const bool anyRadio =
      protoKillSnapshot_.radio1Present || protoKillSnapshot_.radio2Present;

  drawFittedTechText(12, 48, 216, "DUAL NRF24 // AUTHORIZED LAB USE",
                     kSoft, 1, 0);

  if (!anyRadio) {
    display_.fillRoundRect(10, 70, 220, 116, 5, kPanel);
    display_.drawRoundRect(10, 70, 220, 116, 5, kSignalRed);
    display_.fillCircle(24, 88, 3, kSignalRed);
    drawTechText(36, 84, "RADIO HARDWARE OFFLINE", kSignalRed, 1, 1);
    display_.drawFastHLine(18, 103, 204, kStatusLine);
    drawTechText(18, 116, "NRF-A  SPI2 // CE40 CSN41", kLabel, 1, 0);
    drawTechText(18, 137, "NRF-B  SPI3 // CE42 CSN47", kLabel, 1, 0);
    drawFittedTechText(18, 160, 204, "CHECK 3.3V POWER AND WIRING",
                       kSoft, 1, 0);

    display_.fillRoundRect(10, 199, 220, 54, 4, kBlack);
    display_.drawRoundRect(10, 199, 220, 54, 4, kBorder);
    drawTechText(18, 211, "START BLOCKED", kSignalYellow, 1, 1);
    drawFittedTechText(18, 231, 204, "REBOOT AFTER HARDWARE CHECK",
                       kDim, 1, 0);

    drawFooterHints("BOOT: BACK", "");
    endAtomicRender();
    return;
  }

  const uint16_t sessionColor = running ? kSignalRed : kSignalGreen;
  display_.fillRoundRect(10, 61, 220, 24, 4, kPanel);
  display_.drawRoundRect(10, 61, 220, 24, 4, sessionColor);
  display_.fillCircle(21, 73, 3, sessionColor);
  drawTechText(31, 69, running ? "SESSION ACTIVE" : "SYSTEM READY",
               sessionColor, 1, 1);

  char hopsText[24];
  std::snprintf(hopsText, sizeof(hopsText), "HOPS %lu",
                static_cast<unsigned long>(protoKillSnapshot_.hopCount));
  drawFittedTechText(122, 69, 100, hopsText,
                     running ? kSignalRed : kDim, 1, 0, true);

  auto drawEditableRow = [&](uint8_t selectionIndex,
                             int16_t y,
                             const char* label,
                             const char* value,
                             const char* detail,
                             uint16_t valueColor) {
    constexpr int16_t kRowX = 10;
    constexpr int16_t kRowWidth = 220;
    constexpr int16_t kRowHeight = 36;
    const bool selected = !running && protoKillSelected_ == selectionIndex;

    display_.fillRoundRect(kRowX, y, kRowWidth, kRowHeight, 4,
                           selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(kRowX, y, kRowWidth, kRowHeight, 4,
                           selected ? kBorderSelected : kBorder);
    display_.fillRect(15, y + 8, 2, 20,
                      selected ? kWhite : scaleRgb565(valueColor, 55));

    drawTechText(23, y + 5, label, selected ? kWhite : kLabel, 1, 1);
    drawFittedTechText(104, y + 5, 115, value,
                       running ? kSoft : (selected ? kWhite : valueColor),
                       1, 1, true);
    drawFittedTechText(23, y + 21, 171, detail,
                       selected ? kSoft : kDim, 1, 0);
    if (selected) drawTechText(202, y + 21, "<>", kSoft, 1, 0);
  };

  drawEditableRow(0, 91, "PROTOCOL",
                  protoKillProtocolName(protoKillSnapshot_.protocol),
                  running ? "LOCKED WHILE ACTIVE" : "LEFT/RIGHT CYCLES",
                  kSignalYellow);

  drawEditableRow(1, 137, "HOP PATTERN",
                  protoKillHopPatternName(protoKillSnapshot_.hopPattern),
                  running ? "LOCKED WHILE ACTIVE" : "LEFT/RIGHT CYCLES",
                  kWifiBlue);

  char channelText[24];
  if (protoKillSnapshot_.protocol == ProtoKillProtocol::Custom) {
    std::snprintf(channelText, sizeof(channelText), "CH %03u",
                  static_cast<unsigned>(protoKillSnapshot_.customChannel));
  } else {
    std::snprintf(channelText, sizeof(channelText), "%u CHANNELS",
                  static_cast<unsigned>(protoKillSnapshot_.channelCount));
  }
  drawEditableRow(
      2, 183, "CHANNELS", channelText,
      running ? "LOCKED WHILE ACTIVE"
              : (protoKillSnapshot_.protocol == ProtoKillProtocol::Custom
                     ? "LEFT/RIGHT EDIT"
                     : "SELECT CUSTOM TO EDIT"),
      kSignalGreen);

  const uint16_t radioAFrequency =
      static_cast<uint16_t>(2400U + protoKillSnapshot_.radio1Channel);
  const uint16_t radioBFrequency =
      static_cast<uint16_t>(2400U + protoKillSnapshot_.radio2Channel);

  display_.fillRoundRect(10, 229, 220, 45, 4, kPanel);
  display_.drawRoundRect(10, 229, 220, 45, 4, kBorder);
  drawTechText(18, 237, "RADIO STATUS // READ ONLY", kLabel, 1, 1);
  display_.drawFastHLine(18, 250, 204, kStatusLine);

  const char* radioAState =
      protoKillSnapshot_.radio1Present ? "READY" : "MISSING";
  const uint16_t radioAColor =
      protoKillSnapshot_.radio1Present ? kSignalGreen : kSignalRed;
  const char* radioBState =
      protoKillSnapshot_.radio2Present ? "READY" : "MISSING";
  const uint16_t radioBColor =
      protoKillSnapshot_.radio2Present ? kSignalGreen : kSignalRed;
  char radioACompact[22];
  char radioBCompact[22];
  std::snprintf(radioACompact, sizeof(radioACompact), "A  %s", radioAState);
  std::snprintf(radioBCompact, sizeof(radioBCompact), "B  %s", radioBState);
  drawTechText(18, 256, radioACompact, radioAColor, 1, 1);
  drawTechText(122, 256, radioBCompact, radioBColor, 1, 1);

  char radioAChannel[22];
  char radioBChannel[22];
  std::snprintf(radioAChannel, sizeof(radioAChannel), "CH%03u %uM",
                static_cast<unsigned>(protoKillSnapshot_.radio1Channel),
                static_cast<unsigned>(radioAFrequency));
  std::snprintf(radioBChannel, sizeof(radioBChannel), "CH%03u %uM",
                static_cast<unsigned>(protoKillSnapshot_.radio2Channel),
                static_cast<unsigned>(radioBFrequency));
  drawFittedTechText(18, 268, 96, radioAChannel, kDim, 1, 0);
  drawFittedTechText(122, 268, 96, radioBChannel, kDim, 1, 0);

  if (running) {
    drawFooterHints("BOOT: STOP/BACK", "SELECT: STOP");
  } else {
    drawFooterHints("BOOT: BACK", "SELECT: START");
  }

  endAtomicRender();
}

void MainMenu::drawGhz24ToolBody() {
  beginAtomicRender();
  drawCompactPageChrome(ghz24ToolName(ghz24Snapshot_.tool));

  const bool anyRadio = ghz24Snapshot_.radio1Present || ghz24Snapshot_.radio2Present;
  if (!anyRadio) {
    display_.drawRoundRect(10, 68, 220, 124, 5, kSignalRed);
    drawCenteredTechText(120, 88, "NO NRF24 RADIOS DETECTED", kSignalRed, 1, 1);
    drawTechText(22, 119, "NRF-A CE40 // CSN41", kLabel, 1, 1);
    drawTechText(22, 142, "NRF-B CE42 // CSN47", kLabel, 1, 1);
    drawTechText(22, 165, "DEDICATED HSPI 45 / 46 / 3", kSoft, 1, 1);
    drawCenteredTechText(120, 219, "CHECK 3.3V POWER + WIRING", kDim, 1, 1);
    display_.drawFastHLine(10, 286, 220, kStatusLine);
    drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
    endAtomicRender();
    return;
  }

  char rate[44];
  std::snprintf(rate, sizeof(rate), "%u.%u SW/S // PASS %u/%u // %s",
                static_cast<unsigned>(ghz24Snapshot_.sweepsPerSecondX10 / 10U),
                static_cast<unsigned>(ghz24Snapshot_.sweepsPerSecondX10 % 10U),
                static_cast<unsigned>(ghz24Snapshot_.batchPasses),
                static_cast<unsigned>(ghz24Snapshot_.passesPerFrame),
                ghz24Snapshot_.radio1Present && ghz24Snapshot_.radio2Present
                    ? "DUAL" : "SINGLE");
  drawTechText(12, 48, rate, kSoft, 1, 1);

  switch (ghz24Snapshot_.tool) {
    case Ghz24ToolId::SpectrumAnalyzer:
      if (ghz24Snapshot_.page == 0U) {
        char line[44];
        std::snprintf(line, sizeof(line), "WIDEBAND %u%% // ACTIVE %u%%",
                      static_cast<unsigned>(ghz24Snapshot_.widebandOccupancy),
                      static_cast<unsigned>(ghz24Snapshot_.activeBandPercent));
        drawTechText(12, 63, line, kLabel, 1, 1);
        // Gqrx-style composition: the live spectrum trace owns the area that
        // previously appeared as an unexplained blank cap, and the waterfall
        // fills the complete lower pane beneath it.
        drawGhz24BandLine(10, 79, 220, 72);
        drawGhz24SpectrumWaterfall(10, 153, 220, 115);
        drawTechText(12, 275, "PAGE 1/2 // TRACE + WATERFALL", kDim, 1, 1);
      } else {
        drawTechText(12, 63, "24-PASS HIT RATE // CH 0-125", kLabel, 1, 1);
        drawGhz24SpectrumBars(10, 81, 220, 174,
                              ghz24Snapshot_.spectrum, kWifiBlue);
        char summary[52];
        std::snprintf(summary, sizeof(summary), "PEAK CH %u // QUIET CH %u",
                      static_cast<unsigned>(ghz24Snapshot_.topNrfChannel),
                      static_cast<unsigned>(ghz24Snapshot_.quietNrfChannel));
        drawTechText(12, 264, summary, kSignalGreen, 1, 1);
        drawTechText(12, 279, "PAGE 2/2 // ALL 126 NRF BINS", kDim, 1, 1);
      }
      break;

    case Ghz24ToolId::InterferenceDetector: {
      const uint16_t stateColor = ghz24Snapshot_.possibleWidebandInterference
          ? kSignalRed
          : (ghz24Snapshot_.interferenceScore >= 45U ? kSignalYellow : kSignalGreen);
      display_.drawRoundRect(10, 68, 220, 42, 4, stateColor);
      drawCenteredTechText(120, 82, ghz24Snapshot_.status, stateColor, 1, 0);
      char value[24];
      std::snprintf(value, sizeof(value), "%u%%",
                    static_cast<unsigned>(ghz24Snapshot_.widebandOccupancy));
      drawInfoRowColored(122, "WIDEBAND", value, stateColor);
      std::snprintf(value, sizeof(value), "%u%%",
                    static_cast<unsigned>(ghz24Snapshot_.activeBandPercent));
      drawInfoRowColored(156, "ACTIVE BAND", value, stateColor);
      std::snprintf(value, sizeof(value), "%u%%",
                    static_cast<unsigned>(ghz24Snapshot_.baselineOccupancy));
      drawInfoRowColored(190, "BASELINE", value, kSoft);
      std::snprintf(value, sizeof(value), "%u / 100",
                    static_cast<unsigned>(ghz24Snapshot_.interferenceScore));
      drawInfoRowColored(224, "SCORE", value, stateColor);
      drawTechText(12, 266, "ENERGY HEURISTIC // NOT SOURCE ID", kDim, 1, 0);
      break;
    }

    case Ghz24ToolId::ChannelOccupancy: {
      drawTechText(12, 63, "2400-2525 MHZ // RPD OCCUPANCY", kLabel, 1, 1);
      drawGhz24BandLine(10, 80, 220, 168);
      char top[48];
      std::snprintf(top, sizeof(top), "TOP NRF CH %u // %u MHZ // %u%%",
                    static_cast<unsigned>(ghz24Snapshot_.topNrfChannel),
                    static_cast<unsigned>(2400U + ghz24Snapshot_.topNrfChannel),
                    static_cast<unsigned>(ghz24Snapshot_.spectrum[ghz24Snapshot_.topNrfChannel]));
      drawTechText(12, 258, top, kWifiBlue, 1, 0);
      drawTechText(12, 276, "CE-PULSED RPD // ENERGY THRESHOLD", kDim, 1, 1);
      break;
    }

    case Ghz24ToolId::BurstMonitor: {
      drawTechText(12, 63, "SHORT RISE EVENTS // NRF CH 0-125", kLabel, 1, 0);
      drawGhz24SpectrumBars(10, 81, 220, 166,
                            ghz24Snapshot_.spectrumBurst, kSignalYellow);
      uint8_t hottestBurstChannel = 0;
      for (uint8_t channel = 1; channel < kGhz24SpectrumChannelCount; ++channel) {
        if (ghz24Snapshot_.spectrumBurst[channel] >
            ghz24Snapshot_.spectrumBurst[hottestBurstChannel]) {
          hottestBurstChannel = channel;
        }
      }
      char bursts[52];
      std::snprintf(bursts, sizeof(bursts), "EVENTS %u // HOT CH %u",
                    static_cast<unsigned>(ghz24Snapshot_.burstCount),
                    static_cast<unsigned>(hottestBurstChannel));
      drawTechText(12, 258, bursts, kSignalYellow, 1, 1);
      drawTechText(12, 276, "SELECT: RESET COUNTERS", kDim, 1, 1);
      break;
    }

    case Ghz24ToolId::QuietChannels: {
      drawTechText(12, 63, "BEST LOW-OCCUPANCY NRF CHANNELS", kLabel, 1, 1);
      const uint8_t bestChannel = ghz24Snapshot_.quietChannels[0];
      display_.drawRoundRect(10, 77, 220, 40, 4, kSignalGreen);
      drawTechText(18, 85, "BEST CURRENT CHANNEL", kSignalGreen, 1, 1);
      char best[48];
      std::snprintf(best, sizeof(best), "CH %03u // %04u MHZ // %u%% BUSY",
                    static_cast<unsigned>(bestChannel),
                    static_cast<unsigned>(2400U + bestChannel),
                    static_cast<unsigned>(ghz24Snapshot_.spectrum[bestChannel]));
      drawTechText(18, 101, best, kWhite, 1, 0);

      for (uint8_t index = 0; index < kGhz24QuietChannelCount; ++index) {
        const uint8_t channel = ghz24Snapshot_.quietChannels[index];
        const uint8_t occupied = std::min<uint8_t>(100U, ghz24Snapshot_.spectrum[channel]);
        const uint8_t clean = static_cast<uint8_t>(100U - occupied);
        const int16_t y = static_cast<int16_t>(124 + index * 27);
        display_.drawRoundRect(10, y, 220, 23, 3,
                               index == 0U ? kSignalGreen : kBorder);
        char rank[4];
        std::snprintf(rank, sizeof(rank), "%u", static_cast<unsigned>(index + 1U));
        drawTechText(17, y + 7, rank, kSignalGreen, 1, 1);
        char channelText[20];
        std::snprintf(channelText, sizeof(channelText), "CH %03u", static_cast<unsigned>(channel));
        drawTechText(34, y + 7, channelText, index == 0U ? kWhite : kLabel, 1, 1);
        char mhz[12];
        std::snprintf(mhz, sizeof(mhz), "%04u", static_cast<unsigned>(2400U + channel));
        drawTechText(83, y + 7, mhz, kDim, 1, 0);
        const int16_t barX = 119;
        const int16_t barY = y + 7;
        const int16_t barWidth = 82;
        display_.drawRect(barX, barY, barWidth, 8, kStatusLine);
        const int16_t fill = static_cast<int16_t>((barWidth - 2) * clean / 100U);
        if (fill > 0) display_.fillRect(barX + 1, barY + 1, fill, 6, kSignalGreen);
        char busy[8];
        std::snprintf(busy, sizeof(busy), "%u%%", static_cast<unsigned>(occupied));
        drawTechText(205, y + 7, busy, kDim, 1, 0);
      }
      drawTechText(12, 268, "LONGER GREEN BAR = CLEANER CHANNEL", kDim, 1, 0);
      break;
    }

  }

  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  if (ghz24Snapshot_.pageCount > 1U) {
    drawTechText(88, 298, "L/R: PAGE", kSoft, 1, 1);
  }
  drawTechText(171, 298, "SEL: RESET", kSoft, 1, 0);
  endAtomicRender();
}

void MainMenu::drawModuleSettingsScreen(Screen moduleScreen) {
  beginAtomicRender();
  const char* title="MODULE";
  if(moduleScreen==Screen::BluetoothSettings)title="BLUETOOTH";
  else if(moduleScreen==Screen::SubGhzSettings)title="SUB-GHZ";
  else if(moduleScreen==Screen::Ghz24Settings)title="2.4GHZ";
  else if(moduleScreen==Screen::GpsSettings)title="GPS";
  drawCompactPageChrome(title);
  if(moduleScreen==Screen::BluetoothSettings){
    drawInfoRowColored(58,"STATE","READY / IDLE",kSignalGreen);
    drawInfoRowColored(96,"STACK","NIMBLE",kSignalGreen);
    drawInfoRowColored(134,"STARTUP","ON DEMAND",kSignalYellow);
    drawInfoRow(172,"DEVICE NAME","SKULLBREAKER");
  }
  else if(moduleScreen==Screen::SubGhzSettings){
    refreshSubGhzSnapshot(SubGhzCommand::Snapshot);
    drawInfoRowColored(58,"CC1101-A",
                       subGhzSnapshot_.radio1Present?"READY":"NOT FOUND",
                       subGhzSnapshot_.radio1Present?kSignalGreen:kSignalRed);
    drawInfoRowColored(96,"CC1101-B",
                       subGhzSnapshot_.radio2Present?"READY":"NOT FOUND",
                       subGhzSnapshot_.radio2Present?kSignalGreen:kSignalRed);
    drawInfoRow(134,"DEFAULT","433.920 MHZ");
    drawInfoRowColored(172,"INTERFACE","DUAL SPI / POLLED",
                       subGhzSnapshot_.radio1Present ||
                               subGhzSnapshot_.radio2Present
                           ? kSignalGreen : kSignalYellow);
  }
  else if(moduleScreen==Screen::Ghz24Settings){
    refreshGhz24Snapshot(Ghz24Command::Snapshot);
    drawInfoRowColored(58,"NRF-A",ghz24Snapshot_.radio1Present?"READY":"NOT FOUND",
                       ghz24Snapshot_.radio1Present?kSignalGreen:kSignalRed);
    drawInfoRowColored(96,"NRF-B",ghz24Snapshot_.radio2Present?"READY":"NOT FOUND",
                       ghz24Snapshot_.radio2Present?kSignalGreen:kSignalRed);
    drawInfoRow(134,"CHIPSET","E01 / NRF24L01+");
    drawInfoRowColored(172,"INTERFACE",
                       (ghz24Snapshot_.radio1Present||ghz24Snapshot_.radio2Present)?"SPI READY":"CHECK WIRING",
                       (ghz24Snapshot_.radio1Present||ghz24Snapshot_.radio2Present)?kSignalGreen:kSignalRed);
  }
  else if(moduleScreen==Screen::GpsSettings){drawGpsSettingsScreen();endAtomicRender();return;}
  drawTechText(16,268,"BOOT BUTTON: PREVIOUS SCREEN",kDim,1,1);
  endAtomicRender();
}

void MainMenu::drawToolsRow(uint8_t index, bool selected) {
  if (index >= kToolCount) return;
  constexpr int16_t kTop = 72;
  constexpr int16_t kRowHeight = 43;
  constexpr int16_t kStep = 47;
  const int16_t y = static_cast<int16_t>(kTop + index * kStep);
  display_.fillRect(10, y, 220, kRowHeight, selected ? kPanelSelected : kBlack);
  display_.drawRoundRect(10, y, 220, kRowHeight, 4,
                         selected ? kBorderSelected : kBorder);
  display_.fillRect(16, y + 9, 2, 25, selected ? kWhite : kDim);

  char number[4];
  std::snprintf(number, sizeof(number), "%02u", static_cast<unsigned>(index + 1U));
  drawTechText(26, y + 7, number, selected ? kWhite : kDim, 1, 1);
  drawTechText(50, y + 7, kToolLabels[index], selected ? kWhite : kLabel, 1, 1);
  drawFittedTechText(26, y + 24, 180, kToolSubLabels[index],
                     selected ? kSoft : kDim, 1, 1);
  drawTechText(214, y + 16, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawToolsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("TOOLS");
  drawTechText(12, 49, "SYSTEM UTILITIES // MODULAR", kSoft, 1, 1);
  display_.drawFastHLine(10, 64, 220, kStatusLine);
  for (uint8_t index = 0; index < kToolCount; ++index) {
    drawToolsRow(index, index == toolsSelected_);
  }
  display_.drawFastHLine(10, 264, 220, kStatusLine);
  drawTechText(12, 276, "SELECT: OPEN", kDim, 1, 1);
  presentRegion(0, 42, 240, 278);
  endAtomicRender();
}

// ---- Rubber Ducky UI ----
void MainMenu::drawRubberDuckyHomeRow(uint8_t index, bool selected) {
  if (index >= kRubberDuckyHomeItemCount) return;

  constexpr int16_t kTop = 84;
  constexpr int16_t kStep = 60;
  constexpr int16_t kHeight = 50;
  const int16_t y = static_cast<int16_t>(kTop + index * kStep);
  const uint16_t edge = selected ? kWhite : kBorder;

  display_.fillRect(10, y, 220, kHeight, kBlack);
  display_.drawRect(10, y, 220, kHeight, edge);
  display_.fillRect(14, y + 7, 3, kHeight - 14, selected ? kWhite : kDim);

  if (index == 0U) {
    drawBluetoothIcon(34, y + 25, selected ? kWhite : kLabel, false, 0);
  } else {
    const uint16_t icon = selected ? kWhite : kLabel;
    display_.drawFastVLine(34, y + 14, 21, icon);
    display_.drawLine(34, y + 14, 29, y + 19, icon);
    display_.drawLine(34, y + 14, 39, y + 19, icon);
    display_.fillTriangle(31, y + 13, 37, y + 13, 34, y + 9, icon);
    display_.drawLine(34, y + 26, 27, y + 26, icon);
    display_.fillCircle(25, y + 26, 2, icon);
    display_.drawLine(34, y + 33, 41, y + 33, icon);
    display_.fillRect(41, y + 31, 4, 4, icon);
    display_.fillCircle(34, y + 38, 2, icon);
  }

  drawTechText(54, y + 10, kRubberDuckyHomeLabels[index],
               selected ? kWhite : kLabel, 1, 1);
  drawTechText(54, y + 29,
               index == 0U ? "WIRELESS HID" : "WIRED HID",
               selected ? kSoft : kDim, 1, 1);
  drawTechText(214, y + 19, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawRubberDuckyHomeScreen() {
  beginAtomicRender();
  drawCompactPageChrome("RUBBER DUCKY");

  drawTechText(12, 50, "SELECT HID MODE", kSoft, 1, 1);
  display_.drawFastHLine(10, 68, 220, kStatusLine);

  for (uint8_t i = 0; i < kRubberDuckyHomeItemCount; ++i) {
    drawRubberDuckyHomeRow(i, i == rubberDuckyHomeSelected_);
  }

  display_.drawFastHLine(10, 211, 220, kStatusLine);
  drawTechText(14, 221, "PAYLOADS", kDim, 1, 1);
  drawTechText(14, 240, "MICROSD // .DUCK .TXT .DS", kLabel, 1, 1);
  drawTechText(14, 258, "DIR: /TOOLS/RUBBERDUCKY", kSoft, 1, 1);

  display_.drawFastHLine(10, 292, 220, kStatusLine);
  drawTechText(12, 298, "UP/DOWN: MODE", kLabel, 1, 1);
  const char* right = "SELECT: OPEN";
  drawTechText(228 - measureTechText(right, 1, 1), 298, right, kDim, 1, 1);
  presentRegion(0, 42, 240, 278);
  lastRubberDuckyDrawVersion_ = rubberDuckySnapshot.stateVersion;
  endAtomicRender();
}

void MainMenu::refreshRubberDuckyPayloads(bool preserveSelection) {
  if (fileManagerProvider_ == nullptr) {
    fileManager_ = FileManagerSnapshot{};
    rubberDuckyPayloadsSelected_ = 0;
    rubberDuckyPayloadsScroll_ = 0;
    std::snprintf(fileManager_.message, sizeof(fileManager_.message), "%s", "FILEMANAGER OFFLINE");
    return;
  }

  static FileManagerSnapshot snapshot;
  std::memset(&snapshot, 0, sizeof(snapshot));
  const bool ok = fileManagerProvider_(FileManagerCommand::ListDirectory,
                                       storage_paths::kRubberDuckyPayloads,
                                       nullptr, snapshot);
  fileManager_ = snapshot;
  if (!ok) {
    rubberDuckyPayloadsSelected_ = 0;
    rubberDuckyPayloadsScroll_ = 0;
    return;
  }

  const uint8_t payloadCount = rubberDuckyPayloadCount(fileManager_);
  if (payloadCount == 0U) {
    rubberDuckyPayloadsSelected_ = 0;
    rubberDuckyPayloadsScroll_ = 0;
    return;
  }

  const bool currentSelectionValid = preserveSelection &&
      rubberDuckyPayloadsSelected_ < fileManager_.entryCount &&
      rubberDuckyEntryIsPayload(fileManager_.entries[rubberDuckyPayloadsSelected_]);

  if (!currentSelectionValid) {
    for (uint8_t index = 0; index < fileManager_.entryCount; ++index) {
      if (rubberDuckyEntryIsPayload(fileManager_.entries[index])) {
        rubberDuckyPayloadsSelected_ = index;
        break;
      }
    }
    rubberDuckyPayloadsScroll_ = 0;
    return;
  }

  const int16_t ordinal = rubberDuckyPayloadOrdinal(fileManager_, rubberDuckyPayloadsSelected_);
  const uint8_t maximumScroll = payloadCount > kRubberDuckyPayloadVisibleRows
      ? static_cast<uint8_t>(payloadCount - kRubberDuckyPayloadVisibleRows)
      : 0U;
  if (rubberDuckyPayloadsScroll_ > maximumScroll) {
    rubberDuckyPayloadsScroll_ = maximumScroll;
  }
  if (ordinal >= 0 && ordinal < rubberDuckyPayloadsScroll_) {
    rubberDuckyPayloadsScroll_ = static_cast<uint8_t>(ordinal);
  } else if (ordinal >= 0 && ordinal >=
             static_cast<int16_t>(rubberDuckyPayloadsScroll_ + kRubberDuckyPayloadVisibleRows)) {
    rubberDuckyPayloadsScroll_ = static_cast<uint8_t>(
        ordinal - kRubberDuckyPayloadVisibleRows + 1);
  }
}

void MainMenu::drawRubberDuckyPayloadsRow(uint8_t visibleRow, uint8_t itemIndex, bool selected) {
  if (itemIndex >= fileManager_.entryCount) return;
  const FileManagerEntry& entry = fileManager_.entries[itemIndex];
  const int16_t y = static_cast<int16_t>(82 + visibleRow * 34);

  display_.fillRect(8, y, 225, 32, kBlack);
  if (selected) {
    display_.drawRect(10, y + 1, 220, 30, kWhite);
    display_.fillRect(13, y + 7, 3, 18, kWhite);
  } else {
    display_.drawFastHLine(15, y + 31, 211, kStatusLine);
  }

  drawFileDocumentIcon(19, y + 8, entry.name, selected);

  char shownName[22] = {0};
  const size_t nameLength = std::strlen(entry.name);
  if (nameLength <= 17U) {
    std::snprintf(shownName, sizeof(shownName), "%.17s", entry.name);
  } else {
    std::snprintf(shownName, sizeof(shownName), "%.14s...", entry.name);
  }
  drawTechText(43, y + 11, shownName, selected ? kWhite : kLabel, 1, 1);

  char sizeText[12] = {0};
  unsigned long long displaySize = static_cast<unsigned long long>(entry.sizeBytes);
  char sizeUnit = 'B';
  if (entry.sizeBytes >= (1024ULL * 1024ULL)) {
    displaySize = static_cast<unsigned long long>(entry.sizeBytes / (1024ULL * 1024ULL));
    sizeUnit = 'M';
  } else if (entry.sizeBytes >= 1024ULL) {
    displaySize = static_cast<unsigned long long>(entry.sizeBytes / 1024ULL);
    sizeUnit = 'K';
  }
  std::snprintf(sizeText, sizeof(sizeText), "%llu%c", displaySize, sizeUnit);
  drawTechText(225 - measureTechText(sizeText, 1, 1), y + 11, sizeText,
               selected ? kSoft : kDim, 1, 1);
}

void MainMenu::drawRubberDuckyPayloadsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("RUBBER DUCKY");

  const bool payloadStorageMounted = sdMounted_ || fileManager_.sdMounted;
  const uint8_t payloadCount = rubberDuckyPayloadCount(fileManager_);
  const char* mode = rubberDuckySnapshot.isUsbHid ? "USB HID" : "BLE HID";

  drawTechText(12, 50, "PAYLOADS", kSoft, 1, 1);
  char modeText[28] = {0};
  std::snprintf(modeText, sizeof(modeText), "%s // %s", mode,
                rubberDuckySnapshot.isConnected ? "CONNECTED" : "NO HOST");
  drawTechText(228 - measureTechText(modeText, 1, 1), 50, modeText,
               rubberDuckySnapshot.hidInitialized ? kWhite : kDim, 1, 1);
  display_.drawFastHLine(10, 68, 220, kStatusLine);

  if (!payloadStorageMounted) {
    drawFileDocumentIcon(111, 101, "payload.duck", false);
    drawCenteredTechText(120, 137, "STORAGE OFFLINE", kWhite, 1, 1);
    drawCenteredTechText(120, 162, "INSERT MICROSD CARD", kSoft, 1, 1);
    display_.drawFastHLine(36, 190, 168, kStatusLine);
    drawCenteredTechText(120, 207, "PAYLOAD FOLDER UNAVAILABLE", kDim, 1, 1);
  } else if (payloadCount == 0U) {
    drawFileDocumentIcon(111, 101, "payload.duck", false);
    drawCenteredTechText(120, 137, "NO PAYLOADS", kWhite, 2, 2);
    drawCenteredTechText(120, 175, "ADD .DUCK / .TXT / .DS", kSoft, 1, 1);
    display_.drawFastHLine(36, 199, 168, kStatusLine);
    drawCenteredTechText(120, 216, "TO THE PAYLOADS FOLDER", kDim, 1, 1);
  } else {
    char summary[20] = {0};
    std::snprintf(summary, sizeof(summary), "%u FILE%s",
                  static_cast<unsigned>(payloadCount), payloadCount == 1U ? "" : "S");
    drawTechText(14, 72, summary, kDim, 1, 1);

    uint8_t shown = 0;
    uint8_t visibleOrdinal = 0;
    for (uint8_t raw = 0;
         raw < fileManager_.entryCount && shown < kRubberDuckyPayloadVisibleRows;
         ++raw) {
      if (!rubberDuckyEntryIsPayload(fileManager_.entries[raw])) continue;
      if (visibleOrdinal >= rubberDuckyPayloadsScroll_) {
        drawRubberDuckyPayloadsRow(shown, raw, raw == rubberDuckyPayloadsSelected_);
        ++shown;
      }
      ++visibleOrdinal;
    }

    if (payloadCount > kRubberDuckyPayloadVisibleRows) {
      constexpr int16_t trackY = 83;
      constexpr int16_t trackH = 202;
      display_.drawFastVLine(235, trackY, trackH, kStatusLine);
      const int16_t thumbH = std::max<int16_t>(18,
          static_cast<int16_t>(trackH * kRubberDuckyPayloadVisibleRows / payloadCount));
      const uint8_t maxScroll = static_cast<uint8_t>(
          payloadCount - kRubberDuckyPayloadVisibleRows);
      const int16_t thumbY = static_cast<int16_t>(trackY +
          (maxScroll == 0U ? 0 :
           (trackH - thumbH) * rubberDuckyPayloadsScroll_ / maxScroll));
      display_.fillRect(233, thumbY, 5, thumbH, kSoft);
    }
  }

  display_.drawFastHLine(10, 292, 220, kStatusLine);
  drawTechText(12, 298, payloadCount > 0U ? "UP/DOWN: SELECT" : "BOOT: BACK",
               payloadCount > 0U ? kLabel : kDim, 1, 1);
  const char* right = payloadCount > 0U ? "SELECT: OPEN" : mode;
  drawTechText(228 - measureTechText(right, 1, 1), 298, right, kDim, 1, 1);
  presentRegion(0, 42, 240, 278);
  lastRubberDuckyDrawVersion_ = rubberDuckySnapshot.stateVersion;
  endAtomicRender();
}

void MainMenu::drawRubberDuckyExecuteScreen() {
  beginAtomicRender();
  drawCompactPageChrome("RUBBER DUCKY");

  const char* mode = rubberDuckySnapshot.isUsbHid ? "USB HID" : "BLE HID";
  const char* connection = rubberDuckySnapshot.isConnected
      ? "CONNECTED" : "DISCONNECTED";
  const uint16_t connectionColor = rubberDuckySnapshot.isConnected
      ? kSignalGreen : kSoft;

  drawTechText(12, 50, "EXECUTE", kSoft, 1, 1);
  display_.drawFastHLine(10, 68, 220, kStatusLine);

  drawTechText(14, 80, "MODE", kDim, 1, 1);
  drawTechText(228 - measureTechText(mode, 1, 1), 80, mode, kWhite, 1, 1);
  drawTechText(14, 99, "HOST", kDim, 1, 1);
  display_.fillCircle(77, 103, 2, connectionColor);
  drawTechText(84, 99, connection, connectionColor, 1, 1);
  const char* os = rubberDuckySnapshot.osType[0] != '\0'
      ? rubberDuckySnapshot.osType : "UNKNOWN";
  drawTechText(228 - measureTechText(os, 1, 1), 99, os, kDim, 1, 1);

  display_.drawFastHLine(10, 122, 220, kStatusLine);
  drawTechText(14, 133, "PAYLOAD", kDim, 1, 1);
  drawFileDocumentIcon(17, 153,
      rubberDuckySnapshot.currentPayloadName[0] != '\0'
          ? rubberDuckySnapshot.currentPayloadName : "payload.duck", true);

  const char* name = rubberDuckySnapshot.currentPayloadName[0] != '\0'
      ? rubberDuckySnapshot.currentPayloadName
      : (fileManager_.entryCount > 0 &&
         rubberDuckyPayloadsSelected_ < fileManager_.entryCount
             ? fileManager_.entries[rubberDuckyPayloadsSelected_].name
             : "NO PAYLOAD");
  char shownName[24] = {0};
  const size_t nameLength = std::strlen(name);
  if (nameLength <= 20U) {
    std::snprintf(shownName, sizeof(shownName), "%.20s", name);
  } else {
    std::snprintf(shownName, sizeof(shownName), "%.17s...", name);
  }
  drawTechText(43, 151, shownName, kWhite, 1, 1);
  drawTechText(43, 170,
      rubberDuckySnapshot.payloadLoaded ? "READY" : "NOT LOADED",
      rubberDuckySnapshot.payloadLoaded ? kSoft : kDim, 1, 1);

  display_.drawFastHLine(10, 195, 220, kStatusLine);
  drawTechText(14, 207, "PROGRESS", kDim, 1, 1);
  const uint8_t progress = std::min<uint8_t>(100U,
      rubberDuckySnapshot.executionProgressPercent);
  char pct[8] = {0};
  std::snprintf(pct, sizeof(pct), "%u%%", static_cast<unsigned>(progress));
  drawTechText(228 - measureTechText(pct, 1, 1), 207, pct, kWhite, 1, 1);

  constexpr int16_t barX = 14;
  constexpr int16_t barY = 229;
  constexpr int16_t barW = 212;
  constexpr int16_t barH = 12;
  display_.drawRect(barX, barY, barW, barH, kBorder);
  const int16_t fillW = static_cast<int16_t>((progress * (barW - 4)) / 100U);
  if (fillW > 0) {
    display_.fillRect(barX + 2, barY + 2, fillW, barH - 4, kSignalGreen);
  }

  const char* status = rubberDuckySnapshot.statusMessage[0] != '\0'
      ? rubberDuckySnapshot.statusMessage
      : (rubberDuckySnapshot.payloadLoaded ? "WAITING FOR RUN" : "SELECT A PAYLOAD");
  char shownStatus[29] = {0};
  std::snprintf(shownStatus, sizeof(shownStatus), "%.26s", status);
  drawTechText(14, 253, shownStatus,
               rubberDuckySnapshot.isConnected ? kSoft : kDim, 1, 1);

  display_.drawFastHLine(10, 292, 220, kStatusLine);
  drawTechText(12, 298, "SELECT: RUN", kLabel, 1, 1);
  const char* right = "BOOT: BACK";
  drawTechText(228 - measureTechText(right, 1, 1), 298, right, kDim, 1, 1);
  presentRegion(0, 42, 240, 278);
  lastRubberDuckyDrawVersion_ = rubberDuckySnapshot.stateVersion;
  endAtomicRender();
}

void MainMenu::refreshFindMyLabSnapshot(FindMyLabCommand command) {
  if (findMyLabProvider_ == nullptr) {
    findMyLabSnapshot_ = FindMyLabSnapshot{};
    std::snprintf(findMyLabSnapshot_.status, sizeof(findMyLabSnapshot_.status), "%s",
                  "PROVIDER OFFLINE");
    return;
  }
  findMyLabProvider_(command, findMyLabSnapshot_);
}

void MainMenu::drawFindMyLabRow(uint8_t index, bool selected) {
  if (index >= kFindMyLabActionCount) return;
  constexpr int16_t kTop = 82;
  constexpr int16_t kStep = 36;
  const int16_t y = static_cast<int16_t>(kTop + index * kStep);
  display_.fillRect(10, y, 220, 32, selected ? kPanelSelected : kBlack);
  display_.drawRoundRect(10, y, 220, 32, 3,
                         selected ? kBorderSelected : kBorder);
  display_.fillRect(16, y + 7, 2, 18, selected ? kWhite : kDim);
  drawTechText(25, y + 10, kFindMyLabActionLabels[index],
               selected ? kWhite : kLabel, 1, 1);

  char value[54] = {0};
  switch (index) {
    case 0:
      std::snprintf(value, sizeof(value), "%.18s",
                    findMyLabSnapshot_.profileLoaded
                        ? findMyLabSnapshot_.profileName : "NO ACCESSORY KEY");
      break;
    case 1:
      std::snprintf(value, sizeof(value), "%s",
                    findMyLabSnapshot_.suspendedForRadio ? "PAUSED"
                    : findMyLabSnapshot_.backgroundMode ? "ACTIVE / BG"
                    : findMyLabSnapshot_.running ? "ACTIVE" : "OFF");
      break;
    case 2:
      std::snprintf(value, sizeof(value), "%u-%u MS",
                    static_cast<unsigned>(findMyLabSnapshot_.intervalMs),
                    static_cast<unsigned>(findMyLabSnapshot_.intervalMaxMs));
      break;
    case 3:
      std::snprintf(value, sizeof(value), "%+d DBM",
                    static_cast<int>(findMyLabSnapshot_.txPowerDbm));
      break;
    case 4:
      if (!findMyLabSnapshot_.sdMounted) {
        std::snprintf(value, sizeof(value), "%s", "SD OFFLINE");
      } else {
        std::snprintf(value, sizeof(value), "%u FILE%s",
                      static_cast<unsigned>(findMyLabSnapshot_.profileCount),
                      findMyLabSnapshot_.profileCount == 1 ? "" : "S");
      }
      break;
    default:
      break;
  }
  uint16_t valueColor = selected ? kWhite : kSoft;
  if (!selected) {
    if (index == 0U) valueColor = findMyLabSnapshot_.profileLoaded ? kSignalGreen : kSignalRed;
    else if (index == 1U) {
      valueColor = findMyLabSnapshot_.suspendedForRadio ? kSignalYellow :
          (findMyLabSnapshot_.running ? kSignalGreen : kSoft);
    } else if (index == 4U) {
      valueColor = !findMyLabSnapshot_.sdMounted ? kSignalRed :
          (findMyLabSnapshot_.profileCount > 0U ? kSignalGreen : kSignalYellow);
    }
  }
  const int16_t width = measureTechText(value, 1, 1);
  drawTechText(static_cast<int16_t>(220 - width), y + 10, value,
               valueColor, 1, 1);
}

void MainMenu::drawFindMyLabBody() {
  // Clear only the body beneath the fixed page chrome.
  display_.fillRect(0, 42, 240, 278, kBlack);
  drawTechText(12, 47, "OPENHAYSTACK // OWNER ACCESSORY", kSoft, 1, 1);
  display_.drawFastHLine(10, 67, 220, kStatusLine);

  for (uint8_t index = 0; index < kFindMyLabActionCount; ++index) {
    drawFindMyLabRow(index, index == findMyLabSelected_);
  }

  display_.drawFastHLine(10, 266, 220, kStatusLine);
  drawTechText(12, 270, "STATUS", kDim, 1, 1);
  const uint16_t findMyStatusColor = !findMyLabSnapshot_.sdMounted ||
          !findMyLabSnapshot_.profileLoaded
      ? kSignalRed
      : (findMyLabSnapshot_.suspendedForRadio
          ? kSignalYellow
          : (findMyLabSnapshot_.running ? kSignalGreen : kSoft));
  drawFittedTechText(63, 270, 165, findMyLabSnapshot_.status,
                     findMyStatusColor, 1, 1);

  char identity[54] = {0};
  std::snprintf(identity, sizeof(identity), "ID %s // EST %lu",
                findMyLabSnapshot_.profileId,
                static_cast<unsigned long>(findMyLabSnapshot_.estimatedBroadcasts));
  drawFittedTechText(12, 282, 216, identity, kDim, 1, 1);
  drawFooterHints("BOOT: BACK",
                  findMyLabSnapshot_.running ? "SELECT: STOP" : "SELECT: START");
  presentRegion(0, 42, 240, 278);
}

void MainMenu::drawFindMyLabScreen() {
  beginAtomicRender();
  drawCompactPageChrome("FIND MY");
  drawFindMyLabBody();
  endAtomicRender();
}

void MainMenu::changeFindMyLabSetting(int8_t direction, bool activate) {
  if (findMyLabProvider_ == nullptr) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    return;
  }

  FindMyLabCommand command = FindMyLabCommand::Snapshot;
  bool execute = true;
  switch (findMyLabSelected_) {
    case 0:
      if (direction < 0) command = FindMyLabCommand::PreviousProfile;
      else if (direction > 0 || activate) command = FindMyLabCommand::NextProfile;
      else execute = false;
      break;
    case 1:
      if (activate || direction != 0) command = FindMyLabCommand::ToggleBeacon;
      else execute = false;
      break;
    case 2:
      if (direction < 0) command = FindMyLabCommand::DecreaseInterval;
      else if (direction > 0 || activate) command = FindMyLabCommand::IncreaseInterval;
      else execute = false;
      break;
    case 3:
      if (direction < 0) command = FindMyLabCommand::DecreasePower;
      else if (direction > 0 || activate) command = FindMyLabCommand::IncreasePower;
      else execute = false;
      break;
    case 4:
      if (activate) command = FindMyLabCommand::ReloadProfiles;
      else execute = false;
      break;
    default:
      execute = false;
      break;
  }

  if (!execute) return;
  const bool ok = findMyLabProvider_(command, findMyLabSnapshot_);
  if (!ok && command != FindMyLabCommand::Stop &&
      command != FindMyLabCommand::Shutdown) {
    playSoundEvent(SoundEvent::Error, errorChime_);
  } else if (ok) {
    if (command == FindMyLabCommand::ToggleBeacon && findMyLabSnapshot_.running) {
      triggerStatusLedEvent(StatusLedEvent::Success);
    } else if (command == FindMyLabCommand::ReloadProfiles) {
      triggerStatusLedEvent(findMyLabSnapshot_.profileLoaded
          ? StatusLedEvent::Success : StatusLedEvent::Error);
    } else {
      triggerStatusLedEvent(StatusLedEvent::Action);
    }
  }
  updateLedForCurrentScreen();
  lastFindMyLabDrawVersion_ = findMyLabSnapshot_.stateVersion;
  drawFindMyLabBody();
}

void MainMenu::openPlaceholderApp(const char* title,
                                  const char* category,
                                  Screen returnScreen) {
  std::snprintf(placeholderTitle_, sizeof(placeholderTitle_), "%s",
                title != nullptr ? title : "FEATURE");
  std::snprintf(placeholderCategory_, sizeof(placeholderCategory_), "%s",
                category != nullptr ? category : "APP");
  placeholderReturnScreen_ = returnScreen;
  transitionTo(Screen::AppPlaceholder, true);
  Serial.printf("[DEV MODE] %s // category=%s // implementation pending\n",
                placeholderTitle_, placeholderCategory_);
}

void MainMenu::drawAppPlaceholderScreen() {
  beginAtomicRender();
  drawCompactPageChrome(placeholderCategory_);
  display_.drawFastHLine(18, 83, 204, kStatusLine);
  drawCenteredTechText(120, 102, placeholderTitle_, kWhite, 1, 1);

  display_.drawRoundRect(22, 134, 196, 92, 5, kBorder);
  display_.fillCircle(120, 163, 15, kPanelSelected);
  display_.drawCircle(120, 163, 15, kBorderSelected);
  drawCenteredTechText(120, 157, "D", kWhite, 2, 1);
  drawCenteredTechText(120, 190, "IN DEVELOPMENT", kLabel, 1, 1);
  drawCenteredTechText(120, 207, "IMPLEMENTATION PENDING", kSoft, 1, 1);

  drawCenteredTechText(120, 245, "FEATURE SLOT RESERVED", kDim, 1, 1);
  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  endAtomicRender();
}

const char* MainMenu::gpsConstellationLabel(
    GpsConstellation constellation) const {
  switch (constellation) {
    case GpsConstellation::Gps: return "GPS";
    case GpsConstellation::Glonass: return "GLO";
    case GpsConstellation::Beidou: return "BDS";
    case GpsConstellation::Galileo: return "GAL";
    case GpsConstellation::Qzss: return "QZS";
    case GpsConstellation::Sbas: return "SBA";
    default: return "UNK";
  }
}

void MainMenu::refreshGpsSuiteSnapshot(GpsSuiteCommand command) {
  if (gpsSuiteProvider_ == nullptr) {
    gpsSuite_ = GpsSuiteSnapshot{};
    std::snprintf(gpsSuite_.status, sizeof(gpsSuite_.status), "%s",
                  "GPS SUITE PROVIDER OFFLINE");
    return;
  }
  gpsSuiteProvider_(command, gpsSuite_);
}

void MainMenu::toggleGpsTrackLogger() {
  triggerStatusLedEvent(StatusLedEvent::Error);
  playSoundEvent(SoundEvent::Error, errorChime_);
}

void MainMenu::toggleGpsWardrive() {
  const GpsSuiteCommand command = (gpsSuite_.armed || gpsSuite_.running)
      ? GpsSuiteCommand::StopWardrive
      : GpsSuiteCommand::StartWardrive;
  const bool ok = gpsSuiteProvider_ != nullptr &&
      gpsSuiteProvider_(command, gpsSuite_);
  triggerStatusLedEvent(ok ? StatusLedEvent::Success : StatusLedEvent::Error);
  playSoundEvent(ok ? SoundEvent::Selection : SoundEvent::Error,
                 ok ? selectionChime_ : errorChime_);
}

void MainMenu::toggleGpsWardrive(bool wifiMode) {
  if (!gpsSuite_.armed && !gpsSuite_.running && gpsSuiteProvider_ != nullptr) {
    const GpsWardriveMode target = wifiMode
        ? GpsWardriveMode::WifiOnly : GpsWardriveMode::BleOnly;
    while (gpsSuite_.wardriveMode != target) {
      gpsSuiteProvider_(GpsSuiteCommand::NextWardriveMode, gpsSuite_);
    }
  }
  toggleGpsWardrive();
}

void MainMenu::changeGpsWardriveSetting(int8_t direction) {
  if (gpsSuite_.armed || gpsSuite_.running || gpsSuiteProvider_ == nullptr) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    return;
  }

  bool changed = false;
  if (gpsWardriveSelected_ == 0U) {
    changed = gpsSuiteProvider_(
        direction < 0 ? GpsSuiteCommand::PreviousWardriveMode
                      : GpsSuiteCommand::NextWardriveMode,
        gpsSuite_);
  } else if (gpsWardriveSelected_ == 1U) {
    changed = gpsSuiteProvider_(GpsSuiteCommand::ToggleFilePolicy, gpsSuite_);
  }
  if (changed) {
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    drawGpsWardriveMenuScreen();
  }
}

void MainMenu::drawGpsHomeRow(uint8_t index, bool selected) {
  if (index >= kGpsHomeItemCount) return;
  constexpr int16_t kTop = 62;
  constexpr int16_t kStep = 72;
  constexpr int16_t kHeight = 62;
  const int16_t y = static_cast<int16_t>(kTop + index * kStep);

  display_.fillRect(10, y, 220, kHeight, selected ? kPanelSelected : kBlack);
  display_.drawRoundRect(10, y, 220, kHeight, 5,
                         selected ? kBorderSelected : kBorder);
  display_.fillRect(15, y + 9, 3, 44, selected ? kWhite : kDim);

  char number[4] = {0};
  std::snprintf(number, sizeof(number), "%02u",
                static_cast<unsigned>(index + 1U));
  drawTechText(25, y + 13, number, selected ? kWhite : kDim, 1, 1);
  drawTechText(51, y + 12, kGpsHomeLabels[index],
               selected ? kWhite : kLabel, 1, 1);
  drawTechText(25, y + 38, kGpsHomeSubLabels[index],
               selected ? kSoft : kDim, 1, 0);
  drawTechText(215, y + 24, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawGpsHomeScreen() {
  beginAtomicRender();
  drawCompactPageChrome("GPS SUITE");
  display_.fillRect(0, 42, 240, 278, kBlack);
  drawCenteredTechText(120, 46, "AT6558 // POSITION + WARDRIVE",
                       kSoft, 1, 0);
  for (uint8_t index = 0; index < kGpsHomeItemCount; ++index) {
    drawGpsHomeRow(index, index == gpsHomeSelected_);
  }
  drawTechText(12, 297, gpsLive_.streamActive
      ? "NMEA ACTIVE   SELECT: OPEN"
      : "WAITING NMEA   SELECT: OPEN",
      gpsLive_.streamActive ? kSignalGreen : kSignalYellow, 1, 0);
  presentRegion(0, 42, 240, 278);
  endAtomicRender();
}

void MainMenu::formatTimeZone(char* out, size_t outSize) const {
  if (out == nullptr || outSize == 0U) return;
  if (timeZoneMinutes_ == 0) {
    std::snprintf(out, outSize, "UTC");
    return;
  }
  const int minutes = timeZoneMinutes_;
  const char sign = minutes < 0 ? '-' : '+';
  const int absolute = minutes < 0 ? -minutes : minutes;
  const int hours = absolute / 60;
  const int remain = absolute % 60;
  if (remain == 0) {
    std::snprintf(out, outSize, "UTC%c%d", sign, hours);
  } else {
    std::snprintf(out, outSize, "UTC%c%d:%02d", sign, hours, remain);
  }
}

void MainMenu::changeGpsSetting(int8_t direction, bool activate) {
  if (gpsSettingsSelected_ == kGpsDiagnosticsIndex) {
    if (activate) {
      playSoundEvent(SoundEvent::Selection, selectionChime_);
      transitionTo(Screen::GpsDiagnostics, true);
    }
    return;
  }
  if (gpsSettingsSelected_ == kGpsSyncNowIndex) {
    if (!activate) return;
    if (syncStatusClock()) {
      playSoundEvent(SoundEvent::Selection, selectionChime_);
    } else {
      playSoundEvent(SoundEvent::Error, errorChime_);
      triggerStatusLedEvent(StatusLedEvent::Error);
    }
    return;
  }
  if (gpsSettingsSelected_ == kGpsSetTimeIndex) {
    if (gpsClockSync_) {
      playSoundEvent(SoundEvent::Error, errorChime_);
      triggerStatusLedEvent(StatusLedEvent::Error);
      return;
    }
    if (activate) {
      const uint8_t fieldCount = militaryTime_ ? 2U : 3U;
      manualTimeField_ = static_cast<uint8_t>((manualTimeField_ + 1U) % fieldCount);
      drawGpsSettingsScreen();
      playSoundEvent(SoundEvent::Selection, selectionChime_);
      return;
    }
    if (direction == 0) direction = 1;
    uint8_t hour = 0;
    uint8_t minute = 0;
    if (!localStatusClock(hour, minute)) {
      hour = 0;
      minute = 0;
    }
    if (manualTimeField_ == 0U) {
      int next = static_cast<int>(hour) + direction;
      if (next > 23) next = 0;
      if (next < 0) next = 23;
      hour = static_cast<uint8_t>(next);
    } else if (manualTimeField_ == 1U) {
      int next = static_cast<int>(minute) + direction;
      if (next > 59) next = 0;
      if (next < 0) next = 59;
      minute = static_cast<uint8_t>(next);
    } else if (direction > 0) {
      if (hour < 12U) hour = static_cast<uint8_t>(hour + 12U);
    } else if (hour >= 12U) {
      hour = static_cast<uint8_t>(hour - 12U);
    }
    setManualLocalTime(hour, minute, 0, true);
    saveUiPreferences();
    drawGpsSettingsScreen();
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    return;
  }
  if (direction == 0) direction = 1;
  bool gpsWaitError = false;
  if (gpsSettingsSelected_ == 0U) {
    gpsClockSync_ = !gpsClockSync_;
    if (gpsClockSync_) {
      noteGpsClock(gpsLive_);
      gpsWaitError = gpsTimeWaiting_;
    } else {
      gpsTimeWaiting_ = false;
    }
  } else if (gpsSettingsSelected_ == 1U) {
    int next = static_cast<int>(timeZoneMinutes_) + direction * 30;
    if (next > 14 * 60) next = -12 * 60;
    if (next < -12 * 60) next = 14 * 60;
    timeZoneMinutes_ = static_cast<int16_t>(next);
    drawnClockMinute_ = 0xFF;
  } else if (gpsSettingsSelected_ == 2U) {
    militaryTime_ = !militaryTime_;
    if (militaryTime_ && manualTimeField_ > 1U) manualTimeField_ = 0U;
    drawnClockMinute_ = 0xFF;
  }
  saveUiPreferences();
  drawGpsSettingsScreen();
  if (!gpsWaitError) playSoundEvent(SoundEvent::Selection, selectionChime_);
}

void MainMenu::drawGpsSettingsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("GPS");
  display_.fillRect(0, 42, 240, 278, kBlack);
  if (gpsSettingsSelected_ < gpsSettingsScroll_) {
    gpsSettingsScroll_ = gpsSettingsSelected_;
  }
  if (gpsSettingsSelected_ >= gpsSettingsScroll_ + kGpsSettingVisible) {
    gpsSettingsScroll_ = static_cast<uint8_t>(
        gpsSettingsSelected_ + 1U - kGpsSettingVisible);
  }
  const uint8_t visible = kGpsSettingCount - gpsSettingsScroll_ > kGpsSettingVisible
      ? kGpsSettingVisible
      : static_cast<uint8_t>(kGpsSettingCount - gpsSettingsScroll_);
  for (uint8_t row = 0; row < visible; ++row) {
    const uint8_t index = static_cast<uint8_t>(gpsSettingsScroll_ + row);
    const bool selected = index == gpsSettingsSelected_;
    const bool timeLocked = index == kGpsSetTimeIndex && gpsClockSync_;
    const int16_t y = static_cast<int16_t>(52 + row * 32);
    display_.fillRoundRect(10, y, 220, 28, 4, selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(10, y, 220, 28, 4,
                           selected ? kBorderSelected : kBorder);
    drawTechText(18, y + 10, kGpsSettingLabels[index],
                 timeLocked ? kDim : (selected ? kWhite : kLabel), 1, 1);
    char value[16] = "OPEN";
    if (index == 0U) {
      std::snprintf(value, sizeof(value), "%s",
                    gpsClockSync_ ? (gpsTimeWaiting_ ? "WAITING" : "GPS SYNC")
                                  : "MANUAL");
    } else if (index == 1U) {
      formatTimeZone(value, sizeof(value));
    } else if (index == 2U) {
      std::snprintf(value, sizeof(value), "%s",
                    militaryTime_ ? "MILITARY" : "REGULAR");
    } else if (index == kGpsSyncNowIndex) {
      if (clockSyncResult_ == 4U) {
        std::snprintf(value, sizeof(value), "SYNCING");
      } else if (clockSyncResult_ == 3U) {
        std::snprintf(value, sizeof(value), "FAILED");
      } else if (clockSyncResult_ == 1U) {
        std::snprintf(value, sizeof(value), "PC");
      } else if (clockSyncResult_ == 2U) {
        std::snprintf(value, sizeof(value), "GPS");
      } else if (!gpsLive_.timeValid) {
        std::snprintf(value, sizeof(value), "NO FIX");
      } else {
        int total = static_cast<int>(gpsLive_.hour) * 60 +
            static_cast<int>(gpsLive_.minute) + timeZoneMinutes_;
        total %= 24 * 60;
        if (total < 0) total += 24 * 60;
        formatStatusClock(static_cast<uint8_t>(total / 60),
                          static_cast<uint8_t>(total % 60),
                          value, sizeof(value));
      }
    }
    if (index == kGpsSetTimeIndex) {
      uint8_t hour = 0;
      uint8_t minute = 0;
      if (!localStatusClock(hour, minute)) {
        hour = 0;
        minute = 0;
      }
      char hourText[4] = {0};
      char minuteText[4] = {0};
      char meridiem[3] = {0};
      if (!militaryTime_) {
        const bool postMeridiem = hour >= 12U;
        uint8_t hour12 = static_cast<uint8_t>(hour % 12U);
        if (hour12 == 0U) hour12 = 12U;
        std::snprintf(hourText, sizeof(hourText), "%u",
                      static_cast<unsigned>(hour12));
        std::snprintf(minuteText, sizeof(minuteText), "%02u",
                      static_cast<unsigned>(minute));
        std::snprintf(meridiem, sizeof(meridiem), "%s", postMeridiem ? "PM" : "AM");
      } else {
        std::snprintf(hourText, sizeof(hourText), "%02u",
                      static_cast<unsigned>(hour));
        std::snprintf(minuteText, sizeof(minuteText), "%02u",
                      static_cast<unsigned>(minute));
      }
      const int16_t hourWidth = measureTechText(hourText, 1, 1);
      const int16_t colonWidth = measureTechText(":", 1, 1);
      const int16_t minuteWidth = measureTechText(minuteText, 1, 1);
      const int16_t gapWidth = meridiem[0] == '\0' ? 0 : measureTechText(" ", 1, 1);
      const int16_t meridiemWidth = meridiem[0] == '\0' ? 0 : measureTechText(meridiem, 1, 1);
      const int16_t startX = static_cast<int16_t>(
          214 - (hourWidth + colonWidth + minuteWidth + gapWidth + meridiemWidth));
      const uint16_t timeColor = timeLocked ? kDim : (selected ? kWhite : kSoft);
      const int16_t textY = static_cast<int16_t>(y + 10);
      drawTechText(startX, textY, hourText, timeColor, 1, 1);
      drawTechText(static_cast<int16_t>(startX + hourWidth), textY, ":", timeColor, 1, 1);
      const int16_t minuteX = static_cast<int16_t>(startX + hourWidth + colonWidth);
      drawTechText(minuteX, textY, minuteText, timeColor, 1, 1);
      const int16_t meridiemX = static_cast<int16_t>(minuteX + minuteWidth + gapWidth);
      if (meridiemWidth > 0) drawTechText(meridiemX, textY, meridiem, timeColor, 1, 1);
      if (selected && !timeLocked) {
        int16_t fieldX = startX;
        int16_t fieldWidth = hourWidth;
        if (manualTimeField_ == 1U) {
          fieldX = minuteX;
          fieldWidth = minuteWidth;
        } else if (manualTimeField_ == 2U && meridiemWidth > 0) {
          fieldX = meridiemX;
          fieldWidth = meridiemWidth;
        }
        display_.drawRoundRect(static_cast<int16_t>(fieldX - 2),
                               static_cast<int16_t>(y + 6),
                               static_cast<int16_t>(fieldWidth + 4),
                               14, 2, kWhite);
      }
    } else {
      const int16_t valueWidth = measureTechText(value, 1, 1);
      const uint16_t valueColor = (index == kGpsSyncNowIndex && clockSyncResult_ == 3U)
          ? kSignalRed
          : (index == 0U && gpsClockSync_ && gpsTimeWaiting_)
              ? kSignalYellow
              : (selected ? kWhite : kSoft);
      drawTechText(static_cast<int16_t>(214 - valueWidth), y + 10, value,
                   valueColor, 1, 1);
    }
  }
  if (gpsSettingsSelected_ == kGpsSetTimeIndex && gpsClockSync_) {
    drawFooterHints("GREY UNTIL MANUAL", "");
  } else if (gpsSettingsSelected_ == kGpsSetTimeIndex) {
    drawFooterHints(manualTimeField_ == 0U ? "L/R: HOUR"
                    : (manualTimeField_ == 1U ? "L/R: MINUTE" : "L/R: AM/PM"),
                    "SELECT: FIELD");
  } else if (gpsSettingsSelected_ == kGpsSyncNowIndex && clockSyncResult_ == 4U) {
    drawFooterHints("ASKING USB", "");
  } else if (gpsSettingsSelected_ == kGpsSyncNowIndex && clockSyncResult_ == 3U) {
    drawFooterHints("NO TIME", "CHECK USB");
  } else if (gpsSettingsSelected_ == kGpsSyncNowIndex && clockSyncResult_ == 1U) {
    drawFooterHints("SYNCED FROM PC", "");
  } else if (gpsSettingsSelected_ == kGpsSyncNowIndex && clockSyncResult_ == 2U) {
    drawFooterHints("SYNCED FROM GPS", "");
  } else if (gpsSettingsSelected_ == kGpsSyncNowIndex) {
    drawFooterHints("SELECT: SYNC", "");
  } else if (gpsSettingsSelected_ == 0U && gpsClockSync_ && gpsTimeWaiting_) {
    drawFooterHints("NO TIME SIGNAL", "");
  } else {
    drawFooterHints("L/R: CHANGE", "SELECT");
  }
  endAtomicRender();
}

void MainMenu::drawGpsLiveRows() {
  if (screen_ == Screen::GpsSettings) {
    drawGpsSettingsScreen();
  } else if (gpsReturnScreen_ == Screen::Settings ||
      screen_ == Screen::GpsDiagnostics) {
    drawGpsDiagnosticsScreen();
  } else {
    drawGpsLiveScreen();
  }
}

void MainMenu::drawGpsLiveScreen() {
  beginAtomicRender();
  drawCompactPageChrome("GPS LIVE POSITION");
  display_.fillRect(8, 43, 224, 257, kBlack);

  char latitude[24] = "NO FIX";
  char longitude[24] = "NO FIX";
  char altitude[20] = "--";
  char motion[28] = "--";
  char satellitePair[20] = "-- / --";

  if (gpsLive_.locationValid) {
    std::snprintf(latitude, sizeof(latitude), "%.6f", gpsLive_.latitude);
    std::snprintf(longitude, sizeof(longitude), "%.6f", gpsLive_.longitude);
  }
  if (gpsLive_.altitudeValid) {
    std::snprintf(altitude, sizeof(altitude), "%ld.%02ld M",
                  static_cast<long>(gpsLive_.altitudeCm / 100L),
                  static_cast<long>(std::abs(gpsLive_.altitudeCm % 100L)));
  }
  if (gpsLive_.speedValid || gpsLive_.courseValid) {
    std::snprintf(
        motion, sizeof(motion), "%u.%02u KM/H // %u.%02u DEG",
        static_cast<unsigned>(gpsLive_.speedKphX100 / 100U),
        static_cast<unsigned>(gpsLive_.speedKphX100 % 100U),
        static_cast<unsigned>(gpsLive_.courseDegX100 / 100U),
        static_cast<unsigned>(gpsLive_.courseDegX100 % 100U));
  }
  std::snprintf(
      satellitePair, sizeof(satellitePair), "%s%u / %s%u",
      gpsLive_.satellitesInViewValid ? "" : "--/",
      static_cast<unsigned>(gpsLive_.satellitesInView),
      gpsLive_.satellitesUsedValid ? "" : "--/",
      static_cast<unsigned>(gpsLive_.satellitesUsed));

  const uint16_t fixColor = gpsLive_.locationValid
      ? kSignalGreen : (gpsLive_.streamActive ? kSignalYellow : kSignalRed);

  display_.drawRoundRect(12, 52, 216, 56, 5, fixColor);
  drawTechText(18, 60, "LATITUDE", kSoft, 1, 1);
  drawCenteredTechText(120, 80, latitude, fixColor, 2, 0);

  display_.drawRoundRect(12, 116, 216, 56, 5, fixColor);
  drawTechText(18, 124, "LONGITUDE", kSoft, 1, 1);
  drawCenteredTechText(120, 144, longitude, fixColor, 2, 0);

  drawInfoRowColored(181, "ALTITUDE", altitude,
                     gpsLive_.altitudeValid ? kSignalGreen : kSignalYellow);
  drawInfoRowColored(217, "SPEED / COURSE", motion,
                     gpsLive_.speedValid ? kSignalGreen : kSignalYellow);
  drawInfoRowColored(253, "SATS VIEW / USED", satellitePair,
                     gpsLive_.satellitesUsedValid ? kSignalGreen : kSignalYellow);

  drawTechText(12, 291,
               gpsLive_.locationValid ? "LIVE FIX   BOOT: BACK"
                                      : "ACQUIRING FIX   BOOT: BACK",
               fixColor, 1, 0);
  presentRegion(0, 42, 240, 278);
  endAtomicRender();
}

void MainMenu::drawGpsSatelliteRadar() {
  constexpr int16_t centerX = 120;
  constexpr int16_t centerY = 163;
  constexpr int16_t radius = 78;

  display_.drawCircle(centerX, centerY, radius, kBorderSelected);
  display_.drawCircle(centerX, centerY, 52, kBorder);
  display_.drawCircle(centerX, centerY, 26, kBorder);
  display_.drawFastHLine(centerX - radius, centerY, radius * 2 + 1, kStatusLine);
  display_.drawFastVLine(centerX, centerY - radius, radius * 2 + 1, kStatusLine);
  drawTechText(centerX - 3, centerY - radius - 12, "N", kLabel, 1, 0);
  drawTechText(centerX + radius + 4, centerY - 3, "E", kLabel, 1, 0);
  drawTechText(centerX - 3, centerY + radius + 5, "S", kLabel, 1, 0);
  drawTechText(centerX - radius - 10, centerY - 3, "W", kLabel, 1, 0);

  constexpr float kRadiansPerDegree = 0.01745329251994329577f;
  for (uint8_t index = 0; index < gpsLive_.satelliteCount; ++index) {
    const GpsSatelliteInfo& sat = gpsLive_.satellites[index];
    const float radial = static_cast<float>(radius - 5) *
        static_cast<float>(90U - std::min<uint8_t>(90U, sat.elevationDeg)) /
        90.0f;
    const float angle = static_cast<float>(sat.azimuthDeg % 360U) *
        kRadiansPerDegree;
    const int16_t x = static_cast<int16_t>(std::lround(
        static_cast<float>(centerX) + std::sin(angle) * radial));
    const int16_t y = static_cast<int16_t>(std::lround(
        static_cast<float>(centerY) - std::cos(angle) * radial));

    uint16_t color = kSignalRed;
    if (sat.snrDbHz >= 35U) color = kSignalGreen;
    else if (sat.snrDbHz >= 20U) color = kSignalYellow;
    else if (sat.snrDbHz == 0U) color = kDim;

    const int16_t markerRadius = sat.usedInFix ? 4 : 3;
    display_.fillCircle(x, y, markerRadius, color);
    if (sat.usedInFix) display_.drawCircle(x, y, markerRadius + 2, kWhite);

    char prn[5] = {0};
    std::snprintf(prn, sizeof(prn), "%u",
                  static_cast<unsigned>(sat.prn));
    drawTechText(x + 5, y - 3, prn, color, 1, 0);
  }
}

void MainMenu::drawGpsRadarScreen() {
  beginAtomicRender();
  drawCompactPageChrome("SATELLITE RADAR");
  display_.fillRect(0, 42, 240, 278, kBlack);

  char summary[48] = {0};
  std::snprintf(summary, sizeof(summary),
                "%u PLOTTED // %s%u VIEW // %s%u USED",
                static_cast<unsigned>(gpsLive_.satelliteCount),
                gpsLive_.satellitesInViewValid ? "" : "--/",
                static_cast<unsigned>(gpsLive_.satellitesInView),
                gpsLive_.satellitesUsedValid ? "" : "--/",
                static_cast<unsigned>(gpsLive_.satellitesUsed));
  drawCenteredTechText(120, 48, summary,
                       gpsLive_.satelliteCount > 0U ? kSignalGreen
                                                   : kSignalYellow,
                       1, 0);
  drawGpsSatelliteRadar();

  uint8_t gpsCount = 0;
  uint8_t gloCount = 0;
  uint8_t bdsCount = 0;
  uint8_t galCount = 0;
  for (uint8_t index = 0; index < gpsLive_.satelliteCount; ++index) {
    switch (gpsLive_.satellites[index].constellation) {
      case GpsConstellation::Gps: ++gpsCount; break;
      case GpsConstellation::Glonass: ++gloCount; break;
      case GpsConstellation::Beidou: ++bdsCount; break;
      case GpsConstellation::Galileo: ++galCount; break;
      default: break;
    }
  }

  char constellations[48] = {0};
  std::snprintf(constellations, sizeof(constellations),
                "GPS %u // GLO %u // BDS %u // GAL %u",
                static_cast<unsigned>(gpsCount),
                static_cast<unsigned>(gloCount),
                static_cast<unsigned>(bdsCount),
                static_cast<unsigned>(galCount));
  drawCenteredTechText(120, 258, constellations, kSoft, 1, 0);
  drawCenteredTechText(120, 276,
                       "GREEN 35+ // YELLOW 20+ // RING=USED",
                       kDim, 1, 0);
  drawTechText(12, 298, "LIVE GSV SKY PLOT   BOOT: BACK", kDim, 1, 0);
  presentRegion(0, 42, 240, 278);
  endAtomicRender();
}

void MainMenu::drawGpsTimeScreen() {
  beginAtomicRender();
  drawCompactPageChrome("GPS UTC TIME");
  display_.fillRect(0, 42, 240, 278, kBlack);

  char timeText[24] = "--:--:--.--";
  char dateText[24] = "---- -- --";
  if (gpsLive_.timeValid) {
    std::snprintf(timeText, sizeof(timeText), "%02u:%02u:%02u.%02u",
                  static_cast<unsigned>(gpsLive_.hour),
                  static_cast<unsigned>(gpsLive_.minute),
                  static_cast<unsigned>(gpsLive_.second),
                  static_cast<unsigned>(gpsLive_.centisecond));
  }
  if (gpsLive_.dateValid) {
    std::snprintf(dateText, sizeof(dateText), "%04u-%02u-%02u",
                  static_cast<unsigned>(gpsLive_.year),
                  static_cast<unsigned>(gpsLive_.month),
                  static_cast<unsigned>(gpsLive_.day));
  }

  const uint16_t timeColor =
      gpsLive_.timeValid ? kSignalGreen : kSignalYellow;
  display_.drawRoundRect(12, 66, 216, 72, 5, timeColor);
  drawCenteredTechText(120, 78, "UTC TIME", kSoft, 1, 1);
  drawCenteredTechText(120, 103, timeText, timeColor, 2, 1);

  display_.drawRoundRect(12, 150, 216, 58, 5,
                         gpsLive_.dateValid ? kSignalGreen : kBorder);
  drawCenteredTechText(120, 161, "UTC DATE", kSoft, 1, 1);
  drawCenteredTechText(120, 184, dateText,
                       gpsLive_.dateValid ? kSignalGreen : kSignalYellow,
                       2, 1);

  char age[28] = {0};
  if (gpsLive_.locationAgeMs == UINT32_MAX) {
    std::snprintf(age, sizeof(age), "%s", "NO POSITION");
  } else {
    std::snprintf(age, sizeof(age), "%lu MS",
                  static_cast<unsigned long>(gpsLive_.locationAgeMs));
  }
  drawInfoRowColored(222, "FIX AGE", age,
                     gpsLive_.locationValid ? kSignalGreen : kSignalYellow);
  drawInfoRowColored(258, "NMEA RATE",
                     gpsLive_.streamActive ? "STREAM ACTIVE" : "NO DATA",
                     gpsLive_.streamActive ? kSignalGreen : kSignalRed);
  drawTechText(12, 298, "GNSS UTC // NO NETWORK REQUIRED", kDim, 1, 0);
  presentRegion(0, 42, 240, 278);
  endAtomicRender();
}

void MainMenu::drawGpsDiagnosticsScreen() {
  beginAtomicRender();
  drawCompactPageChrome(
      gpsReturnScreen_ == Screen::Settings || screen_ == Screen::GpsSettings
      ? "GPS DIAGNOSTICS" : "FIX DIAGNOSTICS");
  display_.fillRect(8, 43, 224, 257, kBlack);

  char interfaceLine[32] = {0};
  char fixState[32] = {0};
  char satellitePair[20] = {0};
  char hdop[16] = "--";
  char nmeaRate[24] = {0};
  char checksums[32] = {0};

  std::snprintf(interfaceLine, sizeof(interfaceLine), "RX%u TX%u / %lu",
                static_cast<unsigned>(gpsRxPin_),
                static_cast<unsigned>(GPS_TX),
                static_cast<unsigned long>(gpsBaud_));
  if (!gpsLive_.streamActive) {
    std::snprintf(fixState, sizeof(fixState), "%s", "NO NMEA DATA");
  } else if (!gpsLive_.locationValid) {
    std::snprintf(fixState, sizeof(fixState), "ACQUIRING // TYPE %u",
                  static_cast<unsigned>(gpsLive_.fixType));
  } else {
    std::snprintf(fixState, sizeof(fixState), "%s // QUALITY %u",
                  gpsLive_.fixType >= 3U ? "3D FIX" : "2D FIX",
                  static_cast<unsigned>(gpsLive_.fixQuality));
  }
  std::snprintf(
      satellitePair, sizeof(satellitePair), "%s%u / %s%u",
      gpsLive_.satellitesInViewValid ? "" : "--/",
      static_cast<unsigned>(gpsLive_.satellitesInView),
      gpsLive_.satellitesUsedValid ? "" : "--/",
      static_cast<unsigned>(gpsLive_.satellitesUsed));
  if (gpsLive_.hdopValid) {
    std::snprintf(hdop, sizeof(hdop), "%u.%02u",
                  static_cast<unsigned>(gpsLive_.hdopX100 / 100U),
                  static_cast<unsigned>(gpsLive_.hdopX100 % 100U));
  }
  std::snprintf(nmeaRate, sizeof(nmeaRate), "%u B/S",
                static_cast<unsigned>(gpsLive_.nmeaBytesPerSecond));
  std::snprintf(checksums, sizeof(checksums), "OK %lu // BAD %lu",
                static_cast<unsigned long>(gpsLive_.passedChecksum),
                static_cast<unsigned long>(gpsLive_.failedChecksum));

  drawInfoRowColored(52, "MODULE", gpsDetected_ ? "DETECTED" : "NOT DETECTED",
                     gpsDetected_ ? kSignalGreen : kSignalRed);
  drawInfoRowColored(88, "UART", interfaceLine,
                     gpsDetected_ ? kSignalGreen : kSignalYellow);
  drawInfoRowColored(124, "FIX STATE", fixState,
                     gpsLive_.locationValid ? kSignalGreen :
                     (gpsLive_.streamActive ? kSignalYellow : kSignalRed));
  drawInfoRowColored(160, "SATS VIEW / USED", satellitePair,
                     gpsLive_.satellitesUsedValid ? kSignalGreen : kSignalYellow);
  drawInfoRowColored(196, "HDOP", hdop,
                     gpsLive_.hdopValid ? kSignalGreen : kSignalYellow);
  drawInfoRowColored(232, "NMEA RATE", nmeaRate,
                     gpsLive_.streamActive ? kSignalGreen : kSignalRed);
  drawInfoRowColored(268, "CHECKSUMS", checksums,
                     gpsLive_.failedChecksum == 0U ? kSignalGreen
                                                  : kSignalYellow);
  drawFooterHints("UART READY", "BOOT: BACK");
  presentRegion(0, 42, 240, 278);
  endAtomicRender();
}

void MainMenu::drawGpsTrackLoggerScreen() {
  beginAtomicRender();
  drawCompactPageChrome("GPS TRACK LOGGER");
  display_.fillRect(0, 42, 240, 278, kBlack);

  const bool active =
      gpsSuite_.mode == GpsSuiteMode::TrackLogger && gpsSuite_.running;
  const uint16_t stateColor = active ? kSignalGreen :
      (gpsSuite_.sdMounted ? kSignalYellow : kSignalRed);

  display_.drawRoundRect(12, 58, 216, 58, 5, stateColor);
  drawCenteredTechText(120, 68, active ? "RECORDING TRACK" : "TRACK LOGGER IDLE",
                       stateColor, 1, 1);
  char count[32] = {0};
  std::snprintf(count, sizeof(count), "%lu POINTS",
                static_cast<unsigned long>(gpsSuite_.recordsWritten));
  drawCenteredTechText(120, 91, count, kWhite, 2, 1);

  drawInfoRowColored(130, "MICROSD",
                     gpsSuite_.sdMounted ? "READY" : "NOT MOUNTED",
                     gpsSuite_.sdMounted ? kSignalGreen : kSignalRed);
  drawInfoRowColored(166, "GPS FIX",
                     gpsLive_.locationValid ? "VALID" : "WAITING",
                     gpsLive_.locationValid ? kSignalGreen : kSignalYellow);
  drawInfoRowColored(202, "FORMAT", "CSV // 1 HZ", kSoft);

  display_.drawRoundRect(12, 241, 216, 38, 4, kBorder);
  drawFittedTechText(18, 252, 204,
                     gpsSuite_.path[0] != '\0'
                         ? gpsSuite_.path : gpsSuite_.status,
                     active ? kSignalGreen : kSoft, 1, 0);
  drawCenteredTechText(
      120, 290,
      active ? "SELECT: STOP   BOOT: BACK"
             : "SELECT: START   BOOT: BACK",
      stateColor, 1, 0);
  presentRegion(0, 42, 240, 278);
  endAtomicRender();
}

const char* gpsWardriveModeLabel(GpsWardriveMode mode) {
  switch (mode) {
    case GpsWardriveMode::WifiOnly: return "WIFI ONLY";
    case GpsWardriveMode::BleOnly: return "BLE ONLY";
    case GpsWardriveMode::WifiBle: return "WIFI + BLE";
  }
  return "WIFI + BLE";
}

void MainMenu::drawGpsWardriveRow(uint8_t index, bool selected) {
  if (index >= kGpsWardriveItemCount) return;
  constexpr int16_t rowHeight = 46;
  const int16_t y = static_cast<int16_t>(60 + index * 52);
  display_.fillRect(10, y, 220, rowHeight, selected ? kPanelSelected : kBlack);
  display_.drawRoundRect(10, y, 220, rowHeight, 5,
                         selected ? kBorderSelected : kBorder);
  const int16_t labelY = static_cast<int16_t>(y + 8);
  const int16_t valueY = static_cast<int16_t>(y + 26);
  drawCenteredTechText(120, labelY, kGpsWardriveLabels[index],
                       selected ? kWhite : kLabel, 1, 1);

  const char* value = "";
  if (index == 0U) {
    value = gpsWardriveModeLabel(gpsSuite_.wardriveMode);
  } else if (index == 1U) {
    value = gpsSuite_.filePolicy == GpsWardriveFilePolicy::AppendModeFile
        ? "APPEND SAME CSV" : "NEW CSV EACH RUN";
  } else {
    value = gpsSuite_.running ? "STOP WARDRIVE"
        : (gpsSuite_.armed ? "CANCEL WAIT" : "START WARDRIVE");
  }

  const uint16_t valueColor = index == 2U &&
      (gpsSuite_.running || gpsSuite_.armed)
      ? kSignalGreen : (selected ? kWhite : kSoft);
  const bool adjustable = index < 2U && !gpsSuite_.armed && !gpsSuite_.running;
  if (adjustable) {
    drawTechText(22, valueY, "<", selected ? kWhite : kDim, 1, 0);
    drawTechText(210, valueY, ">", selected ? kWhite : kDim, 1, 0);
  }
  drawCenteredTechText(120, valueY, value, valueColor, 1, 0);
}

void MainMenu::drawGpsWardriveMenuScreen() {
  beginAtomicRender();
  drawCompactPageChrome("GPS WARDRIVING");
  display_.fillRect(0, 42, 240, 278, kBlack);
  drawCenteredTechText(120, 48, "WIGLE CSV 1.6 // PASSIVE RX",
                       kSoft, 1, 0);

  for (uint8_t index = 0; index < kGpsWardriveItemCount; ++index) {
    drawGpsWardriveRow(index, index == gpsWardriveSelected_);
  }

  const uint16_t stateColor = gpsSuite_.running ? kSignalGreen
      : (gpsSuite_.armed ? kSignalYellow
                         : (gpsSuite_.sdMounted ? kSoft : kSignalRed));
  display_.drawRoundRect(10, 220, 220, 68, 5, stateColor);

  char recordLine[48] = {0};
  std::snprintf(recordLine, sizeof(recordLine),
                "ROWS %lu // WIFI %lu // BLE %lu",
                static_cast<unsigned long>(gpsSuite_.recordsWritten),
                static_cast<unsigned long>(gpsSuite_.wifiRecordsWritten),
                static_cast<unsigned long>(gpsSuite_.bleRecordsWritten));
  drawFittedTechText(18, 228, 204, gpsSuite_.status, stateColor, 1, 0);
  drawFittedTechText(18, 244, 204, recordLine, kSoft, 1, 0);

  const char* readiness = !gpsSuite_.sdMounted
      ? "SD: INSERT CARD"
      : (!gpsSuite_.gpsFixValid ? "GPS: WAITING FIX + UTC"
                               : "SD + GPS: READY");
  drawFittedTechText(18, 260, 204, readiness,
                     gpsSuite_.sdMounted && gpsSuite_.gpsFixValid
                         ? kSignalGreen : kSignalYellow,
                     1, 0);
  if (gpsSuite_.path[0] != '\0') {
    drawFittedTechText(18, 274, 204, gpsSuite_.path, kDim, 1, 0);
  }

  drawFooterHints("UP/DN: ROW", "L/R: CHANGE");
  presentRegion(0, 42, 240, 278);
  endAtomicRender();
}

void MainMenu::drawGpsWardriveStatusScreen(bool wifiMode) {
  (void)wifiMode;
  drawGpsWardriveMenuScreen();
}


bool MainMenu::refreshFileDirectory(const char* path, bool preserveSelection,
                                    const char* preferredPath) {
  if (fileManagerProvider_ == nullptr) return false;
  char selectedPath[241] = {0};
  if (preserveSelection && preferredPath != nullptr && preferredPath[0] != '\0') {
    std::snprintf(selectedPath, sizeof(selectedPath), "%s", preferredPath);
  } else if (preserveSelection && fileManager_.entryCount > 0 && fileSelected_ < fileManager_.entryCount) {
    std::snprintf(selectedPath, sizeof(selectedPath), "%s", fileManager_.entries[fileSelected_].path);
  } else if (preserveSelection && fileSelectedPath_[0] != '\0') {
    std::snprintf(selectedPath, sizeof(selectedPath), "%s", fileSelectedPath_);
  }
  const bool ok = fileManagerProvider_(FileManagerCommand::ListDirectory, path, nullptr, fileManager_);
  clearFileMarks();
  std::snprintf(fileCurrentPath_, sizeof(fileCurrentPath_), "%s",
                fileManager_.currentPath[0] != '\0' ? fileManager_.currentPath : path);
  fileSelected_ = 0;
  fileScroll_ = 0;
  if (ok && selectedPath[0] != '\0') {
    for (uint8_t index = 0; index < fileManager_.entryCount; ++index) {
      if (std::strcmp(fileManager_.entries[index].path, selectedPath) == 0) {
        fileSelected_ = index;
        break;
      }
    }
  }
  clampFileManagerSelection();
  return ok;
}

void MainMenu::clearFileMarks() {
  fileMarkedBits_ = 0;
  fileMarkedCount_ = 0;
  fileDeleteMarkedMode_ = false;
}

uint64_t fileMarkBit(uint8_t index) {
  if (index >= 64U) return 0;
  return 1ULL << index;
}

void MainMenu::toggleCurrentFileMark() {
  if (assetPickerMode_ != AssetPickerMode::None || !sdMounted_ ||
      fileManager_.entryCount == 0U || fileSelected_ >= fileManager_.entryCount) {
    return;
  }
  const uint64_t bit = fileMarkBit(fileSelected_);
  if (bit == 0U) {
    std::snprintf(fileManager_.message, sizeof(fileManager_.message), "%s",
                  "ONLY THE FIRST 64 FILES CAN BE MARKED");
    drawFileManagerScreen();
    playSoundEvent(SoundEvent::Error, errorChime_);
    return;
  }
  fileMarkedBits_ ^= bit;
  if ((fileMarkedBits_ & bit) != 0U) {
    if (fileMarkedCount_ < 64U) ++fileMarkedCount_;
  } else if (fileMarkedCount_ > 0U) {
    --fileMarkedCount_;
  }
  drawFileManagerScreen();
  playSoundEvent(SoundEvent::Selection, selectionChime_);
}

bool MainMenu::deleteMarkedFileEntries() {
  if (fileManagerProvider_ == nullptr || fileMarkedCount_ == 0U) return false;
  constexpr size_t kPathBytes = sizeof(FileManagerEntry::path);
  const size_t bufferBytes = static_cast<size_t>(fileMarkedCount_) * kPathBytes;
  char* paths = static_cast<char*>(heap_caps_malloc(
      bufferBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (paths == nullptr) {
    std::snprintf(fileManager_.message, sizeof(fileManager_.message), "%s",
                  "BATCH DELETE BUFFER FAILED");
    return false;
  }
  std::memset(paths, 0, bufferBytes);
  uint8_t copied = 0;
  for (uint8_t index = 0; index < fileManager_.entryCount; ++index) {
    if ((fileMarkedBits_ & fileMarkBit(index)) == 0U) continue;
    std::snprintf(paths + static_cast<size_t>(copied) * kPathBytes,
                  kPathBytes, "%s", fileManager_.entries[index].path);
    ++copied;
  }

  bool allDeleted = true;
  for (uint8_t index = 0; index < copied; ++index) {
    const char* path = paths + static_cast<size_t>(index) * kPathBytes;
    if (!fileManagerProvider_(FileManagerCommand::DeleteEntry,
                              path, nullptr, fileManager_)) {
      allDeleted = false;
    }
  }
  free(paths);
  clearFileMarks();
  return allDeleted;
}

const char* MainMenu::assetPickerFolder() const {
  switch (assetPickerMode_) {
    case AssetPickerMode::Sound: return kCustomSoundFolder;
    case AssetPickerMode::Led: return kCustomLedFolder;
    case AssetPickerMode::ScreenSaver: return kCustomSaverFolder;
    case AssetPickerMode::None:
    default: return "/";
  }
}

const char* MainMenu::assetPickerTargetPath() const {
  switch (assetPickerMode_) {
    case AssetPickerMode::Sound: return kCustomSoundTarget;
    case AssetPickerMode::Led: return kCustomLedTarget;
    case AssetPickerMode::ScreenSaver: return kCustomSaverTarget;
    case AssetPickerMode::None:
    default: return "";
  }
}

const char* MainMenu::assetPickerTitle() const {
  switch (assetPickerMode_) {
    case AssetPickerMode::Sound: return "CHOOSE SOUND";
    case AssetPickerMode::Led: return "CHOOSE LED";
    case AssetPickerMode::ScreenSaver: return "CHOOSE SAVER";
    case AssetPickerMode::None:
    default: return "FILE MANAGER";
  }
}

void MainMenu::openAssetPicker(AssetPickerMode mode) {
  if (mode == AssetPickerMode::None || fileManagerProvider_ == nullptr || !sdMounted_) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    triggerStatusLedEvent(StatusLedEvent::Error);
    return;
  }
  assetPickerMode_ = mode;
  assetPickerReturnScreen_ = screen_;
  fileSelectedPath_[0] = '\0';
  if (!refreshFileDirectory(assetPickerFolder(), false)) {
    assetPickerMode_ = AssetPickerMode::None;
    playSoundEvent(SoundEvent::Error, errorChime_);
    triggerStatusLedEvent(StatusLedEvent::Error);
    return;
  }
  transitionTo(Screen::FileManager, true);
}

bool MainMenu::applySelectedAssetFile(const FileManagerEntry& selected) {
  if (assetPickerMode_ == AssetPickerMode::None || selected.isDirectory ||
      fileManagerProvider_ == nullptr) return false;

  const char* extension = std::strrchr(selected.name, '.');
  bool supported = false;
  if (extension != nullptr) {
    char lower[8] = {0};
    size_t index = 0;
    while (extension[index] != '\0' && index + 1U < sizeof(lower)) {
      lower[index] = static_cast<char>(std::tolower(
          static_cast<unsigned char>(extension[index])));
      ++index;
    }
    if (assetPickerMode_ == AssetPickerMode::Sound) {
      supported = std::strcmp(lower, ".txt") == 0 ||
                  std::strcmp(lower, ".snd") == 0 ||
                  std::strcmp(lower, ".tone") == 0;
    } else if (assetPickerMode_ == AssetPickerMode::Led) {
      supported = std::strcmp(lower, ".led") == 0 ||
                  std::strcmp(lower, ".txt") == 0;
    } else if (assetPickerMode_ == AssetPickerMode::ScreenSaver) {
      supported = std::strcmp(lower, ".txt") == 0 ||
                  std::strcmp(lower, ".scr") == 0 ||
                  std::strcmp(lower, ".asc") == 0;
    }
  }
  if (!supported) {
    std::snprintf(fileManager_.message, sizeof(fileManager_.message), "%s",
                  "UNSUPPORTED FILE TYPE");
    playSoundEvent(SoundEvent::Error, errorChime_);
    triggerStatusLedEvent(StatusLedEvent::Error);
    drawFileManagerScreen();
    return false;
  }

  // FileManagerSnapshot is large. Keep this temporary snapshot in PSRAM rather
  // than consuming the UI task stack or scarce internal SRAM.
  FileManagerSnapshot* work = static_cast<FileManagerSnapshot*>(heap_caps_malloc(
      sizeof(FileManagerSnapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (work == nullptr) {
    std::snprintf(fileManager_.message, sizeof(fileManager_.message), "%s",
                  "PSRAM BUFFER FAILED");
    playSoundEvent(SoundEvent::Error, errorChime_);
    triggerStatusLedEvent(StatusLedEvent::Error);
    drawFileManagerScreen();
    return false;
  }
  std::memset(work, 0, sizeof(FileManagerSnapshot));

  if (!fileManagerProvider_(FileManagerCommand::ReadTextFile,
                            selected.path, nullptr, *work) ||
      !work->textReadable || work->textTruncated) {
    std::snprintf(fileManager_.message, sizeof(fileManager_.message), "%s",
                  work->textTruncated ? "FILE TOO LARGE" : "READ FAILED");
    free(work);
    playSoundEvent(SoundEvent::Error, errorChime_);
    triggerStatusLedEvent(StatusLedEvent::Error);
    drawFileManagerScreen();
    return false;
  }

  const size_t length = std::strlen(work->text);
  char* textCopy = static_cast<char*>(heap_caps_malloc(
      length + 1U, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (textCopy == nullptr) {
    free(work);
    std::snprintf(fileManager_.message, sizeof(fileManager_.message), "%s",
                  "PSRAM TEXT BUFFER FAILED");
    playSoundEvent(SoundEvent::Error, errorChime_);
    triggerStatusLedEvent(StatusLedEvent::Error);
    drawFileManagerScreen();
    return false;
  }
  std::memcpy(textCopy, work->text, length + 1U);
  std::memset(work, 0, sizeof(FileManagerSnapshot));

  const bool written = fileManagerProvider_(FileManagerCommand::WriteTextFile,
      assetPickerTargetPath(), textCopy, *work);
  char safeResult[48] = {0};
  std::snprintf(safeResult, sizeof(safeResult), "%s",
                work->message[0] ? work->message : "WRITE FAILED");
  free(textCopy);
  free(work);
  if (!written) {
    std::snprintf(fileManager_.message, sizeof(fileManager_.message), "%s", safeResult);
    playSoundEvent(SoundEvent::Error, errorChime_);
    triggerStatusLedEvent(StatusLedEvent::Error);
    drawFileManagerScreen();
    return false;
  }

  const AssetPickerMode completedMode = assetPickerMode_;
  const Screen returnScreen = assetPickerReturnScreen_;
  assetPickerMode_ = AssetPickerMode::None;
  if (completedMode == AssetPickerMode::Led) applyLedController();
  if (completedMode == AssetPickerMode::ScreenSaver) saverImportedFrameCount_ = 0;
  playSoundEvent(SoundEvent::Selection, selectionChime_);
  triggerStatusLedEvent(StatusLedEvent::Success);
  transitionTo(returnScreen, false);
  return true;
}

void MainMenu::openFileManager() {
  assetPickerMode_ = AssetPickerMode::None;
  startLaunchJob(LaunchJob::FileManager, 0, "FILE MANAGER");
}

void MainMenu::clampFileManagerSelection() {
  constexpr uint8_t kVisibleRows = 8;
  if (fileManager_.entryCount == 0) {
    fileSelected_ = 0;
    fileScroll_ = 0;
    return;
  }
  if (fileSelected_ >= fileManager_.entryCount) fileSelected_ = static_cast<uint8_t>(fileManager_.entryCount - 1U);
  if (fileSelected_ < fileScroll_) fileScroll_ = fileSelected_;
  if (fileSelected_ >= fileScroll_ + kVisibleRows) {
    fileScroll_ = static_cast<uint8_t>(fileSelected_ - kVisibleRows + 1U);
  }
  const uint8_t maximumScroll = fileManager_.entryCount > kVisibleRows
      ? static_cast<uint8_t>(fileManager_.entryCount - kVisibleRows) : 0U;
  if (fileScroll_ > maximumScroll) fileScroll_ = maximumScroll;
}

void MainMenu::drawFileManagerScreen() {
  beginAtomicRender();
  drawCompactPageChrome(assetPickerMode_ == AssetPickerMode::None
      ? "FILE MANAGER" : assetPickerTitle());

  display_.fillRect(10, 47, 220, 16, kBlack);
  char visiblePath[35] = {0};
  const size_t pathLength = std::strlen(fileCurrentPath_);
  if (pathLength <= 31U) {
    std::snprintf(visiblePath, sizeof(visiblePath), "%.31s", fileCurrentPath_);
  } else {
    std::snprintf(visiblePath, sizeof(visiblePath), "...%s",
                  fileCurrentPath_ + pathLength - 28U);
  }
  drawTechText(12, 50, visiblePath, kSoft, 1, 1);
  display_.drawFastHLine(10, 63, 220, kStatusLine);

  if (!sdMounted_ || !fileManager_.sdMounted) {
    drawFlatDataSeparator(91, "STORAGE OFFLINE");
    drawCenteredTechText(120, 112, "SD NOT MOUNTED", kWhite, 1, 1);
    drawCenteredTechText(120, 142, "MOUNT THE CARD FROM", kSoft, 1, 1);
    drawCenteredTechText(120, 159, "SETTINGS > STORAGE", kSoft, 1, 1);
    drawCenteredTechText(120, 184, fileManager_.message, kDim, 1, 1);
    drawFlatDataSeparator(205, nullptr);
  } else if (fileManager_.entryCount == 0) {
    drawFlatDataSeparator(95, assetPickerMode_ == AssetPickerMode::None
        ? "DIRECTORY STREAM" : "NO IMPORT FILES");
    drawCenteredTechText(120, 122, "EMPTY FOLDER", kWhite, 1, 1);
    drawCenteredTechText(120, 150, fileManager_.message, kSoft, 1, 1);
    drawFlatDataSeparator(181, nullptr);
  } else {
    constexpr uint8_t kVisibleRows = 8;
    for (uint8_t row = 0; row < kVisibleRows; ++row) {
      const uint8_t itemIndex = static_cast<uint8_t>(fileScroll_ + row);
      if (itemIndex >= fileManager_.entryCount) break;
      drawFileManagerRow(row, itemIndex, itemIndex == fileSelected_);
    }
    if (fileManager_.entryCount > kVisibleRows) {
      const int16_t trackY = 69;
      const int16_t trackH = 207;
      display_.drawFastVLine(235, trackY, trackH, kStatusLine);
      const int16_t thumbH = std::max<int16_t>(18,
          static_cast<int16_t>(trackH * kVisibleRows / fileManager_.entryCount));
      const uint8_t maxScroll = static_cast<uint8_t>(fileManager_.entryCount - kVisibleRows);
      const int16_t thumbY = trackY + (maxScroll == 0 ? 0 :
          static_cast<int16_t>((trackH - thumbH) * fileScroll_ / maxScroll));
      display_.fillRoundRect(233, thumbY, 5, thumbH, 2, kSoft);
    }
  }

  display_.drawFastHLine(10, 292, 220, kStatusLine);
  if (assetPickerMode_ == AssetPickerMode::None) {
    if (fileMarkedCount_ > 0U) {
      char marked[18];
      std::snprintf(marked, sizeof(marked), "%u MARKED",
                    static_cast<unsigned>(fileMarkedCount_));
      drawTechText(12, 298, marked, kSignalRed, 1, 1);
      const char* right = "SELECT: DELETE";
      drawTechText(228 - measureTechText(right, 1, 1), 298, right,
                   kSignalRed, 1, 1);
    } else {
      drawTechText(12, 298, "SELECT: OPEN", kLabel, 1, 1);
      const char* right = "HOLD MARK  > MANAGE";
      drawTechText(228 - measureTechText(right, 1, 1), 298, right, kDim, 1, 1);
    }
  } else {
    drawTechText(12, 298, "SELECT: USE", kSignalGreen, 1, 1);
    const char* right = "BOOT: CANCEL";
    drawTechText(228 - measureTechText(right, 1, 1), 298, right, kDim, 1, 1);
  }
  endAtomicRender();
}

void MainMenu::drawFlatDataSeparator(int16_t y, const char* label) {
  display_.drawFastHLine(10, y, 220, kStatusLine);
  if (label == nullptr || label[0] == '\0') return;
  display_.fillRect(14, y - 4, measureTechText(label, 1, 1) + 8, 9, kBlack);
  drawTechText(18, y - 3, label, kDim, 1, 1);
}

void MainMenu::drawFileFolderIcon(int16_t x, int16_t y, bool selected) {
  // Crisp 18x16 pixel folder: raised tab, rear shell, and brighter front flap.
  // Integer-aligned edges stay legible on the 240x320 panel and avoid the
  // malformed rounded geometry used by the previous icon.
  constexpr uint16_t kGold = RGB565(235, 185, 0);
  constexpr uint16_t kGoldBright = RGB565(255, 215, 36);
  const uint16_t edge = selected ? kGoldBright : kGold;
  const uint16_t rear = scaleRgb565(kGold, selected ? 58 : 42);
  const uint16_t front = scaleRgb565(edge, selected ? 92 : 78);

  display_.fillRect(x + 2, y + 1, 7, 4, rear);
  display_.drawFastHLine(x + 3, y, 5, edge);
  display_.drawPixel(x + 2, y + 1, edge);
  display_.drawPixel(x + 8, y + 2, edge);

  display_.fillRect(x, y + 4, 18, 12, rear);
  display_.drawFastHLine(x + 1, y + 3, 16, edge);
  display_.drawFastVLine(x, y + 5, 10, edge);
  display_.drawFastVLine(x + 17, y + 5, 10, edge);
  display_.drawFastHLine(x + 1, y + 15, 16, edge);

  display_.fillRect(x + 2, y + 7, 14, 7, front);
  display_.drawFastHLine(x + 2, y + 6, 14, edge);
  display_.drawFastHLine(x + 3, y + 14, 12, scaleRgb565(edge, 64));
  display_.drawPixel(x + 1, y + 7, edge);
  display_.drawPixel(x + 16, y + 7, edge);
}

void MainMenu::drawFileDocumentIcon(int16_t x, int16_t y, const char* name, bool selected) {
  // Folded-corner document silhouette with a solid interior. The previous
  // outline crossed itself around the fold and looked broken at native scale.
  const uint16_t edge = selected ? kWhite : kLabel;
  const uint16_t detail = selected ? kLabel : kDim;
  const uint16_t paper = selected ? scaleRgb565(kWhite, 22) : RGB565(13, 16, 18);

  display_.fillRect(x + 2, y + 1, 12, 15, paper);
  display_.drawFastVLine(x + 2, y + 1, 15, edge);
  display_.drawFastHLine(x + 2, y + 1, 8, edge);
  display_.drawFastHLine(x + 2, y + 15, 12, edge);
  display_.drawFastVLine(x + 13, y + 5, 11, edge);
  display_.drawLine(x + 9, y + 1, x + 13, y + 5, edge);
  display_.drawFastVLine(x + 9, y + 2, 4, edge);
  display_.drawFastHLine(x + 10, y + 5, 4, edge);

  char extension[8] = {0};
  const char* found = name != nullptr ? std::strrchr(name, '.') : nullptr;
  if (found != nullptr) {
    size_t i = 0;
    while (found[i] != '\0' && i + 1U < sizeof(extension)) {
      extension[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(found[i])));
      ++i;
    }
    extension[i] = '\0';
  }

  const bool image = std::strcmp(extension, ".jpg") == 0 ||
                     std::strcmp(extension, ".jpeg") == 0 ||
                     std::strcmp(extension, ".png") == 0 ||
                     std::strcmp(extension, ".bmp") == 0 ||
                     std::strcmp(extension, ".gif") == 0;
  const bool code = std::strcmp(extension, ".json") == 0 ||
                    std::strcmp(extension, ".cfg") == 0 ||
                    std::strcmp(extension, ".ini") == 0 ||
                    std::strcmp(extension, ".csv") == 0 ||
                    std::strcmp(extension, ".xml") == 0;

  if (image) {
    display_.drawPixel(x + 5, y + 7, detail);
    display_.drawLine(x + 4, y + 13, x + 7, y + 10, detail);
    display_.drawLine(x + 7, y + 10, x + 11, y + 13, detail);
    display_.drawPixel(x + 10, y + 8, detail);
  } else if (code) {
    display_.drawLine(x + 6, y + 8, x + 4, y + 10, detail);
    display_.drawLine(x + 4, y + 10, x + 6, y + 12, detail);
    display_.drawLine(x + 10, y + 8, x + 12, y + 10, detail);
    display_.drawLine(x + 12, y + 10, x + 10, y + 12, detail);
  } else {
    display_.drawFastHLine(x + 5, y + 8, 6, detail);
    display_.drawFastHLine(x + 5, y + 11, 6, detail);
    display_.drawFastHLine(x + 5, y + 14, 4, detail);
  }
}

void MainMenu::drawFileManagerRow(uint8_t visibleRow, uint8_t itemIndex, bool selected) {
  if (itemIndex >= fileManager_.entryCount) return;
  const FileManagerEntry& entry = fileManager_.entries[itemIndex];
  const int16_t y = static_cast<int16_t>(67 + visibleRow * 27);
  display_.fillRect(8, y, 225, 26, kBlack);
  if (selected) {
    display_.fillRoundRect(10, y + 1, 220, 24, 3, kPanelSelected);
    display_.drawRoundRect(10, y + 1, 220, 24, 3, kBorderSelected);
    display_.drawFastVLine(14, y + 5, 16, kWhite);
  } else {
    display_.drawFastHLine(14, y + 25, 212, kStatusLine);
  }

  const bool marked = assetPickerMode_ == AssetPickerMode::None &&
      (fileMarkedBits_ & fileMarkBit(itemIndex)) != 0U;
  if (assetPickerMode_ == AssetPickerMode::None) {
    constexpr int16_t boxX = 24;
    display_.drawRect(boxX, y + 8, 8, 8, marked ? kSignalRed : kDim);
    if (marked) {
      display_.fillRect(boxX + 1, y + 9, 6, 6, scaleRgb565(kSignalRed, 65));
      display_.drawLine(boxX + 2, y + 12, boxX + 4, y + 14, kWhite);
      display_.drawLine(boxX + 4, y + 14, boxX + 6, y + 11, kWhite);
    }
  }

  const int16_t iconX = assetPickerMode_ == AssetPickerMode::None ? 38 : 16;
  const int16_t nameX = assetPickerMode_ == AssetPickerMode::None ? 60 : 38;
  if (entry.isDirectory) drawFileFolderIcon(iconX, y + 5, selected);
  else drawFileDocumentIcon(iconX, y + 5, entry.name, selected);

  char sizeText[24] = {0};
  if (entry.isDirectory) {
    std::snprintf(sizeText, sizeof(sizeText), "%s", "DIR");
  } else if (entry.sizeBytes >= 1024ULL * 1024ULL) {
    const unsigned tenths = static_cast<unsigned>((entry.sizeBytes * 10ULL) / (1024ULL * 1024ULL));
    std::snprintf(sizeText, sizeof(sizeText), "%u.%uM", tenths / 10U, tenths % 10U);
  } else if (entry.sizeBytes >= 1024ULL) {
    std::snprintf(sizeText, sizeof(sizeText), "%lluK",
                  static_cast<unsigned long long>(entry.sizeBytes / 1024ULL));
  } else {
    std::snprintf(sizeText, sizeof(sizeText), "%lluB",
                  static_cast<unsigned long long>(entry.sizeBytes));
  }
  const int16_t sizeWidth = measureTechText(sizeText, 1, 1);
  const int16_t sizeX = static_cast<int16_t>(225 - sizeWidth);
  const int16_t nameWidth = static_cast<int16_t>(sizeX - 6 - nameX);
  char shownName[48] = {0};
  copyFittedTechText(shownName, sizeof(shownName), entry.name, nameWidth, 1, 1);
  drawTechText(nameX, y + 9, shownName,
               marked ? kSignalRed : (selected ? kWhite : kLabel), 1, 1);
  drawTechText(sizeX, y + 9, sizeText,
               entry.isDirectory ? kDim : kSoft, 1, 1);
}

void MainMenu::openSelectedFileEntry() {
  if (!sdMounted_ || fileManagerProvider_ == nullptr || fileManager_.entryCount == 0 ||
      fileSelected_ >= fileManager_.entryCount) return;
  const FileManagerEntry selected = fileManager_.entries[fileSelected_];
  std::snprintf(fileSelectedPath_, sizeof(fileSelectedPath_), "%s", selected.path);
  std::snprintf(fileSelectedName_, sizeof(fileSelectedName_), "%s", selected.name);
  if (selected.isDirectory) {
    if (refreshFileDirectory(selected.path, false)) drawFileManagerScreen();
    else {
      playSoundEvent(SoundEvent::Error, errorChime_);
      drawFileManagerScreen();
    }
    return;
  }
  if (assetPickerMode_ != AssetPickerMode::None) {
    applySelectedAssetFile(selected);
    return;
  }
  if (fileManagerProvider_(FileManagerCommand::ReadTextFile,
                           selected.path, nullptr, fileManager_)) {
    prepareTextPreviewLines();
    fileTextScrollLine_ = 0;
    transitionTo(Screen::FileViewer, true);
  } else {
    playSoundEvent(SoundEvent::Error, errorChime_);
    drawFileManagerScreen();
  }
}

void MainMenu::openFileActions() {
  if (!sdMounted_ || fileManager_.entryCount == 0 || fileSelected_ >= fileManager_.entryCount) return;
  const FileManagerEntry& selected = fileManager_.entries[fileSelected_];
  std::snprintf(fileSelectedPath_, sizeof(fileSelectedPath_), "%s", selected.path);
  std::snprintf(fileSelectedName_, sizeof(fileSelectedName_), "%s", selected.name);
  fileActionSelected_ = 0;
  transitionTo(Screen::FileActions, true);
}

void MainMenu::drawFileActionsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("FILE");
  display_.fillRoundRect(10, 52, 220, 52, 5, kPanel);
  display_.drawRoundRect(10, 52, 220, 52, 5, kBorder);
  drawTechText(20, 60, "SELECTED", kDim, 1, 1);
  char name[40] = {0};
  copyFittedTechText(name, sizeof(name), fileSelectedName_, 196, 1, 1);
  drawTechText(20, 78, name, kWhite, 1, 1);
  drawFileActionRow(0, fileActionSelected_ == 0);
  drawFileActionRow(1, fileActionSelected_ == 1);
  drawFooterHints("SELECT: OPEN", "BOOT: BACK");
  endAtomicRender();
}

void MainMenu::drawFileActionRow(uint8_t index, bool selected) {
  constexpr int16_t x = 10;
  constexpr int16_t w = 220;
  constexpr int16_t h = 32;
  const int16_t y = static_cast<int16_t>(122 + index * 40);
  const bool destructive = index == 1U;
  const char* label = destructive ? "DELETE" : "RENAME";
  display_.fillRect(x - 1, y - 1, w + 2, h + 2, kBlack);
  const uint16_t color = destructive ? kSignalRed : (selected ? kWhite : kLabel);
  if (selected) {
    display_.fillRoundRect(x, y, w, h, 4,
                           destructive ? scaleRgb565(kSignalRed, 22) : kPanelSelected);
    display_.drawRoundRect(x, y, w, h, 4,
                           destructive ? kSignalRed : kBorderSelected);
    display_.fillRect(x + 3, y + 8, 2, 16, color);
  } else {
    display_.drawFastHLine(x + 4, y + h - 1, w - 8,
                           destructive ? scaleRgb565(kSignalRed, 50) : kStatusLine);
  }

  const int16_t iconX = 20;
  const int16_t iconY = static_cast<int16_t>(y + 9);
  if (!destructive) {
    display_.drawLine(iconX + 1, iconY + 11, iconX + 10, iconY + 2, color);
    display_.drawLine(iconX + 2, iconY + 12, iconX + 11, iconY + 3, color);
    display_.drawLine(iconX + 9, iconY + 1, iconX + 12, iconY + 4, color);
    display_.drawLine(iconX, iconY + 12, iconX + 3, iconY + 12, color);
  } else {
    display_.drawFastHLine(iconX + 1, iconY + 2, 11, color);
    display_.drawFastVLine(iconX + 5, iconY, 2, color);
    display_.drawFastVLine(iconX + 8, iconY, 2, color);
    display_.drawRect(iconX + 2, iconY + 4, 9, 9, color);
    display_.drawFastVLine(iconX + 5, iconY + 6, 5, color);
    display_.drawFastVLine(iconX + 8, iconY + 6, 5, color);
  }
  drawTechText(40, y + 12, label, color, 1, 1);
  const uint16_t arrow = destructive ? kSignalRed : (selected ? kWhite : kDim);
  display_.drawLine(214, y + 11, 220, y + 16, arrow);
  display_.drawLine(220, y + 16, 214, y + 21, arrow);
}

void MainMenu::beginFileRename() {
  std::snprintf(fileRenameBuffer_, sizeof(fileRenameBuffer_), "%s", fileSelectedName_);
  keyboardSelected_ = 0;
  fileRenameLowercase_ = false;
  transitionTo(Screen::FileRenameKeyboard, true);
}

void MainMenu::drawFileRenameKeyboard() {
  beginAtomicRender();
  drawCompactPageChrome("RENAME");
  drawKeyboardField(fileRenameBuffer_);
  drawKeyboardGrid();
  drawKeyboardFooter(nullptr, kSoft);
  endAtomicRender();
}

bool MainMenu::keyboardLowercase() const {
  switch (screen_) {
    case Screen::WifiSSIDKeyboard: return ssidKeyboardLowercase_;
    case Screen::WifiPasswordKeyboard: return passwordKeyboardLowercase_;
    case Screen::SwiftPairMessageKeyboard: return swiftPairMessageLowercase_;
    default: return fileRenameLowercase_;
  }
}

void MainMenu::drawKeyboardField(const char* text) {
  if (text == nullptr) text = "";
  display_.fillRect(8, 48, 224, 38, kBlack);
  display_.fillRoundRect(10, 52, 220, 28, 4, kPanel);
  display_.drawRoundRect(10, 52, 220, 28, 4, kBorder);
  const size_t length = std::strlen(text);
  const char* shown = length > 28U ? text + length - 28U : text;
  drawTechText(18, 61, shown, kWhite, 1, 1);
  const int16_t cursorX = static_cast<int16_t>(18 + measureTechText(shown, 1, 1));
  display_.drawFastVLine(std::min<int16_t>(220, static_cast<int16_t>(cursorX + 2)),
                         58, 16, kWhite);
}

void MainMenu::drawKeyboardGrid() {
  for (uint8_t index = 0; index < 42U; ++index) {
    drawKeyboardKey(index, index == keyboardSelected_);
  }
}

void MainMenu::drawKeyboardFooter(const char* rightStatus, uint16_t rightColor) {
  display_.fillRect(0, 276, 240, 44, kBlack);
  drawTechText(12, 280, keyboardLowercase() ? "LOWERCASE" : "UPPERCASE", kSoft, 1, 1);
  const char* hold = "HOLD: CASE";
  drawTechText(static_cast<int16_t>(228 - measureTechText(hold, 1, 1)), 280, hold, kDim, 1, 1);
  drawFooterHints("BOOT: BACK", nullptr);
  if (rightStatus == nullptr || rightStatus[0] == '\0') return;
  drawTechText(static_cast<int16_t>(228 - measureTechText(rightStatus, 1, 1)),
               305, rightStatus, rightColor, 1, 1);
}

void MainMenu::moveKeyboard(int8_t columnDelta, int8_t rowDelta) {
  constexpr int kColumns = 6;
  constexpr int kRows = 7;
  const uint8_t previous = keyboardSelected_;
  int column = static_cast<int>(previous % kColumns);
  int row = static_cast<int>(previous / kColumns);
  if (columnDelta > 0 && column == kColumns - 1) {
    column = 0;
    row += 1;
  } else if (columnDelta < 0 && column == 0) {
    column = kColumns - 1;
    row -= 1;
  } else {
    column += columnDelta;
    row += rowDelta;
  }
  if (row < 0) row += kRows;
  if (row >= kRows) row -= kRows;
  const uint8_t next = static_cast<uint8_t>(row * kColumns + column);
  if (next == previous || next >= 42U) return;
  keyboardSelected_ = next;
  redrawKeyboardKeys(previous, next);
}

void MainMenu::redrawKeyboardKeys(uint8_t previous, uint8_t current) {
  drawKeyboardKey(previous, false);
  drawKeyboardKey(current, current == keyboardSelected_);
  auto origin = [](uint8_t index, int16_t& x, int16_t& y) {
    x = static_cast<int16_t>(10 + (index % 6U) * 37);
    y = static_cast<int16_t>(92 + (index / 6U) * 26);
  };
  int16_t x0 = 0;
  int16_t y0 = 0;
  int16_t x1 = 0;
  int16_t y1 = 0;
  origin(previous, x0, y0);
  origin(current, x1, y1);
  const int16_t left = std::min(x0, x1) - 1;
  const int16_t top = std::min(y0, y1) - 1;
  const int16_t right = std::max(x0, x1) + 35;
  const int16_t bottom = std::max(y0, y1) + 23;
  presentRegion(left, top, static_cast<int16_t>(right - left),
                static_cast<int16_t>(bottom - top));
}

void MainMenu::drawKeyboardKey(uint8_t index, bool selected) {
  if (index >= 42U) return;
  const uint8_t column = static_cast<uint8_t>(index % 6U);
  const uint8_t row = static_cast<uint8_t>(index / 6U);
  const int16_t x = static_cast<int16_t>(10 + column * 37);
  const int16_t y = static_cast<int16_t>(92 + row * 26);
  display_.fillRect(x - 1, y - 1, 36, 24, kBlack);
  const bool confirm = index == 41U;
  const bool remove = index == 40U;
  const uint16_t fill = selected
      ? (confirm ? scaleRgb565(kSignalGreen, 28) : kPanelSelected)
      : kPanel;
  const uint16_t border = confirm
      ? kSignalGreen
      : (selected ? kBorderSelected : kBorder);
  display_.fillRoundRect(x, y, 34, 22, 3, fill);
  display_.drawRoundRect(x, y, 34, 22, 3, border);
  if (selected) {
    display_.fillRect(x + 2, y + 4, 2, 14, confirm ? kSignalGreen : kWhite);
  }
  char label[4] = {0};
  if (index < 26U) {
    label[0] = static_cast<char>((keyboardLowercase() ? 'a' : 'A') + index);
  } else if (index < 36U) {
    label[0] = static_cast<char>('0' + index - 26U);
  } else if (index == 36U) {
    label[0] = '-';
  } else if (index == 37U) {
    label[0] = '_';
  } else if (index == 38U) {
    label[0] = '.';
  } else if (index == 39U) {
    std::snprintf(label, sizeof(label), "%s", "SPC");
  } else if (remove) {
    std::snprintf(label, sizeof(label), "%s", "DEL");
  } else {
    std::snprintf(label, sizeof(label), "%s", "OK");
  }
  const uint16_t textColor = selected ? kWhite
      : (confirm ? kSignalGreen : (remove ? kSoft : kLabel));
  drawCenteredTechText(x + 17, y + 7, label, textColor, 1, 1);
}

void MainMenu::activateKeyboardKey() {
  if (keyboardSelected_ == 41U) {
    if (fileRenameBuffer_[0] == '\0' || fileManagerProvider_ == nullptr) {
      playSoundEvent(SoundEvent::Error, errorChime_);
      return;
    }
    const bool ok = fileManagerProvider_(FileManagerCommand::RenameEntry,
                                         fileSelectedPath_, fileRenameBuffer_, fileManager_);
    playSoundEvent(ok ? SoundEvent::Selection : SoundEvent::Error,
                   ok ? selectionChime_ : errorChime_);
    if (ok) returnToFileManager(true);
    else drawFileRenameKeyboard();
    return;
  }
  if (keyboardSelected_ == 40U) {
    const size_t length = std::strlen(fileRenameBuffer_);
    if (length > 0U) fileRenameBuffer_[length - 1U] = '\0';
    drawFileRenameKeyboard();
    return;
  }
  char value = '\0';
  if (keyboardSelected_ < 26U) value = static_cast<char>((fileRenameLowercase_ ? 'a' : 'A') + keyboardSelected_);
  else if (keyboardSelected_ < 36U) value = static_cast<char>('0' + keyboardSelected_ - 26U);
  else if (keyboardSelected_ == 36U) value = '-';
  else if (keyboardSelected_ == 37U) value = '_';
  else if (keyboardSelected_ == 38U) value = '.';
  else if (keyboardSelected_ == 39U) value = ' ';
  const size_t length = std::strlen(fileRenameBuffer_);
  if (value != '\0' && length + 1U < sizeof(fileRenameBuffer_)) {
    fileRenameBuffer_[length] = value;
    fileRenameBuffer_[length + 1U] = '\0';
  }
  drawFileRenameKeyboard();
}

void MainMenu::beginSSIDKeyboard() {
  const char* currentSSID = getEvilPortalSSID();
  std::snprintf(ssidKeyboardBuffer_, sizeof(ssidKeyboardBuffer_), "%s", currentSSID ? currentSSID : "");
  keyboardSelected_ = 0;
  ssidKeyboardLowercase_ = false;
  transitionTo(Screen::WifiSSIDKeyboard, true);
}

void MainMenu::drawSSIDKeyboard() {
  beginAtomicRender();
  drawCompactPageChrome("PORTAL SSID");
  drawKeyboardField(ssidKeyboardBuffer_);
  drawKeyboardGrid();
  drawKeyboardFooter(nullptr, kSoft);
  endAtomicRender();
}

void MainMenu::activateSSIDKeyboardKey() {
  if (keyboardSelected_ == 41U) {
    // OK button - save the SSID
    if (ssidKeyboardBuffer_[0] == '\0') {
      playSoundEvent(SoundEvent::Error, errorChime_);
      return;
    }
    setEvilPortalSSID(ssidKeyboardBuffer_);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    transitionTo(Screen::WifiConfigSettings, false);
    return;
  }
  if (keyboardSelected_ == 40U) {
    // Backspace
    const size_t length = std::strlen(ssidKeyboardBuffer_);
    if (length > 0U) ssidKeyboardBuffer_[length - 1U] = '\0';
    drawSSIDKeyboard();
    return;
  }
  // Character input
  char value = '\0';
  if (keyboardSelected_ < 26U) value = static_cast<char>((ssidKeyboardLowercase_ ? 'a' : 'A') + keyboardSelected_);
  else if (keyboardSelected_ < 36U) value = static_cast<char>('0' + keyboardSelected_ - 26U);
  else if (keyboardSelected_ == 36U) value = '-';
  else if (keyboardSelected_ == 37U) value = '_';
  else if (keyboardSelected_ == 38U) value = '.';
  else if (keyboardSelected_ == 39U) value = ' ';
  const size_t length = std::strlen(ssidKeyboardBuffer_);
  if (value != '\0' && length + 1U < sizeof(ssidKeyboardBuffer_)) {
    ssidKeyboardBuffer_[length] = value;
    ssidKeyboardBuffer_[length + 1U] = '\0';
  }
  drawSSIDKeyboard();
}

void MainMenu::beginPasswordKeyboard() {
  const char* currentPassword = getEvilPortalPassword();
  std::snprintf(passwordKeyboardBuffer_, sizeof(passwordKeyboardBuffer_), "%s", currentPassword ? currentPassword : "");
  keyboardSelected_ = 0;
  passwordKeyboardLowercase_ = false;
  transitionTo(Screen::WifiPasswordKeyboard, true);
}

void MainMenu::drawPasswordKeyboard() {
  beginAtomicRender();
  drawCompactPageChrome("AP PASSWORD");
  drawKeyboardField(passwordKeyboardBuffer_);
  drawKeyboardGrid();
  const size_t length = std::strlen(passwordKeyboardBuffer_);
  char countMsg[24] = {0};
  uint16_t countColor = kSoft;
  if (length < 8U) {
    std::snprintf(countMsg, sizeof(countMsg), "%u/32 MIN 8",
                  static_cast<unsigned>(length));
    countColor = kSignalRed;
  } else if (length >= 32U) {
    std::snprintf(countMsg, sizeof(countMsg), "%u/32 MAX",
                  static_cast<unsigned>(length));
    countColor = kSignalRed;
  } else {
    std::snprintf(countMsg, sizeof(countMsg), "%u/32 OK",
                  static_cast<unsigned>(length));
    countColor = kSignalGreen;
  }
  drawKeyboardFooter(countMsg, countColor);
  endAtomicRender();
}

void MainMenu::activatePasswordKeyboardKey() {
  const size_t length = std::strlen(passwordKeyboardBuffer_);
  
  if (keyboardSelected_ == 41U) {
    // OK button - validate and save
    if (length < 8) {
      // Too short
      playSoundEvent(SoundEvent::Error, errorChime_);
      std::snprintf(storageMessage_, sizeof(storageMessage_), "PASSWORD TOO SHORT (MIN 8)");
      storageMessageUntil_ = millis() + 3000;
      drawPasswordKeyboard();
      return;
    }
    if (length > 32) {
      // Too long (shouldn't happen, but check anyway)
      playSoundEvent(SoundEvent::Error, errorChime_);
      drawPasswordKeyboard();
      return;
    }
    
    setEvilPortalPassword(passwordKeyboardBuffer_);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    transitionTo(Screen::WifiConfigSettings, false);
    return;
  }
  
  if (keyboardSelected_ == 40U) {
    // Backspace
    if (length > 0) passwordKeyboardBuffer_[length - 1U] = '\0';
    drawPasswordKeyboard();
    return;
  }
  
  // Character input - enforce 32 character maximum
  if (length >= 32) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    drawPasswordKeyboard();
    return;
  }
  
  char value = '\0';
  if (keyboardSelected_ < 26U) value = static_cast<char>((passwordKeyboardLowercase_ ? 'a' : 'A') + keyboardSelected_);
  else if (keyboardSelected_ < 36U) value = static_cast<char>('0' + keyboardSelected_ - 26U);
  else if (keyboardSelected_ == 36U) value = '-';
  else if (keyboardSelected_ == 37U) value = '_';
  else if (keyboardSelected_ == 38U) value = '.';
  else if (keyboardSelected_ == 39U) value = ' ';
  
  if (value != '\0' && length + 1U < sizeof(passwordKeyboardBuffer_)) {
    passwordKeyboardBuffer_[length] = value;
    passwordKeyboardBuffer_[length + 1U] = '\0';
  }
  drawPasswordKeyboard();
}

void MainMenu::beginSwiftPairMessageKeyboard() {
  getSwiftPairMessage(swiftPairMessageBuffer_, sizeof(swiftPairMessageBuffer_));
  resetSwiftPairMessageCounters();
  keyboardSelected_ = 0;
  swiftPairMessageLowercase_ = false;
  transitionTo(Screen::SwiftPairMessageKeyboard, true);
}

void MainMenu::drawSwiftPairMessageKeyboard() {
  beginAtomicRender();
  drawCompactPageChrome("SWIFTPAIR");
  drawKeyboardField(swiftPairMessageBuffer_);
  drawKeyboardGrid();
  char statusText[24] = {0};
  uint16_t statusColor = kDim;
  if (isSwiftPairMessageSendInProgress()) {
    std::snprintf(statusText, sizeof(statusText), "SENDING");
    statusColor = kSoft;
  } else if (!getSwiftPairMessageLastSendSucceeded()) {
    std::snprintf(statusText, sizeof(statusText), "SEND FAILED");
    statusColor = kSignalRed;
  } else {
    const uint32_t successfulSends = getSwiftPairMessageSuccessfulSends();
    if (successfulSends > 0U) {
      std::snprintf(statusText, sizeof(statusText), "%lu SENT",
                    static_cast<unsigned long>(successfulSends));
      statusColor = kSignalGreen;
    }
  }
  drawKeyboardFooter(statusText[0] == '\0' ? nullptr : statusText, statusColor);
  endAtomicRender();
}

void MainMenu::activateSwiftPairMessageKeyboardKey() {
  const size_t length = std::strlen(swiftPairMessageBuffer_);

  if (keyboardSelected_ == 41U) {
    if (length == 0) {
      playSoundEvent(SoundEvent::Error, errorChime_);
      return;
    }
    setSwiftPairMessage(swiftPairMessageBuffer_);
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    bluetoothAttackHandoffPending_ = true;
    bluetoothHandoffReadyAt_ = 0;
    initSwiftPairMessage();
    // Stay on the keyboard. The worker publishes status and the UI loop updates
    // only the bottom-right status region after the asynchronous send changes.
    return;
  }

  if (keyboardSelected_ == 40U) {
    if (length > 0) swiftPairMessageBuffer_[length - 1U] = '\0';
    drawSwiftPairMessageKeyboard();
    return;
  }

  if (length >= sizeof(swiftPairMessageBuffer_) - 1U) {
    playSoundEvent(SoundEvent::Error, errorChime_);
    drawSwiftPairMessageKeyboard();
    return;
  }

  char value = '\0';
  if (keyboardSelected_ < 26U) value = static_cast<char>((swiftPairMessageLowercase_ ? 'a' : 'A') + keyboardSelected_);
  else if (keyboardSelected_ < 36U) value = static_cast<char>('0' + keyboardSelected_ - 26U);
  else if (keyboardSelected_ == 36U) value = '-';
  else if (keyboardSelected_ == 37U) value = '_';
  else if (keyboardSelected_ == 38U) value = '.';
  else if (keyboardSelected_ == 39U) value = ' ';

  if (value != '\0') {
    swiftPairMessageBuffer_[length] = value;
    swiftPairMessageBuffer_[length + 1U] = '\0';
  }
  drawSwiftPairMessageKeyboard();
}

void MainMenu::drawBLEAttackSwiftPairMessage() {
  beginAtomicRender();
  drawCompactPageChrome("SWIFTPAIR MSG");
  drawFittedTechText(12, 48, 216, "CUSTOM WINDOWS PAIRING FLOOD",
                     kSoft, 1, 1);
  display_.fillRect(10, 70, 220, 130, kPanel);
  display_.drawRect(10, 70, 220, 130, kBorder);
  drawTechText(18, 80, "PACKETS SENT", kLabel, 1, 1);
  drawTechText(18, 110, "SCAN RESPONSE NAME", kLabel, 1, 1);
  drawTechText(18, 145, "WINDOWS 10 / 11", RGB565(100, 150, 255), 1, 1);
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
  drawBLEAttackSwiftPairMessageBody();
}

void MainMenu::drawBLEAttackSwiftPairMessageBody() {
  char text[32];
  uint32_t packetsSent = getSwiftPairMessagePacketsSent();
  if (packetsSent > 0) {
    std::snprintf(text, sizeof(text), "%lu sent", static_cast<unsigned long>(packetsSent));
    display_.fillRect(18, 95, 200, 32, kPanel);
    drawTechText(18, 95, text, RGB565(0, 200, 0), 2, 1); // Changed color to green
  } else {
    // If no packets sent, clear the region to ensure nothing is displayed
    display_.fillRect(18, 95, 200, 32, kPanel);
  }
  char message[33] = {0};
  getSwiftPairMessage(message, sizeof(message));
  display_.fillRect(18, 125, 200, 9, kPanel);
  drawFittedTechText(18, 125, 200, message, kWhite, 1, 1);
  display_.fillRect(18, 174, 200, 10, kPanel);
  drawFittedTechText(18, 174, 200,
                     isBLEAttackRunning() ? "RUNNING // CUSTOM MESSAGE" : "ERROR // BLE STOPPED",
                     isBLEAttackRunning() ? kSignalGreen : kSignalRed, 1, 1);
  presentRegion(18, 95, 200, 89);
}

void MainMenu::prepareTextPreviewLines() {
  fileTextLineCount_ = 0;
  const char* text = fileManager_.text;
  const size_t textLength = std::strlen(text);
  size_t position = 0;
  constexpr uint8_t kColumns = 34;
  while (position < textLength && fileTextLineCount_ < 256U) {
    const size_t start = position;
    uint8_t length = 0;
    while (position < textLength && text[position] != '\n' && length < kColumns) {
      ++position;
      ++length;
    }
    fileTextLineOffsets_[fileTextLineCount_] = static_cast<uint16_t>(std::min<size_t>(start, 65535U));
    fileTextLineLengths_[fileTextLineCount_] = length;
    ++fileTextLineCount_;
    if (position < textLength && text[position] == '\n') ++position;
    if (length == 0U && position == start) ++position;
  }
  if (fileTextLineCount_ == 0U) {
    fileTextLineOffsets_[0] = 0;
    fileTextLineLengths_[0] = 0;
    fileTextLineCount_ = 1;
  }
}

void MainMenu::drawFileViewerScreen() {
  beginAtomicRender();
  drawCompactPageChrome("TEXT VIEWER");
  drawFileViewerBody();
  endAtomicRender();
}

void MainMenu::drawFileViewerBody() {
  display_.fillRect(8, 46, 224, 266, kBlack);
  char shownName[31] = {0};
  if (std::strlen(fileManager_.activeName) <= 28U) {
    std::snprintf(shownName, sizeof(shownName), "%.28s", fileManager_.activeName);
  } else {
    std::snprintf(shownName, sizeof(shownName), "%.25s...", fileManager_.activeName);
  }
  drawTechText(12, 50, shownName, kWhite, 1, 1);
  char sizeText[20] = {0};
  std::snprintf(sizeText, sizeof(sizeText), "%llu B",
                static_cast<unsigned long long>(fileManager_.fileSizeBytes));
  drawTechText(228 - measureTechText(sizeText, 1, 1), 50, sizeText, kSoft, 1, 1);
  drawFlatDataSeparator(66, fileManager_.textReadable ? "ASCII STREAM" : "FILE INSPECTION");

  if (!fileManager_.textReadable) {
    display_.drawRect(104, 103, 32, 43, kSoft);
    display_.drawLine(125, 103, 136, 114, kSoft);
    display_.drawFastHLine(109, 122, 16, kDim);
    display_.drawFastHLine(109, 128, 13, kDim);
    drawCenteredTechText(120, 171, "BINARY PREVIEW", kWhite, 1, 1);
    drawCenteredTechText(120, 191, "NOT SUPPORTED", kSoft, 1, 1);
  } else {
    constexpr uint16_t kVisibleRows = 15;
    const char* extension = std::strrchr(fileManager_.activeName, '.');
    const bool csvView = extension != nullptr && strcasecmp(extension, ".csv") == 0;
    if (csvView) display_.drawFastVLine(12, 75, 197, kStatusLine);
    for (uint16_t row = 0; row < kVisibleRows; ++row) {
      const uint16_t lineIndex = static_cast<uint16_t>(fileTextScrollLine_ + row);
      if (lineIndex >= fileTextLineCount_) break;
      char line[36] = {0};
      const uint8_t length = fileTextLineLengths_[lineIndex];
      std::memcpy(line, fileManager_.text + fileTextLineOffsets_[lineIndex], length);
      line[length] = '\0';
      if (csvView && (row & 1U) == 0U) {
        display_.drawFastHLine(16, static_cast<int16_t>(88 + row * 13), 205, kStatusLine);
      }
      drawTechText(18, static_cast<int16_t>(77 + row * 13), line, kLabel, 1, 1);
    }
    if (fileTextLineCount_ > kVisibleRows) {
      const int16_t trackY = 76;
      const int16_t trackH = 198;
      display_.drawFastVLine(227, trackY, trackH, kStatusLine);
      const int16_t thumbH = std::max<int16_t>(16,
          static_cast<int16_t>(trackH * kVisibleRows / fileTextLineCount_));
      const uint16_t maximum = static_cast<uint16_t>(fileTextLineCount_ - kVisibleRows);
      const int16_t thumbY = trackY + static_cast<int16_t>(
          (trackH - thumbH) * fileTextScrollLine_ / maximum);
      display_.fillRoundRect(225, thumbY, 5, thumbH, 2, kSoft);
    }
  }
  drawFlatDataSeparator(281, nullptr);
  drawTechText(12, 287, fileManager_.message,
               fileManager_.textTruncated ? kWhite : kDim, 1, 1);
  drawTechText(12, 302, "UP/DOWN: SCROLL  BOOT: BACK", kDim, 1, 1);
  presentRegion(8, 46, 224, 266);
}

void MainMenu::drawFileDeleteConfirmScreen() {
  beginAtomicRender();
  drawCompactPageChrome("DELETE");
  display_.fillRoundRect(14, 56, 212, 152, 7, kPanel);
  display_.drawRoundRect(14, 56, 212, 152, 7, kSignalRed);
  constexpr int16_t iconX = 114;
  constexpr int16_t iconY = 70;
  display_.drawFastHLine(iconX + 1, iconY + 2, 11, kSignalRed);
  display_.drawFastVLine(iconX + 5, iconY, 2, kSignalRed);
  display_.drawFastVLine(iconX + 8, iconY, 2, kSignalRed);
  display_.drawRect(iconX + 2, iconY + 4, 9, 9, kSignalRed);
  display_.drawFastVLine(iconX + 5, iconY + 6, 5, kSignalRed);
  display_.drawFastVLine(iconX + 8, iconY + 6, 5, kSignalRed);
  drawCenteredTechText(120, 100,
                       fileDeleteMarkedMode_ ? "DELETE MARKED ITEMS?"
                                             : "DELETE THIS ITEM?",
                       kWhite, 1, 1);
  char name[32] = {0};
  if (fileDeleteMarkedMode_) {
    std::snprintf(name, sizeof(name), "%u FILES / FOLDERS",
                  static_cast<unsigned>(fileMarkedCount_));
  } else {
    copyFittedTechText(name, sizeof(name), fileSelectedName_, 180, 1, 1);
  }
  drawCenteredTechText(120, 122, name, kLabel, 1, 1);
  drawCenteredTechText(120, 150, "THIS CANNOT BE UNDONE", kSignalRed, 1, 1);
  drawCenteredTechText(120, 168, "FOLDERS INCLUDE CONTENTS", kSoft, 1, 1);
  drawActionButton(16, 224, 98, "CANCEL", fileDeleteSelected_ == 0);
  drawActionButton(126, 224, 98, "DELETE", fileDeleteSelected_ == 1, true);
  drawFooterHints("L/R: CHOOSE", "SELECT");
  endAtomicRender();
}

void MainMenu::redrawFileDeleteChoice(uint8_t previous, uint8_t current) {
  if (previous == current) return;
  drawActionButton(16, 224, 98, "CANCEL", current == 0);
  drawActionButton(126, 224, 98, "DELETE", current == 1, true);
  presentRegion(14, 222, 212, 40);
}

void MainMenu::returnToFileManager(bool refresh) {
  if (refresh) refreshFileDirectory(fileCurrentPath_, false);
  transitionTo(Screen::FileManager, false);
}

void MainMenu::drawFormatProgressScreen() {
  beginAtomicRender();
  drawCompactPageChrome("FORMAT SD");
  drawFormatProgressBody();
  endAtomicRender();
}

void MainMenu::drawFormatProgressBody() {
  display_.fillRect(8, 47, 224, 265, kBlack);
  drawTechText(12, 54, "// FAT32 QUICK FORMAT", kDim, 1, 1);
  drawTechText(228 - measureTechText("CORE 0 TASK", 1, 1), 54, "CORE 0 TASK", kSoft, 1, 1);
  drawFlatDataSeparator(70, nullptr);

  const int16_t centerX = 120;
  const int16_t centerY = 105;
  for (uint8_t segment = 0; segment < 8U; ++segment) {
    // Keep the subtraction signed. The previous unsigned expression wrapped
    // segments 0 and 1 to ~4.29 billion degrees; at that magnitude a float's
    // ULP exceeds the 3-degree loop step and drawArc() could never advance.
    const float startAngle = static_cast<float>(
        static_cast<int16_t>(segment) * 45 - 90);
    const uint8_t distance = static_cast<uint8_t>((segment + 8U - formatSpinnerFrame_) & 0x07U);
    const uint16_t color = storage_.formatFinished
        ? (storage_.formatSuccess ? kWhite : kSignalRed)
        : (distance < 2U ? kWhite : (distance < 5U ? kSoft : kDim));
    drawArc(centerX, centerY, 22, startAngle + 6.0F, startAngle + 30.0F, color, 3);
  }
  display_.drawFastHLine(96, 105, 48, kStatusLine);
  display_.drawFastVLine(120, 81, 48, kStatusLine);
  if (storage_.formatFinished) {
    if (storage_.formatSuccess) {
      display_.drawLine(109, 105, 117, 113, kWhite);
      display_.drawLine(117, 113, 132, 96, kWhite);
    } else {
      display_.drawLine(111, 96, 129, 114, kSignalRed);
      display_.drawLine(129, 96, 111, 114, kSignalRed);
    }
  }

  drawCenteredTechText(120, 137, storage_.formatStage,
                       storage_.formatFinished && !storage_.formatSuccess ? kSignalRed : kWhite, 1, 1);
  char current[48] = {0};
  if (storage_.formatCurrentItem[0] == '\0') std::snprintf(current, sizeof(current), "%s", "WAITING FOR STORAGE");
  else std::snprintf(current, sizeof(current), "%s", storage_.formatCurrentItem);
  drawCenteredTechText(120, 151, current, kDim, 1, 1);

  display_.drawRect(18, 169, 204, 10, kStatusLine);
  const int16_t fill = static_cast<int16_t>(200U * storage_.formatProgressPercent / 100U);
  if (fill > 0) display_.fillRect(20, 171, fill, 6,
      storage_.formatFinished && !storage_.formatSuccess ? kSignalRed : kWhite);
  char percent[12] = {0};
  std::snprintf(percent, sizeof(percent), "%u%%", storage_.formatProgressPercent);
  drawTechText(18, 185, percent, kWhite, 1, 1);

  char items[42] = {0};
  if (std::strcmp(storage_.formatStage, "NEGOTIATING SPI") == 0) {
    std::snprintf(items, sizeof(items), "%s", "SELECTING FASTEST SAFE BUS");
  } else if (std::strcmp(storage_.formatStage, "FORMATTING FAT32") == 0) {
    std::snprintf(items, sizeof(items), "%s", "LIVE ESTIMATE // DIRECT FAT WRITE");
  } else if (std::strcmp(storage_.formatStage, "BUILDING WORKSPACE") == 0) {
    std::snprintf(items, sizeof(items), "%u WORKSPACE FOLDERS",
                  static_cast<unsigned>(storage_.formatCreatedDirectories));
  } else {
    std::snprintf(items, sizeof(items), "%s", "FAT32 METADATA REBUILD");
  }
  drawTechText(18, 203, items, kSoft, 1, 1);
  if (storage_.formatFailedEntries > 0U) {
    char failures[20] = {0};
    std::snprintf(failures, sizeof(failures), "%u FAILED",
                  static_cast<unsigned>(storage_.formatFailedEntries));
    drawTechText(222 - measureTechText(failures, 1, 1), 203, failures, kSignalRed, 1, 1);
  }

  char eta[38] = {0};
  if (storage_.formatFinished) {
    std::snprintf(eta, sizeof(eta), "%s",
                  storage_.formatSuccess ? "CARD READY // LAYOUT CREATED" : "CHECK CARD / RETRY");
  } else if ((std::strcmp(storage_.formatStage, "FORMATTING FAT32") == 0 ||
              std::strcmp(storage_.formatStage, "CREATING FAT32") == 0) &&
             storage_.formatEtaSeconds == 0U) {
    std::snprintf(eta, sizeof(eta), "%s", "FAT WRITE FINALIZING");
  } else if (std::strcmp(storage_.formatStage, "NEGOTIATING SPI") == 0 ||
             std::strcmp(storage_.formatStage, "BUILDING WORKSPACE") == 0 ||
             storage_.formatEtaSeconds == 0U) {
    std::snprintf(eta, sizeof(eta), "%s", "ETA CALCULATING");
  } else if (storage_.formatEtaSeconds >= 60U) {
    std::snprintf(eta, sizeof(eta), "ETA %lu MIN %02lu SEC",
                  static_cast<unsigned long>(storage_.formatEtaSeconds / 60U),
                  static_cast<unsigned long>(storage_.formatEtaSeconds % 60U));
  } else {
    std::snprintf(eta, sizeof(eta), "ETA %lu SEC",
                  static_cast<unsigned long>(storage_.formatEtaSeconds));
  }
  drawCenteredTechText(120, 225, eta, kLabel, 1, 1);
  drawFlatDataSeparator(242, nullptr);
  drawCenteredTechText(120, 250, "DO NOT REMOVE THE SD CARD", kSoft, 1, 1);
  drawCenteredTechText(120, 271, "/WIFI  /BLE  /SUBGHZ  /GPS", kDim, 1, 1);
  drawCenteredTechText(120, 292, "DIRECT FAT32 FORMAT // MAX 128 GB", kDim, 1, 1);
  // A full-width region is contiguous in the PSRAM canvas and avoids copying
  // almost 60K pixels into the narrow-region staging buffer every frame.
  presentRegion(0, 47, 240, 265);
}

void MainMenu::refreshStorageSnapshot(StorageCommand command) {
  if (storageProvider_ == nullptr) return;
  StorageSnapshot refreshed = storage_;
  storageProvider_(command, refreshed, nullptr);
  storage_ = refreshed;
  sdMounted_ = storage_.sdMounted;
}

void MainMenu::drawStorageScreen() {
  beginAtomicRender();
  drawCompactPageChrome("STORAGE");

  auto formatBytes = [](uint64_t bytes, char* output, size_t outputSize) {
    constexpr uint64_t kMiB = 1024ULL * 1024ULL;
    constexpr uint64_t kGiB = 1024ULL * 1024ULL * 1024ULL;
    if (bytes >= kGiB) {
      const uint64_t hundredths = (bytes * 100ULL + kGiB / 2ULL) / kGiB;
      std::snprintf(output, outputSize, "%llu.%02llu GB",
                    static_cast<unsigned long long>(hundredths / 100ULL),
                    static_cast<unsigned long long>(hundredths % 100ULL));
    } else {
      const uint64_t hundredths = (bytes * 100ULL + kMiB / 2ULL) / kMiB;
      std::snprintf(output, outputSize, "%llu.%02llu MB",
                    static_cast<unsigned long long>(hundredths / 100ULL),
                    static_cast<unsigned long long>(hundredths % 100ULL));
    }
  };

  display_.fillRoundRect(10, 51, 220, 88, 6, kPanel);
  display_.drawRoundRect(10, 51, 220, 88, 6, kBorder);
  drawTechText(18, 61, "MICROSD", kWhite, 1, 1);
  const char* state = storage_.sdMounted ? "MOUNTED" :
      (storage_.sdRecoveryActive ? "RETRYING" :
       (storage_.sdCardRemoved ? "REMOVED" :
        (storage_.sdMountAttempted ? "MOUNT FAILED" : "NOT MOUNTED")));
  const int16_t stateWidth = measureTechText(state, 1, 1);
  drawTechText(222 - stateWidth, 61, state, storage_.sdMounted ? kWhite : kSoft, 1, 1);
  display_.drawFastHLine(16, 79, 208, kStatusLine);

  if (storage_.sdMounted) {
    const uint64_t total = storage_.sdTotalBytes > 0 ? storage_.sdTotalBytes : storage_.sdCardBytes;
    const uint64_t used = storage_.sdUsedBytes;
    const uint64_t freeBytes = total > used ? total - used : 0;
    const uint8_t usedPercent = total > 0 ? static_cast<uint8_t>((used * 100ULL / total) > 100ULL ? 100ULL : (used * 100ULL / total)) : 0;
    char totalText[24], usedText[24], freeText[24], line[34];
    formatBytes(total, totalText, sizeof(totalText));
    formatBytes(used, usedText, sizeof(usedText));
    formatBytes(freeBytes, freeText, sizeof(freeText));
    std::snprintf(line, sizeof(line), "TOTAL %s", totalText);
    drawTechText(18, 89, line, kLabel, 1, 1);
    std::snprintf(line, sizeof(line), "USED %s", usedText);
    drawTechText(18, 105, line, kSoft, 1, 1);
    std::snprintf(line, sizeof(line), "FREE %s", freeText);
    const int16_t lineWidth = measureTechText(line, 1, 1);
    drawTechText(222 - lineWidth, 105, line, kSoft, 1, 1);
    display_.fillRoundRect(18, 124, 204, 7, 3, kBlack);
    display_.drawRoundRect(18, 124, 204, 7, 3, kStatusLine);
    const int16_t fillWidth = static_cast<int16_t>(200U * usedPercent / 100U);
    if (fillWidth > 0) display_.fillRoundRect(20, 126, fillWidth, 3, 1, kWhite);
  } else {
    drawTechText(18, 91, storage_.sdCardRemoved ? "CARD WAS UNPLUGGED" : "CARD COULD NOT MOUNT", kSoft, 1, 1);
    drawTechText(18, 108, storage_.sdRecoveryActive
                              ? "BACKGROUND RETRY IN PROGRESS"
                              : "INSERT CARD // AUTO-RETRY",
                 kLabel, 1, 1);
    display_.drawRoundRect(18, 124, 204, 7, 3, kStatusLine);
  }

  char littleFsLine[42];
  const unsigned littleFsUsedKb = static_cast<unsigned>(
      (storage_.littleFsUsedBytes / 1024ULL) > 99999ULL ? 99999ULL : storage_.littleFsUsedBytes / 1024ULL);
  const unsigned littleFsTotalKb = static_cast<unsigned>(
      (storage_.littleFsTotalBytes / 1024ULL) > 99999ULL ? 99999ULL : storage_.littleFsTotalBytes / 1024ULL);
  std::snprintf(littleFsLine, sizeof(littleFsLine), "LITTLEFS %s  %u/%u KB",
                storage_.littleFsMounted ? "ONLINE" : "OFFLINE",
                littleFsUsedKb, littleFsTotalKb);
  drawTechText(14, 145, littleFsLine, storage_.littleFsMounted ? kLabel : kSoft, 1, 1);
  display_.drawFastHLine(10, 159, 220, kStatusLine);

  for (uint8_t index = 0; index < kStorageActionCount; ++index) {
    drawStorageActionRow(index, index == storageSelected_);
  }

  if (storageMessage_[0] != '\0') {
    display_.fillRect(10, 300, 220, 12, kBlack);
    drawCenteredTechText(120, 302, storageMessage_, kSoft, 1, 1);
  } else {
    drawTechText(12, 304, "BOOT: BACK", kDim, 1, 1);
  }
  endAtomicRender();
}

void MainMenu::drawStorageActionRow(uint8_t index, bool selected) {
  if (index >= kStorageActionCount) return;
  const char* label = "";
  if (index == 0) label = storage_.sdMounted ? "REMOUNT SD" : "MOUNT SD";
  else if (index == 1) label = "UNMOUNT SD";
  else if (index == 2) label = "IMPORT SETTINGS.JSON";
  else if (index == 3) label = "EXPORT SETTINGS.JSON";
  else label = "FORMAT / ERASE SD";
  constexpr int16_t x = 10, w = 220, h = 25;
  const int16_t y = 164 + index * 27;
  display_.fillRect(x - 1, y - 1, w + 2, h + 2, kBlack);
  const bool destructive = index == kStorageActionCount - 1U;
  if (selected) {
    display_.fillRoundRect(x, y, w, h, 4,
        destructive ? scaleRgb565(kSignalRed, 18) : kPanelSelected);
    display_.drawRoundRect(x, y, w, h, 4,
        destructive ? kSignalRed : kBorderSelected);
  } else {
    display_.drawFastHLine(x + 4, y + h - 1, w - 8,
        destructive ? scaleRgb565(kSignalRed, 48) : kStatusLine);
  }
  drawTechText(16, y + 9, label,
               destructive ? kSignalRed : (selected ? kWhite : kLabel), 1, 1);
}

void MainMenu::executeStorageAction() {
  if (storageProvider_ == nullptr) return;
  bool ok = false;
  StorageSnapshot refreshed = storage_;
  if (storageSelected_ == 0) {
    ok = storageProvider_(StorageCommand::Mount, refreshed, nullptr);
    std::snprintf(storageMessage_, sizeof(storageMessage_), "%s", ok ? "SD MOUNTED" : "MOUNT FAILED");
  } else if (storageSelected_ == 1) {
    ok = storageProvider_(StorageCommand::Unmount, refreshed, nullptr);
    std::snprintf(storageMessage_, sizeof(storageMessage_), "%s", ok ? "SD UNMOUNTED" : "NOT MOUNTED");
  } else if (storageSelected_ == 2) {
    UiSettingsSnapshot imported = currentSettingsSnapshot();
    ok = storageProvider_(StorageCommand::ImportSettings, refreshed, &imported);
    if (ok) applyImportedSettings(imported);
    std::snprintf(storageMessage_, sizeof(storageMessage_), "%s", ok ? "SETTINGS IMPORTED" : "IMPORT FAILED");
  } else if (storageSelected_ == 3) {
    UiSettingsSnapshot exported = currentSettingsSnapshot();
    ok = storageProvider_(StorageCommand::ExportSettings, refreshed, &exported);
    std::snprintf(storageMessage_, sizeof(storageMessage_), "%s", ok ? "SETTINGS.JSON SAVED" : "EXPORT FAILED");
  } else {
    formatSelected_ = 0;
    transitionTo(Screen::FormatConfirm, true);
    return;
  }
  storage_ = refreshed;
  sdMounted_ = storage_.sdMounted;
  storageMessageUntil_ = millis() + 2600U;
  if (!ok) {
    playSoundEvent(SoundEvent::Error, errorChime_);
  } else {
    playSoundEvent(SoundEvent::Selection, selectionChime_);
    triggerStatusLedEvent(StatusLedEvent::Success);
  }
  drawStorageScreen();
}

void MainMenu::redrawFormatChoice(uint8_t previous, uint8_t current) {
  if (previous == current) return;
  drawActionButton(16, 224, 98, "CANCEL", current == 0);
  drawActionButton(126, 224, 98, "FORMAT", current == 1, true);
  presentRegion(14, 222, 212, 40);
}

void MainMenu::drawFormatConfirmScreen() {
  beginAtomicRender();
  drawCompactPageChrome("FORMAT SD");
  drawFlatDataSeparator(76, "DESTRUCTIVE STORAGE ACTION");
  drawCenteredTechText(120, 94, "DELETE EVERYTHING?", kWhite, 2, 1);
  drawCenteredTechText(120, 137, "ALL FILES ON THE SD CARD", kSoft, 1, 1);
  drawCenteredTechText(120, 155, "WILL BE PERMANENTLY ERASED", kSoft, 1, 1);
  drawCenteredTechText(120, 178, "THIS CANNOT BE UNDONE", kWhite, 1, 1);
  drawCenteredTechText(120, 196, "OUTPUT: FAT32 // MAXIMUM 128 GB", kDim, 1, 1);
  drawFlatDataSeparator(211, nullptr);
  drawActionButton(16, 224, 98, "CANCEL", formatSelected_ == 0);
  drawActionButton(126, 224, 98, "FORMAT", formatSelected_ == 1, true);
  drawTechText(16, 286, "LEFT/RIGHT CHOOSE  SELECT CONFIRM", kDim, 1, 1);
  drawTechText(16, 302, "BOOT BUTTON: BACK", kDim, 1, 1);
  endAtomicRender();
}

void MainMenu::drawPacked2BitImage(int16_t x, int16_t y, uint16_t width, uint16_t height, const uint8_t* packed) {
  const uint16_t palette[4] = {kBlack, RGB565(78,78,78), RGB565(162,162,162), kWhite};
  for(uint16_t row=0;row<height;++row){
    uint16_t column=0;
    while(column<width){
      const uint32_t pixelIndex=static_cast<uint32_t>(row)*width+column;
      const uint8_t byteValue=pgm_read_byte(packed+(pixelIndex>>2));
      const uint8_t shift=static_cast<uint8_t>(6-((pixelIndex&3U)*2U));
      const uint8_t level=(byteValue>>shift)&0x03U;
      uint16_t run=1;
      while(column+run<width){
        const uint32_t nextIndex=static_cast<uint32_t>(row)*width+column+run;
        const uint8_t nextByte=pgm_read_byte(packed+(nextIndex>>2));
        const uint8_t nextShift=static_cast<uint8_t>(6-((nextIndex&3U)*2U));
        if(((nextByte>>nextShift)&0x03U)!=level)break;
        ++run;
      }
      if(level!=0)display_.drawFastHLine(x+column,y+row,run,palette[level]);
      column+=run;
    }
  }
}

void MainMenu::drawAboutAsciiSkull(int16_t x, int16_t y) {
  display_.fillRect(x,y,kAboutAsciiSkullWidth,kAboutAsciiSkullHeight,kBlack);
  drawPacked2BitImage(x,y,kAboutAsciiSkullWidth,kAboutAsciiSkullHeight,kAboutAsciiSkull2bpp);
}

uint8_t MainMenu::packed2BitLevel(const uint8_t* packed, uint32_t pixelIndex) const {
  const uint8_t byteValue = pgm_read_byte(packed + (pixelIndex >> 2U));
  const uint8_t shift = static_cast<uint8_t>(6U - ((pixelIndex & 3U) * 2U));
  return static_cast<uint8_t>((byteValue >> shift) & 0x03U);
}

void MainMenu::drawSaverAsciiSkullFrame(int16_t x, int16_t y, uint8_t frame) {
  const uint16_t palette[4] = {
      kBlack, RGB565(78,78,78), RGB565(162,162,162), kWhite};

  if (frame >= kSaverAsciiSkullFrameCount) frame = 0;
  const uint8_t* nextPacked = kSaverAsciiSkullFrames2bpp[frame];

  if (!saverAsciiFrameValid_) {
    display_.fillRect(x, y, kSaverAsciiSkullWidth, kSaverAsciiSkullHeight, kBlack);
    drawPacked2BitImage(x, y, kSaverAsciiSkullWidth, kSaverAsciiSkullHeight, nextPacked);
    saverAsciiPreviousFrame_ = frame;
    saverAsciiFrameValid_ = true;
    return;
  }

  const uint8_t* previousPacked =
      kSaverAsciiSkullFrames2bpp[saverAsciiPreviousFrame_];

  // Update only pixels whose 2-bit level changed. Runs are grouped by row so
  // there is no full black clear between frames and therefore no visible flash.
  for (uint16_t row = 0; row < kSaverAsciiSkullHeight; ++row) {
    uint16_t column = 0;
    while (column < kSaverAsciiSkullWidth) {
      const uint32_t pixelIndex =
          static_cast<uint32_t>(row) * kSaverAsciiSkullWidth + column;
      const uint8_t oldLevel = packed2BitLevel(previousPacked, pixelIndex);
      const uint8_t newLevel = packed2BitLevel(nextPacked, pixelIndex);

      if (oldLevel == newLevel) {
        ++column;
        continue;
      }

      uint16_t run = 1;
      while (column + run < kSaverAsciiSkullWidth) {
        const uint32_t nextIndex = static_cast<uint32_t>(row) *
            kSaverAsciiSkullWidth + column + run;
        const uint8_t runOld = packed2BitLevel(previousPacked, nextIndex);
        const uint8_t runNew = packed2BitLevel(nextPacked, nextIndex);
        if (runOld == runNew || runNew != newLevel) break;
        ++run;
      }

      display_.drawFastHLine(x + column, y + row, run, palette[newLevel]);
      column = static_cast<uint16_t>(column + run);
    }
  }

  saverAsciiPreviousFrame_ = frame;
}

void MainMenu::drawAboutScreen() {
  beginAtomicRender();
  drawCompactPageChrome("ABOUT");
  drawAboutAsciiSkull(64,48);
  drawCenteredTechText(120,164,"SKULLBREAKER V2",kWhite,1,1);
  display_.drawFastHLine(44,179,152,kStatusLine);
  drawTechText(16,190,"FIRMWARE: v1.0.4",kLabel,1,1);
  drawTechText(16,206,"BUILD: 2026-11-30",kSoft,1,1);
  drawTechText(16,222,"BOARD: ESP32-S3 N16R8",kSoft,1,1);
  drawTechText(16,238,"BY: ARXHSZ",kSoft,1,1);
  for(uint8_t i=0;i<kAboutActionCount;++i)drawAboutActionRow(i,i==aboutSelected_);
  endAtomicRender();
}

void MainMenu::drawAboutActionRow(uint8_t index, bool selected) {
  if(index>=kAboutActionCount)return;
  constexpr int16_t x=10,w=220,h=27;const int16_t y=258+index*30;
  display_.fillRect(x-1,y-1,w+2,h+2,kBlack);
  const bool destructive = index == 1U;
  const uint16_t accent = destructive ? kSignalRed : kBorderSelected;
  if(selected){
    display_.fillRoundRect(x,y,w,h,4,
        destructive ? scaleRgb565(kSignalRed, 18) : kPanelSelected);
    display_.drawRoundRect(x,y,w,h,4,accent);
  } else {
    display_.drawFastHLine(x+4,y+h-1,w-8,
        destructive ? scaleRgb565(kSignalRed, 50) : kStatusLine);
  }
  drawTechText(16,y+9,kAboutActionLabels[index],
               destructive ? kSignalRed : (selected?kWhite:kLabel),1,1);
  uint16_t c=destructive ? kSignalRed : (selected?kWhite:kDim);
  display_.drawLine(216,y+8,222,y+13,c);display_.drawLine(222,y+13,216,y+18,c);
}



void MainMenu::drawActionButton(
    int16_t x, int16_t y, int16_t width, const char* label, bool selected,
    bool destructive) {
  const uint16_t fill = destructive
      ? (selected ? scaleRgb565(kSignalRed, 22) : scaleRgb565(kSignalRed, 10))
      : (selected ? kPanelSelected : kPanel);
  const uint16_t border = destructive ? kSignalRed
      : (selected ? kBorderSelected : kBorder);
  const uint16_t textColor = destructive ? kSignalRed
      : (selected ? kWhite : kLabel);
  display_.fillRoundRect(x, y, width, 36, 6, fill);
  display_.drawRoundRect(x, y, width, 36, 6, border);
  if (selected) display_.fillRect(x + 3, y + 8, 2, 20,
                                  destructive ? kSignalRed : kWhite);
  drawCenteredTechText(x + width / 2, y + 14, label, textColor, 1, 1);
}

void MainMenu::redrawRebootChoice(uint8_t previous, uint8_t current) {
  if (previous == current) return;
  drawActionButton(16, 224, 98, "CANCEL", current == 0);
  drawActionButton(126, 224, 98, "REBOOT", current == 1);
  presentRegion(14, 222, 212, 40);
}

void MainMenu::drawRebootConfirmScreen() {
  beginAtomicRender();
  drawCompactPageChrome("REBOOT");
  display_.fillRoundRect(14,78,212,116,7,kPanel);display_.drawRoundRect(14,78,212,116,7,kBorder);
  drawCenteredTechText(120,101,"RESTART DEVICE?",kWhite,2,1);
  drawCenteredTechText(120,143,"CURRENT SESSION WILL END",kSoft,1,1);
  drawCenteredTechText(120,162,"SETTINGS ARE SAVED",kSoft,1,1);
  drawActionButton(16,224,98,"CANCEL",rebootSelected_==0);
  drawActionButton(126,224,98,"REBOOT",rebootSelected_==1);
  drawTechText(16,286,"LEFT/RIGHT CHOOSE  SELECT CONFIRM",kDim,1,1);
  drawTechText(16,302,"BOOT BUTTON: BACK",kDim,1,1);
  endAtomicRender();
}

void MainMenu::redrawResetChoice(uint8_t previous, uint8_t current) {
  if (previous == current) return;
  drawActionButton(16, 224, 98, "CANCEL", current == 0);
  drawActionButton(126, 224, 98, "RESET", current == 1, true);
  presentRegion(14, 222, 212, 40);
}

void MainMenu::drawResetConfirmScreen() {
  beginAtomicRender();
  const bool allSettings = resetAction_ == ResetAction::AllSettings;
  drawCompactPageChrome(allSettings ? "RESET SETTINGS" : "RESET PORTAL HTML");
  drawFlatDataSeparator(76, "DESTRUCTIVE ACTION");
  drawCenteredTechText(120, 98,
      allSettings ? "RESET ALL SETTINGS?" : "RESTORE DEFAULT HTML?",
      kWhite, 1, 1);
  if (allSettings) {
    drawCenteredTechText(120, 133, "SAVED UI AND APP SETTINGS", kSoft, 1, 1);
    drawCenteredTechText(120, 151, "WILL RETURN TO DEFAULTS", kSoft, 1, 1);
    drawCenteredTechText(120, 178, "THE DEVICE WILL REBOOT", kSignalRed, 1, 1);
  } else {
    drawCenteredTechText(120, 133, "CUSTOM PORTAL HTML", kSoft, 1, 1);
    drawCenteredTechText(120, 151, "WILL BE REPLACED", kSoft, 1, 1);
    drawCenteredTechText(120, 178, "THIS CANNOT BE UNDONE", kSignalRed, 1, 1);
  }
  drawFlatDataSeparator(203, nullptr);
  drawActionButton(16, 224, 98, "CANCEL", resetSelected_ == 0);
  drawActionButton(126, 224, 98, "RESET", resetSelected_ == 1, true);
  drawTechText(16, 294, "LEFT/RIGHT CHOOSE  SELECT CONFIRM", kDim, 1, 1);
  endAtomicRender();
}



void MainMenu::reset3dSaverState() {
  saver3dShapeFrame_ = 0;
  saverDroneFrame_ = 0;
  saverSceneFrameValid_ = false;
  if (saverSceneFront_ != nullptr) {
    std::memset(saverSceneFront_, 0, kSaverScenePixels);
  }
  if (saverSceneBack_ != nullptr) {
    std::memset(saverSceneBack_, 0, kSaverScenePixels);
  }
}

bool MainMenu::ensureSaverSceneBuffers() {
  if (saverSceneFront_ != nullptr && saverSceneBack_ != nullptr) return true;

  auto allocateBuffer = []() -> uint8_t* {
    uint8_t* buffer = static_cast<uint8_t*>(
        heap_caps_malloc(kSaverScenePixels, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (buffer == nullptr) {
      buffer = static_cast<uint8_t*>(std::malloc(kSaverScenePixels));
    }
    return buffer;
  };

  if (saverSceneFront_ == nullptr) saverSceneFront_ = allocateBuffer();
  if (saverSceneBack_ == nullptr) saverSceneBack_ = allocateBuffer();

  if (saverSceneFront_ == nullptr || saverSceneBack_ == nullptr) {
    Serial.println("[UI] 3D scene buffers unavailable");
    return false;
  }

  std::memset(saverSceneFront_, 0, kSaverScenePixels);
  std::memset(saverSceneBack_, 0, kSaverScenePixels);
  saverSceneFrameValid_ = false;
  Serial.printf("[UI] Saver scene buffers ready: %u bytes\n",
                static_cast<unsigned>(kSaverScenePixels * 2U));
  return true;
}

void MainMenu::clearSaverSceneBack() {
  if (saverSceneBack_ != nullptr) {
    std::memset(saverSceneBack_, 0, kSaverScenePixels);
  }
}

void MainMenu::scenePixel(int16_t x, int16_t y, uint8_t level) {
  if (saverSceneBack_ == nullptr || x < 0 || y < 0 ||
      x >= kSaverSceneWidth || y >= kSaverSceneHeight) {
    return;
  }
  if (level > 3U) level = 3U;
  const size_t offset = static_cast<size_t>(y) * kSaverSceneWidth + x;
  if (level > saverSceneBack_[offset]) saverSceneBack_[offset] = level;
}

void MainMenu::sceneLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                         uint8_t level, uint8_t thickness) {
  int16_t dx = static_cast<int16_t>(std::abs(x1 - x0));
  int16_t sx = x0 < x1 ? 1 : -1;
  int16_t dy = static_cast<int16_t>(-std::abs(y1 - y0));
  int16_t sy = y0 < y1 ? 1 : -1;
  int16_t error = static_cast<int16_t>(dx + dy);
  const int8_t radius = thickness > 1U ? 1 : 0;

  while (true) {
    for (int8_t oy = -radius; oy <= radius; ++oy) {
      for (int8_t ox = -radius; ox <= radius; ++ox) {
        if (radius == 0 || ox == 0 || oy == 0) {
          scenePixel(static_cast<int16_t>(x0 + ox),
                     static_cast<int16_t>(y0 + oy), level);
        }
      }
    }
    if (x0 == x1 && y0 == y1) break;
    const int16_t doubled = static_cast<int16_t>(2 * error);
    if (doubled >= dy) {
      error = static_cast<int16_t>(error + dy);
      x0 = static_cast<int16_t>(x0 + sx);
    }
    if (doubled <= dx) {
      error = static_cast<int16_t>(error + dx);
      y0 = static_cast<int16_t>(y0 + sy);
    }
  }
}

void MainMenu::sceneCircle(int16_t centerX, int16_t centerY, int16_t radius,
                           uint8_t level) {
  int16_t x = radius;
  int16_t y = 0;
  int16_t error = 1 - x;
  while (x >= y) {
    scenePixel(centerX + x, centerY + y, level);
    scenePixel(centerX + y, centerY + x, level);
    scenePixel(centerX - y, centerY + x, level);
    scenePixel(centerX - x, centerY + y, level);
    scenePixel(centerX - x, centerY - y, level);
    scenePixel(centerX - y, centerY - x, level);
    scenePixel(centerX + y, centerY - x, level);
    scenePixel(centerX + x, centerY - y, level);
    ++y;
    if (error < 0) {
      error = static_cast<int16_t>(error + 2 * y + 1);
    } else {
      --x;
      error = static_cast<int16_t>(error + 2 * (y - x) + 1);
    }
  }
}

void MainMenu::sceneTechText(int16_t x, int16_t y, const char* text,
                             uint8_t level, uint8_t scale, uint8_t spacing) {
  if (text == nullptr || scale == 0U) return;
  int16_t cursorX = x;
  for (size_t characterIndex = 0; text[characterIndex] != '\0'; ++characterIndex) {
    const uint8_t* rows = glyphRows(text[characterIndex]);
    for (uint8_t row = 0; row < 7U; ++row) {
      for (uint8_t column = 0; column < 5U; ++column) {
        if ((rows[row] & (1U << (4U - column))) == 0U) continue;
        for (uint8_t sy = 0; sy < scale; ++sy) {
          for (uint8_t sx = 0; sx < scale; ++sx) {
            scenePixel(static_cast<int16_t>(cursorX + column * scale + sx),
                       static_cast<int16_t>(y + row * scale + sy), level);
          }
        }
      }
    }
    cursorX = static_cast<int16_t>(cursorX + 5 * scale + spacing);
  }
}

void MainMenu::sceneCenteredTechText(int16_t centerX, int16_t y,
                                     const char* text, uint8_t level,
                                     uint8_t scale, uint8_t spacing) {
  if (text == nullptr) return;
  const size_t length = std::strlen(text);
  const int16_t width = length == 0U
      ? 0
      : static_cast<int16_t>(length * (5 * scale + spacing) - spacing);
  sceneTechText(static_cast<int16_t>(centerX - width / 2), y, text,
                level, scale, spacing);
}

void MainMenu::presentSaverScene() {
  if (saverSceneFront_ == nullptr || saverSceneBack_ == nullptr) return;
  const uint16_t colors[4] = {
      kBlack, RGB565(40, 40, 40), RGB565(118, 118, 118), kWhite};

  for (int16_t y = 0; y < kSaverSceneHeight; ++y) {
    int16_t x = 0;
    const size_t rowOffset = static_cast<size_t>(y) * kSaverSceneWidth;
    while (x < kSaverSceneWidth) {
      const size_t offset = rowOffset + x;
      if (saverSceneFrameValid_ &&
          saverSceneFront_[offset] == saverSceneBack_[offset]) {
        ++x;
        continue;
      }

      const uint8_t level = saverSceneBack_[offset] & 0x03U;
      const int16_t runStart = x;
      ++x;
      while (x < kSaverSceneWidth) {
        const size_t nextOffset = rowOffset + x;
        if ((saverSceneBack_[nextOffset] & 0x03U) != level) break;
        if (saverSceneFrameValid_ &&
            saverSceneFront_[nextOffset] == saverSceneBack_[nextOffset]) break;
        ++x;
      }

      display_.drawFastHLine(
          static_cast<int16_t>(kSaverSceneX + runStart),
          static_cast<int16_t>(kSaverSceneY + y),
          static_cast<int16_t>(x - runStart), colors[level]);
      std::memcpy(saverSceneFront_ + rowOffset + runStart,
                  saverSceneBack_ + rowOffset + runStart,
                  static_cast<size_t>(x - runStart));
    }
  }
  saverSceneFrameValid_ = true;
  presentRegion(kSaverSceneX, kSaverSceneY, kSaverSceneWidth, kSaverSceneHeight);
}

void MainMenu::render3dSaver(bool cycleShapes) {
  if (!ensureSaverSceneBuffers()) return;
  clearSaverSceneBack();

  const uint32_t frame = saver3dShapeFrame_;
  constexpr uint16_t holdFrames = 82U;
  constexpr uint16_t morphFrames = 108U;
  constexpr uint16_t segmentFrames = holdFrames + morphFrames;

  uint8_t sourceShape = 0U;
  uint8_t targetShape = 0U;
  float morph = 0.0f;
  if (cycleShapes) {
    const uint32_t segment = frame / segmentFrames;
    const uint16_t phase = static_cast<uint16_t>(frame % segmentFrames);
    sourceShape = static_cast<uint8_t>(segment % 3U);
    targetShape = static_cast<uint8_t>((sourceShape + 1U) % 3U);
    if (phase >= holdFrames) {
      morph = smoothMorph(static_cast<float>(phase - holdFrames) /
                          static_cast<float>(morphFrames - 1U));
    }
  }

  // Subtle star field and HUD brackets give the saver the richer, authored
  // feel of a small handheld animation without copying another device's art.
  for (uint8_t star = 0; star < 22U; ++star) {
    const int16_t sx = static_cast<int16_t>((star * 47U + 13U) % 218U + 3U);
    const int16_t sy = static_cast<int16_t>((star * 71U + 19U) % 158U + 18U);
    const uint8_t twinkle = static_cast<uint8_t>((frame / 7U + star * 3U) % 11U);
    scenePixel(sx, sy, twinkle == 0U ? 2U : 1U);
  }

  sceneLine(4, 12, 24, 12, 1); sceneLine(4, 12, 4, 30, 1);
  sceneLine(219, 12, 199, 12, 1); sceneLine(219, 12, 219, 30, 1);
  sceneLine(4, 216, 24, 216, 1); sceneLine(4, 216, 4, 198, 1);
  sceneLine(219, 216, 199, 216, 1); sceneLine(219, 216, 219, 198, 1);

  // Perspective floor grid.
  constexpr int16_t horizonY = 168;
  sceneLine(10, horizonY, 214, horizonY, 1);
  for (int16_t row = 0; row < 5; ++row) {
    int16_t y = static_cast<int16_t>(horizonY + 10 + row * row * 3);
    if (y > 214) y = 214;
    sceneLine(12, y, 212, y, 1);
  }
  for (int16_t ray = -4; ray <= 4; ++ray) {
    sceneLine(112 + ray * 7, horizonY,
              112 + ray * 25, 214, 1);
  }

  SaverVec3 morphed[8];
  for (uint8_t vertex = 0; vertex < 8U; ++vertex) {
    const SaverVec3& from = kMorphTargets[sourceShape][vertex];
    const SaverVec3& to = kMorphTargets[targetShape][vertex];
    morphed[vertex] = {
        lerpFloat(from.x, to.x, morph),
        lerpFloat(from.y, to.y, morph),
        lerpFloat(from.z, to.z, morph)};
  }

  const float basePhase = static_cast<float>(frame) * 0.030f;
  const float angleX = basePhase * 0.63f + 0.30f;
  const float angleY = basePhase + 0.48f;
  const float angleZ = sinf(basePhase * 0.33f) * 0.28f;
  const float sx = sinf(angleX), cx = cosf(angleX);
  const float sy = sinf(angleY), cy = cosf(angleY);
  const float sz = sinf(angleZ), cz = cosf(angleZ);

  int16_t projectedX[8] = {0};
  int16_t projectedY[8] = {0};
  float projectedDepth[8] = {0.0f};
  constexpr float cameraDistance = 4.15f;
  constexpr float projectionScale = 108.0f;
  const int16_t centerX = 112;
  const int16_t centerY = static_cast<int16_t>(111 + sinf(basePhase * 0.45f) * 4.0f);

  for (uint8_t vertex = 0; vertex < 8U; ++vertex) {
    const SaverVec3& source = morphed[vertex];
    const float x1 = source.x;
    const float y1 = source.y * cx - source.z * sx;
    const float z1 = source.y * sx + source.z * cx;
    const float x2 = x1 * cy + z1 * sy;
    const float y2 = y1;
    const float z2 = -x1 * sy + z1 * cy;
    const float x3 = x2 * cz - y2 * sz;
    const float y3 = x2 * sz + y2 * cz;
    const float z3 = z2;
    const float perspective = projectionScale / (cameraDistance - z3);
    projectedX[vertex] = static_cast<int16_t>(lroundf(centerX + x3 * perspective));
    projectedY[vertex] = static_cast<int16_t>(lroundf(centerY + y3 * perspective));
    projectedDepth[vertex] = z3;
  }

  // Orbiting telemetry pips.
  for (uint8_t pip = 0; pip < 3U; ++pip) {
    const float orbit = basePhase * (0.7f + pip * 0.15f) + pip * 2.094f;
    const int16_t px = static_cast<int16_t>(centerX + cosf(orbit) * (72 + pip * 7));
    const int16_t py = static_cast<int16_t>(centerY + sinf(orbit) * (32 + pip * 5));
    sceneCircle(px, py, pip == 0U ? 2 : 1, pip == 0U ? 3U : 2U);
  }

  for (uint8_t edgeIndex = 0;
       edgeIndex < sizeof(kMorphEdges) / sizeof(kMorphEdges[0]);
       ++edgeIndex) {
    const SaverEdge& edge = kMorphEdges[edgeIndex];
    const float fromWeight = static_cast<float>(kMorphEdgeWeights[sourceShape][edgeIndex]);
    const float toWeight = static_cast<float>(kMorphEdgeWeights[targetShape][edgeIndex]);
    const float weight = lerpFloat(fromWeight, toWeight, morph);
    if (weight < 20.0f) continue;

    const float depth = (projectedDepth[edge.a] + projectedDepth[edge.b]) * 0.5f;
    uint8_t level = weight > 185.0f ? 3U : (weight > 72.0f ? 2U : 1U);
    if (depth < -0.25f && level > 1U) --level;
    sceneLine(projectedX[edge.a], projectedY[edge.a],
              projectedX[edge.b], projectedY[edge.b], level,
              (level == 3U && depth > 0.35f) ? 2U : 1U);
  }

  for (uint8_t vertex = 0; vertex < 8U; ++vertex) {
    const uint8_t level = projectedDepth[vertex] >= 0.0f ? 3U : 2U;
    sceneCircle(projectedX[vertex], projectedY[vertex],
                projectedDepth[vertex] > 0.5f ? 2 : 1, level);
  }

  const int16_t scanY = static_cast<int16_t>(48 + (frame * 2U) % 118U);
  sceneLine(35, scanY, 189, scanY, 1);

  char title[40];
  if (!cycleShapes) {
    std::snprintf(title, sizeof(title), "CUBE // VECTOR CORE");
  } else if (morph <= 0.001f) {
    std::snprintf(title, sizeof(title), "%s // STABLE",
                  kMorphShapeNames[sourceShape]);
  } else {
    std::snprintf(title, sizeof(title), "%s > %s  %02u%%",
                  kMorphShapeNames[sourceShape], kMorphShapeNames[targetShape],
                  static_cast<unsigned>(morph * 100.0f));
  }
  sceneCenteredTechText(112, 2, title, 2U, 1U, 1U);
  // Dedicated footer band keeps status text clear of the perspective grid.
  sceneLine(6, 220, 218, 220, 1U);
  sceneTechText(7, 230, "GEOMETRY ENGINE", 1U, 1U, 1U);
  sceneTechText(132, 230, cycleShapes ? "MORPH ONLINE" : "ROTATION LOCK", 1U, 1U, 1U);

  presentSaverScene();
  ++saver3dShapeFrame_;
}

void MainMenu::renderSkullDroneSaver() {
  if (!ensureSaverSceneBuffers()) return;
  clearSaverSceneBack();
  const uint32_t frame = saverDroneFrame_;

  for (uint8_t star = 0; star < 28U; ++star) {
    const int16_t x = static_cast<int16_t>((star * 43U + 17U) % 218U + 3U);
    const int16_t y = static_cast<int16_t>((star * 61U + 29U) % 210U + 8U);
    const uint8_t phase = static_cast<uint8_t>((frame / 9U + star * 5U) % 17U);
    scenePixel(x, y, phase == 0U ? 2U : 1U);
  }

  sceneCenteredTechText(112, 2, "SKULL UNIT // IDLE LOOP", 2U, 1U, 1U);
  sceneLine(8, 15, 216, 15, 1U);

  const float motion = static_cast<float>(frame) * 0.045f;
  const uint32_t segment = frame / 180U;
  const uint16_t segmentPhase = static_cast<uint16_t>(frame % 180U);
  auto targetPoint = [](uint32_t seed, int16_t low, int16_t span) -> int16_t {
    seed ^= seed << 13U; seed ^= seed >> 17U; seed ^= seed << 5U;
    return static_cast<int16_t>(low + static_cast<int16_t>(seed % static_cast<uint32_t>(span)));
  };
  const int16_t fromX = targetPoint(segment + 31U, 52, 120);
  const int16_t toX = targetPoint(segment + 32U, 52, 120);
  const int16_t fromY = targetPoint(segment + 79U, 78, 58);
  const int16_t toY = targetPoint(segment + 80U, 78, 58);
  const float travel = smoothMorph(static_cast<float>(segmentPhase) / 179.0f);
  const int16_t cx = static_cast<int16_t>(fromX + (toX - fromX) * travel);
  const int16_t cy = static_cast<int16_t>(fromY + (toY - fromY) * travel + sinf(motion) * 3.0f);
  const bool blink = (frame % 126U) >= 116U;
  const bool scanActive = segmentPhase > 86U && segmentPhase < 154U;
  const bool scanRight = ((segment * 1103515245U + 12345U) & 1U) != 0U;

  // Antenna and radio pulse.
  sceneLine(cx, cy - 38, cx, cy - 28, 3U);
  sceneCircle(cx, cy - 40, 2, 3U);
  const uint8_t pulse = static_cast<uint8_t>((frame / 8U) % 4U);
  for (uint8_t ring = 1U; ring <= pulse; ++ring) {
    sceneCircle(cx, cy - 40, static_cast<int16_t>(ring * 5), ring == pulse ? 2U : 1U);
  }

  // Skull shell.
  sceneLine(cx - 21, cy - 25, cx - 28, cy - 12, 3U);
  sceneLine(cx - 28, cy - 12, cx - 25, cy + 10, 3U);
  sceneLine(cx - 25, cy + 10, cx - 15, cy + 22, 3U);
  sceneLine(cx - 15, cy + 22, cx - 10, cy + 32, 3U);
  sceneLine(cx - 10, cy + 32, cx + 10, cy + 32, 3U);
  sceneLine(cx + 10, cy + 32, cx + 15, cy + 22, 3U);
  sceneLine(cx + 15, cy + 22, cx + 25, cy + 10, 3U);
  sceneLine(cx + 25, cy + 10, cx + 28, cy - 12, 3U);
  sceneLine(cx + 28, cy - 12, cx + 21, cy - 25, 3U);
  sceneLine(cx + 21, cy - 25, cx + 10, cy - 31, 3U);
  sceneLine(cx + 10, cy - 31, cx - 10, cy - 31, 3U);
  sceneLine(cx - 10, cy - 31, cx - 21, cy - 25, 3U);

  if (blink) {
    sceneLine(cx - 17, cy - 7, cx - 5, cy - 7, 3U, 2U);
    sceneLine(cx + 5, cy - 7, cx + 17, cy - 7, 3U, 2U);
  } else {
    sceneCircle(cx - 11, cy - 7, 7, 3U);
    sceneCircle(cx + 11, cy - 7, 7, 3U);
    sceneCircle(cx - 11, cy - 7, 2, 1U);
    sceneCircle(cx + 11, cy - 7, 2, 1U);
  }
  sceneLine(cx, cy + 2, cx - 4, cy + 9, 2U);
  sceneLine(cx - 4, cy + 9, cx + 4, cy + 9, 2U);
  sceneLine(cx + 4, cy + 9, cx, cy + 2, 2U);
  sceneLine(cx - 11, cy + 18, cx + 11, cy + 18, 3U);
  for (int8_t tooth = -8; tooth <= 8; tooth += 4) {
    sceneLine(cx + tooth, cy + 18, cx + tooth, cy + 28, 2U);
  }

  // Small hover body and animated arms.
  sceneLine(cx - 17, cy + 35, cx + 17, cy + 35, 3U);
  sceneLine(cx - 17, cy + 35, cx - 22, cy + 51, 2U);
  sceneLine(cx + 17, cy + 35, cx + 22, cy + 51, 2U);
  sceneLine(cx - 22, cy + 51, cx + 22, cy + 51, 3U);
  const int16_t handLift = static_cast<int16_t>(sinf(motion * 1.6f) * 8.0f);
  sceneLine(cx - 19, cy + 39, cx - 36, cy + 45 - handLift, 2U);
  sceneCircle(cx - 38, cy + 46 - handLift, 2, 3U);
  sceneLine(cx + 19, cy + 39, cx + 36, cy + 45 + handLift, 2U);
  sceneCircle(cx + 38, cy + 46 + handLift, 2, 3U);

  // Hover wash and optional scan cone.
  sceneLine(cx - 16, cy + 58, cx + 16, cy + 58, 2U);
  sceneLine(cx - 11, cy + 63, cx + 11, cy + 63, 1U);
  if (scanActive) {
    const int16_t beamStart = static_cast<int16_t>(cx + (scanRight ? 16 : -16));
    const int16_t beamEnd = scanRight ? 216 : 8;
    sceneLine(beamStart, cy - 7, beamEnd, cy - 25, 1U);
    sceneLine(beamStart, cy - 7, beamEnd, cy + 12, 1U);
    const int16_t span = static_cast<int16_t>(std::abs(beamEnd - beamStart));
    const int16_t travelPixels = static_cast<int16_t>(
        span * static_cast<int16_t>(segmentPhase - 86U) / 68);
    const int16_t sweepX = static_cast<int16_t>(beamStart + (scanRight ? travelPixels : -travelPixels));
    sceneLine(sweepX, cy - 20, sweepX, cy + 8, 2U);
  }

  const char* status = scanActive ? "RF SNIFF ACTIVE" :
      ((frame / 140U) & 1U ? "NO THREATS FOUND" : "AWAITING SIGNAL");
  sceneCenteredTechText(112, 218, status, scanActive ? 3U : 2U, 1U, 1U);
  sceneTechText(7, 231, "UNIT 02", 1U, 1U, 1U);
  sceneTechText(166, 231, "LINK OK", 1U, 1U, 1U);

  presentSaverScene();
  ++saverDroneFrame_;
}

void MainMenu::drawMatrixGlyph(
    int16_t x, int16_t y, uint8_t glyph, uint16_t color) {
  // Low-memory pseudo-kana bank inspired by the Japanese-character mode in
  // Arduino Digital Rain. These are original 5x7 bitmaps, so the saver gets
  // the angular Matrix look without pulling a full Unicode font into flash.
  static constexpr uint8_t kRainGlyphs[][7] = {
      {0x1F,0x04,0x04,0x1F,0x04,0x04,0x04},
      {0x11,0x1F,0x01,0x07,0x04,0x04,0x0C},
      {0x1F,0x01,0x01,0x0F,0x01,0x01,0x1F},
      {0x04,0x1F,0x04,0x04,0x1F,0x04,0x04},
      {0x10,0x1F,0x02,0x04,0x08,0x10,0x0F},
      {0x1F,0x10,0x17,0x14,0x17,0x10,0x1F},
      {0x01,0x1F,0x05,0x05,0x09,0x11,0x01},
      {0x15,0x15,0x1F,0x04,0x04,0x04,0x0C},
      {0x1F,0x04,0x0E,0x15,0x04,0x04,0x04},
      {0x1C,0x04,0x1F,0x04,0x04,0x08,0x10},
      {0x11,0x11,0x1F,0x01,0x02,0x04,0x18},
      {0x1F,0x10,0x1E,0x02,0x02,0x04,0x18},
      {0x04,0x04,0x1F,0x04,0x0A,0x11,0x01},
      {0x1F,0x01,0x05,0x05,0x09,0x11,0x01},
      {0x08,0x1F,0x09,0x09,0x09,0x01,0x06},
      {0x1F,0x04,0x04,0x04,0x04,0x08,0x10},
      {0x10,0x10,0x1F,0x02,0x04,0x08,0x10},
      {0x1F,0x08,0x08,0x0F,0x08,0x08,0x07},
      {0x02,0x1F,0x12,0x12,0x02,0x04,0x18},
      {0x1F,0x01,0x0F,0x01,0x1F,0x04,0x04},
      {0x11,0x0A,0x04,0x1F,0x04,0x0A,0x11},
      {0x1F,0x10,0x10,0x1E,0x10,0x10,0x0F},
      {0x04,0x0E,0x15,0x04,0x1F,0x04,0x04},
      {0x01,0x07,0x04,0x1F,0x04,0x04,0x18},
  };
  static constexpr char kAsciiGlyphs[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ<>[]{}";
  if ((glyph & 0x03U) == 0U) {
    char text[2] = {kAsciiGlyphs[glyph % (sizeof(kAsciiGlyphs) - 1U)], '\0'};
    drawTechText(x, y, text, color, 1, 0);
    return;
  }
  const uint8_t* rows = kRainGlyphs[glyph %
      (sizeof(kRainGlyphs) / sizeof(kRainGlyphs[0]))];
  for (uint8_t row = 0; row < 7U; ++row) {
    for (uint8_t column = 0; column < 5U; ++column) {
      if ((rows[row] & (1U << (4U - column))) != 0U) {
        display_.drawPixel(x + column, y + row, color);
      }
    }
  }
}

void MainMenu::renderMatrixSaver(bool whiteMode) {
  display_.fillScreen(kBlack);
  constexpr uint8_t kColumns = 24;
  constexpr int16_t kColumnSpacing = 10;
  constexpr int16_t kGlyphSpacing = 11;
  const uint16_t greenHead = RGB565(224, 255, 228);
  const uint16_t greenBright = RGB565(35, 255, 92);
  const uint16_t greenMedium = RGB565(8, 158, 48);
  const uint16_t greenDim = RGB565(0, 58, 18);
  const uint16_t whiteHead = kWhite;
  const uint16_t whiteBright = RGB565(205, 205, 205);
  const uint16_t whiteMedium = RGB565(105, 105, 105);
  const uint16_t whiteDim = RGB565(35, 35, 35);

  for (uint8_t column = 0; column < kColumns; ++column) {
    if (saverMatrixSpeed_[column] == 0U) {
      saverMatrixSpeed_[column] = static_cast<uint8_t>(1U + ((column * 5U + 3U) % 4U));
      saverMatrixTail_[column] = static_cast<uint8_t>(7U + ((column * 7U + 5U) % 10U));
      saverMatrixGlyph_[column] = static_cast<uint8_t>((column * 13U + 17U) % 53U);
      saverMatrixY_[column] = static_cast<int16_t>(-20 - ((column * 37U) % 330U));
    }

    saverMatrixY_[column] = static_cast<int16_t>(
        saverMatrixY_[column] + saverMatrixSpeed_[column] * 3U);
    if (((screenSaverFrame_ + column * 3U) % 5U) == 0U) {
      saverMatrixGlyph_[column] = static_cast<uint8_t>(
          saverMatrixGlyph_[column] + 1U + ((column + screenSaverFrame_) % 7U));
    }
    const int16_t tailBottom = static_cast<int16_t>(
        saverMatrixY_[column] -
        static_cast<int16_t>(saverMatrixTail_[column] - 1U) * kGlyphSpacing);
    // Do not recycle a stream until its final (topmost) tail glyph has moved
    // below the panel. Recycling on the head position cut the visible stream
    // in half as soon as the head crossed the bottom edge.
    if (tailBottom > static_cast<int16_t>(display_.height() + 8)) {
      saverMatrixY_[column] = static_cast<int16_t>(
          -30 - ((column * 29U + screenSaverFrame_ * 11U) % 240U));
      saverMatrixSpeed_[column] = static_cast<uint8_t>(
          1U + ((column * 3U + screenSaverFrame_) % 4U));
      saverMatrixTail_[column] = static_cast<uint8_t>(
          7U + ((column * 11U + screenSaverFrame_) % 10U));
      saverMatrixGlyph_[column] = static_cast<uint8_t>(
          (column * 17U + screenSaverFrame_ * 5U) % 53U);
    }

    const int16_t x = static_cast<int16_t>(column * kColumnSpacing + 1);
    const uint8_t tailLength = saverMatrixTail_[column];
    for (uint8_t tail = 0; tail < tailLength; ++tail) {
      const int16_t y = static_cast<int16_t>(
          saverMatrixY_[column] - static_cast<int16_t>(tail) * kGlyphSpacing);
      if (y < -8 || y > 315) continue;
      uint16_t color;
      if (whiteMode) {
        color = tail == 0 ? whiteHead :
            (tail < 3U ? whiteBright : (tail < 7U ? whiteMedium : whiteDim));
      } else {
        color = tail == 0 ? greenHead :
            (tail < 3U ? greenBright : (tail < 7U ? greenMedium : greenDim));
      }
      const uint8_t glyph = static_cast<uint8_t>(
          saverMatrixGlyph_[column] + tail * 9U + screenSaverFrame_ / 7U);
      drawMatrixGlyph(x, y, glyph, color);
    }
  }
  presentFull();
}

void MainMenu::renderPixelDriftSaver() {
  display_.fillScreen(kBlack);
  for (uint8_t index = 0; index < 40U; ++index) {
    if (saverDriftDx_[index] == 0 && saverDriftDy_[index] == 0) {
      saverDriftX_[index] = static_cast<int16_t>((index * 47U + 19U) % 238U + 1U);
      saverDriftY_[index] = static_cast<int16_t>((index * 71U + 31U) % 318U + 1U);
      saverDriftDx_[index] = static_cast<int8_t>((index & 1U) ? 1 : -1);
      saverDriftDy_[index] = static_cast<int8_t>((index % 3U) ? 1 : -1);
    }
    saverDriftX_[index] = static_cast<int16_t>(saverDriftX_[index] + saverDriftDx_[index]);
    saverDriftY_[index] = static_cast<int16_t>(saverDriftY_[index] + saverDriftDy_[index]);
    if (saverDriftX_[index] <= 1 || saverDriftX_[index] >= 238) saverDriftDx_[index] = static_cast<int8_t>(-saverDriftDx_[index]);
    if (saverDriftY_[index] <= 1 || saverDriftY_[index] >= 318) saverDriftDy_[index] = static_cast<int8_t>(-saverDriftDy_[index]);
    const uint16_t color = (index % 7U == 0U) ? kWhite :
        ((index % 3U == 0U) ? RGB565(38, 220, 96) : kSoft);
    display_.drawPixel(saverDriftX_[index], saverDriftY_[index], color);
    if ((index & 3U) == 0U) display_.drawPixel(saverDriftX_[index] - saverDriftDx_[index], saverDriftY_[index] - saverDriftDy_[index], kDim);
  }
  drawTechText(10, 303, "PIXEL DRIFT // IDLE", kDim, 1, 1);
  presentFull();
}

void MainMenu::renderRadarSaver() {
  display_.fillScreen(kBlack);
  constexpr int16_t centerX = 120;
  constexpr int16_t centerY = 160;
  const uint16_t radar = RGB565(36, 220, 86);
  const uint16_t radarDim = RGB565(10, 72, 30);
  for (int16_t radius = 24; radius <= 104; radius += 20) display_.drawCircle(centerX, centerY, radius, radarDim);
  display_.drawFastHLine(14, centerY, 212, radarDim);
  display_.drawFastVLine(centerX, 54, 212, radarDim);
  const float angle = static_cast<float>(screenSaverFrame_ % 180U) * 2.0f * 3.14159265f / 180.0f;
  const int16_t x = static_cast<int16_t>(centerX + cosf(angle) * 104.0f);
  const int16_t y = static_cast<int16_t>(centerY + sinf(angle) * 104.0f);
  display_.drawLine(centerX, centerY, x, y, radar);
  for (uint8_t target = 0; target < 7U; ++target) {
    const int16_t tx = static_cast<int16_t>(34 + ((target * 61U + 17U) % 172U));
    const int16_t ty = static_cast<int16_t>(74 + ((target * 83U + 29U) % 172U));
    const uint8_t pulse = static_cast<uint8_t>((screenSaverFrame_ + target * 13U) % 28U);
    display_.fillCircle(tx, ty, pulse < 5U ? 3 : 1, pulse < 5U ? kWhite : radar);
  }
  drawCenteredTechText(120, 28, "PASSIVE RADAR SWEEP", kSoft, 1, 1);
  drawCenteredTechText(120, 286, "NO ACTIVE TRANSMISSION", kDim, 1, 1);
  presentFull();
}

void MainMenu::renderStarfieldSaver() {
  display_.fillScreen(kBlack);
  constexpr int16_t centerX = 120;
  constexpr int16_t centerY = 160;
  for (uint8_t star = 0; star < 72U; ++star) {
    const uint32_t seed = star * 1103515245U + 12345U;
    const float angle = static_cast<float>(seed % 628U) / 100.0f;
    const uint16_t phase = static_cast<uint16_t>((screenSaverFrame_ * 3U + star * 17U) % 180U);
    const float radius = 2.0f + static_cast<float>(phase) * 0.74f;
    const int16_t x = static_cast<int16_t>(centerX + cosf(angle) * radius);
    const int16_t y = static_cast<int16_t>(centerY + sinf(angle) * radius * 1.25f);
    if (x < 1 || x > 238 || y < 1 || y > 318) continue;
    const uint16_t color = phase > 120U ? kWhite : (phase > 70U ? kSoft : kDim);
    display_.drawPixel(x, y, color);
    if (phase > 145U) display_.drawPixel(x - static_cast<int16_t>(cosf(angle) * 2.0f), y - static_cast<int16_t>(sinf(angle) * 2.0f), kDim);
  }
  drawCenteredTechText(120, 20, "DEEP FIELD // VECTOR", kDim, 1, 1);
  presentFull();
}

bool MainMenu::loadImportedSaver() {
  saverImportedFrameCount_ = 0;
  std::memset(saverImportedRows_, 0, sizeof(saverImportedRows_));
  std::memset(saverImportedFrames_, 0, sizeof(saverImportedFrames_));
  File file = SD.open("/system/screensavers/custom.txt", FILE_READ);
  if (!file) return false;
  uint8_t frame = 0;
  uint8_t row = 0;
  while (file.available() && frame < 6U) {
    String line = file.readStringUntil('\n');
    line.replace("\r", "");
    if (line == "---") {
      if (row > 0U) {
        saverImportedRows_[frame] = row;
        ++frame;
      }
      row = 0;
      continue;
    }
    if (line.startsWith("#") && row == 0U) continue;
    if (row < 14U) {
      std::snprintf(saverImportedFrames_[frame][row], 33, "%.32s", line.c_str());
      ++row;
    }
  }
  if (frame < 6U && row > 0U) {
    saverImportedRows_[frame] = row;
    ++frame;
  }
  file.close();
  saverImportedFrameCount_ = frame;
  Serial.printf("[UI] Imported %u screen-saver frame%s\n",
                static_cast<unsigned>(frame), frame == 1 ? "" : "s");
  return frame > 0U;
}

void MainMenu::renderImportedSaver() {
  display_.fillScreen(kBlack);
  if (saverImportedFrameCount_ == 0U && !loadImportedSaver()) {
    drawCenteredTechText(120, 112, "NO IMPORTED SAVER", kWhite, 1, 1);
    drawCenteredTechText(120, 140, "/SYSTEM/SCREENSAVERS", kSoft, 1, 1);
    drawCenteredTechText(120, 158, "CUSTOM.TXT", kSoft, 1, 1);
    drawCenteredTechText(120, 198, "SEPARATE FRAMES WITH ---", kDim, 1, 1);
    presentFull();
    return;
  }
  const uint8_t frame = static_cast<uint8_t>((screenSaverFrame_ / 5U) % saverImportedFrameCount_);
  const uint8_t rows = saverImportedRows_[frame];
  const int16_t startY = static_cast<int16_t>(160 - (rows * 12) / 2);
  for (uint8_t row = 0; row < rows; ++row) {
    drawCenteredTechText(120, static_cast<int16_t>(startY + row * 12),
                         saverImportedFrames_[frame][row],
                         (row + frame) % 5U == 0U ? kWhite : RGB565(52, 220, 102), 1, 0);
  }
  presentFull();
}

void MainMenu::drawScreenSaverInitial() {
  beginAtomicRender();
  display_.fillScreen(kBlack);
  reset3dSaverState();
  const uint8_t style=screenSaverStyleIndex_;
  if(style==0){
    drawCenteredTechText(120,18,"SKULLBREAKER // IDLE",kSoft,1,1);display_.drawFastHLine(18,34,204,kStatusLine);
    drawTechText(14,54,"> SYSTEM STANDBY",kWhite,1,1);drawTechText(14,74,"> RADIO TASKS PAUSED",kSoft,1,1);
    drawTechText(14,94,"> DISPLAY ACTIVE",kSoft,1,1);drawTechText(14,114,"> AWAITING INPUT",kWhite,1,1);
    display_.drawFastHLine(14,126,170,kStatusLine);display_.fillRect(14,136,6,8,kWhite);
  } else if(style==1){
    drawSaverAsciiSkullFrame(44,48,0);drawCenteredTechText(120,226,"SYSTEM IDLE",kWhite,1,1);drawCenteredTechText(120,246,"PROJECT SKULLBREAKER",kSoft,1,1);
  } else if(style==2){
    moireAx_=12;moireAy_=28;moireBx_=224;moireBy_=298;
    moireAdx_=1;moireAdy_=1;moireBdx_=-1;moireBdy_=-1;
    moireErasePhase_=false;moireHue_=0;moireFrameCounter_=0;
  } else if(style==3){
    drawCenteredTechText(120,28,"PASSIVE SIGNAL MONITOR",kSoft,1,1);display_.drawRoundRect(14,70,212,128,6,kBorder);display_.drawFastHLine(22,182,196,kDim);drawCenteredTechText(120,220,"SYSTEM IDLE",kWhite,1,1);
  } else if(style==5){
    render3dSaver(false);
  } else if(style==6){
    render3dSaver(true);
  } else if(style==7){
    renderSkullDroneSaver();
  } else if(style==8){
    std::memset(saverMatrixSpeed_, 0, sizeof(saverMatrixSpeed_));
    renderMatrixSaver(false);
  } else if(style==9){
    std::memset(saverMatrixSpeed_, 0, sizeof(saverMatrixSpeed_));
    renderMatrixSaver(true);
  } else if(style==10){
    std::memset(saverDriftDx_, 0, sizeof(saverDriftDx_));
    std::memset(saverDriftDy_, 0, sizeof(saverDriftDy_));
    renderPixelDriftSaver();
  } else if(style==11){
    renderRadarSaver();
  } else if(style==12){
    renderStarfieldSaver();
  } else if(style==13){
    saverImportedFrameCount_ = 0;
    loadImportedSaver();
    renderImportedSaver();
  }
  if(screenSaverPreview_)drawCenteredTechText(120,308,"PRESS ANY KEY TO RETURN",kDim,1,1);
  endAtomicRender();
}

void MainMenu::updateScreenSaverFrame() {
  const uint32_t now=millis();
  uint32_t interval=500;
  if(screenSaverStyleIndex_==1)interval=120;
  else if(screenSaverStyleIndex_==2)interval=44;
  else if(screenSaverStyleIndex_==3)interval=120;
  else if(screenSaverStyleIndex_==4)interval=1000;
  else if(screenSaverStyleIndex_>=5 && screenSaverStyleIndex_<=12)interval=44;
  else if(screenSaverStyleIndex_==13)interval=140;
  if(now-lastScreenSaverFrameAt_<interval)return;
  lastScreenSaverFrameAt_=now;++screenSaverFrame_;
  if(screenSaverStyleIndex_==0){
    display_.fillRect(14,136,6,8,(screenSaverFrame_&1U)?kWhite:kBlack);
    presentRegion(14,136,6,8);
  } else if(screenSaverStyleIndex_==1){
    const uint8_t span=static_cast<uint8_t>(kSaverAsciiSkullFrameCount*2U-2U);
    const uint8_t phase=static_cast<uint8_t>(screenSaverFrame_%span);
    const uint8_t frame=phase<kSaverAsciiSkullFrameCount?phase:static_cast<uint8_t>(span-phase);
    drawSaverAsciiSkullFrame(44,48,frame);
    presentRegion(44,48,kSaverAsciiSkullWidth,kSaverAsciiSkullHeight);
  } else if(screenSaverStyleIndex_==2){
    auto bounce=[](int16_t& value,int8_t& delta,int16_t low,int16_t high){
      value=static_cast<int16_t>(value+delta);
      if(value>=high){value=high;delta=-1;}
      else if(value<=low){value=low;delta=1;}
    };
    // SnarkDesign-style moving endpoints: the line itself walks across the
    // panel and persistent alternating strokes create the interference field.
    for (uint8_t step = 0; step < 4U; ++step) {
      const int16_t previousAx = moireAx_;
      const int16_t previousAy = moireAy_;
      const int16_t previousBx = moireBx_;
      const int16_t previousBy = moireBy_;
      bounce(moireAx_,moireAdx_,2,237);
      bounce(moireAy_,moireAdy_,2,317);
      bounce(moireBx_,moireBdx_,2,237);
      bounce(moireBy_,moireBdy_,2,317);
      if (moireAx_ == moireBx_ && moireAdx_ == moireBdx_) moireAdx_ = static_cast<int8_t>(-moireAdx_);
      if (moireAy_ == moireBy_ && moireAdy_ == moireBdy_) moireAdy_ = static_cast<int8_t>(-moireAdy_);
      if (((moireFrameCounter_ + step * 17U) % 113U) == 0U) moireAdx_ = static_cast<int8_t>(-moireAdx_);
      if (((moireFrameCounter_ + step * 23U) % 149U) == 0U) moireBdy_ = static_cast<int8_t>(-moireBdy_);
      // Persistent color-only strokes. Black erase lines and timed screen
      // clears made the pattern look broken and caused visible random resets.
      const uint16_t color = moireColorWheel(
          static_cast<uint8_t>(moireHue_ + step * 13U));
      // Fill the one-pixel swept strip between consecutive strokes. Parallel
      // Bresenham lines otherwise leave diagonal black pinholes that join into
      // distracting seams as the pattern grows.
      display_.fillTriangle(previousAx, previousAy, previousBx, previousBy,
                            moireBx_, moireBy_, color);
      display_.fillTriangle(previousAx, previousAy, moireAx_, moireAy_,
                            moireBx_, moireBy_, color);
      display_.drawLine(moireAx_, moireAy_, moireBx_, moireBy_, color);
      moireHue_ = static_cast<uint8_t>(moireHue_ + 3U);
      ++moireFrameCounter_;
    }
    presentFull();
  } else if(screenSaverStyleIndex_==3){
    display_.fillRect(20,78,200,102,kBlack);for(uint8_t bar=0;bar<24;++bar){uint8_t value=static_cast<uint8_t>((bar*17U+screenSaverFrame_*11U+(bar%5U)*19U)%88U);int16_t height=8+value;display_.fillRect(23+bar*8,178-height,4,height,(bar+screenSaverFrame_)%7U==0?kWhite:kSoft);}
    presentRegion(20,78,200,102);
  } else if(screenSaverStyleIndex_==5){
    render3dSaver(false);
  } else if(screenSaverStyleIndex_==6){
    render3dSaver(true);
  } else if(screenSaverStyleIndex_==7){
    renderSkullDroneSaver();
  } else if(screenSaverStyleIndex_==8){
    renderMatrixSaver(false);
  } else if(screenSaverStyleIndex_==9){
    renderMatrixSaver(true);
  } else if(screenSaverStyleIndex_==10){
    renderPixelDriftSaver();
  } else if(screenSaverStyleIndex_==11){
    renderRadarSaver();
  } else if(screenSaverStyleIndex_==12){
    renderStarfieldSaver();
  } else if(screenSaverStyleIndex_==13){
    renderImportedSaver();
  }
}



void MainMenu::drawItem(uint8_t index, bool selected) {
  if (index >= kItemCount) {
    return;
  }

  int16_t x;
  int16_t y;
  int16_t width;
  int16_t height;
  itemBounds(index, x, y, width, height);

  const uint16_t background = selected ? kPanelSelected : kPanel;
  const uint16_t border = selected ? kBorderSelected : kBorder;
  const uint16_t labelColor = selected ? kWhite : kLabel;

  display_.fillRoundRect(x, y, width, height, 7, background);
  display_.drawRoundRect(x, y, width, height, 7, border);

  // A single white rail and the brighter border are enough to show focus.
  // The two small gray corner marks from v8 were intentionally removed.
  if (selected) {
    display_.fillRect(x + 3, y + 10, 2, height - 20, kWhite);
  }

  if (index < 6) {
    const int16_t centerX = x + width / 2;
    drawIcon(index, centerX, y + 20, kWhite, background, selected, selected ? animationFrame_ : 0);
    display_.drawFastHLine(x + 15, y + 41, width - 30, kDim);
    drawCenteredTechText(centerX, y + 47, kLabels[index], labelColor, 1, 1);
  } else {
    drawSettingsIcon(x + 79, y + 20, kWhite, background, selected, selected ? animationFrame_ : 0);
    drawTechText(x + 104, y + 17, "SETTINGS", labelColor, 1, 1);
  }
}

uint8_t MainMenu::animationFrameCount(uint8_t index) const {
  switch (index) {
    case 0:
    case 1: return 6;   // Full, reset, four cumulative reveal stages.
    case 2:
    case 3:
    case 5: return 5;   // Full, reset, three cumulative reveal stages.
    case 4: return kToolsWrenchFrameCount;  // Reference wrench performs a compact torque rock.
    case 6: return 16;  // Sixteen-step whole-cog rotation.
    default: return 1;
  }
}

uint32_t MainMenu::animationIntervalMs(uint8_t index) const {
  // Existing WiFi, Bluetooth, Sub-GHz, 2.4 GHz and Files timing is preserved.
  // Tools and Settings use smoother motion while remaining slow enough to read.
  switch (index) {
    case 0: return 420;  // WiFi reveal.
    case 1: return 430;  // Bluetooth trace.
    case 2: return 460;  // Sub-GHz wave propagation.
    case 3: return 390;  // 2.4 GHz level build.
    case 4: return 120;  // Compact wrench torque movement.
    case 5: return 440;  // File data reveal.
    case 6: return 180;  // Slow whole-cog rotation.
    default: return 450;
  }
}

uint32_t MainMenu::animationRepeatDelayMs(uint8_t index) const {
  // The previous build held the completed icon for multiple full frame
  // intervals before restarting. Keep a short, deliberate pause instead.
  switch (index) {
    case 4: return 180;
    case 6: return 180;
    default: return 180;
  }
}

uint8_t MainMenu::animationRestartFrame(uint8_t index) const {
  // Cumulative reveal animations restart at their reset frame, skipping the
  // duplicate fully-visible frame that caused the long pause in v10.
  switch (index) {
    case 0:
    case 1:
    case 2:
    case 3:
    case 5: return 1;
    case 4:
    case 6:
    default: return 0;
  }
}

uint8_t MainMenu::animationVisualStage(uint8_t index, uint8_t frame) const {
  switch (index) {
    case 0:  // Full -> hidden -> dot -> inner -> middle -> full -> hold.
    case 1:  // Full -> stem -> trace each Bluetooth branch -> full -> hold.
      if (frame == 0) return 4;
      if (frame <= 5) return static_cast<uint8_t>(frame - 1U);
      return 4;

    case 2:  // Full -> antenna -> three outward wave bands -> hold.
      if (frame == 0) return 3;
      if (frame <= 4) return static_cast<uint8_t>(frame - 1U);
      return 3;

    case 3:  // Full -> one bar -> two -> three -> four -> hold.
    case 5:  // Full -> empty folder -> three data lines -> hold.
      if (frame == 0) return 3;
      if (frame <= 4) return static_cast<uint8_t>(frame - 1U);
      return 3;

    case 4:
      return static_cast<uint8_t>(frame % 8U);

    case 6:
      return static_cast<uint8_t>(frame % 16U);

    default:
      return 0;
  }
}

void MainMenu::drawAnimationTransition(uint8_t previousFrame, uint8_t nextFrame) {
  int16_t x;
  int16_t y;
  int16_t width;
  int16_t height;
  itemBounds(selected_, x, y, width, height);

  const uint8_t previousStage = animationVisualStage(selected_, previousFrame);
  const uint8_t nextStage = animationVisualStage(selected_, nextFrame);
  if (previousStage == nextStage) {
    return;
  }

  if (selected_ < 6) {
    const int16_t centerX = x + width / 2;
    const int16_t centerY = y + 20;

    if (selected_ == 4) {
      // The thin vector wrench is redrawn inside a compact 31x31 region while
      // it rocks through a small torque motion. The region remains above the
      // card divider and clear of the rounded card edge.
      constexpr int16_t kToolsClearHalf = kToolsWrenchBitmapSize / 2;
      display_.fillRect(
          centerX - kToolsClearHalf,
          centerY - kToolsClearHalf,
          kToolsWrenchBitmapSize,
          kToolsWrenchBitmapSize,
          kPanelSelected);
      drawToolsIcon(centerX, centerY, kWhite, kPanelSelected, true, nextFrame);
      presentRegion(
          centerX - kToolsClearHalf,
          centerY - kToolsClearHalf,
          kToolsWrenchBitmapSize,
          kToolsWrenchBitmapSize);
      return;
    }

    // Cumulative reveal animations normally add only the next primitive.
    // When a sequence returns to its minimal state, erase only the animated
    // strokes—not the whole icon rectangle—so the TFT never flashes a blank
    // block between frames.
    if (nextStage < previousStage) {
      switch (selected_) {
        case 0:
          drawArc(centerX, centerY + 9, 13, 210.0f, 330.0f, kPanelSelected, 2);
          drawArc(centerX, centerY + 9, 9, 210.0f, 330.0f, kPanelSelected, 2);
          drawArc(centerX, centerY + 9, 5, 210.0f, 330.0f, kPanelSelected, 2);
          display_.fillCircle(centerX, centerY + 10, 2, kPanelSelected);
          break;

        case 1:
          drawThickLine(centerX, centerY - 12, centerX + 7, centerY - 6, kPanelSelected);
          drawThickLine(centerX + 7, centerY - 6, centerX - 7, centerY + 6, kPanelSelected);
          drawThickLine(centerX, centerY + 12, centerX + 7, centerY + 6, kPanelSelected);
          drawThickLine(centerX + 7, centerY + 6, centerX - 7, centerY - 6, kPanelSelected);
          // Erasing diagonals can touch the center stem at intersections.
          drawThickLine(centerX, centerY - 12, centerX, centerY + 12, kWhite);
          break;

        case 2: {
          // Erase both side-emitting wavefronts from the antenna tip before
          // the cumulative reveal restarts.
          const int16_t tipY = centerY - 5;
          for (const int16_t radius : {5, 9, 13}) {
            drawArc(centerX, tipY, radius, -58.0f, 58.0f, kPanelSelected, 2);
            drawArc(centerX, tipY, radius, 122.0f, 238.0f, kPanelSelected, 2);
          }
          break;
        }

        case 3:
          display_.fillRect(centerX - 13, centerY - 12, 27, 23, kPanelSelected);
          break;

        case 5:
          display_.drawFastHLine(centerX - 7, centerY + 0, 14, kPanelSelected);
          display_.drawFastHLine(centerX - 7, centerY + 3, 14, kPanelSelected);
          display_.drawFastHLine(centerX - 7, centerY + 6, 14, kPanelSelected);
          break;

        default:
          break;
      }
    }

    drawIcon(selected_, centerX, centerY, kWhite, kPanelSelected, true, nextFrame);
    presentRegion(x, y, width, height);
    return;
  }

  // The whole cog rotates. Redraw only its compact 35x35 icon region; the
  // card, divider and label remain untouched, so the animation stays clean.
  const int16_t centerX = x + 79;
  const int16_t centerY = y + 20;
  display_.fillRect(centerX - 17, centerY - 17, 35, 35, kPanelSelected);
  drawSettingsIcon(centerX, centerY, kWhite, kPanelSelected, true, nextFrame);
  presentRegion(centerX - 17, centerY - 17, 35, 35);
}

void MainMenu::drawIcon(
    uint8_t index,
    int16_t centerX,
    int16_t centerY,
    uint16_t color,
    uint16_t background,
    bool selected,
    uint8_t animationFrame) {
  switch (index) {
    case 0: drawWifiIcon(centerX, centerY, color, selected, animationFrame); break;
    case 1: drawBluetoothIcon(centerX, centerY, color, selected, animationFrame); break;
    case 2: drawSubGhzIcon(centerX, centerY, color, selected, animationFrame); break;
    case 3: draw24GhzIcon(centerX, centerY, color, selected, animationFrame); break;
    case 4: drawToolsIcon(centerX, centerY, color, background, selected, animationFrame); break;
    case 5: drawFilesIcon(centerX, centerY, color, selected, animationFrame); break;
    default: break;
  }
}

void MainMenu::drawArc(
    int16_t cx,
    int16_t cy,
    int16_t radius,
    float startDegrees,
    float endDegrees,
    uint16_t color,
    uint8_t thickness) {
  constexpr float kPi = 3.14159265358979323846f;
  constexpr float kStepDegrees = 3.0f;

  if (radius <= 0 || thickness == 0U || !std::isfinite(startDegrees) ||
      !std::isfinite(endDegrees)) {
    return;
  }
  const float spanDegrees = endDegrees - startDegrees;
  if (spanDegrees < 0.0f || spanDegrees > 360.0f) return;
  // Derive a finite integer iteration count once. Never use an incrementing
  // float as the loop-control variable: very large angles can round
  // `degrees + step` back to `degrees` and create a permanent UI lockup.
  const uint16_t stepCount = static_cast<uint16_t>(
      std::min<float>(120.0f, std::ceil(spanDegrees / kStepDegrees)));
  if (stepCount == 0U) return;

  for (uint8_t band = 0; band < thickness; ++band) {
    const int16_t activeRadius = radius - static_cast<int16_t>(band);
    if (activeRadius <= 0) break;
    float previousX = cx + std::cos(startDegrees * kPi / 180.0f) * activeRadius;
    float previousY = cy + std::sin(startDegrees * kPi / 180.0f) * activeRadius;

    for (uint16_t step = 1U; step <= stepCount; ++step) {
      const float degrees = startDegrees + static_cast<float>(step) * kStepDegrees;
      const float clamped = step == stepCount || degrees > endDegrees
          ? endDegrees : degrees;
      const float nextX = cx + std::cos(clamped * kPi / 180.0f) * activeRadius;
      const float nextY = cy + std::sin(clamped * kPi / 180.0f) * activeRadius;
      display_.drawLine(
          static_cast<int16_t>(std::lround(previousX)),
          static_cast<int16_t>(std::lround(previousY)),
          static_cast<int16_t>(std::lround(nextX)),
          static_cast<int16_t>(std::lround(nextY)),
          color);
      previousX = nextX;
      previousY = nextY;
    }
  }
}

void MainMenu::drawThickLine(
    int16_t x1,
    int16_t y1,
    int16_t x2,
    int16_t y2,
    uint16_t color,
    uint8_t thickness) {
  display_.drawLine(x1, y1, x2, y2, color);
  if (thickness < 2) {
    return;
  }

  const int16_t dx = static_cast<int16_t>(std::abs(x2 - x1));
  const int16_t dy = static_cast<int16_t>(std::abs(y2 - y1));
  if (dx >= dy) {
    display_.drawLine(x1, y1 + 1, x2, y2 + 1, color);
  } else {
    display_.drawLine(x1 + 1, y1, x2 + 1, y2, color);
  }
}

void MainMenu::drawWifiIcon(
    int16_t cx,
    int16_t cy,
    uint16_t color,
    bool selected,
    uint8_t animationFrame) {
  const uint8_t stage = selected ? animationVisualStage(0, animationFrame) : 4;

  // The selected animation intentionally starts fully visible, clears once,
  // then reveals the dot and each WiFi band from the inside outward.
  if (stage >= 4U) {
    drawArc(cx, cy + 9, 13, 210.0f, 330.0f, color, 2);
  }
  if (stage >= 3U) {
    drawArc(cx, cy + 9, 9, 210.0f, 330.0f, color, 2);
  }
  if (stage >= 2U) {
    drawArc(cx, cy + 9, 5, 210.0f, 330.0f, color, 2);
  }
  if (stage >= 1U) {
    display_.fillCircle(cx, cy + 10, 2, color);
  }
}

void MainMenu::drawBluetoothIcon(
    int16_t cx,
    int16_t cy,
    uint16_t color,
    bool selected,
    uint8_t animationFrame) {
  const uint8_t stage = selected ? animationVisualStage(1, animationFrame) : 4;

  // Trace the real Bluetooth rune in a deliberate sequence instead of
  // alternating whole halves, which previously read as flicker.
  drawThickLine(cx, cy - 12, cx, cy + 12, color);
  if (stage >= 1U) {
    drawThickLine(cx, cy - 12, cx + 7, cy - 6, color);
  }
  if (stage >= 2U) {
    drawThickLine(cx + 7, cy - 6, cx - 7, cy + 6, color);
  }
  if (stage >= 3U) {
    drawThickLine(cx, cy + 12, cx + 7, cy + 6, color);
  }
  if (stage >= 4U) {
    drawThickLine(cx + 7, cy + 6, cx - 7, cy - 6, color);
  }
}

void MainMenu::drawSubGhzIcon(
    int16_t cx,
    int16_t cy,
    uint16_t color,
    bool selected,
    uint8_t animationFrame) {
  const uint8_t stage = selected ? animationVisualStage(2, animationFrame) : 3;
  const int16_t tipY = cy - 5;

  // Keep the antenna itself stable. The three cumulative wavefronts now
  // originate beside the antenna tip and expand left and right, which reads
  // as RF leaving the top of the antenna instead of a WiFi symbol underneath.
  display_.fillCircle(cx, tipY, 2, color);
  display_.fillRect(cx - 1, tipY + 2, 3, 14, color);
  display_.drawFastHLine(cx - 5, cy + 11, 11, color);

  auto drawWavePair = [&](int16_t radius) {
    drawArc(cx, tipY, radius, -58.0f, 58.0f, color, 2);
    drawArc(cx, tipY, radius, 122.0f, 238.0f, color, 2);
  };

  if (stage >= 1U) drawWavePair(5);
  if (stage >= 2U) drawWavePair(9);
  if (stage >= 3U) drawWavePair(13);
}

void MainMenu::draw24GhzIcon(
    int16_t cx,
    int16_t cy,
    uint16_t color,
    bool selected,
    uint8_t animationFrame) {
  constexpr int16_t heights[] = {5, 9, 14, 20};
  constexpr int16_t offsets[] = {-11, -5, 1, 7};
  const uint8_t stage = selected ? animationVisualStage(3, animationFrame) : 3;
  const uint8_t visibleBars = static_cast<uint8_t>(stage + 1U);

  for (uint8_t index = 0; index < visibleBars; ++index) {
    display_.fillRect(
        cx + offsets[index],
        cy + 10 - heights[index],
        5,
        heights[index] + 1,
        color);
  }
}

void MainMenu::drawToolsIcon(
    int16_t cx,
    int16_t cy,
    uint16_t color,
    uint16_t background,
    bool selected,
    uint8_t animationFrame) {
  (void)background;
  static constexpr int8_t kRockX[kToolsWrenchFrameCount] = {-1, 0, 1, 1, 0, -1, -1, 0};
  static constexpr int8_t kRockY[kToolsWrenchFrameCount] = {0, -1, -1, 0, 1, 1, 0, 0};
  const uint8_t frame = selected
      ? static_cast<uint8_t>(animationFrame % kToolsWrenchFrameCount)
      : 7U;
  const int16_t originX = static_cast<int16_t>(cx - 15 + kRockX[frame]);
  const int16_t originY = static_cast<int16_t>(cy - 15 + kRockY[frame]);
  for (uint8_t row = 0; row < kToolsWrenchBitmapSize; ++row) {
    const uint32_t bits = kToolsWrenchRows[row];
    for (uint8_t column = 0; column < kToolsWrenchBitmapSize; ++column) {
      if ((bits & (1UL << (30U - column))) != 0U) {
        display_.drawPixel(originX + column, originY + row, color);
      }
    }
  }
}

void MainMenu::drawGpsIcon(
    int16_t cx,
    int16_t cy,
    uint16_t color,
    uint16_t background,
    bool selected,
    uint8_t animationFrame) {
  // Stable filled location pin with a radar-style lock animation inside it.
  // The center dot never disappears; a thin ring expands and contracts around
  // it, which reads as GPS acquisition rather than a blinking light.
  display_.fillCircle(cx, cy - 4, 9, color);
  display_.fillTriangle(cx - 8, cy, cx + 8, cy, cx, cy + 13, color);
  display_.fillCircle(cx, cy - 4, 5, background);
  display_.fillCircle(cx, cy - 4, 1, color);

  if (!selected) {
    display_.drawCircle(cx, cy - 4, 3, color);
    return;
  }

  constexpr uint8_t kLockRadius[6] = {1, 2, 3, 4, 3, 2};
  const uint8_t radius = kLockRadius[animationVisualStage(4, animationFrame)];
  display_.drawCircle(cx, cy - 4, radius, color);

  if (radius == 4U) {
    display_.drawPixel(cx, cy - 9, color);
    display_.drawPixel(cx + 5, cy - 4, color);
    display_.drawPixel(cx, cy + 1, color);
    display_.drawPixel(cx - 5, cy - 4, color);
  }
}

void MainMenu::drawFilesIcon(
    int16_t cx,
    int16_t cy,
    uint16_t color,
    bool selected,
    uint8_t animationFrame) {
  display_.drawLine(cx - 12, cy - 8, cx - 3, cy - 8, color);
  display_.drawLine(cx - 3, cy - 8, cx + 1, cy - 4, color);
  display_.drawLine(cx + 1, cy - 4, cx + 12, cy - 4, color);
  display_.drawLine(cx + 12, cy - 4, cx + 12, cy + 9, color);
  display_.drawLine(cx + 12, cy + 9, cx - 12, cy + 9, color);
  display_.drawLine(cx - 12, cy + 9, cx - 12, cy - 8, color);
  display_.drawFastHLine(cx - 11, cy - 3, 23, color);

  const uint8_t stage = selected ? animationVisualStage(5, animationFrame) : 3;
  if (stage >= 1U) {
    display_.drawFastHLine(cx - 7, cy + 0, 14, color);
  }
  if (stage >= 2U) {
    display_.drawFastHLine(cx - 7, cy + 3, 14, color);
  }
  if (stage >= 3U) {
    display_.drawFastHLine(cx - 7, cy + 6, 14, color);
  }
}

void MainMenu::drawSettingsIcon(
    int16_t cx,
    int16_t cy,
    uint16_t color,
    uint16_t background,
    bool selected,
    uint8_t animationFrame) {
  constexpr float kPi = 3.14159265358979323846f;
  constexpr uint8_t kToothCount = 8;
  constexpr float kRootRadius = 7.0f;
  constexpr float kTipRadius = 12.0f;
  constexpr float kHalfWidth = 1.75f;
  constexpr float kFrameRotationDegrees = 45.0f / 16.0f;
  const uint8_t stage = selected ? animationVisualStage(6, animationFrame) : 0;
  const float rotation = selected ? static_cast<float>(stage) * kFrameRotationDegrees : 0.0f;

  // Thin precision cog: outlined ring, shorter teeth and a smaller center hub.
  // It keeps the existing rotation animation without the previous heavy mass.
  display_.drawCircle(cx, cy, 8, color);
  display_.drawCircle(cx, cy, 7, color);
  for (uint8_t tooth = 0; tooth < kToothCount; ++tooth) {
    const float angle = (rotation + tooth * 45.0f) * kPi / 180.0f;
    const float ux = std::cos(angle), uy = std::sin(angle);
    const float vx = -uy, vy = ux;
    const int16_t x0 = cx + static_cast<int16_t>(std::lround(ux * kRootRadius + vx * kHalfWidth));
    const int16_t y0 = cy + static_cast<int16_t>(std::lround(uy * kRootRadius + vy * kHalfWidth));
    const int16_t x1 = cx + static_cast<int16_t>(std::lround(ux * kTipRadius + vx * kHalfWidth));
    const int16_t y1 = cy + static_cast<int16_t>(std::lround(uy * kTipRadius + vy * kHalfWidth));
    const int16_t x2 = cx + static_cast<int16_t>(std::lround(ux * kTipRadius - vx * kHalfWidth));
    const int16_t y2 = cy + static_cast<int16_t>(std::lround(uy * kTipRadius - vy * kHalfWidth));
    const int16_t x3 = cx + static_cast<int16_t>(std::lround(ux * kRootRadius - vx * kHalfWidth));
    const int16_t y3 = cy + static_cast<int16_t>(std::lround(uy * kRootRadius - vy * kHalfWidth));
    display_.fillTriangle(x0, y0, x1, y1, x2, y2, color);
    display_.fillTriangle(x0, y0, x2, y2, x3, y3, color);
  }
  display_.fillCircle(cx, cy, 3, background);
  display_.drawCircle(cx, cy, 3, color);
}

int16_t MainMenu::measureTechText(
    const char* text,
    uint8_t scale,
    uint8_t spacing) const {
  if (text == nullptr || text[0] == '\0' || scale == 0U) return 0;
  const uint8_t readableSpacing = spacing == 0 ? 1 : spacing;
  const int32_t advance = static_cast<int32_t>(5U * scale) + readableSpacing;
  const int32_t chars = static_cast<int32_t>(std::strlen(text));
  const int32_t width = chars * advance - readableSpacing;
  if (width <= 0) return 0;
  if (width > 32767) return 32767;
  return static_cast<int16_t>(width);
}

void MainMenu::copyFittedTechText(
    char* dest,
    size_t destSize,
    const char* text,
    int16_t maxWidth,
    uint8_t scale,
    uint8_t spacing) const {
  if (dest == nullptr || destSize == 0U) return;
  dest[0] = '\0';
  if (text == nullptr || maxWidth <= 0 || scale == 0U) return;

  char full[96];
  size_t length = 0;
  while (text[length] != '\0' && length + 1U < sizeof(full)) {
    full[length] = text[length];
    ++length;
  }
  full[length] = '\0';
  if (measureTechText(full, scale, spacing) <= maxWidth) {
    std::snprintf(dest, destSize, "%s", full);
    return;
  }

  for (size_t keep = length; keep > 0U; --keep) {
    char trial[100];
    std::snprintf(trial, sizeof(trial), "%.*s...", static_cast<int>(keep), full);
    if (std::strlen(trial) >= destSize) continue;
    if (measureTechText(trial, scale, spacing) <= maxWidth) {
      std::snprintf(dest, destSize, "%s", trial);
      return;
    }
  }

  const char* marks[] = {"...", "..", ".", ""};
  for (const char* mark : marks) {
    if (measureTechText(mark, scale, spacing) <= maxWidth &&
        std::strlen(mark) < destSize) {
      std::snprintf(dest, destSize, "%s", mark);
      return;
    }
  }
}

void MainMenu::drawFittedTechText(
    int16_t x,
    int16_t y,
    int16_t maxWidth,
    const char* text,
    uint16_t color,
    uint8_t scale,
    uint8_t spacing,
    bool alignRight) {
  if (text == nullptr || maxWidth <= 0) return;
  char fitted[96];
  copyFittedTechText(fitted, sizeof(fitted), text, maxWidth, scale, spacing);
  if (fitted[0] == '\0') return;
  const int16_t width = measureTechText(fitted, scale, spacing);
  const int16_t drawX = alignRight
      ? static_cast<int16_t>(x + maxWidth - width) : x;
  drawTechText(drawX, y, fitted, color, scale, spacing);
}

void MainMenu::drawCenteredTechText(
    int16_t centerX,
    int16_t y,
    const char* text,
    uint16_t color,
    uint8_t scale,
    uint8_t spacing) {
  drawTechText(
      centerX - measureTechText(text, scale, spacing) / 2,
      y,
      text,
      color,
      scale,
      spacing);
}

void MainMenu::drawTechText(
    int16_t x,
    int16_t y,
    const char* text,
    uint16_t color,
    uint8_t scale,
    uint8_t spacing) {
  if (text == nullptr || scale == 0U) return;
  constexpr int16_t kDisplayWidth = 240;
  constexpr int16_t kDisplayHeight = 320;
  const int16_t glyphHeight = static_cast<int16_t>(7U * scale);
  if (y >= kDisplayHeight || y + glyphHeight <= 0) return;

  const uint8_t readableSpacing = spacing == 0 ? 1 : spacing;
  int16_t cursorX = x;
  for (const char* current = text; *current != '\0'; ++current) {
    const int16_t glyphWidth = static_cast<int16_t>(5U * scale);
    if (cursorX >= kDisplayWidth) break;
    if (cursorX + glyphWidth > 0) {
      const uint8_t* rows = glyphRows(*current);
      for (uint8_t row = 0; row < 7; ++row) {
        for (uint8_t column = 0; column < 5; ++column) {
          if ((rows[row] & (1U << (4U - column))) == 0) continue;
          const int16_t pixelX = static_cast<int16_t>(cursorX + column * scale);
          const int16_t pixelY = static_cast<int16_t>(y + row * scale);
          if (pixelX >= kDisplayWidth || pixelY >= kDisplayHeight ||
              pixelX + scale <= 0 || pixelY + scale <= 0) {
            continue;
          }
          const int16_t clippedX = std::max<int16_t>(0, pixelX);
          const int16_t clippedY = std::max<int16_t>(0, pixelY);
          const int16_t clippedRight = std::min<int16_t>(kDisplayWidth, pixelX + scale);
          const int16_t clippedBottom = std::min<int16_t>(kDisplayHeight, pixelY + scale);
          display_.fillRect(clippedX, clippedY,
                            clippedRight - clippedX,
                            clippedBottom - clippedY,
                            color);
        }
      }
    }
    cursorX = static_cast<int16_t>(cursorX + glyphWidth + readableSpacing);
  }
}


void MainMenu::refreshWifiSnapshot(WifiCommand command) {
  if (wifiProvider_ == nullptr) return;
  wifiProvider_(command, wifiSnapshot_.tool, wifiSnapshot_);
}

void MainMenu::startSelectedWifiTool() {
  const WifiToolId tool = kWifiMenuTools[wifiSnifferSelected_];
  startLaunchJob(LaunchJob::WifiTool, wifiSnifferSelected_, wifiToolName(tool));
}

void MainMenu::drawWifiHomeRow(uint8_t index, bool selected) {
  if (index >= kWifiHomeItemCount) return;
  const int16_t y = static_cast<int16_t>(70 + index * 58);
  display_.fillRect(10, y, 220, 44, selected ? kPanelSelected : kBlack);
  display_.drawRoundRect(10, y, 220, 44, 3, selected ? kBorderSelected : kBorder);
  display_.fillRect(16, y + 12, 2, 20, selected ? kWhite : kDim);
  drawTechText(26, y + 8, kWifiHomeLabels[index], selected ? kWhite : kLabel, 1, 1);
  drawTechText(26, y + 25, kWifiHomeSubLabels[index], selected ? kSoft : kDim, 1, 1);
  drawTechText(214, y + 18, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawWifiHomeScreen() {
  beginAtomicRender();
  drawCompactPageChrome("WIFI");
  display_.fillCircle(18, 51, 2, kWifiBlue);
  drawTechText(28, 48, "PASSIVE RADIO OPERATIONS", kSoft, 1, 1);
  for (uint8_t index = 0; index < kWifiHomeItemCount; ++index) drawWifiHomeRow(index, index == wifiHomeSelected_);
  const VendorDatabaseStatus db = vendorDatabaseStatus();
  char dbLine[58];
  std::snprintf(dbLine, sizeof(dbLine), "OUI %s // %lu RECORDS", db.sourceLabel,
                static_cast<unsigned long>(db.recordCount));
  drawTechText(14, 218, dbLine, db.crcValid ? kSoft : kSignalRed, 1, 1);
  drawTechText(14, 239, "AUTHORIZED RECEIVE-ONLY WORKFLOW", kDim, 1, 1);
  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(142, 298, "SELECT: OPEN", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawWifiDiagnosticsScreen() {
  beginAtomicRender();
  drawCompactPageChrome("ESP32 RADIO");
  const VendorDatabaseStatus db = vendorDatabaseStatus();
  drawInfoRowColored(57, "WIFI ENGINE", wifiRadioActive() ? "ACTIVE" : "READY / IDLE", kSignalGreen);
  drawInfoRowColored(91, "BLE ENGINE", bluetoothRadioActive() ? "ACTIVE" : "READY / IDLE", kSignalGreen);
  drawInfoRowColored(125, "COEX HANDOFF", "EXCLUSIVE / GUARDED", kSignalGreen);
  drawInfoRow(159, "OUI SOURCE", db.sourceLabel);
  char records[32];
  std::snprintf(records, sizeof(records), "%lu // CRC %s",
                static_cast<unsigned long>(db.recordCount), db.crcValid ? "VALID" : "INVALID");
  drawInfoRowColored(193, "VENDOR DB", records, db.crcValid ? kSignalGreen : kSignalRed);
  drawInfoRowColored(227, "MODE", "PASSIVE RX ONLY", kSignalGreen);
  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawWifiSnifferRow(uint8_t visibleRow, uint8_t itemIndex, bool selected) {
  if (itemIndex >= kWifiSnifferCount) return;
  const int16_t y = static_cast<int16_t>(61 + visibleRow * 28);
  display_.fillRect(10, y, 216, 27, selected ? kPanelSelected : kBlack);
  if (selected) display_.drawRoundRect(10, y, 216, 27, 3, kBorderSelected);
  else display_.drawFastHLine(14, y + 26, 208, kStatusLine);
  char number[4];
  std::snprintf(number, sizeof(number), "%02u", static_cast<unsigned>(itemIndex + 1U));
  drawTechText(18, y + 9, number, selected ? kWhite : kDim, 1, 1);
  drawTechText(44, y + 9, wifiToolName(kWifiMenuTools[itemIndex]), selected ? kWhite : kLabel, 1, 1);
  drawTechText(214, y + 9, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawWifiSnifferMenu() {
  beginAtomicRender();
  drawCompactPageChrome("WIFI SNIFFERS");
  drawFittedTechText(12, 48, 216,
                     kWifiSnifferDescriptions[wifiSnifferSelected_],
                     kSoft, 1, 0);
  for (uint8_t row = 0; row < kWifiVisibleRows; ++row) {
    const uint8_t item = static_cast<uint8_t>(wifiSnifferScroll_ + row);
    if (item < kWifiSnifferCount) {
      drawWifiSnifferRow(row, item, item == wifiSnifferSelected_);
    }
  }
  const int16_t trackY = 62;
  const int16_t trackH = 223;
  display_.drawFastVLine(237, trackY, trackH, kStatusLine);
  const int16_t thumbH = static_cast<int16_t>((trackH * kWifiVisibleRows) / kWifiSnifferCount);
  const int16_t maxScroll = kWifiSnifferCount - kWifiVisibleRows;
  const int16_t thumbY = maxScroll == 0 ? trackY :
      static_cast<int16_t>(trackY + ((trackH - thumbH) * wifiSnifferScroll_) / maxScroll);
  display_.fillRect(236, thumbY, 3, thumbH, kWifiBlue);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(142, 298, "SELECT: START", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawWifiAttackRow(uint8_t visibleRow, uint8_t itemIndex, bool selected) {
  if (itemIndex >= kWifiAttackCount) return;
  const int16_t y = static_cast<int16_t>(61 + visibleRow * 28);
  display_.fillRect(10, y, 216, 27, selected ? kPanelSelected : kBlack);
  if (selected) display_.drawRoundRect(10, y, 216, 27, 3, kBorderSelected);
  else display_.drawFastHLine(14, y + 26, 208, kStatusLine);

  char number[4];
  std::snprintf(number, sizeof(number), "%02u", static_cast<unsigned>(itemIndex + 1U));
  drawTechText(18, y + 9, number, selected ? kWhite : kDim, 1, 1);
  drawTechText(44, y + 9, kWifiAttackLabels[itemIndex], selected ? kWhite : kLabel, 1, 1);
  drawTechText(214, y + 9, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawWifiAttackMenu() {
  beginAtomicRender();
  drawCompactPageChrome("WIFI ATTACKS");
  drawFittedTechText(12, 48, 216,
                     kWifiAttackDescriptions[wifiAttackSelected_],
                     kSoft, 1, 0);
  for (uint8_t row = 0; row < kWifiAttackVisibleRows; ++row) {
    const uint8_t item = static_cast<uint8_t>(wifiAttackScroll_ + row);
    if (item < kWifiAttackCount) {
      drawWifiAttackRow(row, item, item == wifiAttackSelected_);
    }
  }

  if (kWifiAttackCount > kWifiAttackVisibleRows) {
    const int16_t trackY = 62;
    const int16_t trackH = 223;
    display_.drawFastVLine(237, trackY, trackH, kStatusLine);
    int16_t thumbH = static_cast<int16_t>((trackH * kWifiAttackVisibleRows) /
                                          kWifiAttackCount);
    if (thumbH < 12) thumbH = 12;
    const uint8_t maxScroll = kWifiAttackCount - kWifiAttackVisibleRows;
    const int16_t thumbY = static_cast<int16_t>(
        trackY + ((trackH - thumbH) * wifiAttackScroll_) / maxScroll);
    display_.fillRect(236, thumbY, 3, thumbH, kWhite);
  }

  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(132, 298, "SELECT: OPEN", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawWifiEntryList(int16_t topY, uint8_t maxRows) {
  clampWifiToolSelection();
  if (wifiSnapshot_.entryCount == 0) {
    drawCenteredTechText(120, topY + 48,
                         wifiSnapshot_.scanning ? "SNIFFING CHANNELS" : "NO RESULTS YET",
                         kDim, 1, 1);
    return;
  }

  const uint8_t available = wifiSnapshot_.entryCount > wifiToolScroll_
      ? static_cast<uint8_t>(wifiSnapshot_.entryCount - wifiToolScroll_) : 0;
  const uint8_t rows = available < maxRows ? available : maxRows;
  for (uint8_t row = 0; row < rows; ++row) {
    const uint8_t index = static_cast<uint8_t>(wifiToolScroll_ + row);
    const WifiListEntry& entry = wifiSnapshot_.entries[index];
    const bool selected = index == wifiToolSelected_;
    
    const int16_t y = static_cast<int16_t>(topY + row * 30);
    display_.fillRect(10, y, 220, 29, selected ? kPanelSelected : kBlack);
    if (selected) {
      display_.drawRoundRect(10, y, 220, 29, 3, kBorderSelected);
    } else {
      display_.drawFastHLine(14, y + 28, 212, kStatusLine);
    }
    
    char primary[22];
    std::snprintf(primary, sizeof(primary), "%.21s", entry.primary);
    char secondary[31];
    std::snprintf(secondary, sizeof(secondary), "%.30s", entry.secondary);
    while (std::strlen(primary) > 3U && measureTechText(primary, 1, 1) > 168) {
      primary[std::strlen(primary) - 1U] = '\0';
    }
    while (std::strlen(secondary) > 3U && measureTechText(secondary, 1, 1) > 198) {
      secondary[std::strlen(secondary) - 1U] = '\0';
    }
    drawTechText(17, y + 4, primary, selected ? kWhite : kLabel, 1, 1);
    drawTechText(17, y + 16, secondary, selected ? kSoft : kDim, 1, 1);
    char rssi[10];
    std::snprintf(rssi, sizeof(rssi), "%d", static_cast<int>(entry.rssi));
    const int16_t rssiWidth = measureTechText(rssi, 1, 1);
    drawTechText(222 - rssiWidth, y + 4, rssi,
                 selected ? kWifiBlue : kSoft, 1, 1);
  }

  if (wifiSnapshot_.entryCount > maxRows) {
    const int16_t trackY = topY + 1;
    const int16_t trackH = static_cast<int16_t>(maxRows * 30 - 3);
    display_.drawFastVLine(237, trackY, trackH, kStatusLine);
    int16_t thumbH = static_cast<int16_t>((trackH * maxRows) / wifiSnapshot_.entryCount);
    if (thumbH < 10) thumbH = 10;
    const uint8_t maxScroll = static_cast<uint8_t>(wifiSnapshot_.entryCount - maxRows);
    const int16_t thumbY = maxScroll == 0 ? trackY :
        static_cast<int16_t>(trackY + ((trackH - thumbH) * wifiToolScroll_) / maxScroll);
    display_.fillRect(236, thumbY, 3, thumbH, kWifiBlue);
  }
}

void MainMenu::drawWifiRateGraph(int16_t x, int16_t y, int16_t width, int16_t height,
                                 bool signalMode) {
  display_.drawRoundRect(x, y, width, height, 4, kBorder);
  display_.drawFastHLine(x + 1, y + height - 1, width - 2, kStatusLine);
  uint16_t maximum = 1;
  for (uint8_t index = 0; index < 48; ++index) {
    if (wifiSnapshot_.rateGraph[index] > maximum) maximum = wifiSnapshot_.rateGraph[index];
  }
  if (signalMode && maximum < 700) maximum = 700;
  int16_t previousX = x + 4;
  int16_t previousY = y + height - 5;
  for (uint8_t index = 0; index < 48; ++index) {
    const int16_t px = static_cast<int16_t>(x + 4 + (index * (width - 8)) / 47);
    const uint16_t value = wifiSnapshot_.rateGraph[index];
    const int16_t py = static_cast<int16_t>(y + height - 5 -
        (static_cast<uint32_t>(value) * (height - 10)) / maximum);
    if (index > 0) display_.drawLine(previousX, previousY, px, py, kWifiBlue);
    previousX = px;
    previousY = py;
  }
}

void MainMenu::drawWifiChannelGraph(int16_t x, int16_t y, int16_t width, int16_t height) {
  display_.fillRoundRect(x, y, width, height, 4, kBlack);
  display_.drawRoundRect(x, y, width, height, 4, kBorder);
  const int16_t baseline = static_cast<int16_t>(y + height - 18);
  display_.drawFastHLine(x + 3, baseline, width - 6, kStatusLine);
  for (uint8_t channel = 1; channel <= kWifiChannelCount; ++channel) {
    const int16_t cx = static_cast<int16_t>(x + 7 + ((channel - 1U) * (width - 14)) / 12);
    display_.drawFastVLine(cx, y + 4, baseline - y - 5,
                           channel == wifiSnapshot_.channel ? RGB565(22, 30, 38) : RGB565(8, 12, 16));
  }
  for (uint8_t band = 1; band < 4; ++band) {
    const int16_t gy = static_cast<int16_t>(y + 6 + (baseline - y - 8) * band / 4);
    display_.drawFastHLine(x + 4, gy, width - 8, RGB565(10, 13, 17));
  }

  constexpr uint16_t colors[] = {
      RGB565(0, 145, 255), RGB565(0, 220, 205), RGB565(62, 210, 102),
      RGB565(136, 88, 255), RGB565(245, 190, 35), RGB565(255, 82, 66),
      RGB565(46, 122, 238), RGB565(210, 70, 220)};
  constexpr int16_t baseHalfWidth = 24;
  constexpr int16_t topHalfWidth = 7;
  const uint8_t shapes = wifiSnapshot_.entryCount > 18 ? 18 : wifiSnapshot_.entryCount;
  // Weaker APs render first so strong AP outlines remain readable on top.
  for (int16_t reverse = static_cast<int16_t>(shapes) - 1; reverse >= 0; --reverse) {
    const WifiListEntry& entry = wifiSnapshot_.entries[reverse];
    uint8_t channel = 0;
    for (uint8_t candidate = 1; candidate <= kWifiChannelCount; ++candidate) {
      if ((entry.channelMask & (1U << (candidate - 1U))) != 0) { channel = candidate; break; }
    }
    if (channel == 0) continue;
    const int16_t center = static_cast<int16_t>(x + 7 + ((channel - 1U) * (width - 14)) / 12);
    int16_t normalized = static_cast<int16_t>(entry.smoothedRssi == -127 ? entry.rssi : entry.smoothedRssi) + 100;
    if (normalized < 4) normalized = 4;
    if (normalized > 70) normalized = 70;
    const int16_t peakHeight = static_cast<int16_t>(10 + (normalized * (height - 49)) / 70);
    const int16_t topY = static_cast<int16_t>(baseline - peakHeight);
    const int16_t left = center - baseHalfWidth < x + 3 ? x + 3 : center - baseHalfWidth;
    const int16_t right = center + baseHalfWidth > x + width - 4 ? x + width - 4 : center + baseHalfWidth;
    const int16_t flatLeft = center - topHalfWidth;
    const int16_t flatRight = center + topHalfWidth;
    uint8_t colorIndex = 0;
    for (const char* cursor = entry.mac; *cursor != '\0'; ++cursor) {
      colorIndex = static_cast<uint8_t>(colorIndex * 33U + static_cast<uint8_t>(*cursor));
    }
    const uint16_t bright = entry.stale ? kDim : colors[colorIndex % (sizeof(colors) / sizeof(colors[0]))];
    const uint16_t fill = scaleRgb565(bright, entry.stale ? 20 : 26);
    display_.fillTriangle(left, baseline - 1, flatLeft, topY, flatRight, topY, fill);
    display_.fillTriangle(left, baseline - 1, flatRight, topY, right, baseline - 1, fill);
    display_.drawLine(left, baseline, flatLeft, topY, bright);
    display_.drawFastHLine(flatLeft, topY, flatRight - flatLeft + 1, bright);
    display_.drawLine(flatRight, topY, right, baseline, bright);
    display_.drawFastHLine(flatLeft + 1, topY + 2, flatRight - flatLeft - 1,
                           scaleRgb565(bright, 65));

    if (!entry.hidden && entry.primary[0] != '\0' && reverse < 12) {
      char label[8];
      std::snprintf(label, sizeof(label), "%.7s", entry.primary);
      const int16_t labelWidth = measureTechText(label, 1, 1);
      int16_t labelY = static_cast<int16_t>(topY - 10 - ((reverse % 3) * 8));
      if (labelY < y + 4) labelY = y + 4;
      const int16_t labelX = static_cast<int16_t>(center - labelWidth / 2);
      display_.fillRect(labelX - 2, labelY - 1, labelWidth + 4, 9, kBlack);
      drawTechText(labelX, labelY, label, bright, 1, 1);
    }
  }

  for (uint8_t channel = 1; channel <= kWifiChannelCount; ++channel) {
    char number[3];
    std::snprintf(number, sizeof(number), "%u", static_cast<unsigned>(channel));
    const int16_t center = static_cast<int16_t>(x + 7 + ((channel - 1U) * (width - 14)) / 12);
    const int16_t numberWidth = measureTechText(number, 1, 1);
    drawTechText(center - numberWidth / 2, y + height - 10, number,
                 channel == wifiSnapshot_.channel ? kWhite : kDim, 1, 1);
  }
}

void MainMenu::drawWifiChannelOccupancy(int16_t x, int16_t y,
                                          int16_t width, int16_t height) {
  display_.fillRoundRect(x, y, width, height, 4, kBlack);
  display_.drawRoundRect(x, y, width, height, 4, kBorder);
  const int16_t baseline = static_cast<int16_t>(y + height - 19);
  const int16_t graphTop = static_cast<int16_t>(y + 18);
  display_.drawFastHLine(x + 3, baseline, width - 6, kStatusLine);
  for (uint8_t grid = 1; grid < 4; ++grid) {
    const int16_t gy = static_cast<int16_t>(
        graphTop + (baseline - graphTop) * grid / 4);
    display_.drawFastHLine(x + 4, gy, width - 8, RGB565(10, 13, 17));
  }

  uint16_t maximum = 8;
  for (uint8_t channel = 0; channel < kWifiChannelCount; ++channel) {
    if (wifiSnapshot_.channelPeak[channel] > maximum) {
      maximum = wifiSnapshot_.channelPeak[channel];
    }
    if (wifiSnapshot_.channelRate[channel] > maximum) {
      maximum = wifiSnapshot_.channelRate[channel];
    }
  }
  maximum = static_cast<uint16_t>(maximum + maximum / 5U + 1U);

  // Divide the usable card width into thirteen true slots. The old center
  // formula placed CH13 directly on the right border and produced a negative
  // final bar width, which clipped the channel label and top value.
  const int16_t innerLeft = static_cast<int16_t>(x + 5);
  const int16_t innerWidth = static_cast<int16_t>(width - 10);
  const int16_t graphHeight = static_cast<int16_t>(baseline - graphTop);
  for (uint8_t channel = 0; channel < kWifiChannelCount; ++channel) {
    const int16_t slotLeft = static_cast<int16_t>(
        innerLeft + (static_cast<int32_t>(channel) * innerWidth) /
                        kWifiChannelCount);
    const int16_t slotRight = static_cast<int16_t>(
        innerLeft + (static_cast<int32_t>(channel + 1U) * innerWidth) /
                        kWifiChannelCount - 1);
    const int16_t center = static_cast<int16_t>((slotLeft + slotRight) / 2);
    const int16_t left = static_cast<int16_t>(slotLeft + 1);
    const int16_t barWidth = std::max<int16_t>(
        2, static_cast<int16_t>(slotRight - slotLeft - 1));
    const int16_t barHeight = static_cast<int16_t>(
        (static_cast<uint32_t>(wifiSnapshot_.channelRate[channel]) *
         graphHeight) /
        maximum);
    const int16_t peakHeight = static_cast<int16_t>(
        (static_cast<uint32_t>(wifiSnapshot_.channelPeak[channel]) *
         graphHeight) /
        maximum);
    const uint16_t rate = wifiSnapshot_.channelRate[channel];
    const uint16_t color = rate > maximum * 3U / 4U
                               ? kSignalRed
                               : (rate > maximum / 2U
                                      ? kSignalYellow
                                      : (rate > maximum / 5U
                                             ? RGB565(0, 220, 190)
                                             : kWifiBlue));

    if (barHeight > 0) {
      const int16_t top = static_cast<int16_t>(baseline - barHeight);
      display_.fillRect(left, top, barWidth, barHeight,
                        scaleRgb565(color, 34));
      display_.drawFastVLine(left, top, barHeight, color);
      display_.drawFastVLine(static_cast<int16_t>(left + barWidth - 1),
                             top, barHeight, color);
      display_.drawFastHLine(left, top, barWidth, color);
    }
    if (peakHeight > 0) {
      display_.drawFastHLine(left,
                             static_cast<int16_t>(baseline - peakHeight),
                             barWidth, kWhite);
    }

    char apCount[4];
    std::snprintf(apCount, sizeof(apCount), "%u",
                  static_cast<unsigned>(
                      wifiSnapshot_.channelApCount[channel]));
    drawCenteredTechText(center, static_cast<int16_t>(y + 5), apCount,
                         wifiSnapshot_.channelApCount[channel] ? kSoft : kDim,
                         1, 1);

    char number[3];
    std::snprintf(number, sizeof(number), "%u",
                  static_cast<unsigned>(channel + 1U));
    drawCenteredTechText(center, static_cast<int16_t>(baseline + 6), number,
                         channel + 1U == wifiSnapshot_.channel ? kWhite : kDim,
                         1, 1);
    if (channel + 1U == wifiSnapshot_.channel) {
      display_.fillTriangle(center - 2, graphTop - 3, center + 2,
                            graphTop - 3, center, graphTop + 1, kWhite);
    }
  }
}

uint16_t MainMenu::wifiWaterfallColor(uint8_t intensity) const {
  if (intensity < 7) return kBlack;
  const auto blend = [intensity](uint8_t low, uint8_t high,
                                 uint8_t r0, uint8_t g0, uint8_t b0,
                                 uint8_t r1, uint8_t g1, uint8_t b1) {
    const int32_t span = std::max<int32_t>(1, high - low);
    const int32_t t = std::min<int32_t>(span, intensity - low);
    const uint8_t r = static_cast<uint8_t>(r0 +
        (static_cast<int32_t>(r1) - r0) * t / span);
    const uint8_t g = static_cast<uint8_t>(g0 +
        (static_cast<int32_t>(g1) - g0) * t / span);
    const uint8_t b = static_cast<uint8_t>(b0 +
        (static_cast<int32_t>(b1) - b0) * t / span);
    return static_cast<uint16_t>(RGB565(r, g, b));
  };
  if (intensity < 24) return blend(7, 24, 0, 0, 0, 0, 3, 16);
  if (intensity < 48) return blend(24, 48, 0, 3, 16, 0, 12, 52);
  if (intensity < 76) return blend(48, 76, 0, 12, 52, 0, 42, 135);
  if (intensity < 104) return blend(76, 104, 0, 42, 135, 0, 125, 225);
  if (intensity < 132) return blend(104, 132, 0, 125, 225, 0, 225, 235);
  if (intensity < 160) return blend(132, 160, 0, 225, 235, 42, 215, 130);
  if (intensity < 190) return blend(160, 190, 42, 215, 130, 188, 220, 48);
  if (intensity < 218) return blend(190, 218, 188, 220, 48, 255, 174, 30);
  if (intensity < 242) return blend(218, 242, 255, 174, 30, 255, 62, 82);
  return blend(242, 255, 255, 62, 82, 255, 255, 255);
}

uint8_t MainMenu::sampleWaterfallBilinear(const uint8_t* history, uint8_t head,
                                           uint8_t rows, uint8_t historyRows,
                                           uint16_t binCount, uint32_t x256,
                                           uint32_t age256) const {
  if (history == nullptr || rows == 0U || historyRows == 0U || binCount == 0U) {
    return 0U;
  }
  const uint16_t x0 = std::min<uint16_t>(binCount - 1U,
                                         static_cast<uint16_t>(x256 >> 8U));
  const uint16_t x1 = std::min<uint16_t>(binCount - 1U,
                                         static_cast<uint16_t>(x0 + 1U));
  const uint8_t xFraction = static_cast<uint8_t>(x256 & 0xFFU);
  const uint8_t age0 = static_cast<uint8_t>(age256 >> 8U);
  if (age0 >= rows) return 0U;
  const uint8_t age1 = std::min<uint8_t>(rows - 1U,
                                         static_cast<uint8_t>(age0 + 1U));
  const uint8_t ageFraction = static_cast<uint8_t>(age256 & 0xFFU);

  const auto spatialSample = [&](uint8_t age) {
    const uint8_t sourceRow = static_cast<uint8_t>(
        (static_cast<uint16_t>(head) + historyRows - 1U - age) % historyRows);
    const uint8_t* source = history + static_cast<size_t>(sourceRow) * binCount;
    return static_cast<uint8_t>(
        (static_cast<uint16_t>(source[x0]) * (256U - xFraction) +
         static_cast<uint16_t>(source[x1]) * xFraction) >> 8U);
  };
  const uint8_t sample0 = spatialSample(age0);
  const uint8_t sample1 = spatialSample(age1);
  return static_cast<uint8_t>(
      (static_cast<uint16_t>(sample0) * (256U - ageFraction) +
       static_cast<uint16_t>(sample1) * ageFraction) >> 8U);
}

void MainMenu::drawWifiWaterfall(int16_t x, int16_t y, int16_t width, int16_t height) {
  if (width != kWifiWaterfallWidth || height <= 0 || height > 128 || wifiWaterfallHistory_ == nullptr) {
    display_.fillRoundRect(x, y, width, height, 4, kBlack);
    display_.drawRoundRect(x, y, width, height, 4, kBorder);
    drawCenteredTechText(x + width / 2, y + height / 2 - 4,
                         "WATERFALL BUFFER UNAVAILABLE", kDim, 1, 1);
    return;
  }
  const bool packetSniffer = wifiSnapshot_.tool == WifiToolId::PacketSniffer;
  const bool packetModeChanged = packetSniffer && wifiWaterfallInitialized_ &&
      wifiWaterfallAutomatic_ != wifiSnapshot_.automaticChannel;
  const bool manualChannelChanged = packetSniffer &&
      !wifiSnapshot_.automaticChannel && wifiWaterfallInitialized_ &&
      wifiWaterfallChannel_ != wifiSnapshot_.channel;
  const bool newWaterfallSession = !wifiWaterfallInitialized_ ||
      wifiWaterfallTool_ != wifiSnapshot_.tool ||
      packetModeChanged || manualChannelChanged ||
      wifiSnapshot_.waterfallSequence < wifiWaterfallSequence_;
  if (newWaterfallSession) {
    std::memset(wifiWaterfallHistory_, 0,
                static_cast<size_t>(kWifiWaterfallWidth) * 128U);
    wifiWaterfallHead_ = 0;
    wifiWaterfallRows_ = 0;
    // Skip any row produced before the first UI frame. The next live sample
    // becomes row one, so every waterfall opens visibly blank with no trail
    // inherited from a previous tool or previous run.
    wifiWaterfallSequence_ = wifiSnapshot_.waterfallSequence;
    wifiWaterfallTool_ = wifiSnapshot_.tool;
    wifiWaterfallAutomatic_ = wifiSnapshot_.automaticChannel;
    wifiWaterfallChannel_ = wifiSnapshot_.channel;
    wifiWaterfallInitialized_ = true;
  }
  if (wifiSnapshot_.waterfallSequence != wifiWaterfallSequence_) {
    std::memcpy(wifiWaterfallHistory_ +
                    static_cast<size_t>(wifiWaterfallHead_) * kWifiWaterfallWidth,
                wifiSnapshot_.waterfallRow, kWifiWaterfallWidth);
    wifiWaterfallHead_ = static_cast<uint8_t>((wifiWaterfallHead_ + 1U) % 128U);
    if (wifiWaterfallRows_ < 128U) ++wifiWaterfallRows_;
    wifiWaterfallSequence_ = wifiSnapshot_.waterfallSequence;
  }
  display_.fillRect(x, y, width, height, kBlack);
  display_.drawRoundRect(x, y, width, height, 4, kBorder);
  const int16_t innerX = x + 2;
  const int16_t innerY = y + 2;
  const int16_t innerWidth = width - 4;
  const int16_t innerHeight = height - 16;
  if (wifiWaterfallRows_ == 0U) {
    drawCenteredTechText(x + width / 2, y + height / 2 - 6,
                         "WAITING FOR WIFI ACTIVITY", kDim, 1, 0);
  } else {
    for (int16_t row = 0; row < innerHeight; ++row) {
      const uint32_t agePosition = static_cast<uint32_t>(row) * 127U * 256UL /
          std::max<int16_t>(1, innerHeight - 1);
      if ((agePosition >> 8U) >= wifiWaterfallRows_) continue;
      uint16_t runColor = wifiWaterfallColor(sampleWaterfallBilinear(
          wifiWaterfallHistory_, wifiWaterfallHead_, wifiWaterfallRows_, 128U,
          kWifiWaterfallWidth, 0U, agePosition));
      int16_t runStart = 0;
      for (int16_t column = 0; column <= innerWidth; ++column) {
        uint16_t nextColor = static_cast<uint16_t>(~runColor);
        if (column < innerWidth) {
          const uint32_t position = static_cast<uint32_t>(column) *
              (kWifiWaterfallWidth - 1U) * 256UL /
              std::max<int16_t>(1, innerWidth - 1);
          nextColor = wifiWaterfallColor(sampleWaterfallBilinear(
              wifiWaterfallHistory_, wifiWaterfallHead_, wifiWaterfallRows_,
              128U, kWifiWaterfallWidth, position, agePosition));
        }
        if (column == innerWidth || nextColor != runColor) {
          display_.drawFastHLine(innerX + runStart, innerY + row,
                                 column - runStart, runColor);
          runStart = column;
          runColor = nextColor;
        }
      }
    }
  }
  // Channel labels stay in the footer strip, matching the Sub-GHz frequency
  // labels without painting fake grid energy over the SDR-style history.
  for (uint8_t channel = 1; channel <= kWifiChannelCount; ++channel) {
    const int16_t cx = static_cast<int16_t>(x + ((channel - 1U) * (width - 1)) / 12);
    if (channel == 1 || channel == 6 || channel == 11 || channel == 13) {
      char number[3];
      std::snprintf(number, sizeof(number), "%u", static_cast<unsigned>(channel));
      const int16_t labelWidth = measureTechText(number, 1, 1);
      int16_t labelX = static_cast<int16_t>(cx - labelWidth / 2);
      if (labelX < x + 2) labelX = x + 2;
      if (labelX + labelWidth > x + width - 2) {
        labelX = static_cast<int16_t>(x + width - 2 - labelWidth);
      }
      drawTechText(labelX, y + height - 12, number,
                   channel == wifiSnapshot_.channel ? kWhite : RGB565(65, 80, 92), 1, 1);
    }
  }
}

void MainMenu::drawWifiFrameCompositionBar(
    int16_t x, int16_t y, int16_t width, int16_t height) {
  display_.fillRoundRect(x, y, width, height, 3, kBlack);
  display_.drawRoundRect(x, y, width, height, 3,
                         wifiSnapshot_.deauthAlertActive ? kSignalRed : kBorder);
  const uint32_t total = wifiSnapshot_.managementPackets +
      wifiSnapshot_.dataPackets + wifiSnapshot_.controlPackets;
  if (total == 0 || width <= 4 || height <= 4) {
    drawCenteredTechText(x + width / 2, y + 2, "WAITING FOR FRAMES", kDim, 1, 1);
    return;
  }
  const int16_t innerWidth = width - 4;
  int16_t managementWidth = static_cast<int16_t>(
      (static_cast<uint64_t>(wifiSnapshot_.managementPackets) * innerWidth) / total);
  int16_t dataWidth = static_cast<int16_t>(
      (static_cast<uint64_t>(wifiSnapshot_.dataPackets) * innerWidth) / total);
  if (managementWidth < 0) managementWidth = 0;
  if (dataWidth < 0) dataWidth = 0;
  if (managementWidth + dataWidth > innerWidth) dataWidth = innerWidth - managementWidth;
  const int16_t controlWidth = innerWidth - managementWidth - dataWidth;
  int16_t cursor = x + 2;
  if (managementWidth > 0) {
    display_.fillRect(cursor, y + 2, managementWidth, height - 4, kWifiBlue);
    cursor += managementWidth;
  }
  if (dataWidth > 0) {
    display_.fillRect(cursor, y + 2, dataWidth, height - 4, kSignalGreen);
    cursor += dataWidth;
  }
  if (controlWidth > 0) {
    display_.fillRect(cursor, y + 2, controlWidth, height - 4, kSignalYellow);
  }
}

void MainMenu::drawWifiDistanceBar(int16_t x, int16_t y, int16_t width,
                                   int8_t rssi, uint16_t distanceDm) {
  display_.fillRoundRect(x, y, width, 12, 3, kBlack);
  display_.drawRoundRect(x, y, width, 12, 3, kBorder);
  int16_t normalized = static_cast<int16_t>(rssi) + 95;
  if (normalized < 0) normalized = 0;
  if (normalized > 60) normalized = 60;
  const int16_t fillWidth = static_cast<int16_t>((width - 4) * normalized / 60);
  const uint16_t color = rssi >= -55 ? kSignalGreen :
                         (rssi >= -72 ? kSignalYellow : kSignalRed);
  if (fillWidth > 0) display_.fillRoundRect(x + 2, y + 2, fillWidth, 8, 2, color);
  char distance[24];
  std::snprintf(distance, sizeof(distance), "EST %u.%u M",
                static_cast<unsigned>(distanceDm / 10U),
                static_cast<unsigned>(distanceDm % 10U));
  drawTechText(x, y + 17, "FAR", kDim, 1, 1);
  const int16_t distanceWidth = measureTechText(distance, 1, 1);
  drawTechText(x + width - distanceWidth, y + 17, distance, color, 1, 1);
}

bool MainMenu::wifiToolUsesEntryList() const {
  switch (wifiSnapshot_.tool) {
    case WifiToolId::ProbeRequestSniff:
    case WifiToolId::BeaconSniff:
    case WifiToolId::DeauthSniff:
    case WifiToolId::EapolPmkidScan:
    case WifiToolId::ScanAps:
    case WifiToolId::RawSniff:
    case WifiToolId::ScanStations:
    case WifiToolId::HiddenSsidSniff:
    case WifiToolId::SecuritySniff:
    case WifiToolId::VendorSummary:
    case WifiToolId::FlockDetector:
      return true;
    case WifiToolId::ScanAll:
      return wifiSnapshot_.viewIndex >= 1 && wifiSnapshot_.viewIndex <= 3;
    default:
      return false;
  }
}

uint8_t MainMenu::wifiVisibleEntryRows() const {
  return 6U;
}

void MainMenu::clampWifiToolSelection() {
  if (wifiSnapshot_.entryCount == 0) {
    wifiToolSelected_ = 0;
    wifiToolScroll_ = 0;
    return;
  }
  if (wifiToolSelected_ >= wifiSnapshot_.entryCount) {
    wifiToolSelected_ = static_cast<uint8_t>(wifiSnapshot_.entryCount - 1U);
  }
  const uint8_t visibleRows = wifiVisibleEntryRows();
  if (wifiSnapshot_.entryCount <= visibleRows) {
    wifiToolScroll_ = 0;
  } else {
    const uint8_t maxScroll = static_cast<uint8_t>(wifiSnapshot_.entryCount - visibleRows);
    if (wifiToolScroll_ > maxScroll) wifiToolScroll_ = maxScroll;
    if (wifiToolSelected_ < wifiToolScroll_) wifiToolScroll_ = wifiToolSelected_;
    if (wifiToolSelected_ >= wifiToolScroll_ + visibleRows) {
      wifiToolScroll_ = static_cast<uint8_t>(wifiToolSelected_ - visibleRows + 1U);
    }
  }
}

void MainMenu::rememberWifiToolSelection() {
  if (wifiSnapshot_.entryCount == 0 || wifiToolSelected_ >= wifiSnapshot_.entryCount) {
    wifiSelectedPrimary_[0] = '\0';
    wifiSelectedMac_[0] = '\0';
    return;
  }
  const WifiListEntry& entry = wifiSnapshot_.entries[wifiToolSelected_];
  std::snprintf(wifiSelectedPrimary_, sizeof(wifiSelectedPrimary_), "%s", entry.primary);
  std::snprintf(wifiSelectedMac_, sizeof(wifiSelectedMac_), "%s", entry.mac);
}

void MainMenu::restoreWifiToolSelection() {
  if (wifiSnapshot_.entryCount == 0) {
    wifiToolSelected_ = 0;
    wifiToolScroll_ = 0;
    wifiSelectedPrimary_[0] = '\0';
    wifiSelectedMac_[0] = '\0';
    return;
  }

  if (wifiSelectedPrimary_[0] != '\0' || wifiSelectedMac_[0] != '\0') {
    for (uint8_t index = 0; index < wifiSnapshot_.entryCount; ++index) {
      const WifiListEntry& candidate = wifiSnapshot_.entries[index];
      const bool macMatch = wifiSelectedMac_[0] != '\0' && candidate.mac[0] != '\0' &&
          std::strncmp(candidate.mac, wifiSelectedMac_, sizeof(candidate.mac)) == 0;
      const bool primaryMatch = wifiSelectedPrimary_[0] != '\0' &&
          std::strncmp(candidate.primary, wifiSelectedPrimary_, sizeof(candidate.primary)) == 0;
      if (macMatch || primaryMatch) {
        const uint8_t visibleRows = wifiVisibleEntryRows();
        const uint8_t maxScroll = wifiSnapshot_.entryCount > visibleRows
            ? static_cast<uint8_t>(wifiSnapshot_.entryCount - visibleRows) : 0;
        if (wifiToolScroll_ > maxScroll) wifiToolScroll_ = maxScroll;
        if (wifiToolAnchorRow_ >= visibleRows) wifiToolAnchorRow_ = visibleRows - 1U;
        uint8_t targetIndex = static_cast<uint8_t>(wifiToolScroll_ + wifiToolAnchorRow_);
        if (targetIndex >= wifiSnapshot_.entryCount) targetIndex = wifiSnapshot_.entryCount - 1U;

        // RSSI sorting may reorder every refresh. Move the pinned identity back
        // into its visual slot so the highlight and the selected item remain
        // physically stationary until the user scrolls or the signal expires.
        if (index != targetIndex) {
          const WifiListEntry pinned = wifiSnapshot_.entries[index];
          if (index > targetIndex) {
            for (uint8_t move = index; move > targetIndex; --move) {
              wifiSnapshot_.entries[move] = wifiSnapshot_.entries[move - 1U];
            }
          } else {
            for (uint8_t move = index; move < targetIndex; ++move) {
              wifiSnapshot_.entries[move] = wifiSnapshot_.entries[move + 1U];
            }
          }
          wifiSnapshot_.entries[targetIndex] = pinned;
        }
        wifiToolSelected_ = targetIndex;
        return;
      }
    }
    // The selected signal aged out of the cache. Clear the pin and keep the
    // nearest valid row rather than allowing RSSI resorting to jump endlessly.
    wifiSelectedPrimary_[0] = '\0';
    wifiSelectedMac_[0] = '\0';
  }
  clampWifiToolSelection();
  rememberWifiToolSelection();
}

void MainMenu::openWifiSelectedDetail() {
  clampWifiToolSelection();
  if (wifiSnapshot_.entryCount == 0 || wifiToolSelected_ >= wifiSnapshot_.entryCount) return;
  wifiDetailEntry_ = wifiSnapshot_.entries[wifiToolSelected_];
  wifiDetailBssidIndex_ = 0;
  std::snprintf(wifiDetailPrimary_, sizeof(wifiDetailPrimary_), "%s", wifiDetailEntry_.primary);
  std::snprintf(wifiDetailMac_, sizeof(wifiDetailMac_), "%s", wifiDetailEntry_.mac);
  std::snprintf(wifiSnapshot_.focusPrimary, sizeof(wifiSnapshot_.focusPrimary), "%s", wifiDetailPrimary_);
  std::snprintf(wifiSnapshot_.focusMac, sizeof(wifiSnapshot_.focusMac), "%s", wifiDetailMac_);
  if (wifiProvider_ != nullptr) {
    wifiProvider_(WifiCommand::FocusEntry, wifiSnapshot_.tool, wifiSnapshot_);
  }
  lastWifiRefreshAt_ = 0;
  lastWifiDrawVersion_ = 0;
  transitionTo(Screen::WifiDetail, true);
}

void MainMenu::updateWifiDetailEntry() {
  if (wifiSnapshot_.focusActive && wifiSnapshot_.targetSsid[0] != '\0') {
    std::snprintf(wifiDetailEntry_.primary, sizeof(wifiDetailEntry_.primary), "%s", wifiSnapshot_.targetSsid);
    std::snprintf(wifiDetailEntry_.mac, sizeof(wifiDetailEntry_.mac), "%s", wifiSnapshot_.targetBssid);
    std::snprintf(wifiDetailEntry_.vendor, sizeof(wifiDetailEntry_.vendor), "%s", wifiSnapshot_.targetVendor);
    std::snprintf(wifiDetailEntry_.security, sizeof(wifiDetailEntry_.security), "%s", wifiSnapshot_.targetSecurity);
    wifiDetailEntry_.rssi = wifiSnapshot_.targetRssi;
    wifiDetailEntry_.channelMask = wifiSnapshot_.targetChannelMask;
    wifiDetailEntry_.distanceDm = wifiSnapshot_.targetDistanceDm;
    wifiDetailEntry_.lastSeenMs = wifiSnapshot_.targetLastSeenMs;
    return;
  }
  for (uint8_t index = 0; index < wifiSnapshot_.entryCount; ++index) {
    const WifiListEntry& candidate = wifiSnapshot_.entries[index];
    const bool primaryMatch = wifiDetailPrimary_[0] != '\0' &&
        std::strncmp(candidate.primary, wifiDetailPrimary_, sizeof(candidate.primary)) == 0;
    const bool macMatch = wifiDetailMac_[0] != '\0' &&
        std::strncmp(candidate.mac, wifiDetailMac_, sizeof(candidate.mac)) == 0;
    if (primaryMatch || macMatch) {
      wifiDetailEntry_ = candidate;
      return;
    }
  }
}

void MainMenu::drawWifiToolBody() {
  display_.fillRect(0, 47, 240, 251, kBlack);
  const WifiToolId tool = wifiSnapshot_.tool;
  char statusLine[48];
  if (wifiSnapshot_.running && !wifiSnapshot_.scanning) {
    std::snprintf(statusLine, sizeof(statusLine), "%s // CH %u",
                  wifiSnapshot_.status, static_cast<unsigned>(wifiSnapshot_.channel));
  } else {
    std::snprintf(statusLine, sizeof(statusLine), "%s", wifiSnapshot_.status);
  }
  display_.fillCircle(15, 54, 3,
      wifiSnapshot_.running || wifiSnapshot_.scanning ? kWifiBlue : kDim);
  drawTechText(24, 51, statusLine, kSoft, 1, 1);

  if (tool == WifiToolId::ChannelAnalyzer) {
    char viewLine[48];
    const char* viewName = wifiSnapshot_.viewIndex == 0 ? "AP CHANNEL MAP" :
                           (wifiSnapshot_.viewIndex == 1 ? "CHANNEL OCCUPANCY" : "WIFI ACTIVITY WATERFALL");
    std::snprintf(viewLine, sizeof(viewLine), "VIEW %u/3 // %s",
                  static_cast<unsigned>(wifiSnapshot_.viewIndex + 1U), viewName);
    drawTechText(14, 67, viewLine, kWifiBlue, 1, 0);
    if (wifiSnapshot_.viewIndex == 0) {
      drawWifiChannelGraph(12, 82, 216, 164);
    } else if (wifiSnapshot_.viewIndex == 1) {
      drawWifiChannelOccupancy(12, 82, 216, 164);
    } else {
      drawWifiChannelOccupancy(12, 82, 216, 58);
      drawWifiWaterfall(12, 146, 216, 112);
    }
    char total[48];
    std::snprintf(total, sizeof(total), "CH %u // %u PPS // PKT %lu",
                  static_cast<unsigned>(wifiSnapshot_.channel),
                  static_cast<unsigned>(wifiSnapshot_.packetsPerSecond),
                  static_cast<unsigned long>(wifiSnapshot_.totalPackets));
    drawTechText(14, 265, total, kLabel, 1, 0);
  } else if (tool == WifiToolId::PacketSniffer) {
    const uint16_t modeColor = wifiSnapshot_.automaticChannel ? kWifiBlue : kSignalYellow;
    drawTechText(14, 66,
                 wifiSnapshot_.automaticChannel ? "AUTO LIVE FIELD // CH 1-13"
                                                : "MANUAL // LEFT/RIGHT CHANNEL",
                 modeColor, 1, 0);

    // Compact all-channel selector. AUTO highlights the channel currently
    // being sampled; MANUAL keeps the chosen channel highlighted.
    for (uint8_t channel = 1; channel <= 13; ++channel) {
      const int16_t boxX = static_cast<int16_t>(12 + (channel - 1U) * 16);
      const bool active = channel == wifiSnapshot_.channel;
      display_.fillRect(boxX, 78, 15, 14, active ? scaleRgb565(modeColor, 32) : kBlack);
      display_.drawRect(boxX, 78, 15, 14, active ? modeColor : kBorder);
      char label[3];
      std::snprintf(label, sizeof(label), "%u", static_cast<unsigned>(channel));
      drawCenteredTechText(static_cast<int16_t>(boxX + 7), 82, label,
                           active ? kWhite : kDim, 1, 1);
    }

    drawWifiWaterfall(12, 97, 216, 66);
    drawTechText(14, 168, "FRAME MIX", kLabel, 1, 1);
    drawTechText(78, 168, "MGMT", kWifiBlue, 1, 1);
    drawTechText(117, 168, "DATA", kSignalGreen, 1, 1);
    drawTechText(155, 168, "CTRL", kSignalYellow, 1, 1);
    if (wifiSnapshot_.deauthAlertActive) {
      drawTechText(192, 168, "ALERT", kSignalRed, 1, 1);
    }
    drawWifiFrameCompositionBar(12, 181, 216, 11);

    char line[64];
    std::snprintf(line, sizeof(line), "M %lu  D %lu  C %lu  TOTAL %lu",
                  static_cast<unsigned long>(wifiSnapshot_.managementPackets),
                  static_cast<unsigned long>(wifiSnapshot_.dataPackets),
                  static_cast<unsigned long>(wifiSnapshot_.controlPackets),
                  static_cast<unsigned long>(wifiSnapshot_.totalPackets));
    drawTechText(14, 198, line, kWhite, 1, 0);
    std::snprintf(line, sizeof(line), "BEACON %lu  DEAUTH %lu  DIS %lu",
                  static_cast<unsigned long>(wifiSnapshot_.beacons),
                  static_cast<unsigned long>(wifiSnapshot_.deauthFrames),
                  static_cast<unsigned long>(wifiSnapshot_.disassociationFrames));
    drawTechText(14, 215, line,
                 wifiSnapshot_.deauthAlertActive ? kSignalRed : kSoft,
                 1, 0);
    std::snprintf(line, sizeof(line), "AP %u  STA %u  RATE %u PPS",
                  static_cast<unsigned>(wifiSnapshot_.apCount),
                  static_cast<unsigned>(wifiSnapshot_.stationCount),
                  static_cast<unsigned>(wifiSnapshot_.packetsPerSecond));
    drawTechText(14, 232, line, kSoft, 1, 0);
    std::snprintf(line, sizeof(line), "PCAP %s  SAVE %lu  DROP %lu  Q %u",
                  wifiSnapshot_.pcapLogging ? "REC" : "OFF",
                  static_cast<unsigned long>(wifiSnapshot_.pcapSavedPackets),
                  static_cast<unsigned long>(wifiSnapshot_.pcapDroppedPackets),
                  static_cast<unsigned>(wifiSnapshot_.pcapQueuedPackets));
    drawTechText(14, 249, line,
                 wifiSnapshot_.pcapLogging ? kSignalGreen : kSignalYellow, 1, 0);
    drawTechText(14, 266, "HOLD SELECT: RESET / NEW PCAP", kDim, 1, 0);
  } else if (tool == WifiToolId::PacketMonitor) {
    drawWifiRateGraph(12, 82, 216, 116, false);
    char line1[48];
    char line2[64];
    std::snprintf(line1, sizeof(line1), "RATE %u PPS // TOTAL %lu",
                  static_cast<unsigned>(wifiSnapshot_.packetsPerSecond),
                  static_cast<unsigned long>(wifiSnapshot_.totalPackets));
    std::snprintf(line2, sizeof(line2), "MGMT %lu DATA %lu CTRL %lu",
                  static_cast<unsigned long>(wifiSnapshot_.managementPackets),
                  static_cast<unsigned long>(wifiSnapshot_.dataPackets),
                  static_cast<unsigned long>(wifiSnapshot_.controlPackets));
    drawTechText(16, 214, line1, kWhite, 1, 1);
    drawTechText(16, 235, line2, kSoft, 1, 1);
  } else if (tool == WifiToolId::PacketCount) {
    char value[24];
    std::snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(wifiSnapshot_.totalPackets));
    drawInfoRow(64, "TOTAL PACKETS", value);
    std::snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(wifiSnapshot_.managementPackets));
    drawInfoRow(101, "MANAGEMENT", value);
    std::snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(wifiSnapshot_.controlPackets));
    drawInfoRow(138, "CONTROL", value);
    std::snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(wifiSnapshot_.dataPackets));
    drawInfoRow(175, "DATA", value);
    std::snprintf(value, sizeof(value), "%u PPS", static_cast<unsigned>(wifiSnapshot_.packetsPerSecond));
    drawInfoRow(212, "CURRENT RATE", value);
  } else if (tool == WifiToolId::SignalMonitor) {
    drawTechText(14, 72,
                 wifiSnapshot_.targetSsid[0] ? wifiSnapshot_.targetSsid : "LOCATING STRONGEST AP",
                 kWhite, 1, 1);
    drawTechText(14, 89, wifiSnapshot_.targetBssid, kDim, 1, 1);
    drawTechText(14, 105, wifiSnapshot_.targetVendor, kSoft, 1, 1);
    char channels[28];
    formatWifiChannels(wifiSnapshot_.targetChannelMask, channels, sizeof(channels));
    char rssi[48];
    std::snprintf(rssi, sizeof(rssi), "RSSI %d DBM // %s",
                  static_cast<int>(wifiSnapshot_.targetRssi), channels);
    drawTechText(14, 121, rssi, kWifiBlue, 1, 1);
    drawWifiRateGraph(12, 141, 216, 84, true);
    drawWifiDistanceBar(14, 237, 212, wifiSnapshot_.targetRssi, wifiSnapshot_.targetDistanceDm);
  } else if (tool == WifiToolId::ScanAll) {
    static constexpr const char* viewNames[] = {"OVERVIEW", "ACCESS POINTS", "STATIONS", "EVENTS", "CHANNELS"};
    char viewLine[48];
    std::snprintf(viewLine, sizeof(viewLine), "VIEW %u/5 // %s",
                  static_cast<unsigned>(wifiSnapshot_.viewIndex + 1U), viewNames[wifiSnapshot_.viewIndex]);
    drawTechText(14, 68, viewLine, kWifiBlue, 1, 1);
    if (wifiSnapshot_.viewIndex == 0) {
      char value[32];
      std::snprintf(value, sizeof(value), "%lu // %u PPS", static_cast<unsigned long>(wifiSnapshot_.totalPackets),
                    static_cast<unsigned>(wifiSnapshot_.packetsPerSecond));
      drawInfoRow(88, "PACKETS", value);
      std::snprintf(value, sizeof(value), "%u AP // %u STA", static_cast<unsigned>(wifiSnapshot_.apCount),
                    static_cast<unsigned>(wifiSnapshot_.stationCount));
      drawInfoRow(119, "INVENTORY", value);
      std::snprintf(value, sizeof(value), "%lu PROBE", static_cast<unsigned long>(wifiSnapshot_.probeRequests));
      drawInfoRow(150, "PROBES", value);
      std::snprintf(value, sizeof(value), "%lu // %lu", static_cast<unsigned long>(wifiSnapshot_.deauthFrames),
                    static_cast<unsigned long>(wifiSnapshot_.disassociationFrames));
      drawInfoRow(181, "DEAUTH / DISASSOC", value);
      std::snprintf(value, sizeof(value), "%lu // DROP %lu", static_cast<unsigned long>(wifiSnapshot_.eapolFrames),
                    static_cast<unsigned long>(wifiSnapshot_.droppedEvents));
      drawInfoRow(212, "EAPOL / QUEUE", value);
    } else if (wifiSnapshot_.viewIndex <= 3) {
      drawWifiEntryList(88, 6);
    } else {
      drawWifiChannelOccupancy(12, 88, 216, 166);
    }
  } else if (tool == WifiToolId::ScanAps || tool == WifiToolId::HiddenSsidSniff ||
             tool == WifiToolId::SecuritySniff || tool == WifiToolId::VendorSummary) {
    char summary[48];
    if (tool == WifiToolId::HiddenSsidSniff) {
      std::snprintf(summary, sizeof(summary), "%u HIDDEN BSSIDS", static_cast<unsigned>(wifiSnapshot_.entryCount));
    } else if (tool == WifiToolId::SecuritySniff) {
      std::snprintf(summary, sizeof(summary), "%u SECURITY APS // %u BSSIDS",
                    static_cast<unsigned>(wifiSnapshot_.entryCount),
                    static_cast<unsigned>(wifiSnapshot_.apCount));
    } else if (tool == WifiToolId::VendorSummary) {
      std::snprintf(summary, sizeof(summary), "%u VENDORS // %u APS",
                    static_cast<unsigned>(wifiSnapshot_.entryCount),
                    static_cast<unsigned>(wifiSnapshot_.apCount));
    } else {
      std::snprintf(summary, sizeof(summary), "%u APS // GROUPED BY SSID",
                    static_cast<unsigned>(wifiSnapshot_.apCount));
    }
    drawTechText(14, 70, summary, kSoft, 1, 1);
    drawWifiEntryList(88, 6);
  } else {
    char summary[56];
    if (tool == WifiToolId::ProbeRequestSniff) {
      std::snprintf(summary, sizeof(summary), "%lu PROBES // %u PPS // %u SSIDS",
                    static_cast<unsigned long>(wifiSnapshot_.probeRequests),
                    static_cast<unsigned>(wifiSnapshot_.packetsPerSecond),
                    static_cast<unsigned>(wifiSnapshot_.entryCount));
    } else if (tool == WifiToolId::BeaconSniff) {
      std::snprintf(summary, sizeof(summary), "%lu BEACONS // %u GROUPED SSIDS",
                    static_cast<unsigned long>(wifiSnapshot_.beacons),
                    static_cast<unsigned>(wifiSnapshot_.entryCount));
    } else if (tool == WifiToolId::DeauthSniff) {
      std::snprintf(summary, sizeof(summary), "%lu DEAUTH / DISASSOC EVENTS",
                    static_cast<unsigned long>(wifiSnapshot_.deauthFrames));
    } else if (tool == WifiToolId::EapolPmkidScan) {
      std::snprintf(summary, sizeof(summary), "%lu EAPOL // %lu PMKID CANDIDATES",
                    static_cast<unsigned long>(wifiSnapshot_.eapolFrames),
                    static_cast<unsigned long>(wifiSnapshot_.pmkidCandidates));
    } else if (tool == WifiToolId::ScanStations) {
      std::snprintf(summary, sizeof(summary), "%u UNIQUE STATIONS // %u PPS",
                    static_cast<unsigned>(wifiSnapshot_.stationCount),
                    static_cast<unsigned>(wifiSnapshot_.packetsPerSecond));
    } else {
      std::snprintf(summary, sizeof(summary), "%lu FRAMES // %u PPS",
                    static_cast<unsigned long>(wifiSnapshot_.totalPackets),
                    static_cast<unsigned>(wifiSnapshot_.packetsPerSecond));
    }
    drawTechText(14, 70, summary, kSoft, 1, 1);
    drawWifiEntryList(88, 6);
  }

  display_.fillRect(0, 268, 240, 52, kBlack);
  const bool wifiHoldHint = tool == WifiToolId::ChannelAnalyzer ||
      tool == WifiToolId::ScanAll || tool == WifiToolId::ScanAps ||
      tool == WifiToolId::HiddenSsidSniff || tool == WifiToolId::SecuritySniff ||
      tool == WifiToolId::VendorSummary;
  if (wifiHoldHint) drawTechText(12, 274, "HOLD: RESNIFF", kDim, 1, 1);
  const char* wifiFooterRight = "SELECT: RESNIFF";
  if (tool == WifiToolId::PacketSniffer) {
    wifiFooterRight = wifiSnapshot_.automaticChannel ? "SELECT: MANUAL" : "SELECT: AUTO";
  } else if (tool == WifiToolId::ChannelAnalyzer) {
    wifiFooterRight = "SELECT: VIEW";
  } else if (tool == WifiToolId::ScanAll) {
    wifiFooterRight = "L/R: VIEW";
  } else if (wifiToolUsesEntryList()) {
    wifiFooterRight = "SELECT: OPEN";
  }
  drawFooterHints("BOOT: BACK", wifiFooterRight);
  presentRegion(0, 47, 240, 273);
}

void MainMenu::drawWifiDetailBody() {
  display_.fillRect(0, 47, 240, 251, kBlack);
  updateWifiDetailEntry();
  const WifiToolId tool = wifiSnapshot_.tool;
  const WifiListEntry& entry = wifiDetailEntry_;
  char channels[28];
  formatWifiChannels(entry.channelMask, channels, sizeof(channels));
  const bool apDetail = tool == WifiToolId::BeaconSniff || tool == WifiToolId::ScanAps ||
      tool == WifiToolId::ScanAll || tool == WifiToolId::HiddenSsidSniff ||
      tool == WifiToolId::SecuritySniff;
  const WifiBssidDetail* bssid = wifiSnapshot_.bssidDetailCount > 0
      ? &wifiSnapshot_.bssidDetails[wifiDetailBssidIndex_ % wifiSnapshot_.bssidDetailCount] : nullptr;
  const char* detailMac = bssid != nullptr ? bssid->bssid : entry.mac;
  const char* detailVendor = bssid != nullptr ? bssid->vendor : entry.vendor;
  const char* detailSecurity = bssid != nullptr ? bssid->security : entry.security;
  const int8_t detailRssi = bssid != nullptr ? bssid->rssi : entry.rssi;
  char rssiText[24];
  std::snprintf(rssiText, sizeof(rssiText), "%d DBM", static_cast<int>(detailRssi));

  const char* primaryLabel = "ITEM";
  if (tool == WifiToolId::ProbeRequestSniff || tool == WifiToolId::BeaconSniff ||
      tool == WifiToolId::ScanAps || tool == WifiToolId::ScanAll ||
      tool == WifiToolId::HiddenSsidSniff) primaryLabel = "SSID";
  else if (tool == WifiToolId::ScanStations) primaryLabel = "STATION";
  else if (tool == WifiToolId::VendorSummary) primaryLabel = "VENDOR";
  else if (tool == WifiToolId::SecuritySniff) primaryLabel = "SSID";
  else primaryLabel = "EVENT";

  if (apDetail) {
    char vendorUi[32];
    if (std::strlen(detailVendor) > 27) std::snprintf(vendorUi, sizeof(vendorUi), "%.24s...", detailVendor);
    else std::snprintf(vendorUi, sizeof(vendorUi), "%.31s", detailVendor[0] ? detailVendor : "UNKNOWN");
    drawInfoRow(52, primaryLabel, entry.primary);
    drawInfoRow(81, "BSSID", detailMac);
    drawInfoRow(110, "VENDOR", vendorUi);
    drawInfoRow(139, "SECURITY", detailSecurity[0] ? detailSecurity : "UNKNOWN");
    drawInfoRow(168, "CHANNELS", channels);
    drawInfoRow(197, "RSSI", rssiText);
    const uint16_t detailDistance = bssid != nullptr ? bssid->distanceDm : entry.distanceDm;
    drawWifiDistanceBar(14, 230, 212, detailRssi, detailDistance);
    char status[56];
    const bool pmfCapable = bssid != nullptr ? bssid->pmfCapable : entry.pmfCapable;
    const bool pmfRequired = bssid != nullptr ? bssid->pmfRequired : entry.pmfRequired;
    const bool wps = bssid != nullptr ? bssid->wpsPresent : entry.wpsPresent;
    std::snprintf(status, sizeof(status), "PMF %s // WPS %s // BSSID %u/%u",
                  pmfRequired ? "REQ" : (pmfCapable ? "CAP" : "NO"),
                  wps ? "YES" : "NO",
                  static_cast<unsigned>(wifiSnapshot_.bssidDetailCount == 0 ? 0 : wifiDetailBssidIndex_ + 1U),
                  static_cast<unsigned>(wifiSnapshot_.bssidDetailCount));
    drawTechText(14, 266, status, kWifiBlue, 1, 1);
  } else {
    drawInfoRow(55, primaryLabel, entry.primary);
    drawInfoRow(86, (tool == WifiToolId::ScanStations) ? "MAC" : "BSSID / MAC", entry.mac);
    drawInfoRow(117, "VENDOR", entry.vendor[0] ? entry.vendor : "UNKNOWN");
    drawInfoRow(148, "CHANNELS", channels);
    drawInfoRow(179, "RSSI", rssiText);
    char details[48];
    if (tool == WifiToolId::ProbeRequestSniff) {
      std::snprintf(details, sizeof(details), "%lu REQUESTS // %u DEVICES",
                    static_cast<unsigned long>(entry.count),
                    static_cast<unsigned>(entry.uniqueCount));
    } else if (tool == WifiToolId::DeauthSniff) {
      std::snprintf(details, sizeof(details), "%lu EVENTS // REASON %u",
                    static_cast<unsigned long>(entry.count),
                    static_cast<unsigned>(entry.reasonCode));
    } else if (tool == WifiToolId::RawSniff) {
      std::snprintf(details, sizeof(details), "TYPE %u/%u // LEN %u",
                    static_cast<unsigned>(entry.frameType),
                    static_cast<unsigned>(entry.frameSubtype),
                    static_cast<unsigned>(entry.frameLength));
    } else {
      std::snprintf(details, sizeof(details), "%lu OBSERVATIONS",
                    static_cast<unsigned long>(entry.count));
    }
    drawTechText(14, 220, details, kWifiBlue, 1, 1);
    drawTechText(14, 242, entry.secondary, kSoft, 1, 1);
  }

  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: LIST", kSoft, 1, 1);
  if (apDetail && wifiSnapshot_.bssidDetailCount > 1) {
    drawTechText(124, 298, "SELECT: NEXT BSSID", kSoft, 1, 0);
  }
  presentRegion(0, 47, 240, 273);
}

void MainMenu::drawWifiToolScreen() {
  beginAtomicRender();
  display_.fillScreen(kBlack);
  drawStatusBar();
  drawTechText(10, 28, "WIFI", kWhite, 1, 1);
  drawTechText(46, 28, "//", kDim, 1, 1);
  
  // Show "TARGET PICKER" title if in attack target selection mode
  if (attackTargetSelectionMode_ && wifiSnapshot_.tool == WifiToolId::ScanAps) {
    drawTechText(66, 28, "TARGET PICKER", RGB565(255, 165, 0), 1, 1); // Orange
  } else {
    drawTechText(66, 28, wifiToolName(wifiSnapshot_.tool), kWifiBlue, 1, 1);
  }
  
  display_.drawFastHLine(10, 44, 220, kStatusLine);
  drawWifiToolBody();
  
  // Show footer hints for target selection mode
  if (attackTargetSelectionMode_ && wifiSnapshot_.tool == WifiToolId::ScanAps) {
    display_.drawFastHLine(10, 286, 220, kStatusLine);
    
    // Calculate remaining scan time (10 seconds total)
    const uint32_t elapsed = millis() - lastWifiRefreshAt_;
    const uint32_t remaining = elapsed < 10000 ? (10000 - elapsed) / 1000 : 0;
    
    // Clear footer text area to prevent overlap
    display_.fillRect(10, 290, 220, 20, kBlack);
    
    if (remaining > 0) {
      char hint[48];
      std::snprintf(hint, sizeof(hint), "SCANNING APS... %lu SEC // BACK: CANCEL", remaining);
      drawTechText(12, 298, hint, kSoft, 1, 1);
    } else {
      drawTechText(12, 298, "SELECT: PICK TARGET // BACK: CANCEL", kSoft, 1, 1);
    }
  }
  
  lastWifiDrawVersion_ = wifiSnapshot_.stateVersion;
  endAtomicRender();
}

void MainMenu::drawWifiDetailScreen() {
  beginAtomicRender();
  display_.fillScreen(kBlack);
  drawStatusBar();
  drawTechText(10, 28, "WIFI", kWhite, 1, 1);
  drawTechText(46, 28, "//", kDim, 1, 1);
  drawTechText(66, 28, "SNIFF DETAIL", kWifiBlue, 1, 1);
  display_.drawFastHLine(10, 44, 220, kStatusLine);
  drawWifiDetailBody();
  lastWifiDrawVersion_ = wifiSnapshot_.stateVersion;
  endAtomicRender();
}

void MainMenu::drawBeaconSpamScreen() {
  beginAtomicRender();
  drawCompactPageChrome("BEACON SPAM");
  drawFittedTechText(12, 48, 216, "SSID ROTATION // ACTIVE TRANSMISSION",
                     kSoft, 1, 1);

  // Display beacon spam statistics
  char buffer[48];

  // Current SSID
  const char* ssid = getBeaconSpamCurrentSsid();
  if (ssid == nullptr || ssid[0] == '\0') {
    std::snprintf(buffer, sizeof(buffer), "INITIALIZING...");
  } else {
    std::snprintf(buffer, sizeof(buffer), "%.32s", ssid);
  }
  drawInfoRow(57, "CURRENT SSID", buffer);

  // Current WiFi Channel
  uint8_t channel = getBeaconSpamChannel();
  std::snprintf(buffer, sizeof(buffer), "CH %u (1/6/11 CYCLE)", channel);
  drawInfoRow(91, "FREQUENCY", buffer);

  // Frame Rate (frames per second)
  uint32_t frameRate = getBeaconSpamFrameRate();
  std::snprintf(buffer, sizeof(buffer), "%lu FPS", frameRate);
  drawInfoRow(125, "TX RATE", buffer);

  // Total Frames Sent
  uint32_t totalFrames = getBeaconSpamTotalFrames();
  std::snprintf(buffer, sizeof(buffer), "%lu FRAMES", totalFrames);
  drawInfoRow(159, "TX TOTAL", buffer);

  // MAC Address
  const char* mac = getBeaconSpamMacAddress();
  std::snprintf(buffer, sizeof(buffer), "%s", mac != nullptr ? mac : "N/A");
  drawInfoRow(193, "MAC ADDRESS", buffer);

  // Status
  drawInfoRow(227, "STATUS", beaconSpamRadioTxEnabled() ? "RADIO TX" :
              (isBeaconSpamActive() ? "ACTIVE" : "STOPPED"));

  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: STOP & BACK", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawBeaconSpamBody() {
  // Redraw only the changing values. Each string is clipped with the same
  // width rule as drawInfoRow(), preventing a long demo SSID from painting
  // over its label while keeping the physical TFT transfer tightly bounded.
  constexpr int16_t kRightEdge = 222;
  constexpr int16_t kPresentX = 64;
  constexpr int16_t kPresentY = 66;
  constexpr int16_t kPresentWidth = kRightEdge - kPresentX;
  constexpr int16_t kPresentHeight = 113;

  auto drawValue = [&](int16_t rowY, const char* label, const char* value) {
    char safeValue[48];
    std::snprintf(safeValue, sizeof(safeValue), "%s", value != nullptr ? value : "");

    const int16_t labelRight = static_cast<int16_t>(
        16 + measureTechText(label, 1, 1) + 10);
    const int16_t availableWidth = static_cast<int16_t>(kRightEdge - labelRight);
    const size_t originalLength = std::strlen(safeValue);
    size_t length = originalLength;
    while (length > 3U && measureTechText(safeValue, 1, 1) > availableWidth) {
      safeValue[--length] = '\0';
    }
    if (originalLength > length && length >= 3U) {
      safeValue[length - 3U] = '.';
      safeValue[length - 2U] = '.';
      safeValue[length - 1U] = '.';
    }

    display_.fillRect(labelRight, rowY + 9, availableWidth, 11, kBlack);
    const int16_t width = measureTechText(safeValue, 1, 1);
    drawTechText(static_cast<int16_t>(kRightEdge - width), rowY + 9,
                 safeValue, kSoft, 1, 1);
  };

  char buffer[48];
  const char* ssid = getBeaconSpamCurrentSsid();
  drawValue(57, "CURRENT SSID",
            (ssid == nullptr || ssid[0] == '\0') ? "INITIALIZING..." : ssid);

  std::snprintf(buffer, sizeof(buffer), "CH %u (1/6/11 CYCLE)",
                static_cast<unsigned>(getBeaconSpamChannel()));
  drawValue(91, "FREQUENCY", buffer);

  std::snprintf(buffer, sizeof(buffer), "%lu FPS",
                static_cast<unsigned long>(getBeaconSpamFrameRate()));
  drawValue(125, "TX RATE", buffer);

  std::snprintf(buffer, sizeof(buffer), "%lu FRAMES",
                static_cast<unsigned long>(getBeaconSpamTotalFrames()));
  drawValue(159, "TX TOTAL", buffer);

  // The old code called display_.flush() here, resending all 76,800 pixels and
  // creating a visible full-panel brightness pulse. This transfers only the
  // changing value column: 16,272 pixels, about 79% less display traffic.
  presentRegion(kPresentX, kPresentY, kPresentWidth, kPresentHeight);
}

void MainMenu::drawRickRollBeaconScreen() {
  beginAtomicRender();
  drawCompactPageChrome("RICK ROLL BEACON");
  drawTechText(12, 48, "RICK ASTLEY // RADIO TX ENABLED", 0xFFC0, 1, 1); // Orange

  char buffer[48];

  // Current SSID
  const char* ssid = getRickRollBeaconCurrentSsid();
  if (ssid == nullptr || ssid[0] == '\0') {
    std::snprintf(buffer, sizeof(buffer), "INITIALIZING...");
  } else {
    std::snprintf(buffer, sizeof(buffer), "%.32s", ssid);
  }
  drawInfoRow(57, "CURRENT", buffer);

  // Current WiFi Channel
  uint8_t channel = getRickRollBeaconChannel();
  std::snprintf(buffer, sizeof(buffer), "CH %u (1/6/11 CYCLE)", channel);
  drawInfoRow(91, "FREQUENCY", buffer);

  // Frame Rate
  uint32_t frameRate = getRickRollBeaconFrameRate();
  std::snprintf(buffer, sizeof(buffer), "%lu FPS", frameRate);
  drawInfoRow(125, "TX RATE", buffer);

  // Total Frames
  uint32_t totalFrames = getRickRollBeaconTotalFrames();
  std::snprintf(buffer, sizeof(buffer), "%lu FRAMES", totalFrames);
  drawInfoRow(159, "TX TOTAL", buffer);

  // MAC Address
  const char* mac = getRickRollBeaconMacAddress();
  std::snprintf(buffer, sizeof(buffer), "%s", mac != nullptr ? mac : "N/A");
  drawInfoRow(193, "MAC ADDRESS", buffer);

  // Status
  drawInfoRow(227, "STATUS", rickRollBeaconRadioTxEnabled() ? "TRANSMITTING" :
              (isRickRollBeaconActive() ? "ACTIVE" : "STOPPED"));

  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: STOP & BACK", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawRickRollBeaconBody() {
  constexpr int16_t kRightEdge = 222;
  constexpr int16_t kPresentX = 64;
  constexpr int16_t kPresentY = 66;
  constexpr int16_t kPresentWidth = kRightEdge - kPresentX;
  constexpr int16_t kPresentHeight = 113;

  auto drawValue = [&](int16_t rowY, const char* label, const char* value) {
    char safeValue[48];
    std::snprintf(safeValue, sizeof(safeValue), "%s", value != nullptr ? value : "");

    const int16_t labelRight = static_cast<int16_t>(
        16 + measureTechText(label, 1, 1) + 10);
    const int16_t availableWidth = static_cast<int16_t>(kRightEdge - labelRight);
    const size_t originalLength = std::strlen(safeValue);
    size_t length = originalLength;
    while (length > 3U && measureTechText(safeValue, 1, 1) > availableWidth) {
      safeValue[--length] = '\0';
    }
    if (originalLength > length && length >= 3U) {
      safeValue[length - 3U] = '.';
      safeValue[length - 2U] = '.';
      safeValue[length - 1U] = '.';
    }

    display_.fillRect(labelRight, rowY + 9, availableWidth, 11, kBlack);
    const int16_t width = measureTechText(safeValue, 1, 1);
    drawTechText(static_cast<int16_t>(kRightEdge - width), rowY + 9,
                 safeValue, kSoft, 1, 1);
  };

  char buffer[48];
  const char* ssid = getRickRollBeaconCurrentSsid();
  drawValue(57, "CURRENT",
            (ssid == nullptr || ssid[0] == '\0') ? "INITIALIZING..." : ssid);

  std::snprintf(buffer, sizeof(buffer), "CH %u (1/6/11 CYCLE)",
                static_cast<unsigned>(getRickRollBeaconChannel()));
  drawValue(91, "FREQUENCY", buffer);

  std::snprintf(buffer, sizeof(buffer), "%lu FPS",
                static_cast<unsigned long>(getRickRollBeaconFrameRate()));
  drawValue(125, "TX RATE", buffer);

  std::snprintf(buffer, sizeof(buffer), "%lu FRAMES",
                static_cast<unsigned long>(getRickRollBeaconTotalFrames()));
  drawValue(159, "TX TOTAL", buffer);

  presentRegion(kPresentX, kPresentY, kPresentWidth, kPresentHeight);
}

void MainMenu::drawEvilPortalScreen() {
  beginAtomicRender();
  drawCompactPageChrome("EVIL PORTAL");
  
  // Show SD card status
  bool sdAvailable = isEvilPortalSDAvailable();
  if (sdAvailable) {
    drawTechText(12, 48, "PORTAL // CSV: /WIFI/CAPTURES/", kSoft, 1, 1);
  } else {
    drawTechText(12, 48, "CAPTIVE PORTAL // NO SD CARD", kSignalRed, 1, 1);
  }

  // Display Evil Portal statistics
  char buffer[64];

  // AP SSID
  const char* ssid = getEvilPortalSSID();
  std::snprintf(buffer, sizeof(buffer), "%.32s", ssid != nullptr ? ssid : "N/A");
  drawInfoRow(57, "AP SSID", buffer);

  // AP IP Address
  const char* ip = getEvilPortalIP();
  std::snprintf(buffer, sizeof(buffer), "%s", ip != nullptr ? ip : "N/A");
  drawInfoRow(91, "IP ADDRESS", buffer);

  // Connected Clients
  uint32_t clients = getEvilPortalClientCount();
  std::snprintf(buffer, sizeof(buffer), "%lu CLIENT%s", clients, clients == 1 ? "" : "S");
  drawInfoRow(125, "CONNECTED", buffer);

  // Credentials Captured
  uint32_t creds = getEvilPortalCredCount();
  std::snprintf(buffer, sizeof(buffer), "%lu CAPTURED", creds);
  drawInfoRow(159, "CREDENTIALS", buffer);

  // Last Username
  const char* lastUser = getEvilPortalLastUser();
  if (lastUser != nullptr && lastUser[0] != '\0') {
    std::snprintf(buffer, sizeof(buffer), "%.32s", lastUser);
  } else {
    std::snprintf(buffer, sizeof(buffer), "NONE YET");
  }
  drawInfoRow(193, "LAST USER", buffer);

  // Status
  drawInfoRow(227, "STATUS", isEvilPortalActive() ? "ACTIVE" : "STOPPED");

  display_.drawFastHLine(10, 286, 220, kStatusLine);
  if (sdAvailable) {
    drawTechText(12, 298, "BOOT: STOP & BACK", kSoft, 1, 1);
  } else {
    drawTechText(12, 298, "NO SD // NOT SAVED // BOOT: BACK", kSoft, 1, 1);
  }
  endAtomicRender();
}

void MainMenu::drawEvilPortalBody() {
  // Redraw only the changing values to avoid flicker
  constexpr int16_t kRightEdge = 222;

  auto drawValue = [&](int16_t rowY, const char* label, const char* value) {
    char safeValue[64];
    std::snprintf(safeValue, sizeof(safeValue), "%s", value != nullptr ? value : "");

    const int16_t labelRight = static_cast<int16_t>(
        16 + measureTechText(label, 1, 1) + 10);
    const int16_t availableWidth = static_cast<int16_t>(kRightEdge - labelRight);
    const size_t originalLength = std::strlen(safeValue);
    size_t length = originalLength;
    while (length > 3U && measureTechText(safeValue, 1, 1) > availableWidth) {
      safeValue[--length] = '\0';
    }
    if (originalLength > length && length >= 3U) {
      safeValue[length - 3U] = '.';
      safeValue[length - 2U] = '.';
      safeValue[length - 1U] = '.';
    }

    display_.fillRect(labelRight, rowY + 9, availableWidth, 11, kBlack);
    const int16_t width = measureTechText(safeValue, 1, 1);
    drawTechText(static_cast<int16_t>(kRightEdge - width), rowY + 9,
                 safeValue, kSoft, 1, 1);
  };

  char buffer[64];

  // Connected Clients
  uint32_t clients = getEvilPortalClientCount();
  std::snprintf(buffer, sizeof(buffer), "%lu CLIENT%s", clients, clients == 1 ? "" : "S");
  drawInfoRow(125, "CONNECTED", buffer);

  // Credentials Captured
  uint32_t creds = getEvilPortalCredCount();
  std::snprintf(buffer, sizeof(buffer), "%lu CAPTURED", creds);
  drawInfoRow(159, "CREDENTIALS", buffer);

  // Last Username
  const char* lastUser = getEvilPortalLastUser();
  if (lastUser != nullptr && lastUser[0] != '\0') {
    std::snprintf(buffer, sizeof(buffer), "%.32s", lastUser);
  } else {
    std::snprintf(buffer, sizeof(buffer), "NONE YET");
  }
  drawInfoRow(193, "LAST USER", buffer);

  // Transfer only the changed region
  constexpr int16_t kPresentX = 78;
  constexpr int16_t kPresentY = 134;  // Start at connected clients row
  constexpr int16_t kPresentWidth = kRightEdge - kPresentX;
  constexpr int16_t kPresentHeight = 79;  // Cover 3 rows
  presentRegion(kPresentX, kPresentY, kPresentWidth, kPresentHeight);
}

void MainMenu::refreshBluetoothSnapshot(BluetoothCommand command) {
  if (bluetoothProvider_ == nullptr) return;
  bluetoothProvider_(command, bluetoothSnapshot_.tool,
                     bluetoothSnapshot_.manufacturerFilter, bluetoothSnapshot_);
}

void MainMenu::startSelectedBluetoothTool() {
  const BluetoothToolId tool = kBluetoothMenuTools[bluetoothSnifferSelected_];
  startLaunchJob(LaunchJob::BluetoothTool, bluetoothSnifferSelected_,
                 bluetoothToolName(tool));
}

void MainMenu::drawBluetoothHomeRow(uint8_t index, bool selected) {
  if (index >= kBluetoothHomeItemCount) return;
  const int16_t y = static_cast<int16_t>(70 + index * 58);
  display_.fillRect(10, y, 220, 44, selected ? kPanelSelected : kBlack);
  display_.drawRoundRect(10, y, 220, 44, 3, selected ? kBorderSelected : kBorder);
  display_.fillRect(16, y + 12, 2, 20, selected ? kWhite : kDim);
  drawTechText(26, y + 8, kBluetoothHomeLabels[index], selected ? kWhite : kLabel, 1, 1);
  drawTechText(26, y + 25, kBluetoothHomeSubLabels[index], selected ? kSoft : kDim, 1, 1);
  drawTechText(214, y + 18, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawBluetoothHomeScreen() {
  beginAtomicRender();
  drawCompactPageChrome("BLUETOOTH");
  display_.fillCircle(18, 51, 2, kBluetoothBlueBright);
  drawTechText(28, 48, "PASSIVE BLE OPERATIONS", kSoft, 1, 1);
  for (uint8_t index = 0; index < kBluetoothHomeItemCount; ++index) drawBluetoothHomeRow(index, index == bluetoothHomeSelected_);
  const BluetoothCompanyDatabaseStatus db = bluetoothCompanyDatabaseStatus();
  char dbLine[52];
  std::snprintf(dbLine, sizeof(dbLine), "SIG IDS %s // %lu RECORDS", db.sourceLabel,
                static_cast<unsigned long>(db.recordCount));
  drawTechText(14, 218, dbLine, db.crcValid ? kSoft : kSignalRed, 1, 1);
  drawTechText(14, 239, "NO CONNECTIONS // RECEIVE ONLY", kDim, 1, 1);
  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(142, 298, "SELECT: OPEN", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawBluetoothSnifferRow(uint8_t visibleRow, uint8_t itemIndex, bool selected) {
  if (itemIndex >= kBluetoothSnifferCount) return;
  const int16_t y = static_cast<int16_t>(61 + visibleRow * 28);
  display_.fillRect(10, y, 216, 27, selected ? kPanelSelected : kBlack);
  if (selected) display_.drawRoundRect(10, y, 216, 27, 3, kBorderSelected);
  else display_.drawFastHLine(14, y + 26, 208, kStatusLine);
  char number[4];
  std::snprintf(number, sizeof(number), "%02u", static_cast<unsigned>(itemIndex + 1U));
  drawTechText(18, y + 9, number, selected ? kWhite : kDim, 1, 1);
  drawTechText(44, y + 9, bluetoothToolName(kBluetoothMenuTools[itemIndex]), selected ? kWhite : kLabel, 1, 1);
  drawTechText(214, y + 9, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawBluetoothSnifferMenu() {
  beginAtomicRender();
  drawCompactPageChrome("BLE SNIFFERS");
  drawFittedTechText(12, 48, 216,
                     kBluetoothSnifferDescriptions[bluetoothSnifferSelected_],
                     kSoft, 1, 0);
  for (uint8_t row = 0; row < kBluetoothVisibleRows; ++row) {
    const uint8_t item = static_cast<uint8_t>(bluetoothSnifferScroll_ + row);
    if (item < kBluetoothSnifferCount) {
      drawBluetoothSnifferRow(row, item, item == bluetoothSnifferSelected_);
    }
  }
  if (kBluetoothSnifferCount > kBluetoothVisibleRows) {
    const int16_t trackY = 62;
    const int16_t trackH = 223;
    display_.drawFastVLine(237, trackY, trackH, kStatusLine);
    int16_t thumbH = static_cast<int16_t>((trackH * kBluetoothVisibleRows) /
                                          kBluetoothSnifferCount);
    if (thumbH < 12) thumbH = 12;
    const int16_t maxScroll = kBluetoothSnifferCount - kBluetoothVisibleRows;
    const int16_t thumbY = static_cast<int16_t>(
        trackY + ((trackH - thumbH) * bluetoothSnifferScroll_) / maxScroll);
    display_.fillRect(236, thumbY, 3, thumbH, kWhite);
  }
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(142, 298, "SELECT: START", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawBluetoothAttackRow(uint8_t visibleRow, uint8_t itemIndex, bool selected) {
  if (itemIndex >= kBluetoothAttackCount) return;
  const int16_t y = static_cast<int16_t>(61 + visibleRow * 36);
  display_.fillRect(10, y, 216, 35, selected ? kPanelSelected : kBlack);
  if (selected) display_.drawRoundRect(10, y, 216, 35, 3, kBorderSelected);
  else display_.drawFastHLine(14, y + 34, 208, kStatusLine);

  char number[4];
  std::snprintf(number, sizeof(number), "%02u", static_cast<unsigned>(itemIndex + 1U));
  drawTechText(18, y + 13, number, selected ? kWhite : kDim, 1, 1);
  drawTechText(44, y + 13, kBluetoothAttackLabels[itemIndex],
               selected ? kWhite : kLabel, 1, 1);
  drawTechText(214, y + 13, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawBluetoothAttackMenu() {
  beginAtomicRender();
  drawCompactPageChrome("BLE ATTACKS");
  drawFittedTechText(12, 48, 216,
                     kBluetoothAttackDescriptions[bluetoothAttackSelected_],
                     kSoft, 1, 0);
  for (uint8_t row = 0; row < kBluetoothAttackVisibleRows; ++row) {
    const uint8_t item = static_cast<uint8_t>(bluetoothAttackScroll_ + row);
    if (item < kBluetoothAttackCount) {
      drawBluetoothAttackRow(row, item, item == bluetoothAttackSelected_);
    }
  }
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(132, 298, "SELECT: OPEN", kSoft, 1, 1);
  endAtomicRender();
}

void MainMenu::drawBluetoothManufacturerRow(uint8_t visibleRow, uint8_t itemIndex, bool selected) {
  const uint8_t count = bluetoothManufacturerFilterCount();
  if (itemIndex >= count) return;
  const int16_t y = static_cast<int16_t>(61 + visibleRow * 28);
  display_.fillRect(10, y, 216, 27, selected ? kPanelSelected : kBlack);
  if (selected) display_.drawRoundRect(10, y, 216, 27, 3, kBorderSelected);
  else display_.drawFastHLine(14, y + 26, 208, kStatusLine);
  char number[4];
  std::snprintf(number, sizeof(number), "%02u", static_cast<unsigned>(itemIndex + 1U));
  drawTechText(18, y + 9, number, selected ? kWhite : kDim, 1, 1);
  drawTechText(44, y + 9, bluetoothManufacturerFilterName(itemIndex), selected ? kWhite : kLabel, 1, 1);
  drawTechText(214, y + 9, ">", selected ? kWhite : kDim, 1, 1);
}

void MainMenu::drawBluetoothManufacturerMenu() {
  beginAtomicRender();
  drawCompactPageChrome("BLE COMPANY FILTER");
  drawTechText(12, 48, "SIG COMPANY ID + PUBLIC OUI", kSoft, 1, 1);
  const uint8_t count = bluetoothManufacturerFilterCount();
  for (uint8_t row = 0; row < kBluetoothVisibleRows; ++row) {
    const uint8_t item = static_cast<uint8_t>(bluetoothManufacturerScroll_ + row);
    if (item < count) drawBluetoothManufacturerRow(row, item, item == bluetoothManufacturerSelected_);
  }
  const int16_t trackY = 62;
  const int16_t trackH = 223;
  display_.drawFastVLine(237, trackY, trackH, kStatusLine);
  int16_t thumbH = static_cast<int16_t>((trackH * kBluetoothVisibleRows) / count);
  if (thumbH < 12) thumbH = 12;
  const uint8_t maxScroll = count > kBluetoothVisibleRows ? count - kBluetoothVisibleRows : 0;
  const int16_t thumbY = maxScroll == 0 ? trackY :
      static_cast<int16_t>(trackY + ((trackH - thumbH) * bluetoothManufacturerScroll_) / maxScroll);
  display_.fillRect(236, thumbY, 3, thumbH, kWhite);
  drawTechText(12, 298, "BOOT: BACK", kSoft, 1, 1);
  drawTechText(142, 298, "SELECT: START", kSoft, 1, 1);
  endAtomicRender();
}

uint8_t MainMenu::bluetoothVisibleEntryRows() const {
  return bluetoothSnapshot_.tool == BluetoothToolId::AirTagMonitor ? 1U : 5U;
}

void MainMenu::drawBluetoothEntryList(int16_t topY, uint8_t maxRows) {
  if (bluetoothSnapshot_.entryCount == 0) {
    drawCenteredTechText(120, topY + 48,
                         bluetoothSnapshot_.running ? "LISTENING FOR BLE" : "NO RESULTS YET",
                         kDim, 1, 1);
    return;
  }
  if (bluetoothToolSelected_ >= bluetoothSnapshot_.entryCount) {
    bluetoothToolSelected_ = static_cast<uint8_t>(bluetoothSnapshot_.entryCount - 1U);
  }
  if (bluetoothToolSelected_ < bluetoothToolScroll_) bluetoothToolScroll_ = bluetoothToolSelected_;
  if (bluetoothToolSelected_ >= bluetoothToolScroll_ + maxRows) {
    bluetoothToolScroll_ = static_cast<uint8_t>(bluetoothToolSelected_ - maxRows + 1U);
  }
  const uint8_t available = static_cast<uint8_t>(bluetoothSnapshot_.entryCount - bluetoothToolScroll_);
  const uint8_t rows = available < maxRows ? available : maxRows;
  for (uint8_t row = 0; row < rows; ++row) {
    const uint8_t index = static_cast<uint8_t>(bluetoothToolScroll_ + row);
    const BluetoothListEntry& entry = bluetoothSnapshot_.entries[index];
    const bool selected = index == bluetoothToolSelected_;
    const int16_t y = static_cast<int16_t>(topY + row * 30);
    display_.fillRect(10, y, 220, 29, selected ? kPanelSelected : kBlack);
    if (selected) {
      display_.drawRoundRect(10, y, 220, 29, 3, kBorderSelected);
    } else {
      display_.drawFastHLine(14, y + 28, 212, kStatusLine);
    }
    char name[25];
    std::snprintf(name, sizeof(name), "%.24s", entry.name);
    char vendor[30];
    std::snprintf(vendor, sizeof(vendor), "%.29s", entry.hint[0] ? entry.hint : entry.vendor);
    while (std::strlen(name) > 3U && measureTechText(name, 1, 1) > 168) {
      const size_t n = std::strlen(name);
      name[n - 1U] = '\0';
    }
    while (std::strlen(vendor) > 3U && measureTechText(vendor, 1, 1) > 198) {
      const size_t n = std::strlen(vendor);
      vendor[n - 1U] = '\0';
    }
    drawTechText(17, y + 4, name, selected ? kWhite : kLabel, 1, 1);
    drawTechText(17, y + 16, vendor, selected ? kSoft : kDim, 1, 1);
    char rssi[10];
    std::snprintf(rssi, sizeof(rssi), "%d", static_cast<int>(entry.rssi));
    drawTechText(222 - measureTechText(rssi, 1, 1), y + 4, rssi,
                 selected ? kBluetoothBlueBright : kSoft, 1, 1);
  }
  if (bluetoothSnapshot_.entryCount > maxRows) {
    const int16_t trackY = topY + 1;
    const int16_t trackH = static_cast<int16_t>(maxRows * 30 - 3);
    display_.drawFastVLine(237, trackY, trackH, kStatusLine);
    int16_t thumbH = static_cast<int16_t>((trackH * maxRows) / bluetoothSnapshot_.entryCount);
    if (thumbH < 10) thumbH = 10;
    const uint8_t maxScroll = static_cast<uint8_t>(bluetoothSnapshot_.entryCount - maxRows);
    const int16_t thumbY = static_cast<int16_t>(trackY +
        ((trackH - thumbH) * bluetoothToolScroll_) / maxScroll);
    display_.fillRect(236, thumbY, 3, thumbH, kWhite);
  }
}

void MainMenu::drawBluetoothRateGraph(int16_t x, int16_t y, int16_t width, int16_t height) {
  display_.fillRoundRect(x, y, width, height, 4, kBlack);
  display_.drawRoundRect(x, y, width, height, 4, kBorder);
  for (uint8_t grid = 1; grid < 4; ++grid) {
    const int16_t gy = static_cast<int16_t>(y + (height * grid) / 4);
    display_.drawFastHLine(x + 3, gy, width - 6, RGB565(12, 18, 26));
  }
  uint16_t maximum = 8;
  for (uint8_t index = 0; index < 48; ++index) {
    if (bluetoothSnapshot_.rateGraph[index] > maximum) maximum = bluetoothSnapshot_.rateGraph[index];
  }
  // Leave headroom so a brief peak does not stick to the top border.
  maximum = static_cast<uint16_t>(maximum + maximum / 5U + 1U);
  int16_t previousX = x + 4;
  int16_t previousY = y + height - 5;
  for (uint8_t index = 0; index < 48; ++index) {
    const int16_t px = static_cast<int16_t>(x + 4 + (index * (width - 8)) / 47);
    const int16_t py = static_cast<int16_t>(y + height - 5 -
        (static_cast<uint32_t>(bluetoothSnapshot_.rateGraph[index]) * (height - 11)) / maximum);
    if (index > 0) {
      display_.drawLine(previousX, previousY, px, py, kBluetoothBlueDim);
      display_.drawLine(previousX, previousY - 1, px, py - 1, kBluetoothBlueBright);
    }
    previousX = px;
    previousY = py;
  }
  char scale[20];
  std::snprintf(scale, sizeof(scale), "MAX %u ADV/S", static_cast<unsigned>(maximum));
  drawTechText(x + 6, y + 6, scale, kDim, 1, 1);
}

void MainMenu::drawBluetoothWaterfall(int16_t x, int16_t y,
                                         int16_t width, int16_t height) {
  if (width <= 4 || height <= 18 || height > 96 ||
      bluetoothWaterfallHistory_ == nullptr) {
    display_.fillRoundRect(x, y, width, height, 4, kBlack);
    display_.drawRoundRect(x, y, width, height, 4, kBorder);
    drawCenteredTechText(x + width / 2, y + height / 2 - 4,
                         "BLE WATERFALL UNAVAILABLE", kDim, 1, 1);
    return;
  }

  const bool newWaterfallSession = !bluetoothWaterfallInitialized_ ||
      bluetoothWaterfallTool_ != bluetoothSnapshot_.tool ||
      bluetoothSnapshot_.waterfallSequence < bluetoothWaterfallSequence_;
  if (newWaterfallSession) {
    std::memset(bluetoothWaterfallHistory_, 0,
                static_cast<size_t>(kBluetoothWaterfallWidth) * 96U);
    bluetoothWaterfallHead_ = 0;
    bluetoothWaterfallRows_ = 0;
    bluetoothWaterfallSequence_ = 0;
    bluetoothWaterfallTool_ = bluetoothSnapshot_.tool;
    bluetoothWaterfallInitialized_ = true;
  }
  if (bluetoothSnapshot_.waterfallSequence != bluetoothWaterfallSequence_) {
    std::memcpy(bluetoothWaterfallHistory_ +
                    static_cast<size_t>(bluetoothWaterfallHead_) * kBluetoothWaterfallWidth,
                bluetoothSnapshot_.waterfallRow, kBluetoothWaterfallWidth);
    bluetoothWaterfallHead_ = static_cast<uint8_t>(
        (bluetoothWaterfallHead_ + 1U) % 96U);
    if (bluetoothWaterfallRows_ < 96U) ++bluetoothWaterfallRows_;
    bluetoothWaterfallSequence_ = bluetoothSnapshot_.waterfallSequence;
  }

  display_.fillRect(x, y, width, height, kBlack);
  display_.drawRoundRect(x, y, width, height, 4, kBorder);
  const int16_t innerX = x + 2;
  const int16_t innerY = y + 2;
  const int16_t innerWidth = width - 4;
  const int16_t innerHeight = height - 16;
  if (bluetoothWaterfallRows_ == 0U) {
    drawCenteredTechText(x + width / 2, y + height / 2 - 6,
                         "WAITING FOR BLE ACTIVITY", kDim, 1, 0);
  } else {
    for (int16_t row = 0; row < innerHeight; ++row) {
      const uint32_t agePosition = static_cast<uint32_t>(row) * 95U * 256UL /
          std::max<int16_t>(1, innerHeight - 1);
      if ((agePosition >> 8U) >= bluetoothWaterfallRows_) continue;
      uint16_t runColor = wifiWaterfallColor(sampleWaterfallBilinear(
          bluetoothWaterfallHistory_, bluetoothWaterfallHead_,
          bluetoothWaterfallRows_, 96U, kBluetoothWaterfallWidth, 0U,
          agePosition));
      int16_t runStart = 0;
      for (int16_t column = 0; column <= innerWidth; ++column) {
        uint16_t nextColor = static_cast<uint16_t>(~runColor);
        if (column < innerWidth) {
          const uint32_t position = static_cast<uint32_t>(column) *
              (kBluetoothWaterfallWidth - 1U) * 256UL /
              std::max<int16_t>(1, innerWidth - 1);
          nextColor = wifiWaterfallColor(sampleWaterfallBilinear(
              bluetoothWaterfallHistory_, bluetoothWaterfallHead_,
              bluetoothWaterfallRows_, 96U, kBluetoothWaterfallWidth,
              position, agePosition));
        }
        if (column == innerWidth || nextColor != runColor) {
          display_.drawFastHLine(innerX + runStart, innerY + row,
                                 column - runStart, runColor);
          runStart = column;
          runColor = nextColor;
        }
      }
    }
  }
  drawTechText(innerX, y + height - 12, "FAR", RGB565(70, 86, 98), 1, 1);
  const char* nearText = "NEAR";
  drawTechText(x + width - 2 - measureTechText(nearText, 1, 1),
               y + height - 12, nearText, kBluetoothBlueBright, 1, 1);
}

void MainMenu::drawBluetoothDistanceBar(int16_t x, int16_t y, int16_t width,
                                        int8_t rssi, uint16_t distanceDm,
                                        bool live) {
  display_.fillRoundRect(x, y, width, 12, 3, kBlack);
  display_.drawRoundRect(x, y, width, 12, 3, kBorder);
  if (!live) {
    for (int16_t markerX = x + 4; markerX < x + width - 3; markerX += 8) {
      display_.drawFastHLine(markerX, y + 5, 4, kDim);
    }
    drawTechText(x, y + 17, "FAR", kDim, 1, 1);
    const char* status = "NOT DETECTED";
    drawTechText(x + width - measureTechText(status, 1, 1), y + 17,
                 status, kSignalYellow, 1, 1);
    return;
  }
  int16_t normalized = static_cast<int16_t>(rssi) + 95;
  if (normalized < 0) normalized = 0;
  if (normalized > 60) normalized = 60;
  const int16_t fillWidth = static_cast<int16_t>((width - 4) * normalized / 60);
  const uint16_t color = rssi >= -55 ? kSignalGreen :
                         (rssi >= -72 ? kSignalYellow : kSignalRed);
  if (fillWidth > 0) display_.fillRoundRect(x + 2, y + 2, fillWidth, 8, 2, color);
  char distance[24];
  std::snprintf(distance, sizeof(distance), "EST %u.%u M",
                static_cast<unsigned>(distanceDm / 10U),
                static_cast<unsigned>(distanceDm % 10U));
  drawTechText(x, y + 17, "FAR", kDim, 1, 1);
  const int16_t distanceWidth = measureTechText(distance, 1, 1);
  drawTechText(x + width - distanceWidth, y + 17, distance, color, 1, 1);
}

void MainMenu::pinBluetoothDetailEntry() {
  if (bluetoothSnapshot_.entryCount == 0 ||
      bluetoothToolSelected_ >= bluetoothSnapshot_.entryCount) return;
  bluetoothDetailEntry_ = bluetoothSnapshot_.entries[bluetoothToolSelected_];
  std::snprintf(bluetoothDetailAddress_, sizeof(bluetoothDetailAddress_), "%s",
                bluetoothDetailEntry_.address);
}

void MainMenu::rememberBluetoothToolSelection() {
  if (bluetoothSnapshot_.entryCount == 0 ||
      bluetoothToolSelected_ >= bluetoothSnapshot_.entryCount) {
    bluetoothSelectedIdentityKey_ = 0;
    bluetoothSelectedAddress_[0] = '\0';
    return;
  }
  const BluetoothListEntry& entry = bluetoothSnapshot_.entries[bluetoothToolSelected_];
  bluetoothSelectedIdentityKey_ = entry.identityKey;
  std::snprintf(bluetoothSelectedAddress_, sizeof(bluetoothSelectedAddress_), "%s",
                entry.address);
}

void MainMenu::restoreBluetoothToolSelection() {
  if (bluetoothSnapshot_.entryCount == 0) {
    bluetoothToolSelected_ = 0;
    bluetoothToolScroll_ = 0;
    bluetoothSelectedIdentityKey_ = 0;
    bluetoothSelectedAddress_[0] = '\0';
    return;
  }

  if (bluetoothSelectedIdentityKey_ != 0 || bluetoothSelectedAddress_[0] != '\0') {
    for (uint8_t index = 0; index < bluetoothSnapshot_.entryCount; ++index) {
      const BluetoothListEntry& candidate = bluetoothSnapshot_.entries[index];
      const bool identityMatch = bluetoothSelectedIdentityKey_ != 0 &&
          candidate.identityKey == bluetoothSelectedIdentityKey_;
      const bool addressMatch = bluetoothSelectedAddress_[0] != '\0' &&
          candidate.address[0] != '\0' &&
          std::strncmp(candidate.address, bluetoothSelectedAddress_,
                       sizeof(candidate.address)) == 0;
      if (identityMatch || addressMatch) {
        const uint8_t visibleRows = bluetoothVisibleEntryRows();
        const uint8_t maxScroll = bluetoothSnapshot_.entryCount > visibleRows
            ? static_cast<uint8_t>(bluetoothSnapshot_.entryCount - visibleRows) : 0;
        if (bluetoothToolScroll_ > maxScroll) bluetoothToolScroll_ = maxScroll;
        if (bluetoothToolAnchorRow_ >= visibleRows) bluetoothToolAnchorRow_ = visibleRows - 1U;
        uint8_t targetIndex = static_cast<uint8_t>(bluetoothToolScroll_ + bluetoothToolAnchorRow_);
        if (targetIndex >= bluetoothSnapshot_.entryCount) {
          targetIndex = bluetoothSnapshot_.entryCount - 1U;
        }

        if (index != targetIndex) {
          const BluetoothListEntry pinned = bluetoothSnapshot_.entries[index];
          if (index > targetIndex) {
            for (uint8_t move = index; move > targetIndex; --move) {
              bluetoothSnapshot_.entries[move] = bluetoothSnapshot_.entries[move - 1U];
            }
          } else {
            for (uint8_t move = index; move < targetIndex; ++move) {
              bluetoothSnapshot_.entries[move] = bluetoothSnapshot_.entries[move + 1U];
            }
          }
          bluetoothSnapshot_.entries[targetIndex] = pinned;
        }
        bluetoothToolSelected_ = targetIndex;
        return;
      }
    }
    bluetoothSelectedIdentityKey_ = 0;
    bluetoothSelectedAddress_[0] = '\0';
  }

  if (bluetoothToolSelected_ >= bluetoothSnapshot_.entryCount) {
    bluetoothToolSelected_ = static_cast<uint8_t>(bluetoothSnapshot_.entryCount - 1U);
  }
  rememberBluetoothToolSelection();
}

bool MainMenu::updatePinnedBluetoothDetailEntry() {
  for (uint8_t index = 0; index < bluetoothSnapshot_.entryCount; ++index) {
    const BluetoothListEntry& candidate = bluetoothSnapshot_.entries[index];
    const bool identityMatch = bluetoothDetailEntry_.identityKey != 0 &&
        candidate.identityKey == bluetoothDetailEntry_.identityKey;
    const bool addressMatch = bluetoothDetailAddress_[0] != '\0' &&
        std::strncmp(candidate.address, bluetoothDetailAddress_, sizeof(candidate.address)) == 0;
    if (identityMatch || addressMatch) {
      bluetoothDetailEntry_ = candidate;
      std::snprintf(bluetoothDetailAddress_, sizeof(bluetoothDetailAddress_), "%s",
                    candidate.address);
      return true;
    }
  }
  return false;
}

uint16_t MainMenu::bluetoothRadarColor(const BluetoothListEntry& entry) const {
  static constexpr uint16_t colors[] = {
      RGB565(66,210,255), RGB565(72,255,126), RGB565(255,190,52),
      RGB565(214,92,255), RGB565(255,84,108), RGB565(70,238,220),
      RGB565(245,245,245), RGB565(115,135,255), RGB565(255,120,48),
      RGB565(118,255,232), RGB565(255,102,196), RGB565(182,255,70),
      RGB565(255,230,92), RGB565(92,172,255), RGB565(206,132,255),
      RGB565(255,152,154)};
  uint32_t key = entry.identityKey;
  if (key == 0U) {
    key = 2166136261U;
    for (const char* current = entry.address; *current != '\0'; ++current) {
      key = (key ^ static_cast<uint8_t>(*current)) * 16777619U;
    }
  }
  return colors[key % (sizeof(colors) / sizeof(colors[0]))];
}

void MainMenu::drawBluetoothRadar(int16_t centerX, int16_t centerY, int16_t radius) {
  const uint16_t grid = RGB565(8, 44, 36);
  const uint16_t gridBright = RGB565(18, 92, 70);
  const uint16_t sweep = RGB565(58, 255, 150);
  display_.fillCircle(centerX, centerY, radius + 2, kBlack);
  for (int16_t ring = radius / 3; ring <= radius; ring += radius / 3) {
    display_.drawCircle(centerX, centerY, ring, ring == radius ? gridBright : grid);
  }
  display_.drawFastHLine(centerX - radius, centerY, radius * 2 + 1, grid);
  display_.drawFastVLine(centerX, centerY - radius, radius * 2 + 1, grid);
  display_.drawLine(centerX - radius * 7 / 10, centerY - radius * 7 / 10,
                    centerX + radius * 7 / 10, centerY + radius * 7 / 10, grid);
  display_.drawLine(centerX + radius * 7 / 10, centerY - radius * 7 / 10,
                    centerX - radius * 7 / 10, centerY + radius * 7 / 10, grid);

  const float sweepAngle = static_cast<float>((millis() / 18U) % 360U) *
      3.14159265f / 180.0f;
  for (uint8_t trail = 0; trail < 4U; ++trail) {
    const float angle = sweepAngle - static_cast<float>(trail) * 0.055f;
    const int16_t sx = static_cast<int16_t>(centerX + cosf(angle) * radius);
    const int16_t sy = static_cast<int16_t>(centerY + sinf(angle) * radius);
    display_.drawLine(centerX, centerY, sx, sy,
                      trail == 0 ? sweep :
                      scaleRgb565(sweep, static_cast<uint8_t>(65U - trail * 14U)));
  }
  display_.fillCircle(centerX, centerY, 2, sweep);

  for (uint8_t index = 0; index < bluetoothSnapshot_.entryCount; ++index) {
    const BluetoothListEntry& entry = bluetoothSnapshot_.entries[index];
    if (entry.name[0] == '\0' || std::strcmp(entry.name, "UNNAMED DEVICE") == 0) continue;
    const uint32_t hash = entry.identityKey != 0 ? entry.identityKey :
        static_cast<uint32_t>(index + 1U) * 2654435761U;
    const float angle = static_cast<float>(hash % 360U) * 3.14159265f / 180.0f;

    // One antenna cannot provide bearing. Radius is based directly on RSSI so
    // bringing a device closer updates immediately and does not depend on an
    // unreliable advertised TX-power byte.
    const int16_t rssi = entry.smoothedRssi == -127 ? entry.rssi : entry.smoothedRssi;
    float normalized = static_cast<float>(-rssi - 35) / 60.0f;
    if (normalized < 0.0f) normalized = 0.0f;
    if (normalized > 1.0f) normalized = 1.0f;
    const float radial = 8.0f + normalized * static_cast<float>(radius - 13);
    const int16_t dotX = static_cast<int16_t>(centerX + cosf(angle) * radial);
    const int16_t dotY = static_cast<int16_t>(centerY + sinf(angle) * radial);
    const uint16_t color = bluetoothRadarColor(entry);
    const bool selected = index == bluetoothToolSelected_;
    if (selected) {
      display_.drawLine(centerX, centerY, dotX, dotY, scaleRgb565(color, 45));
      display_.drawCircle(dotX, dotY, 7, kWhite);
      display_.drawCircle(dotX, dotY, 5, color);
      display_.fillCircle(dotX, dotY, 3, color);
    } else {
      display_.fillCircle(dotX, dotY, 3, color);
      display_.drawCircle(dotX, dotY, 4, scaleRgb565(color, 58));
    }
  }
}

void MainMenu::drawBluetoothToolBody() {
  display_.fillRect(0, 47, 240, 273, kBlack);
  const BluetoothToolId tool = bluetoothSnapshot_.tool;

  char status[42];
  std::snprintf(status, sizeof(status), "%s // %u ADV/S",
                bluetoothSnapshot_.running ? "SCAN ACTIVE" : "SCAN STOPPED",
                static_cast<unsigned>(bluetoothSnapshot_.advertisementsPerSecond));
  drawTechText(12, 51, status,
               bluetoothSnapshot_.running ? kBluetoothBlueBright : kSignalRed,
               1, 0);
  char totals[46];
  std::snprintf(totals, sizeof(totals), "%u DEV // %lu ADV // DROP %lu",
                static_cast<unsigned>(bluetoothSnapshot_.uniqueDevices),
                static_cast<unsigned long>(bluetoothSnapshot_.totalAdvertisements),
                static_cast<unsigned long>(bluetoothSnapshot_.droppedAdvertisements));
  drawTechText(12, 66, totals, kSoft, 1, 0);

  if (tool == BluetoothToolId::Radar) {
    drawTechText(14, 82, "NAMED DEVICES ONLY", kLabel, 1, 1);
    drawTechText(14, 95, "RSSI RANGE // NO PHYSICAL BEARING", kDim, 1, 0);
    drawBluetoothRadar(120, 167, 59);
    if (bluetoothSnapshot_.entryCount == 0) {
      drawCenteredTechText(120, 236, "NO NAMED BLE DEVICES", kDim, 1, 1);
      drawCenteredTechText(120, 252, "SCANNING CONTINUOUSLY", kSoft, 1, 1);
    } else {
      if (bluetoothToolSelected_ >= bluetoothSnapshot_.entryCount) bluetoothToolSelected_ = 0;
      const BluetoothListEntry& selected = bluetoothSnapshot_.entries[bluetoothToolSelected_];
      char nameLine[34];
      std::snprintf(nameLine, sizeof(nameLine), "%.32s", selected.name);
      drawTechText(14, 235, nameLine, bluetoothRadarColor(selected), 1, 0);
      char vendorLine[34];
      std::snprintf(vendorLine, sizeof(vendorLine), "%.32s",
                    selected.vendor[0] ? selected.vendor : "UNKNOWN VENDOR");
      drawTechText(14, 251, vendorLine, kSoft, 1, 0);
      const int8_t rssi = selected.smoothedRssi == -127 ? selected.rssi : selected.smoothedRssi;
      const char* proximity = rssi >= -45 ? "VERY CLOSE" :
                              (rssi >= -58 ? "CLOSE" :
                               (rssi >= -70 ? "NEAR" :
                                (rssi >= -82 ? "FAR" : "VERY FAR")));
      char detailLine[48];
      std::snprintf(detailLine, sizeof(detailLine), "%s // %d DBM // EST %u.%u M",
                    proximity, static_cast<int>(rssi),
                    static_cast<unsigned>(selected.distanceDm / 10U),
                    static_cast<unsigned>(selected.distanceDm % 10U));
      drawFittedTechText(14, 267, 212, detailLine,
                   rssi >= -58 ? kSignalGreen :
                   (rssi >= -75 ? kSignalYellow : kSignalRed), 1, 0);
    }
  } else if (tool == BluetoothToolId::Analyzer) {
    drawTechText(14, 82, "BLE ACTIVITY WATERFALL", kLabel, 1, 1);
    drawBluetoothWaterfall(12, 96, 216, 76);
    drawTechText(14, 178, "ADVERTISEMENT RATE", kLabel, 1, 1);
    drawBluetoothRateGraph(12, 191, 216, 41);
    char addresses[48];
    std::snprintf(addresses, sizeof(addresses), "PUBLIC %u // RANDOM %u // NAMED %u",
                  static_cast<unsigned>(bluetoothSnapshot_.publicAddresses),
                  static_cast<unsigned>(bluetoothSnapshot_.randomAddresses),
                  static_cast<unsigned>(bluetoothSnapshot_.namedDevices));
    drawTechText(14, 238, addresses, kWhite, 1, 0);
    char flagged[42];
    std::snprintf(flagged, sizeof(flagged), "FLAGGED %u // CACHE %u",
                  static_cast<unsigned>(bluetoothSnapshot_.flaggedDevices),
                  static_cast<unsigned>(bluetoothSnapshot_.entryCount));
    drawTechText(14, 254, flagged, kSoft, 1, 0);
    drawTechText(14, 270, "PASSIVE RX // NO CONNECTIONS", kDim, 1, 0);
  } else if (tool == BluetoothToolId::AdvertisementMonitor) {
    drawTechText(14, 86, "RECENT ADV // BURSTS MERGED", kLabel, 1, 1);
    drawBluetoothEntryList(101, 5);
  } else if (tool == BluetoothToolId::AirTagMonitor) {
    drawTechText(14, 86, "FIND MY PRESENCE MONITOR", kLabel, 1, 1);
    if (bluetoothSnapshot_.entryCount == 0) {
      drawCenteredTechText(120, 145, "NO FIND MY DEVICES", kDim, 1, 1);
      drawCenteredTechText(120, 164, "LISTENING CONTINUOUSLY", kSoft, 1, 1);
    } else {
      const BluetoothListEntry& strongest = bluetoothSnapshot_.entries[0];
      char count[40];
      std::snprintf(count, sizeof(count), "%u ACTIVE FIND MY DEVICES",
                    static_cast<unsigned>(bluetoothSnapshot_.entryCount));
      drawTechText(14, 104, count, kBluetoothBlueBright, 1, 1);
      drawTechText(14, 124, strongest.name, kWhite, 1, 0);
      drawTechText(14, 142, strongest.address, kDim, 1, 1);
      char signal[30];
      std::snprintf(signal, sizeof(signal), "%d DBM // OBS %u",
                    static_cast<int>(strongest.smoothedRssi),
                    static_cast<unsigned>(strongest.observations));
      drawTechText(14, 160, signal, kSoft, 1, 1);
      drawBluetoothDistanceBar(14, 187, 212, strongest.smoothedRssi,
                               strongest.distanceDm);
      drawBluetoothEntryList(239, 1);
    }
  } else if (tool == BluetoothToolId::ManufacturerSniff) {
    drawTechText(14, 84, "STRICT MANUFACTURER FILTER", kDim, 1, 1);
    char filter[36];
    std::snprintf(filter, sizeof(filter), "%.35s",
                  bluetoothManufacturerFilterName(bluetoothSnapshot_.manufacturerFilter));
    drawTechText(14, 98, filter, kLabel, 1, 0);
    drawBluetoothEntryList(115, 5);
  } else if (tool == BluetoothToolId::VendorSummary) {
    drawTechText(14, 86, "VENDOR GROUPS // OBSERVATION TOTALS", kLabel, 1, 0);
    drawBluetoothEntryList(101, 5);
  } else {
    drawTechText(14, 86, "GROUPED DEVICES // IDS MERGED", kLabel, 1, 0);
    drawBluetoothEntryList(101, 5);
  }

  display_.fillRect(0, 284, 240, 36, kBlack);
  if (tool == BluetoothToolId::Radar) {
    drawFooterHints("UP/DOWN: TARGET", "BOOT: BACK");
  } else if (tool == BluetoothToolId::Analyzer) {
    drawFooterHints("BOOT: BACK", "SELECT: RESNIFF");
  } else {
    drawFooterHints("BOOT: BACK", "SELECT: OPEN");
  }
  presentRegion(0, 47, 240, 273);
}

void MainMenu::drawBluetoothToolScreen() {
  beginAtomicRender();
  display_.fillScreen(kBlack);
  drawStatusBar();
  drawTechText(10, 28, "BLE", kWhite, 1, 1);
  drawTechText(38, 28, "//", kDim, 1, 1);
  const char* title = bluetoothToolName(bluetoothSnapshot_.tool);
  if (bluetoothSnapshot_.tool == BluetoothToolId::Radar) title = "RADAR";
  else if (bluetoothSnapshot_.tool == BluetoothToolId::Analyzer) title = "ANALYZER";
  else if (bluetoothSnapshot_.tool == BluetoothToolId::AdvertisementMonitor) title = "ADV MONITOR";
  else if (bluetoothSnapshot_.tool == BluetoothToolId::ManufacturerSniff) title = "VENDOR SNIFF";
  drawTechText(58, 28, title, kBluetoothBlueBright, 1, 0);
  display_.drawFastHLine(10, 44, 220, kStatusLine);
  drawBluetoothToolBody();
  lastBluetoothDrawVersion_ = bluetoothSnapshot_.stateVersion;
  endAtomicRender();
}

void MainMenu::openBluetoothSelectedDetail() {
  if (bluetoothSnapshot_.entryCount == 0 ||
      bluetoothToolSelected_ >= bluetoothSnapshot_.entryCount) return;
  pinBluetoothDetailEntry();
  transitionTo(Screen::BluetoothDetail, true);
}

void MainMenu::drawBluetoothDetailBody() {
  display_.fillRect(0, 47, 240, 251, kBlack);
  const bool live = updatePinnedBluetoothDetailEntry();
  const BluetoothListEntry& entry = bluetoothDetailEntry_;
  if (entry.identityKey == 0 && entry.address[0] == '\0') {
    drawCenteredTechText(120, 140, "DEVICE DETAIL UNAVAILABLE", kDim, 1, 1);
  } else if (bluetoothSnapshot_.tool == BluetoothToolId::VendorSummary &&
             entry.address[0] == '\0') {
    char devices[24];
    std::snprintf(devices, sizeof(devices), "%u", static_cast<unsigned>(entry.groupedAddresses));
    char observations[24];
    std::snprintf(observations, sizeof(observations), "%u", static_cast<unsigned>(entry.observations));
    char strongest[24];
    std::snprintf(strongest, sizeof(strongest), "%d DBM", static_cast<int>(entry.rssi));
    char firstSeen[28];
    std::snprintf(firstSeen, sizeof(firstSeen), "%lu SEC AGO",
                  static_cast<unsigned long>((millis() - entry.firstSeenMs) / 1000U));
    char lastSeen[28];
    std::snprintf(lastSeen, sizeof(lastSeen), "%lu SEC AGO",
                  static_cast<unsigned long>((millis() - entry.lastSeenMs) / 1000U));
    drawInfoRow(55, "VENDOR", entry.vendor[0] ? entry.vendor : entry.name);
    drawInfoRow(86, "DEVICES", devices);
    drawInfoRow(117, "OBSERVATIONS", observations);
    drawInfoRow(148, "STRONGEST", strongest);
    drawInfoRow(179, "FIRST SEEN", firstSeen);
    drawInfoRow(210, "LAST SEEN", lastSeen);
    drawTechText(14, 252, "AGGREGATE VENDOR SUMMARY", kBluetoothBlueBright, 1, 1);
    drawTechText(14, 270, live ? "LIVE GROUP" : "GROUP NO LONGER VISIBLE",
                 live ? kSoft : kSignalYellow, 1, 1);
  } else {
    char vendor[32];
    std::snprintf(vendor, sizeof(vendor), "%.31s", entry.vendor[0] ? entry.vendor : "UNKNOWN");
    char rssi[28];
    std::snprintf(rssi, sizeof(rssi), "%d DBM // TX %d", static_cast<int>(entry.smoothedRssi),
                  static_cast<int>(entry.txPower));
    char company[40];
    if (entry.companyId == 0xFFFF) std::snprintf(company, sizeof(company), "NONE");
    else std::snprintf(company, sizeof(company), "0X%04X // SIG", entry.companyId);
    char service[30];
    if (entry.serviceUuid == 0) std::snprintf(service, sizeof(service), "NONE");
    else std::snprintf(service, sizeof(service), "0X%04X", entry.serviceUuid);
    drawInfoRow(52, "NAME", entry.name);
    drawInfoRow(81, "ADDRESS", entry.address[0] ? entry.address : "AGGREGATE");
    drawInfoRow(110, "VENDOR", vendor);
    drawInfoRow(139, "COMPANY", company);
    drawInfoRow(168, "SERVICE", service);
    drawInfoRow(197, "RSSI", rssi);
    drawBluetoothDistanceBar(14, 230, 212, entry.smoothedRssi,
                             entry.distanceDm, live);
    char details[64];
    std::snprintf(details, sizeof(details), "%s // OBS %u // ADDR %u // %s",
                  entry.publicAddress ? "PUBLIC" : "RANDOMIZED",
                  static_cast<unsigned>(entry.observations),
                  static_cast<unsigned>(entry.groupedAddresses), live ? "LIVE" : "STALE");
    drawTechText(14, 266, details, live ? kBluetoothBlueBright : kSignalYellow, 1, 1);
  }
  display_.drawFastHLine(10, 286, 220, kStatusLine);
  drawTechText(12, 298, "BOOT: LIST", kSoft, 1, 1);
  presentRegion(0, 47, 240, 273);
}

void MainMenu::drawBluetoothDetailScreen() {
  beginAtomicRender();
  display_.fillScreen(kBlack);
  drawStatusBar();
  drawTechText(10, 28, "BLE", kWhite, 1, 1);
  drawTechText(38, 28, "//", kDim, 1, 1);
  drawTechText(58, 28, "DEVICE DETAIL", kBluetoothBlueBright, 1, 1);
  display_.drawFastHLine(10, 44, 220, kStatusLine);
  drawBluetoothDetailBody();
  lastBluetoothDrawVersion_ = bluetoothSnapshot_.stateVersion;
  endAtomicRender();
}

// ===== PROBE FLOOD =====
void MainMenu::drawProbeFloodScreen() {
  beginAtomicRender();
  drawCompactPageChrome("PROBE FLOOD");
  drawFittedTechText(12, 48, 216, "PROBE SPAM // RADIO TX ENABLED",
                     0x07FF, 1, 1); // Cyan
  drawProbeFloodBody();
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
}

void MainMenu::drawProbeFloodBody() {
  constexpr int16_t kPresentX = 10;
  constexpr int16_t kPresentY = 57;
  constexpr int16_t kPresentWidth = 220;
  constexpr int16_t kPresentHeight = 210;
  
  display_.fillRect(kPresentX, kPresentY, kPresentWidth, kPresentHeight, kBlack);
  
  char buffer[48];
  
  std::snprintf(buffer, sizeof(buffer), "CH %u",
                static_cast<unsigned>(getProbeFloodChannel()));
  drawInfoRow(91, "CHANNEL", buffer);
  
  std::snprintf(buffer, sizeof(buffer), "%lu SENT",
                static_cast<unsigned long>(getProbeFloodPacketsSent()));
  drawInfoRow(125, "PACKETS", buffer);
  
  std::snprintf(buffer, sizeof(buffer), "%d TARGET%s",
                getProbeFloodTargetCount(),
                getProbeFloodTargetCount() == 1 ? "" : "S");
  drawInfoRow(159, "ATTACKING", buffer);
  
  const char* currentTarget = getProbeFloodCurrentTarget();
  if (currentTarget != nullptr && currentTarget[0] != '\0') {
    std::snprintf(buffer, sizeof(buffer), "%.32s", currentTarget);
    drawInfoRow(193, "CURRENT SSID", buffer);
  }
  drawInfoRowColored(227, "STATUS",
                     isProbeFloodActive() ? "TRANSMITTING" : "START FAILED",
                     isProbeFloodActive() ? kSignalGreen : kSignalRed);
  
  presentRegion(kPresentX, kPresentY, kPresentWidth, kPresentHeight);
}

// ===== DEAUTH FLOOD =====
void MainMenu::drawDeauthFloodScreen() {
  beginAtomicRender();
  drawCompactPageChrome("DEAUTH FLOOD");
  drawFittedTechText(12, 48, 216, "DISCONNECT // RADIO TX ENABLED",
                     0xF800, 1, 1); // Red
  drawDeauthFloodBody();
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
}

void MainMenu::drawDeauthFloodBody() {
  constexpr int16_t kPresentX = 10;
  constexpr int16_t kPresentY = 57;
  constexpr int16_t kPresentWidth = 220;
  constexpr int16_t kPresentHeight = 210;
  
  display_.fillRect(kPresentX, kPresentY, kPresentWidth, kPresentHeight, kBlack);
  
  char buffer[48];
  
  std::snprintf(buffer, sizeof(buffer), "CH %u",
                static_cast<unsigned>(getDeauthFloodChannel()));
  drawInfoRow(91, "CHANNEL", buffer);
  
  std::snprintf(buffer, sizeof(buffer), "%lu SENT",
                static_cast<unsigned long>(getDeauthFloodPacketsSent()));
  drawInfoRow(125, "PACKETS", buffer);
  
  std::snprintf(buffer, sizeof(buffer), "%d TARGET%s",
                getDeauthFloodTargetCount(),
                getDeauthFloodTargetCount() == 1 ? "" : "S");
  drawInfoRow(159, "ATTACKING", buffer);
  
  const char* currentTarget = getDeauthFloodCurrentTarget();
  if (currentTarget != nullptr && currentTarget[0] != '\0') {
    std::snprintf(buffer, sizeof(buffer), "%.32s", currentTarget);
    drawInfoRow(193, "CURRENT SSID", buffer);
  }
  drawInfoRowColored(227, "STATUS",
                     isDeauthFloodActive() ? "TRANSMITTING" : "START FAILED",
                     isDeauthFloodActive() ? kSignalGreen : kSignalRed);
  
  presentRegion(kPresentX, kPresentY, kPresentWidth, kPresentHeight);
}

// ===== AP CLONE SPAM =====
void MainMenu::drawAPCloneSpamScreen() {
  beginAtomicRender();
  drawCompactPageChrome("AP CLONE SPAM");
  drawFittedTechText(12, 48, 216, "CLONE AP BEACONS // RADIO TX ENABLED",
                     0xB41F, 1, 1); // Purple
  drawAPCloneSpamBody();
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
}

void MainMenu::drawAPCloneSpamBody() {
  constexpr int16_t kPresentX = 10;
  constexpr int16_t kPresentY = 57;
  constexpr int16_t kPresentWidth = 220;
  constexpr int16_t kPresentHeight = 210;
  
  display_.fillRect(kPresentX, kPresentY, kPresentWidth, kPresentHeight, kBlack);
  
  char buffer[48];
  
  std::snprintf(buffer, sizeof(buffer), "CH %u",
                static_cast<unsigned>(getAPCloneSpamChannel()));
  drawInfoRow(91, "CHANNEL", buffer);
  
  std::snprintf(buffer, sizeof(buffer), "%lu SENT",
                static_cast<unsigned long>(getAPCloneSpamPacketsSent()));
  drawInfoRow(125, "BEACONS", buffer);
  
  std::snprintf(buffer, sizeof(buffer), "%d x 10 CLONES",
                 getAPCloneSpamTargetCount());
  drawInfoRow(159, "TARGETS", buffer);
  drawInfoRowColored(227, "STATUS",
                     isAPCloneSpamActive() ? "TRANSMITTING" : "START FAILED",
                     isAPCloneSpamActive() ? kSignalGreen : kSignalRed);
  
  presentRegion(kPresentX, kPresentY, kPresentWidth, kPresentHeight);
}

// ===== BAD MSG ATTACK =====
void MainMenu::drawBadMsgScreen() {
  beginAtomicRender();
  drawCompactPageChrome("BAD MSG");
  drawFittedTechText(12, 48, 216, "MALFORMED FRAMES // RADIO TX ENABLED",
                     0xFC60, 1, 1); // Orange
  drawBadMsgBody();
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
}

void MainMenu::drawBadMsgBody() {
  constexpr int16_t kPresentX = 10;
  constexpr int16_t kPresentY = 57;
  constexpr int16_t kPresentWidth = 220;
  constexpr int16_t kPresentHeight = 210;
  
  display_.fillRect(kPresentX, kPresentY, kPresentWidth, kPresentHeight, kBlack);
  
  char buffer[48];
  
  std::snprintf(buffer, sizeof(buffer), "CH %u",
                static_cast<unsigned>(getBadMsgChannel()));
  drawInfoRow(91, "CHANNEL", buffer);
  
  std::snprintf(buffer, sizeof(buffer), "%lu SENT",
                static_cast<unsigned long>(getBadMsgPacketsSent()));
  drawInfoRow(125, "PACKETS", buffer);
  drawInfoRowColored(227, "STATUS",
                     isBadMsgActive() ? "TRANSMITTING" : "START FAILED",
                     isBadMsgActive() ? kSignalGreen : kSignalRed);
  
  presentRegion(kPresentX, kPresentY, kPresentWidth, kPresentHeight);
}

// ===== CHANNEL SWITCH ATTACK =====
void MainMenu::drawChannelSwitchScreen() {
  beginAtomicRender();
  drawCompactPageChrome("CHANNEL SWITCH");
  drawFittedTechText(12, 48, 216, "CHANNEL HOP // RADIO TX ENABLED",
                     0x67EA, 1, 1); // Green
  drawChannelSwitchBody();
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
}

void MainMenu::drawChannelSwitchBody() {
  constexpr int16_t kPresentX = 10;
  constexpr int16_t kPresentY = 57;
  constexpr int16_t kPresentWidth = 220;
  constexpr int16_t kPresentHeight = 210;
  
  display_.fillRect(kPresentX, kPresentY, kPresentWidth, kPresentHeight, kBlack);
  
  char buffer[48];
  
  std::snprintf(buffer, sizeof(buffer), "CH %u",
                static_cast<unsigned>(getChannelSwitchChannel()));
  drawInfoRow(91, "CHANNEL", buffer);
  
  std::snprintf(buffer, sizeof(buffer), "%lu SENT",
                static_cast<unsigned long>(getChannelSwitchPacketsSent()));
  drawInfoRow(125, "PACKETS", buffer);
  drawInfoRowColored(227, "STATUS",
                     isChannelSwitchActive() ? "TRANSMITTING" : "START FAILED",
                     isChannelSwitchActive() ? kSignalGreen : kSignalRed);
  
  presentRegion(kPresentX, kPresentY, kPresentWidth, kPresentHeight);
}


// ===== QUIET ATTACK =====
void MainMenu::drawQuietAttackScreen() {
  beginAtomicRender();
  drawCompactPageChrome("QUIET ATTACK");
  drawFittedTechText(12, 48, 216, "SILENCE NETWORK // RADIO TX ENABLED",
                     0xFFE0, 1, 1); // Yellow
  drawQuietAttackBody();
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
}

void MainMenu::drawQuietAttackBody() {
  constexpr int16_t kPresentX = 10;
  constexpr int16_t kPresentY = 57;
  constexpr int16_t kPresentWidth = 220;
  constexpr int16_t kPresentHeight = 210;
  
  display_.fillRect(kPresentX, kPresentY, kPresentWidth, kPresentHeight, kBlack);
  
  char buffer[48];
  
  std::snprintf(buffer, sizeof(buffer), "CH %u",
                static_cast<unsigned>(getQuietAttackChannel()));
  drawInfoRow(91, "CHANNEL", buffer);
  
  std::snprintf(buffer, sizeof(buffer), "%lu SENT",
                static_cast<unsigned long>(getQuietAttackPacketsSent()));
  drawInfoRow(125, "PACKETS", buffer);
  drawInfoRowColored(227, "STATUS",
                     isQuietAttackActive() ? "TRANSMITTING" : "START FAILED",
                     isQuietAttackActive() ? kSignalGreen : kSignalRed);
  
  presentRegion(kPresentX, kPresentY, kPresentWidth, kPresentHeight);
}

// ===== ASSOC SLEEP ATTACK =====
void MainMenu::drawAssocSleepScreen() {
  beginAtomicRender();
  drawCompactPageChrome("SLEEP ATTACK");
  drawFittedTechText(12, 48, 216, "FORCE POWER SAVE // RADIO TX ENABLED",
                     0xF81F, 1, 1); // Magenta
  drawAssocSleepBody();
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
}

void MainMenu::drawAssocSleepBody() {
  constexpr int16_t kPresentX = 10;
  constexpr int16_t kPresentY = 57;
  constexpr int16_t kPresentWidth = 220;
  constexpr int16_t kPresentHeight = 210;
  
  display_.fillRect(kPresentX, kPresentY, kPresentWidth, kPresentHeight, kBlack);
  
  char buffer[48];
  
  std::snprintf(buffer, sizeof(buffer), "CH %u",
                static_cast<unsigned>(getAssocSleepChannel()));
  drawInfoRow(91, "CHANNEL", buffer);
  
  std::snprintf(buffer, sizeof(buffer), "%lu SENT",
                static_cast<unsigned long>(getAssocSleepPacketsSent()));
  drawInfoRow(125, "PACKETS", buffer);
  drawInfoRowColored(227, "STATUS",
                     isAssocSleepActive() ? "TRANSMITTING" : "START FAILED",
                     isAssocSleepActive() ? kSignalGreen : kSignalRed);
  
  presentRegion(kPresentX, kPresentY, kPresentWidth, kPresentHeight);
}

// ===== SAE COMMIT FLOOD (WPA3 DoS) =====
void MainMenu::drawSAECommitFloodScreen() {
  beginAtomicRender();
  drawCompactPageChrome("SAE COMMIT FLOOD");
  drawFittedTechText(12, 48, 216, "WPA3 DOS ATTACK // DRAGONBLOOD",
                     0xF800, 1, 1); // Red
  drawSAECommitFloodBody();
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
}

void MainMenu::drawSAECommitFloodBody() {
  constexpr int16_t kPresentX = 10;
  constexpr int16_t kPresentY = 57;
  constexpr int16_t kPresentWidth = 220;
  constexpr int16_t kPresentHeight = 210;
  
  display_.fillRect(kPresentX, kPresentY, kPresentWidth, kPresentHeight, kBlack);
  
  char buffer[48];
  
  std::snprintf(buffer, sizeof(buffer), "CH %u",
                static_cast<unsigned>(getSAECommitFloodChannel()));
  drawInfoRow(91, "CHANNEL", buffer);
  
  std::snprintf(buffer, sizeof(buffer), "%lu SENT",
                static_cast<unsigned long>(getSAECommitFloodPacketsSent()));
  drawInfoRow(125, "COMMITS", buffer);
  drawInfoRowColored(227, "STATUS",
                     isSAECommitFloodActive() ? "TRANSMITTING" : "START FAILED",
                     isSAECommitFloodActive() ? kSignalGreen : kSignalRed);
  
  presentRegion(kPresentX, kPresentY, kPresentWidth, kPresentHeight);
}

// ==================== BLE ATTACK SCREENS ====================
// Pattern: draw*() = full page drawn once on entry via transitionTo/redrawCurrentScreen
//          draw*Body() = partial stats redraw called every 500ms from tick()

// ---- SOUR APPLE ----
void MainMenu::drawBLEAttackSourApple() {
  beginAtomicRender();
  drawCompactPageChrome("SOUR APPLE");
  drawFittedTechText(12, 48, 216, "APPLE PROXIMITY // AIRPODS + BEATS",
                     kSoft, 1, 1);
  display_.fillRect(10, 70, 220, 130, kPanel);
  display_.drawRect(10, 70, 220, 130, kBorder);
  drawTechText(18, 80, "PACKETS SENT", kLabel, 1, 1);
  drawTechText(18, 130, "MAC ROTATION", kLabel, 1, 1);
  drawTechText(18, 145, "ACTIVE // NEW MAC PER BURST", RGB565(0, 255, 0), 1, 1);
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
  drawBLEAttackSourAppleBody();
}

void MainMenu::drawBLEAttackSourAppleBody() {
  char text[32];
  std::snprintf(text, sizeof(text), "%lu", static_cast<unsigned long>(getSourApplePacketsSent()));
  display_.fillRect(18, 95, 200, 32, kPanel);
  drawTechText(18, 95, text, RGB565(255, 100, 100), 2, 1);
  display_.fillRect(18, 174, 200, 10, kPanel);
  drawFittedTechText(18, 174, 200,
                     isBLEAttackRunning() ? "RUNNING // ADV BURSTS" : "ERROR // BLE STOPPED",
                     isBLEAttackRunning() ? kSignalGreen : kSignalRed, 1, 1);
  presentRegion(18, 95, 200, 89);
}

// ---- SWIFTPAIR SPAM ----
void MainMenu::drawBLEAttackSwiftPair() {
  beginAtomicRender();
  drawCompactPageChrome("SWIFTPAIR SPAM");
  drawFittedTechText(12, 48, 216, "WINDOWS PAIRING NOTIFICATION FLOOD",
                     kSoft, 1, 1);
  display_.fillRect(10, 70, 220, 130, kPanel);
  display_.drawRect(10, 70, 220, 130, kBorder);
  drawTechText(18, 80, "PACKETS SENT", kLabel, 1, 1);
  drawTechText(18, 130, "TARGET", kLabel, 1, 1);
  drawTechText(18, 145, "WINDOWS 10 / 11", RGB565(100, 150, 255), 1, 1);
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
  drawBLEAttackSwiftPairBody();
}

void MainMenu::drawBLEAttackSwiftPairBody() {
  char text[32];
  std::snprintf(text, sizeof(text), "%lu", static_cast<unsigned long>(getSwiftPairPacketsSent()));
  display_.fillRect(18, 95, 200, 32, kPanel);
  drawTechText(18, 95, text, RGB565(100, 150, 255), 2, 1);
  display_.fillRect(18, 174, 200, 10, kPanel);
  drawFittedTechText(18, 174, 200,
                     isBLEAttackRunning() ? "RUNNING // SWIFTPAIR" : "ERROR // BLE STOPPED",
                     isBLEAttackRunning() ? kSignalGreen : kSignalRed, 1, 1);
  presentRegion(18, 95, 200, 89);
}

// ---- ANDROID SPAM ----
void MainMenu::drawBLEAttackSamsung() {
  beginAtomicRender();
  drawCompactPageChrome("ANDROID SPAM");
  drawFittedTechText(12, 48, 216, "SAMSUNG / FAST PAIR DEVICE FLOOD",
                     kSoft, 1, 1);
  display_.fillRect(10, 70, 220, 130, kPanel);
  display_.drawRect(10, 70, 220, 130, kBorder);
  drawTechText(18, 80, "PACKETS SENT", kLabel, 1, 1);
  drawTechText(18, 130, "TARGET", kLabel, 1, 1);
  drawTechText(18, 145, "ANDROID FAST PAIR DEVICES", RGB565(100, 200, 255), 1, 1);
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
  drawBLEAttackSamsungBody();
}

void MainMenu::drawBLEAttackSamsungBody() {
  char text[32];
  std::snprintf(text, sizeof(text), "%lu", static_cast<unsigned long>(getSamsungPacketsSent()));
  display_.fillRect(18, 95, 200, 32, kPanel);
  drawTechText(18, 95, text, RGB565(100, 200, 255), 2, 1);
  display_.fillRect(18, 174, 200, 10, kPanel);
  drawFittedTechText(18, 174, 200,
                     isBLEAttackRunning() ? "RUNNING // FAST PAIR" : "ERROR // BLE STOPPED",
                     isBLEAttackRunning() ? kSignalGreen : kSignalRed, 1, 1);
  presentRegion(18, 95, 200, 89);
}

// ---- BT SPAM ALL ----
void MainMenu::drawBLEAttackSpamAll() {
  beginAtomicRender();
  drawCompactPageChrome("BT SPAM ALL");
  drawFittedTechText(12, 48, 216, "COMBINED ATTACK // ALL PLATFORMS",
                     kSoft, 1, 1);
  display_.fillRect(10, 70, 220, 160, kPanel);
  display_.drawRect(10, 70, 220, 160, kBorder);
  drawTechText(18, 80, "PACKETS SENT", kLabel, 1, 1);
  drawTechText(18, 140, "CYCLING", kLabel, 1, 1);
  drawTechText(18, 155, "APPLE", RGB565(255, 100, 100), 1, 1);
  drawTechText(80, 155, "WINDOWS", RGB565(100, 150, 255), 1, 1);
  drawTechText(160, 155, "ANDROID", RGB565(100, 200, 255), 1, 1);
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
  drawBLEAttackSpamAllBody();
}

void MainMenu::drawBLEAttackSpamAllBody() {
  char text[32];
  std::snprintf(text, sizeof(text), "%lu", static_cast<unsigned long>(getBTSpamAllPacketsSent()));
  display_.fillRect(18, 95, 200, 32, kPanel);
  drawTechText(18, 95, text, RGB565(255, 0, 255), 2, 1);
  display_.fillRect(18, 190, 200, 10, kPanel);
  drawFittedTechText(18, 190, 200,
                     isBLEAttackRunning() ? "RUNNING // ROTATING MODES" : "ERROR // BLE STOPPED",
                     isBLEAttackRunning() ? kSignalGreen : kSignalRed, 1, 1);
  presentRegion(18, 95, 200, 105);
}

// ---- BLE SPOOFER (v1 style: one screen, SELECT sends once) ----
void MainMenu::drawBLESpooferMenuRow(uint8_t visibleRow, uint8_t itemIndex, bool selected) {
  if (itemIndex >= static_cast<uint8_t>(getBLESpooferDeviceCount())) return;
  const int16_t y = static_cast<int16_t>(61 + visibleRow * 30);
  display_.fillRect(11, y + 1, 214, 27, selected ? kPanelSelected : kBlack);
  display_.drawRect(10, y, 216, 29, selected ? kBorderSelected : kBorder);
  char number[4];
  std::snprintf(number, sizeof(number), "%02u", static_cast<unsigned>(itemIndex + 1U));
  drawTechText(18, y + 10, number, selected ? kWhite : kDim, 1, 1);
  drawFittedTechText(44, y + 10, 158,
                     getBLESpooferDeviceName(itemIndex),
                     selected ? kWhite : kLabel, 1, 1);
  if (selected) drawTechText(210, y + 10, ">", kWhite, 1, 1);
}

void MainMenu::drawBLESpooferMenu() {
  beginAtomicRender();
  drawCompactPageChrome("BLE SPOOFER");
  drawTechText(12, 48, "SELECT DEVICE // SELECT TO SEND", kSoft, 1, 1);

  constexpr uint8_t kSpooferVisible = 7;
  display_.fillRect(10, 61, 216, kSpooferVisible * 30, kBlack);
  display_.drawRect(10, 61, 216, kSpooferVisible * 30, kBorder);
  for (uint8_t row = 0; row < kSpooferVisible; ++row) {
    const uint8_t item = static_cast<uint8_t>(bleSpooferScroll_ + row);
    if (item < static_cast<uint8_t>(getBLESpooferDeviceCount())) {
      drawBLESpooferMenuRow(row, item, item == bleSpooferSelected_);
    }
  }

  // Sent feedback row at bottom
  if (bleSpooferSentCount_ > 0) {
    char sent[48];
    std::snprintf(sent, sizeof(sent), "SENT %lu // %s",
                  static_cast<unsigned long>(bleSpooferSentCount_),
                  getBLESpooferDeviceName(bleSpooferLastSent_));
    display_.fillRect(10, 275, 220, 14, kBlack);
    drawFittedTechText(12, 276, 216, sent, RGB565(0, 255, 0), 1, 1);
  }

  drawFooterHints("BACK: EXIT", "SELECT: SEND");
  endAtomicRender();
}

// Called from activateSelection() when on BLE Spoofer screen
void MainMenu::bleSendSpooferDevice() {
  // A one-shot spoof still owns NimBLE briefly; preserve the guarded handoff
  // even if the task finishes before the user leaves this menu.
  bluetoothAttackHandoffPending_ = true;
  bluetoothHandoffReadyAt_ = 0;
  // Init BLE if not already done
  initBLESpoofer();
  setBLESpooferDevice(bleSpooferSelected_);
  updateBLESpoofer();  // sends one packet

  const bool started = isBLEAttackRunning();
  if (started) {
    bleSpooferSentCount_++;
    bleSpooferLastSent_ = bleSpooferSelected_;
    updateStatusLedAppActivity(bleSpooferSentCount_);
    triggerStatusLedEvent(StatusLedEvent::Action);
  } else {
    triggerStatusLedEvent(StatusLedEvent::Error);
  }

  // Redraw just the bottom feedback row — no full redraw
  char sent[48];
  if (started) {
    std::snprintf(sent, sizeof(sent), "SENT %lu // %s",
                  static_cast<unsigned long>(bleSpooferSentCount_),
                  getBLESpooferDeviceName(bleSpooferLastSent_));
  } else {
    std::snprintf(sent, sizeof(sent), "SEND FAILED // BLE UNAVAILABLE");
  }
  display_.fillRect(10, 275, 220, 14, kBlack);
  drawFittedTechText(12, 276, 216, sent,
                     started ? RGB565(0, 255, 0) : RGB565(255, 70, 70),
                     1, 1);
  presentRegion(10, 275, 220, 14);
}

// ---- BLE BEACON SPAM ----
void MainMenu::drawBLEAttackBeaconSpam() {
  beginAtomicRender();
  drawCompactPageChrome("BLE BEACON SPAM");
  drawFittedTechText(12, 48, 216, "MULTI-OS // IOS ANDROID WINDOWS",
                     kSoft, 1, 1);
  display_.fillRect(10, 70, 220, 165, kPanel);
  display_.drawRect(10, 70, 220, 165, kBorder);
  drawTechText(18, 80, "BEACONS SENT", kLabel, 1, 1);
  drawTechText(18, 130, "STRATEGY", kLabel, 1, 1);
  drawTechText(18, 155, "LAST DEVICE", kLabel, 1, 1);
  drawFooterHints("BACK: STOP", "");
  endAtomicRender();
  getBLEBeaconSpamLastName(bleBeaconLastName_, sizeof(bleBeaconLastName_));
  drawBLEAttackBeaconSpamBody();
}

void MainMenu::drawBLEAttackBeaconSpamBody() {
  const uint32_t cnt = getBLEBeaconSpamPacketsSent();
  const uint8_t strat = static_cast<uint8_t>(cnt % 3);
  static const char* kStratNames[] = {"GATT NAMED", "HEALTH GATT", "iBEACON"};

  char text[32];
  std::snprintf(text, sizeof(text), "%lu", static_cast<unsigned long>(cnt));
  display_.fillRect(18, 95, 200, 32, kPanel);
  drawTechText(18, 95, text, RGB565(100, 255, 100), 2, 1);

  display_.fillRect(18, 143, 210, 10, kPanel);
  drawTechText(18, 143, kStratNames[strat], RGB565(0, 220, 255), 1, 1);

  display_.fillRect(18, 168, 210, 10, kPanel);
  drawFittedTechText(18, 168, 210, bleBeaconLastName_,
                     RGB565(100, 255, 100), 1, 1);
  display_.fillRect(18, 201, 210, 10, kPanel);
  drawFittedTechText(18, 201, 210,
                     isBLEAttackRunning() ? "RUNNING // BEACON ROTATION" : "ERROR // BLE STOPPED",
                     isBLEAttackRunning() ? kSignalGreen : kSignalRed, 1, 1);

  presentRegion(18, 95, 210, 116);
}

// ---- SUB-GHZ JAMMER ----
void MainMenu::drawSubGhzJammerScreen() {
  drawSubGhzJammerBody();
}

void MainMenu::drawSubGhzJammerBody() {
  beginAtomicRender();

  const bool running = subGhzJammerSnapshot_.running;
  drawCompactPageChrome("SUB-GHZ JAMMER");

  const bool cc1101Present = subGhzJammerSnapshot_.cc1101Present;

  drawTechText(12, 48, "CC1101 SUB-GHZ // AUTHORIZED LAB USE", kSoft, 1, 0);

  if (!cc1101Present) {
    display_.fillRoundRect(10, 70, 220, 116, 5, kPanel);
    display_.drawRoundRect(10, 70, 220, 116, 5, kSignalRed);
    display_.fillCircle(24, 88, 3, kSignalRed);
    drawTechText(36, 84, "CC1101 HARDWARE OFFLINE", kSignalRed, 1, 1);
    display_.drawFastHLine(18, 103, 204, kStatusLine);
    drawTechText(18, 116, "CC1101-A  SPI2 // CS1 GDO0-40", kLabel, 1, 0);
    drawTechText(18, 137, "CC1101-B  SPI2 // CS17 GDO0-42", kLabel, 1, 0);
    drawTechText(18, 160, "CHECK 3.3V POWER AND WIRING", kSoft, 1, 0);

    display_.fillRoundRect(10, 199, 220, 54, 4, kBlack);
    display_.drawRoundRect(10, 199, 220, 54, 4, kBorder);
    drawTechText(18, 211, "START BLOCKED", kSignalYellow, 1, 1);
    drawTechText(18, 231, "REBOOT AFTER HARDWARE CHECK", kDim, 1, 0);

    drawFooterHints("BOOT: BACK", "");
    endAtomicRender();
    return;
  }

  const uint16_t sessionColor = running ? kSignalRed : kSignalGreen;
  display_.fillRoundRect(10, 61, 220, 24, 4, kPanel);
  display_.drawRoundRect(10, 61, 220, 24, 4, sessionColor);
  display_.fillCircle(21, 73, 3, sessionColor);
  drawTechText(31, 69, running ? "JAMMING ACTIVE" : "SYSTEM READY",
               sessionColor, 1, 1);

  char elapsedText[24];
  if (running) {
    uint32_t elapsed = subGhzJammerSnapshot_.elapsedMs / 1000;
    std::snprintf(elapsedText, sizeof(elapsedText), "%lus", static_cast<unsigned long>(elapsed));
  } else {
    strcpy(elapsedText, "IDLE");
  }
  drawTechText(222 - measureTechText(elapsedText, 1, 0), 69,
               elapsedText, running ? kSignalRed : kDim, 1, 0);

  auto drawEditableRow = [&](uint8_t selectionIndex,
                             int16_t y,
                             const char* label,
                             const char* value,
                             const char* detail,
                             uint16_t valueColor) {
    constexpr int16_t kRowX = 10;
    constexpr int16_t kRowWidth = 220;
    constexpr int16_t kRowHeight = 36;
    const bool selected = subGhzJammerSelected_ == selectionIndex;

    display_.fillRoundRect(kRowX, y, kRowWidth, kRowHeight, 4,
                           selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(kRowX, y, kRowWidth, kRowHeight, 4,
                           selected ? kBorderSelected : kBorder);
    display_.fillRect(15, y + 8, 2, 20,
                      selected ? kWhite : scaleRgb565(valueColor, 55));

    drawTechText(23, y + 5, label, selected ? kWhite : kLabel, 1, 1);
    // Keep every changing value inside a dedicated right-hand column. Long
    // preset/frequency names are fitted instead of being right-aligned past
    // the row's left border and colliding with the label.
    drawFittedTechText(126, y + 5, 96, value,
                       selected ? kWhite : valueColor, 1, 1);
    drawTechText(23, y + 20, detail,
                selected ? kWhite : kSoft, 1, 0);
  };

  char freqText[24];
  std::snprintf(freqText, sizeof(freqText), "%lu.%03lu MHz",
                static_cast<unsigned long>(subGhzJammerSnapshot_.frequencyHz / 1000000UL),
                static_cast<unsigned long>((subGhzJammerSnapshot_.frequencyHz / 1000UL) % 1000UL));
  drawEditableRow(0, 91, "FREQUENCY", freqText,
                 running ? "LOCKED WHILE ACTIVE" : "LEFT/RIGHT ADJUST", kSignalYellow);

  drawEditableRow(1, 137, "MODULATION",
                 cc1101jammer::modulationName(subGhzJammerSnapshot_.modulation),
                 running ? "LOCKED WHILE ACTIVE" : "LEFT/RIGHT ADJUST", kWifiBlue);

  drawEditableRow(2, 183, "POWER",
                 cc1101jammer::powerLevelName(
                     subGhzJammerSnapshot_.powerLevel),
                 running ? "LOCKED WHILE ACTIVE" : "LEFT/RIGHT ADJUST", kSignalGreen);

  display_.fillRoundRect(10, 229, 220, 45, 4, kPanel);
  display_.drawRoundRect(10, 229, 220, 45, 4, kBorder);
  drawTechText(18, 237, "STATUS // READ ONLY", kLabel, 1, 1);
  display_.drawFastHLine(18, 250, 204, kStatusLine);
  drawFittedTechText(18, 258, 204, subGhzJammerSnapshot_.status, kSoft, 1, 0);

  drawFooterHints(running ? "SELECT: STOP" : "SELECT: START", "BACK: EXIT");
  endAtomicRender();
}

// ---- SUB-GHZ REPLAY ----
void MainMenu::drawSubGhzReplayScreen() {
  drawSubGhzReplayBody();
}

void MainMenu::drawSubGhzReplayBody() {
  beginAtomicRender();

  drawCompactPageChrome("SUB-GHZ REPLAY");

  const bool cc1101Present = subGhzReplaySnapshot_.cc1101Present;

  drawTechText(12, 48, "CC1101 SUB-GHZ // CAPTURE & REPLAY", kSoft, 1, 0);

  if (!cc1101Present) {
    display_.fillRoundRect(10, 70, 220, 116, 5, kPanel);
    display_.drawRoundRect(10, 70, 220, 116, 5, kSignalRed);
    display_.fillCircle(24, 88, 3, kSignalRed);
    drawTechText(36, 84, "CC1101 HARDWARE OFFLINE", kSignalRed, 1, 1);
    drawTechText(18, 116, "CHECK 3.3V POWER AND WIRING", kSoft, 1, 0);

    display_.fillRoundRect(10, 199, 220, 54, 4, kBlack);
    display_.drawRoundRect(10, 199, 220, 54, 4, kBorder);
    drawTechText(18, 211, "START BLOCKED", kSignalYellow, 1, 1);

    drawFooterHints("BOOT: BACK", "");
    endAtomicRender();
    return;
  }

  const char* stateName = cc1101replay::stateName(subGhzReplaySnapshot_.state);
  const uint16_t stateColor = (subGhzReplaySnapshot_.state == cc1101replay::ReplayState::Listening ||
                              subGhzReplaySnapshot_.state == cc1101replay::ReplayState::Capturing) ?
                              kSignalRed : kSignalGreen;

  display_.fillRoundRect(10, 61, 220, 24, 4, kPanel);
  display_.drawRoundRect(10, 61, 220, 24, 4, stateColor);
  display_.fillCircle(21, 73, 3, stateColor);
  drawTechText(31, 69, stateName, stateColor, 1, 1);

  char freqText[24];
  std::snprintf(freqText, sizeof(freqText), "%lu.%03lu MHz",
                static_cast<unsigned long>(subGhzReplaySnapshot_.frequencyHz / 1000000UL),
                static_cast<unsigned long>((subGhzReplaySnapshot_.frequencyHz / 1000UL) % 1000UL));
  const bool canSave = (subGhzReplaySnapshot_.state == cc1101replay::ReplayState::Decoded ||
                       subGhzReplaySnapshot_.state == cc1101replay::ReplayState::RawCaptured);
  const bool receiving =
      subGhzReplaySnapshot_.state == cc1101replay::ReplayState::Listening ||
      subGhzReplaySnapshot_.state == cc1101replay::ReplayState::Capturing;

  auto drawCompactSetting = [&](uint8_t selectionIndex, int16_t x,
                                const char* label, const char* value,
                                uint16_t valueColor) {
    const bool selected = subGhzReplaySelected_ == selectionIndex;
    display_.fillRoundRect(x, 89, 106, 29, 3,
                           selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(x, 89, 106, 29, 3,
                           selected ? kBorderSelected : kBorder);
    drawTechText(x + 6, 94, label, selected ? kWhite : kLabel, 1, 0);
    drawFittedTechText(x + 6, 106, 94, value,
                       selected ? kWhite : valueColor, 1, 0);
  };
  drawCompactSetting(0, 10, "FREQUENCY", freqText, kSignalYellow);
  drawCompactSetting(1, 124, "PRESET",
                     subghzpreset::presetName(subGhzReplaySnapshot_.preset),
                     kWifiBlue);

  const bool traceSelected = subGhzReplaySelected_ == 2U;
  display_.fillRoundRect(10, 122, 220, 110, 4, kBlack);
  display_.drawRoundRect(10, 122, 220, 110, 4,
                         traceSelected ? kBorderSelected : kBorder);
  char edgesText[24];
  std::snprintf(edgesText, sizeof(edgesText), "RAW TRACE // %u EDGES",
                subGhzReplaySnapshot_.rawTimingCount);
  drawTechText(17, 128, edgesText,
               traceSelected ? kWhite : kSignalGreen, 1, 0);

  const bool saveSelected = subGhzReplaySelected_ == 3U;
  display_.fillRoundRect(171, 126, 52, 17, 2,
                         saveSelected ? kPanelSelected : kPanel);
  display_.drawRoundRect(171, 126, 52, 17, 2,
                         saveSelected ? kBorderSelected : kBorder);
  drawCenteredTechText(197, 131, canSave ? "SAVE" : "NO SD",
                       saveSelected ? kWhite : (canSave ? kSignalGreen : kDim),
                       1, 0);

  constexpr int16_t kPlotX = 16;
  constexpr int16_t kPlotY = 148;
  constexpr int16_t kPlotWidth = 208;
  constexpr int16_t kPlotHeight = 77;
  constexpr int16_t kHighY = kPlotY + 14;
  constexpr int16_t kLowY = kPlotY + kPlotHeight - 14;
  display_.fillRect(kPlotX, kPlotY, kPlotWidth, kPlotHeight, kPanel);
  for (int16_t x = kPlotX; x < kPlotX + kPlotWidth; x += 26) {
    display_.drawFastVLine(x, kPlotY, kPlotHeight, kStatusLine);
  }
  display_.drawFastHLine(kPlotX, kHighY, kPlotWidth, kStatusLine);
  display_.drawFastHLine(kPlotX, kLowY, kPlotWidth, kStatusLine);

  if (subGhzReplaySnapshot_.waveformTimingCount > 0U) {
    uint64_t scaledTotalUs = 0U;
    for (uint16_t index = 0;
         index < subGhzReplaySnapshot_.waveformTimingCount; ++index) {
      const int64_t signedUs = subGhzReplaySnapshot_.waveformTimings[index];
      const uint32_t durationUs = static_cast<uint32_t>(
          signedUs < 0 ? -signedUs : signedUs);
      scaledTotalUs += std::min<uint32_t>(durationUs, 20000U);
    }
    scaledTotalUs = std::max<uint64_t>(scaledTotalUs, 1U);
    uint64_t elapsedUs = 0U;
    int16_t cursorX = kPlotX;
    for (uint16_t index = 0;
         index < subGhzReplaySnapshot_.waveformTimingCount; ++index) {
      const int32_t signedUs = subGhzReplaySnapshot_.waveformTimings[index];
      const uint32_t durationUs = static_cast<uint32_t>(
          signedUs < 0 ? -static_cast<int64_t>(signedUs) : signedUs);
      elapsedUs += std::min<uint32_t>(durationUs, 20000U);
      int16_t nextX = static_cast<int16_t>(
          kPlotX + (elapsedUs * (kPlotWidth - 1U)) / scaledTotalUs);
      nextX = std::max<int16_t>(cursorX + 1, nextX);
      nextX = std::min<int16_t>(kPlotX + kPlotWidth - 1, nextX);
      const int16_t levelY = signedUs >= 0 ? kHighY : kLowY;
      display_.drawFastHLine(cursorX, levelY,
                             std::max<int16_t>(1, nextX - cursorX + 1),
                             kSignalGreen);
      if (index + 1U < subGhzReplaySnapshot_.waveformTimingCount) {
        const int16_t nextY =
            subGhzReplaySnapshot_.waveformTimings[index + 1U] >= 0
                ? kHighY : kLowY;
        if (nextY != levelY) {
          display_.drawFastVLine(nextX, std::min(levelY, nextY),
                                 std::abs(nextY - levelY) + 1,
                                 kSignalGreen);
        }
      }
      cursorX = nextX;
      if (cursorX >= kPlotX + kPlotWidth - 1) break;
    }
  } else {
    drawCenteredTechText(
        120, 181,
        receiving ? "WAITING FOR SIGNAL" : "SELECT TO ARM RECEIVER",
        receiving ? kSignalYellow : kDim, 1, 0);
  }

  display_.fillRoundRect(10, 236, 220, 42, 4, kPanel);
  display_.drawRoundRect(10, 236, 220, 42, 4, kBorder);
  drawTechText(17, 242, "STATUS", kLabel, 1, 0);
  drawFittedTechText(17, 258, 206, subGhzReplaySnapshot_.status,
                     kSoft, 1, 0);

  const char* leftHint = receiving
      ? "SELECT: STOP"
      : (canSave
             ? (subGhzReplaySelected_ == 3U ? "SELECT: SAVE"
                                            : "SELECT: REPLAY")
             : "SELECT: LISTEN");
  drawFooterHints(leftHint, receiving ? "HOLD: REARM" : "HOLD: NEW CAP");
  endAtomicRender();
}

// ---- SUB-GHZ TRANSMIT ----
void MainMenu::drawSubGhzTransmitScreen() {
  drawSubGhzTransmitBody();
}

void MainMenu::drawSubGhzTransmitBody() {
  beginAtomicRender();

  drawCompactPageChrome("SUB-GHZ TRANSMIT");

  const bool cc1101Present = subGhzTransmitSnapshot_.cc1101Present;

  drawTechText(12, 48, "CC1101 SUB-GHZ // LOAD & TRANSMIT", kSoft, 1, 0);

  if (!cc1101Present) {
    display_.fillRoundRect(10, 70, 220, 116, 5, kPanel);
    display_.drawRoundRect(10, 70, 220, 116, 5, kSignalRed);
    display_.fillCircle(24, 88, 3, kSignalRed);
    drawTechText(36, 84, "CC1101 HARDWARE OFFLINE", kSignalRed, 1, 1);
    drawTechText(18, 116, "CHECK 3.3V POWER AND WIRING", kSoft, 1, 0);

    display_.fillRoundRect(10, 199, 220, 54, 4, kBlack);
    display_.drawRoundRect(10, 199, 220, 54, 4, kBorder);
    drawTechText(18, 211, "START BLOCKED", kSignalYellow, 1, 1);

    drawFooterHints("BOOT: BACK", "");
    endAtomicRender();
    return;
  }

  const uint16_t sessionColor = subGhzTransmitSnapshot_.fileLoaded ? kSignalGreen : kSignalRed;
  display_.fillRoundRect(10, 61, 220, 24, 4, kPanel);
  display_.drawRoundRect(10, 61, 220, 24, 4, sessionColor);
  display_.fillCircle(21, 73, 3, sessionColor);
  drawTechText(31, 69, subGhzTransmitSnapshot_.fileLoaded ? "FILE LOADED" : "NO FILE",
               sessionColor, 1, 1);

  auto drawEditableRow = [&](uint8_t selectionIndex,
                             int16_t y,
                             const char* label,
                             const char* value,
                             uint16_t valueColor) {
    constexpr int16_t kRowX = 10;
    constexpr int16_t kRowWidth = 220;
    constexpr int16_t kRowHeight = 36;
    const bool selected = subGhzTransmitSelected_ == selectionIndex;

    display_.fillRoundRect(kRowX, y, kRowWidth, kRowHeight, 4,
                           selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(kRowX, y, kRowWidth, kRowHeight, 4,
                           selected ? kBorderSelected : kBorder);
    display_.fillRect(15, y + 8, 2, 20,
                      selected ? kWhite : scaleRgb565(valueColor, 55));

    drawTechText(23, y + 5, label, selected ? kWhite : kLabel, 1, 1);
    drawFittedTechText(126, y + 5, 96, value,
                       selected ? kWhite : valueColor, 1, 1);
  };

  char freqText[24];
  std::snprintf(freqText, sizeof(freqText), "%lu.%03lu MHz",
                static_cast<unsigned long>(subGhzTransmitSnapshot_.frequencyHz / 1000000UL),
                static_cast<unsigned long>((subGhzTransmitSnapshot_.frequencyHz / 1000UL) % 1000UL));
  drawEditableRow(0, 91, "FREQUENCY", freqText, kSignalYellow);

  drawEditableRow(1, 137, "PROTOCOL", subGhzTransmitSnapshot_.protocol, kWifiBlue);

  char repeatsText[24];
  std::snprintf(repeatsText, sizeof(repeatsText), "%d REPEATS", subGhzTransmitSnapshot_.repeats);
  drawEditableRow(2, 183, "REPEATS", repeatsText, kSignalGreen);

  display_.fillRoundRect(10, 229, 220, 45, 4, kPanel);
  display_.drawRoundRect(10, 229, 220, 45, 4, kBorder);
  drawTechText(18, 237, "STATUS // READ ONLY", kLabel, 1, 1);
  display_.drawFastHLine(18, 250, 204, kStatusLine);
  drawFittedTechText(18, 258, 204, subGhzTransmitSnapshot_.status, kSoft, 1, 0);

  const char* leftHint = subGhzTransmitSnapshot_.fileLoaded ? "SELECT: TRANSMIT" : "SELECT: LOAD";
  drawFooterHints(leftHint, "BACK: EXIT");
  endAtomicRender();
}

// ---- SUB-GHZ SAVED FILES ----
void MainMenu::drawSubGhzSavedFilesScreen() {
  beginAtomicRender();
  drawCompactPageChrome("SAVED SUB-GHZ");

  const bool cc1101Present = subGhzTransmitSnapshot_.cc1101Present;

  if (!sdMounted_ || !fileManager_.sdMounted) {
    display_.fillRoundRect(10, 70, 220, 116, 5, kPanel);
    display_.drawRoundRect(10, 70, 220, 116, 5, kSignalYellow);
    display_.fillCircle(24, 88, 3, kSignalYellow);
    drawTechText(36, 84, "MICROSD NOT MOUNTED", kSignalYellow, 1, 1);
    drawTechText(18, 116, "INSERT A CARD TO LOAD .SUB FILES", kSoft, 1, 0);

    display_.fillRoundRect(10, 199, 220, 54, 4, kBlack);
    display_.drawRoundRect(10, 199, 220, 54, 4, kBorder);
    drawTechText(18, 211, "SAVED FILES UNAVAILABLE", kDim, 1, 1);

    drawFooterHints("BOOT: BACK", "");
    endAtomicRender();
    return;
  }

  if (!cc1101Present) {
    display_.fillRoundRect(10, 70, 220, 116, 5, kPanel);
    display_.drawRoundRect(10, 70, 220, 116, 5, kSignalRed);
    display_.fillCircle(24, 88, 3, kSignalRed);
    drawTechText(36, 84, "CC1101 HARDWARE OFFLINE", kSignalRed, 1, 1);
    drawTechText(18, 116, "CHECK 3.3V POWER AND WIRING", kSoft, 1, 0);

    display_.fillRoundRect(10, 199, 220, 54, 4, kBlack);
    display_.drawRoundRect(10, 199, 220, 54, 4, kBorder);
    drawTechText(18, 211, "LOAD BLOCKED", kSignalYellow, 1, 1);

    drawFooterHints("BOOT: BACK", "");
    endAtomicRender();
    return;
  }

  char countText[32];
  snprintf(countText, sizeof(countText), "%u FILES", subGhzFileCount_);
  drawFittedTechText(12, 49, 138, storage_paths::kSubGhzCaptures,
                     kSoft, 1, 1);
  drawTechText(228 - measureTechText(countText, 1, 1), 49,
               countText, kSoft, 1, 1);
  display_.drawFastHLine(10, 68, 220, kStatusLine);

  constexpr uint8_t kVisibleFiles = 7;
  constexpr int16_t kRowHeight = 27;

  if (subGhzFileCount_ == 0U) {
    drawCenteredTechText(120, 137, "NO .SUB FILES", kWhite, 1, 1);
    drawCenteredTechText(120, 159, "SAVE CAPTURES TO SEE THEM HERE",
                         kSoft, 1, 0);
  }
  for (uint8_t i = 0; i < kVisibleFiles; i++) {
    uint8_t fileIndex = subGhzFileScroll_ + i;
    const bool selected = (subGhzFileSelected_ == fileIndex);
    const bool hasFile = (fileIndex < subGhzFileCount_);
    if (!hasFile) break;

    const int16_t y = 76 + i * kRowHeight;
    display_.fillRect(10, y, 220, 24,
                      selected ? kPanelSelected : kBlack);
    display_.drawRoundRect(10, y, 220, 24, 2,
                           selected ? kBorderSelected : kBorder);
    drawTechText(17, y + 8, "[SUB]", kSignalGreen, 1, 1);
    drawFittedTechText(57, y + 8, 165, subGhzFileNames[fileIndex],
                       selected ? kWhite : kLabel, 1, 1);
  }
  display_.drawFastHLine(10, 289, 220, kStatusLine);
  drawTechText(12, 297, "SELECT LOAD // BOOT BACK", kSoft, 1, 1);
  drawFittedTechText(12, 312, 216, subGhzTransmitSnapshot_.status,
                     kDim, 1, 1);
  endAtomicRender();
}

}  // namespace skull
