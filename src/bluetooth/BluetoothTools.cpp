#include "BluetoothTools.h"

#include <NimBLEDevice.h>
#include <esp_heap_caps.h>
#include <esp_bt.h>
#include <freertos/FreeRTOS.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "BluetoothCompanyDatabase.h"
#include "StatusLed.h"
#include "VendorDatabase.h"
#include "WifiTools.h"
#include "radio/RadioManager.h"

namespace skull {
namespace {

constexpr uint8_t kEventRingSize = 64;
constexpr uint8_t kRecordCount = 64;
constexpr uint8_t kPayloadBytes = 64;
constexpr uint16_t kSnapshotIntervalMs = 200;
constexpr uint16_t kRateIntervalMs = 500;
constexpr uint16_t kGraphIntervalMs = 100;
constexpr uint32_t kRecordExpiryMs = 30000;
constexpr uint32_t kScanStopTimeoutMs = 650;

struct BleEvent {
  uint8_t address[6] = {0};
  uint8_t addressType = 0;
  uint8_t advertisementType = 0;
  int8_t rssi = -127;
  int8_t txPower = 127;
  bool connectable = false;
  bool scannable = false;
  char name[kBluetoothNameLength] = {0};
  uint8_t payloadLength = 0;
  uint8_t payload[kPayloadBytes] = {0};
  uint16_t companyId = 0xFFFF;
  uint16_t serviceUuid = 0;
  uint32_t identityKey = 0;
  uint32_t seenAtMs = 0;
  uint32_t sessionEpoch = 0;
};

struct BleRecord {
  bool used = false;
  uint8_t address[6] = {0};
  uint8_t addressType = 0;
  uint8_t advertisementType = 0;
  int8_t rssi = -127;
  float smoothedRssi = -127.0f;
  int8_t txPower = 127;
  bool connectable = false;
  bool scannable = false;
  bool publicAddress = false;
  char name[kBluetoothNameLength] = {0};
  char vendor[kBluetoothVendorLength] = {0};
  char hint[28] = {0};
  uint8_t payloadLength = 0;
  uint16_t companyId = 0xFFFF;
  uint16_t serviceUuid = 0;
  uint16_t detectFlags = BluetoothDetectNone;
  uint16_t observations = 0;
  uint16_t groupedAddresses = 1;
  uint32_t identityKey = 0;
  uint32_t firstSeenMs = 0;
  uint32_t lastSeenMs = 0;
};

struct ManufacturerFilter {
  const char* label;
  uint16_t id1;
  uint16_t id2;
  const char* text1;
  const char* text2;
  uint16_t requiredFlags;
  bool wifiDetector;
};

constexpr ManufacturerFilter kManufacturerFilters[] = {
    {"APPLE", 0x004C, 0xFFFF, "APPLE", "BEATS", 0, false},
    {"GOOGLE", 0x018E, 0x00E0, "GOOGLE", "PIXEL", 0, false},
    {"SAMSUNG", 0x0075, 0xFFFF, "SAMSUNG", "GALAXY", 0, false},
    {"MICROSOFT", 0x0006, 0xFFFF, "MICROSOFT", "XBOX", 0, false},
    {"TILE", 0x067C, 0x013D, "TILE", "", 0, false},
    {"AMAZON / RING", 0x0171, 0xFFFF, "AMAZON", "RING", 0, false},
    {"FITBIT", 0x00AD, 0xFFFF, "FITBIT", "", 0, false},
    {"GARMIN", 0x0087, 0xFFFF, "GARMIN", "", 0, false},
    {"SONY", 0x012D, 0x0056, "SONY", "PLAYSTATION", 0, false},
    {"BOSE", 0x009E, 0x00F8, "BOSE", "", 0, false},
    {"XIAOMI", 0x038F, 0x0157, "XIAOMI", "REDMI", 0, false},
    {"META", 0x058E, 0x01AB, "META", "OCULUS", BluetoothDetectMeta, false},
    {"BELKIN / WEMO", 0x005C, 0xFFFF, "BELKIN", "WEMO", 0, false},
    {"NORDIC", 0x0059, 0xFFFF, "NORDIC", "", 0, false},
    {"AXON / TASER", 0x034D, 0xFFFF, "AXON ENTERPRISE", "TASER INTERNATIONAL",
     BluetoothDetectAxon, false},
    {"FLIPPER", 0xFFFF, 0xFFFF, "", "", BluetoothDetectFlipper, false},
    {"AIRTAG / FIND MY", 0xFFFF, 0xFFFF, "", "", BluetoothDetectAirTag | BluetoothDetectFindMy, false},
    {"CARD SKIMMER", 0xFFFF, 0xFFFF, "", "", BluetoothDetectSkimmer, false},
    {"FLOCK INFRASTRUCTURE", 0xFFFF, 0xFFFF, "", "", BluetoothDetectFlock, true},
    {"CITY INFRASTRUCTURE", 0xFFFF, 0xFFFF, "", "",
     BluetoothDetectCityInfrastructure, false},
    {"GENERAL INFRASTRUCTURE", 0xFFFF, 0xFFFF, "", "",
     BluetoothDetectInfrastructure, false},
};

constexpr const char* kToolNames[] = {
    "BLUETOOTH ANALYZER", "BLE RADAR", "BLUETOOTH SNIFFER", "ADVERTISEMENT MONITOR",
    "FLIPPER SNIFF", "AIRTAG SNIFF", "AIRTAG MONITOR",
    "DETECT CARD SKIMMERS", "FLOCK SNIFF", "META DETECT",
    "MANUFACTURER SNIFF", "VENDOR SUMMARY",
};

StatusLedProfile ledProfileForTool(BluetoothToolId tool) {
  switch (tool) {
    case BluetoothToolId::Analyzer: return StatusLedProfile::BluetoothAnalyzer;
    case BluetoothToolId::Radar: return StatusLedProfile::BluetoothRadar;
    case BluetoothToolId::Sniffer: return StatusLedProfile::BluetoothSniffer;
    case BluetoothToolId::AdvertisementMonitor: return StatusLedProfile::BluetoothAdvMonitor;
    case BluetoothToolId::AirTagMonitor:
    case BluetoothToolId::AirTagSniff: return StatusLedProfile::BluetoothAirTagMonitor;
    case BluetoothToolId::ManufacturerSniff: return StatusLedProfile::BluetoothManufacturer;
    case BluetoothToolId::VendorSummary:
    case BluetoothToolId::FlockSniff: return StatusLedProfile::BluetoothVendor;
    default: return StatusLedProfile::BluetoothPassive;
  }
}

portMUX_TYPE gBleMux = portMUX_INITIALIZER_UNLOCKED;
BleEvent* gEvents = nullptr;
BleRecord* gRecords = nullptr;
volatile uint8_t gEventHead = 0;
volatile uint8_t gEventTail = 0;
volatile uint32_t gDropped = 0;
volatile uint32_t gTotalAdvertisements = 0;
volatile uint32_t gSessionEpoch = 1;
bool gRunning = false;
bool gTransitionInProgress = false;
uint32_t gLastSnapshotAt = 0;
uint32_t gLastRateAt = 0;
uint32_t gLastGraphAt = 0;
uint32_t gPreviousTotal = 0;
uint32_t gPreviousGraphTotal = 0;
BluetoothListEntry gRecentAdvertisements[kBluetoothMaxEntries]{};
uint8_t gRecentAdvertisementHead = 0;
uint8_t gRecentAdvertisementCount = 0;
BluetoothSnapshot gSnapshot{};
float gBleWaterfallIntensity[kBluetoothWaterfallWidth] = {0.0f};
bool gHybridFlockMode = false;

void appendRecentAdvertisement(const BleRecord& record);

bool containsIgnoreCase(const char* text, const char* needle) {
  if (text == nullptr || needle == nullptr || needle[0] == '\0') return false;
  const size_t needleLength = std::strlen(needle);
  for (size_t offset = 0; text[offset] != '\0'; ++offset) {
    size_t index = 0;
    while (index < needleLength && text[offset + index] != '\0' &&
           std::toupper(static_cast<unsigned char>(text[offset + index])) ==
               std::toupper(static_cast<unsigned char>(needle[index]))) {
      ++index;
    }
    if (index == needleLength) return true;
  }
  return false;
}

bool containsAnyIgnoreCase(const char* text, const char* const* needles, size_t count) {
  for (size_t index = 0; index < count; ++index) {
    if (containsIgnoreCase(text, needles[index])) return true;
  }
  return false;
}

bool sameAddress(const uint8_t first[6], const uint8_t second[6]) {
  return std::memcmp(first, second, 6) == 0;
}

void formatAddress(const uint8_t address[6], char* output, size_t outputSize) {
  std::snprintf(output, outputSize, "%02X:%02X:%02X:%02X:%02X:%02X",
                address[0], address[1], address[2], address[3], address[4], address[5]);
}

bool parseAddress(const char* text, uint8_t output[6]) {
  unsigned values[6] = {0};
  if (text == nullptr || std::sscanf(text, "%x:%x:%x:%x:%x:%x", &values[0], &values[1],
                                    &values[2], &values[3], &values[4], &values[5]) != 6) return false;
  for (uint8_t index = 0; index < 6; ++index) output[index] = static_cast<uint8_t>(values[index]);
  return true;
}

uint16_t estimateBleDistanceDm(int8_t rssi, int8_t txPower) {
  // BLE TX-power fields are optional and frequently malformed. Values such as
  // +20 dBm or 0 dBm from test firmware make the logarithmic estimate explode
  // to 99.9 m even when the device is beside the scanner. Accept only the
  // calibrated range normally used for RSSI-at-one-meter metadata; otherwise
  // use the conventional -59 dBm reference.
  const bool txPowerPlausible = txPower <= -20 && txPower >= -100;
  const float reference = txPowerPlausible ? static_cast<float>(txPower) : -59.0f;
  const float boundedRssi = std::max(-100.0f, std::min(-25.0f, static_cast<float>(rssi)));
  constexpr float kPathLossExponent = 2.15f;
  const float meters = std::pow(10.0f,
      (reference - boundedRssi) / (10.0f * kPathLossExponent));
  // This is a relative range aid, not a tape measure. Keep the display useful
  // and prevent impossible values from dominating radar placement.
  const float clamped = meters < 0.1f ? 0.1f : (meters > 50.0f ? 50.0f : meters);
  return static_cast<uint16_t>(clamped * 10.0f + 0.5f);
}

uint32_t fnv1a32(const uint8_t* data, size_t length, uint32_t hash = 2166136261U) {
  for (size_t index = 0; index < length; ++index) {
    hash ^= data[index];
    hash *= 16777619U;
  }
  return hash;
}

uint32_t eventIdentityKey(const BleEvent& event) {
  // Named/public devices keep exact address identity. Unnamed randomized Apple
  // advertisements frequently rotate addresses and dynamic payload bytes. For
  // those, hash the stable AD-structure shape and Apple message family instead
  // of the changing identity payload. This suppresses anonymous Apple spam
  // without merging named or public devices.
  if (event.name[0] != '\0' || event.addressType == 0 || event.addressType == 2 ||
      event.companyId != 0x004C) {
    return fnv1a32(event.address, sizeof(event.address));
  }

  uint32_t hash = fnv1a32(reinterpret_cast<const uint8_t*>(&event.companyId), sizeof(event.companyId));
  hash = fnv1a32(reinterpret_cast<const uint8_t*>(&event.serviceUuid), sizeof(event.serviceUuid), hash);
  hash = fnv1a32(&event.advertisementType, 1, hash);
  hash = fnv1a32(&event.payloadLength, 1, hash);

  size_t cursor = 0;
  while (cursor + 1U < event.payloadLength) {
    const uint8_t fieldLength = event.payload[cursor];
    if (fieldLength == 0 || cursor + 1U + fieldLength > event.payloadLength) break;
    const uint8_t fieldType = event.payload[cursor + 1U];
    hash = fnv1a32(&fieldLength, 1, hash);
    hash = fnv1a32(&fieldType, 1, hash);
    if (fieldType == 0xFF && fieldLength >= 4U) {
      // Manufacturer data begins with little-endian company ID. The next byte
      // is the Apple continuity/message family and is substantially more stable
      // than the rotating bytes that follow it.
      const uint8_t family = event.payload[cursor + 4U];
      hash = fnv1a32(&family, 1, hash);
    }
    cursor += static_cast<size_t>(fieldLength) + 1U;
  }
  return hash;
}

void copyPrintable(const char* source, size_t length, char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0) return;
  const size_t safe = std::min(length, outputSize - 1U);
  for (size_t index = 0; index < safe; ++index) {
    const uint8_t value = static_cast<uint8_t>(source[index]);
    output[index] = value >= 32 && value <= 126 ? static_cast<char>(value) : '.';
  }
  output[safe] = '\0';
}

bool hasPattern(const uint8_t* payload, size_t length, const uint8_t* pattern, size_t patternLength) {
  if (payload == nullptr || pattern == nullptr || patternLength == 0 || length < patternLength) return false;
  for (size_t offset = 0; offset + patternLength <= length; ++offset) {
    if (std::memcmp(payload + offset, pattern, patternLength) == 0) return true;
  }
  return false;
}

uint16_t firstServiceUuid(const uint8_t* payload, size_t length) {
  for (size_t offset = 0; offset + 1U < length;) {
    const uint8_t fieldLength = payload[offset];
    if (fieldLength == 0 || offset + fieldLength >= length) break;
    const uint8_t type = payload[offset + 1U];
    if ((type == 0x02 || type == 0x03 || type == 0x16) && fieldLength >= 3) {
      return static_cast<uint16_t>(payload[offset + 2U]) |
             static_cast<uint16_t>(payload[offset + 3U] << 8U);
    }
    offset += static_cast<size_t>(fieldLength) + 1U;
  }
  return 0;
}

uint16_t manufacturerCompanyId(const uint8_t* payload, size_t length) {
  for (size_t offset = 0; offset + 1U < length;) {
    const uint8_t fieldLength = payload[offset];
    if (fieldLength == 0 || offset + fieldLength >= length) break;
    if (payload[offset + 1U] == 0xFF && fieldLength >= 3) {
      return static_cast<uint16_t>(payload[offset + 2U]) |
             static_cast<uint16_t>(payload[offset + 3U] << 8U);
    }
    offset += static_cast<size_t>(fieldLength) + 1U;
  }
  return 0xFFFF;
}

void fillNameFromPayload(BleEvent& event) {
  if (event.name[0] != '\0') return;
  for (size_t offset = 0; offset + 1U < event.payloadLength;) {
    const uint8_t fieldLength = event.payload[offset];
    if (fieldLength == 0 || offset + fieldLength >= event.payloadLength) break;
    const uint8_t type = event.payload[offset + 1U];
    if ((type == 0x08 || type == 0x09) && fieldLength >= 2) {
      copyPrintable(reinterpret_cast<const char*>(event.payload + offset + 2U),
                    fieldLength - 1U, event.name, sizeof(event.name));
      return;
    }
    offset += static_cast<size_t>(fieldLength) + 1U;
  }
}

class ScanCallbacks final : public NimBLEScanCallbacks {
 public:
  void onResult(const NimBLEAdvertisedDevice* device) override {
    if (!gRunning || gEvents == nullptr || device == nullptr) return;
    // Capture the active session before parsing. If the user changes filters
    // while this callback is still decoding, the completed event carries the
    // old epoch and is discarded by the normal processing service.
    const uint32_t callbackEpoch = gSessionEpoch;
    BleEvent event{};
    event.sessionEpoch = callbackEpoch;
    const std::string address = device->getAddress().toString();
    if (!parseAddress(address.c_str(), event.address)) return;
    event.addressType = device->getAddressType();
    event.advertisementType = device->getAdvType();
    event.rssi = static_cast<int8_t>(device->getRSSI());
    event.txPower = device->haveTXPower() ? static_cast<int8_t>(device->getTXPower()) : 127;
    event.connectable = device->isConnectable();
    event.scannable = device->isScannable();
    const std::string name = device->getName();
    copyPrintable(name.c_str(), name.size(), event.name, sizeof(event.name));
    const std::vector<uint8_t>& payload = device->getPayload();
    event.payloadLength = static_cast<uint8_t>(std::min(payload.size(), static_cast<size_t>(kPayloadBytes)));
    if (event.payloadLength > 0) std::memcpy(event.payload, payload.data(), event.payloadLength);
    fillNameFromPayload(event);
    event.companyId = manufacturerCompanyId(event.payload, event.payloadLength);
    event.serviceUuid = firstServiceUuid(event.payload, event.payloadLength);
    event.identityKey = eventIdentityKey(event);
    event.seenAtMs = millis();

    portENTER_CRITICAL(&gBleMux);
    const uint8_t next = static_cast<uint8_t>((gEventHead + 1U) % kEventRingSize);
    if (next == gEventTail) {
      ++gDropped;
    } else {
      gEvents[gEventHead] = event;
      gEventHead = next;
      ++gTotalAdvertisements;
    }
    portEXIT_CRITICAL(&gBleMux);
  }
};

ScanCallbacks gCallbacks;

bool popEvent(BleEvent& event) {
  bool available = false;
  portENTER_CRITICAL(&gBleMux);
  if (gEventTail != gEventHead) {
    event = gEvents[gEventTail];
    gEventTail = static_cast<uint8_t>((gEventTail + 1U) % kEventRingSize);
    available = true;
  }
  portEXIT_CRITICAL(&gBleMux);
  return available;
}

uint16_t classify(const BleEvent& event, uint16_t companyId, uint16_t serviceUuid,
                  const char* vendor, char* hint, size_t hintSize) {
  uint16_t flags = BluetoothDetectNone;
  const uint8_t flipperBlack[] = {0x81, 0x30};
  const uint8_t flipperWhite[] = {0x82, 0x30};
  const uint8_t flipperClear[] = {0x83, 0x30};
  const uint8_t airTagFull[] = {0x1E, 0xFF, 0x4C, 0x00};
  const uint8_t airTagBody[] = {0x4C, 0x00, 0x12, 0x19};
  const uint8_t dultUuidPrefix[] = {0x01, 0x00, 0x19, 0x15};

  if (serviceUuid == 0x3081 || hasPattern(event.payload, event.payloadLength, flipperBlack, 2)) {
    flags |= BluetoothDetectFlipper;
    std::snprintf(hint, hintSize, "FLIPPER BLACK");
  } else if (serviceUuid == 0x3082 || hasPattern(event.payload, event.payloadLength, flipperWhite, 2)) {
    flags |= BluetoothDetectFlipper;
    std::snprintf(hint, hintSize, "FLIPPER WHITE");
  } else if (serviceUuid == 0x3083 || hasPattern(event.payload, event.payloadLength, flipperClear, 2)) {
    flags |= BluetoothDetectFlipper;
    std::snprintf(hint, hintSize, "FLIPPER CLEAR");
  } else if (containsIgnoreCase(event.name, "FLIPPER")) {
    flags |= BluetoothDetectFlipper;
    std::snprintf(hint, hintSize, "FLIPPER NAME MATCH");
  }

  const bool findMy = serviceUuid == 0xFD44 ||
      hasPattern(event.payload, event.payloadLength, dultUuidPrefix, sizeof(dultUuidPrefix));
  const bool airTag = hasPattern(event.payload, event.payloadLength, airTagFull, sizeof(airTagFull)) ||
      hasPattern(event.payload, event.payloadLength, airTagBody, sizeof(airTagBody));
  if (findMy) flags |= BluetoothDetectFindMy;
  if (airTag) flags |= BluetoothDetectAirTag;
  if (airTag || findMy) {
    std::snprintf(hint, hintSize, "%s", airTag ? "APPLE FIND MY" : "FIND MY ACCESSORY");
  }

  static const char* skimmerWords[] = {
      "HC-03", "HC-05", "HC-06", "LINVOR", "BT05", "BT-05", "BT06", "BT-06",
      "SKIMMER", "VERIFONE", "INGENICO", "BBPOS", "MAGTEK", "IDTECH", "WISEPAD", "MPOS"};
  for (const char* word : skimmerWords) {
    if (containsIgnoreCase(event.name, word)) {
      flags |= BluetoothDetectSkimmer;
      std::snprintf(hint, hintSize, "NAME MATCH // VERIFY");
      break;
    }
  }

  const bool flockText = containsIgnoreCase(event.name, "FLOCK") ||
      containsIgnoreCase(event.name, "PENGUIN-") ||
      containsIgnoreCase(event.name, "FS EXT BATTERY") ||
      containsIgnoreCase(event.name, "RAVEN") || containsIgnoreCase(vendor, "XUNTONG") ||
      containsIgnoreCase(vendor, "FLOCK");
  if (companyId == 0x09C8 || flockText) {
    flags |= BluetoothDetectFlock | BluetoothDetectInfrastructure;
    std::snprintf(hint, hintSize, "%s", companyId == 0x09C8 ? "FLOCK / XUNTONG" : "FLOCK NAME MATCH");
  }

  const bool metaService = serviceUuid == 0xFD5F || serviceUuid == 0xFEB7 ||
      serviceUuid == 0xFEB8;
  const bool metaCompany = companyId == 0x058E || companyId == 0x01AB || companyId == 0x0D53;
  const bool metaText = containsIgnoreCase(event.name, "META") ||
      containsIgnoreCase(event.name, "QUEST") || containsIgnoreCase(event.name, "OCULUS") ||
      containsIgnoreCase(event.name, "RAY-BAN") || containsIgnoreCase(vendor, "META PLATFORMS") ||
      containsIgnoreCase(vendor, "LUXOTTICA");
  if (metaService || metaCompany || metaText) {
    flags |= BluetoothDetectMeta;
    std::snprintf(hint, hintSize, "META / QUEST / RAY-BAN");
  }

  // Axon Enterprise previously used the TASER International Bluetooth SIG
  // company identifier (0x034D). Keep the historical name as an alias, but
  // normalize the displayed vendor to Axon Enterprise. The public WiFi OUI
  // 00:25:DF is resolved by the IEEE database and reaches this path through
  // the vendor string.
  const bool axonCompany = companyId == 0x034D;
  const bool axonVendor = containsIgnoreCase(vendor, "AXON ENTERPRISE") ||
      containsIgnoreCase(vendor, "TASER INTERNATIONAL");
  const bool axonName = companyId == 0xFFFF &&
      (containsIgnoreCase(event.name, "AXON BODY") ||
       containsIgnoreCase(event.name, "TASER CAM") ||
       containsIgnoreCase(event.name, "AXON CAM"));
  if (axonCompany || axonVendor || axonName) {
    flags |= BluetoothDetectAxon | BluetoothDetectCityInfrastructure |
             BluetoothDetectInfrastructure;
    std::snprintf(hint, hintSize, "AXON PUBLIC SAFETY");
  }

  static const char* const cityWords[] = {
      "TRAFFIC", "STREET", "PARKING", "METER", "TRANSIT", "INTERSECTION",
      "ROADWAY", "MUNICIPAL", "SMART CITY", "SMARTCITY", "CROSSWALK",
      "PEDESTRIAN", "BUS STOP", "NEMA", "ALPR", "LPR", "SPEED RADAR",
      "SIGNAL CABINET", "STREETLIGHT", "LIGHT POLE", "CITY SENSOR"};
  static const char* const cityVendors[] = {
      "ECONOLITE", "ITERIS", "MIOVISION", "SENSYS", "SIEMENS",
      "CUBIC", "CLEVER DEVICES", "KAPSCH", "GENETEC", "AXON ENTERPRISE",
      "TASER INTERNATIONAL", "MOTOROLA SOLUTIONS", "GRIDSMART", "TRAFFICWARE", "WAVETRONIX",
      "SWARCO", "Q-FREE", "MCCAIN", "TRANSCORE", "VER-MAC",
      "GLOBAL TRAFFIC TECHNOLOGIES", "TOMAR", "LUMINATOR", "SENSUS",
      "ITRON", "ACLARA", "LANDIS+GYR", "SILVER SPRING NETWORKS",
      "SCHNEIDER ELECTRIC", "JOHNSON CONTROLS", "HONEYWELL", "FLIR",
      "TELEDYNE"};
  const bool cityName = containsAnyIgnoreCase(
      event.name, cityWords, sizeof(cityWords) / sizeof(cityWords[0]));
  const bool cityVendor = containsAnyIgnoreCase(
      vendor, cityVendors, sizeof(cityVendors) / sizeof(cityVendors[0]));
  if (cityName || cityVendor) {
    flags |= BluetoothDetectCityInfrastructure | BluetoothDetectInfrastructure;
    if (hint[0] == '\0') {
      std::snprintf(hint, hintSize, "%s", cityVendor ? "CITY INFRA VENDOR" : "CITY INFRA SIGNATURE");
    }
  }

  if (serviceUuid == 0x181A || serviceUuid == 0x1821 || serviceUuid == 0xFEAA ||
      containsIgnoreCase(event.name, "SENSOR") || containsIgnoreCase(event.name, "GATEWAY") ||
      containsIgnoreCase(event.name, "CAMERA") || containsIgnoreCase(event.name, "BEACON") ||
      containsIgnoreCase(event.name, "CONTROLLER") || containsIgnoreCase(event.name, "TELEMETRY")) {
    flags |= BluetoothDetectInfrastructure;
    if (hint[0] == '\0') std::snprintf(hint, hintSize, "INFRASTRUCTURE BLE");
  }
  return flags;
}

BleRecord* findOrAllocate(const BleEvent& event) {
  BleRecord* identityMatch = nullptr;
  BleRecord* freeRecord = nullptr;
  BleRecord* oldest = nullptr;
  for (uint8_t index = 0; index < kRecordCount; ++index) {
    BleRecord& record = gRecords[index];
    if (record.used && record.addressType == event.addressType &&
        sameAddress(record.address, event.address)) return &record;
    if (record.used && record.identityKey == event.identityKey) identityMatch = &record;
    if (!record.used && freeRecord == nullptr) freeRecord = &record;
    if (record.used && (oldest == nullptr || record.lastSeenMs < oldest->lastSeenMs)) oldest = &record;
  }
  if (identityMatch != nullptr) return identityMatch;
  if (freeRecord != nullptr) return freeRecord;
  return oldest;
}

void resolveVendor(BleRecord& record) {
  char company[kBluetoothVendorLength] = "UNKNOWN";
  if (record.companyId != 0xFFFF) lookupBluetoothCompany(record.companyId, company, sizeof(company));
  if (record.companyId == 0x034D) {
    std::snprintf(record.vendor, sizeof(record.vendor), "AXON ENTERPRISE / TASER");
    return;
  }
  if (std::strcmp(company, "UNKNOWN") != 0) {
    std::snprintf(record.vendor, sizeof(record.vendor), "%s", company);
    return;
  }
  if (record.publicAddress) {
    lookupVendor(record.address, record.vendor, sizeof(record.vendor));
  } else {
    std::snprintf(record.vendor, sizeof(record.vendor), "RANDOMIZED / LOCAL");
  }
}

void refineVendorFromIdentity(BleRecord& record) {
  if (record.companyId != 0xFFFF || record.publicAddress) return;
  if ((record.detectFlags & BluetoothDetectFlipper) != 0) {
    std::snprintf(record.vendor, sizeof(record.vendor), "FLIPPER DEVICES");
  } else if ((record.detectFlags & BluetoothDetectMeta) != 0) {
    std::snprintf(record.vendor, sizeof(record.vendor), "META PLATFORMS");
  } else if ((record.detectFlags & BluetoothDetectFlock) != 0) {
    std::snprintf(record.vendor, sizeof(record.vendor), "FLOCK SAFETY / XUNTONG");
  } else if ((record.detectFlags & BluetoothDetectAxon) != 0) {
    std::snprintf(record.vendor, sizeof(record.vendor), "AXON ENTERPRISE / TASER");
  } else if ((record.detectFlags & (BluetoothDetectAirTag | BluetoothDetectFindMy)) != 0) {
    std::snprintf(record.vendor, sizeof(record.vendor), "FIND MY ECOSYSTEM");
  }
}

void processEvent(const BleEvent& event) {
  if (event.sessionEpoch != gSessionEpoch) return;
  BleRecord* record = findOrAllocate(event);
  if (record == nullptr) return;
  const bool exactAddress = record->used && record->addressType == event.addressType &&
      sameAddress(record->address, event.address);
  const bool fresh = !record->used;
  if (fresh) {
    *record = BleRecord{};
    record->used = true;
    record->identityKey = event.identityKey;
    std::memcpy(record->address, event.address, sizeof(record->address));
    record->addressType = event.addressType;
    record->publicAddress = event.addressType == 0 || event.addressType == 2;
    record->firstSeenMs = event.seenAtMs;
    triggerStatusLedEvent(StatusLedEvent::NewStation);
  } else if (exactAddress && record->identityKey != event.identityKey &&
             event.companyId != 0xFFFF) {
    // A scan response may add manufacturer/service data after the initial
    // advertisement. Keep one device record and adopt the richer identity.
    record->identityKey = event.identityKey;
  }
  if (!fresh && !exactAddress && !sameAddress(record->address, event.address)) {
    if (record->groupedAddresses < UINT16_MAX) ++record->groupedAddresses;
    std::memcpy(record->address, event.address, sizeof(record->address));
  }
  record->advertisementType = event.advertisementType;
  record->rssi = event.rssi;
  if (record->observations == 0) {
    record->smoothedRssi = static_cast<float>(event.rssi);
  } else {
    const float incoming = static_cast<float>(event.rssi);
    // React quickly when a device moves closer, but decay more slowly when a
    // single weak packet arrives. This makes the radar feel responsive without
    // allowing one noisy advertisement to throw a target across the display.
    const float alpha = incoming > record->smoothedRssi + 3.0f ? 0.68f : 0.24f;
    record->smoothedRssi = record->smoothedRssi * (1.0f - alpha) + incoming * alpha;
  }
  record->txPower = event.txPower;
  record->connectable = event.connectable;
  record->scannable = event.scannable;
  record->payloadLength = event.payloadLength;
  if (event.name[0] != '\0') std::snprintf(record->name, sizeof(record->name), "%s", event.name);
  if (event.companyId != 0xFFFF) record->companyId = event.companyId;
  if (event.serviceUuid != 0) record->serviceUuid = event.serviceUuid;
  resolveVendor(*record);
  record->hint[0] = '\0';
  record->detectFlags = classify(event, record->companyId, record->serviceUuid,
                                 record->vendor, record->hint, sizeof(record->hint));
  refineVendorFromIdentity(*record);
  if (record->observations < UINT16_MAX) ++record->observations;
  record->lastSeenMs = event.seenAtMs;
  appendRecentAdvertisement(*record);
  if ((record->detectFlags & BluetoothDetectFlock) != 0 && wifiFlockHybridActive()) {
    char address[18];
    formatAddress(record->address, address, sizeof(address));
    wifiSubmitFlockBleObservation(record->name[0] ? record->name : "FLOCK BLE",
                                  address, record->vendor,
                                  static_cast<int8_t>(std::lround(record->smoothedRssi)),
                                  record->observations, record->lastSeenMs);
  }
}

bool matchesManufacturer(const BleRecord& record, uint8_t filterIndex) {
  if (filterIndex >= sizeof(kManufacturerFilters) / sizeof(kManufacturerFilters[0])) return true;
  const ManufacturerFilter& filter = kManufacturerFilters[filterIndex];
  if (filter.requiredFlags != 0) return (record.detectFlags & filter.requiredFlags) != 0;
  if (filter.wifiDetector) return false;

  // Company ID is authoritative. If one is present and does not match, do not
  // allow a weak name substring to cross-contaminate another manufacturer.
  if (record.companyId != 0xFFFF) {
    return record.companyId == filter.id1 || record.companyId == filter.id2;
  }
  if (record.publicAddress && std::strcmp(record.vendor, "UNKNOWN") != 0) {
    return containsIgnoreCase(record.vendor, filter.text1) ||
           containsIgnoreCase(record.vendor, filter.text2);
  }
  // Name matching is last-resort only when no authoritative identity exists.
  return containsIgnoreCase(record.name, filter.text1) ||
         containsIgnoreCase(record.name, filter.text2);
}

bool matchesTool(const BleRecord& record) {
  switch (gSnapshot.tool) {
    case BluetoothToolId::FlipperSniff: return (record.detectFlags & BluetoothDetectFlipper) != 0;
    case BluetoothToolId::AirTagSniff:
    case BluetoothToolId::AirTagMonitor:
      return (record.detectFlags & (BluetoothDetectAirTag | BluetoothDetectFindMy)) != 0;
    case BluetoothToolId::CardSkimmerDetect: return (record.detectFlags & BluetoothDetectSkimmer) != 0;
    case BluetoothToolId::FlockSniff: return (record.detectFlags & BluetoothDetectFlock) != 0;
    case BluetoothToolId::MetaDetect: return (record.detectFlags & BluetoothDetectMeta) != 0;
    case BluetoothToolId::ManufacturerSniff: return matchesManufacturer(record, gSnapshot.manufacturerFilter);
    default: return true;
  }
}

void copyEntry(const BleRecord& record, BluetoothListEntry& entry) {
  std::snprintf(entry.name, sizeof(entry.name), "%s", record.name[0] ? record.name : "UNNAMED DEVICE");
  formatAddress(record.address, entry.address, sizeof(entry.address));
  std::snprintf(entry.vendor, sizeof(entry.vendor), "%s", record.vendor);
  std::snprintf(entry.hint, sizeof(entry.hint), "%s", record.hint);
  entry.rssi = record.rssi;
  entry.smoothedRssi = static_cast<int8_t>(std::lround(record.smoothedRssi));
  entry.txPower = record.txPower;
  entry.addressType = record.addressType;
  entry.advertisementType = record.advertisementType;
  entry.payloadLength = record.payloadLength;
  entry.companyId = record.companyId;
  entry.serviceUuid = record.serviceUuid;
  entry.detectFlags = record.detectFlags;
  entry.observations = record.observations;
  entry.firstSeenMs = record.firstSeenMs;
  entry.lastSeenMs = record.lastSeenMs;
  entry.connectable = record.connectable;
  entry.scannable = record.scannable;
  entry.publicAddress = record.publicAddress;
  entry.distanceDm = estimateBleDistanceDm(entry.smoothedRssi, entry.txPower);
  entry.groupedAddresses = record.groupedAddresses;
  entry.identityKey = record.identityKey;
}

void appendRecentAdvertisement(const BleRecord& record) {
  // Advertisement Monitor is an event stream, but identical high-rate packets
  // from one device are coalesced for 700 ms so Apple rotation/noise cannot
  // starve real devices from the visible list.
  const uint32_t now = record.lastSeenMs;
  for (uint8_t offset = 0; offset < gRecentAdvertisementCount; ++offset) {
    const uint8_t index = static_cast<uint8_t>((gRecentAdvertisementHead + kBluetoothMaxEntries - 1U - offset) %
                                               kBluetoothMaxEntries);
    BluetoothListEntry& recent = gRecentAdvertisements[index];
    if (recent.identityKey == record.identityKey &&
        recent.advertisementType == record.advertisementType &&
        now - recent.lastSeenMs < 700U) {
      copyEntry(record, recent);
      char type[28];
      std::snprintf(type, sizeof(type), "ADV %u // %uB // X%u",
                    static_cast<unsigned>(record.advertisementType),
                    static_cast<unsigned>(record.payloadLength),
                    static_cast<unsigned>(record.observations));
      std::snprintf(recent.hint, sizeof(recent.hint), "%s", type);
      return;
    }
  }
  BluetoothListEntry entry{};
  copyEntry(record, entry);
  char type[28];
  std::snprintf(type, sizeof(type), "ADV %u // %uB // NEW",
                static_cast<unsigned>(record.advertisementType),
                static_cast<unsigned>(record.payloadLength));
  std::snprintf(entry.hint, sizeof(entry.hint), "%s", type);
  gRecentAdvertisements[gRecentAdvertisementHead] = entry;
  gRecentAdvertisementHead = static_cast<uint8_t>((gRecentAdvertisementHead + 1U) % kBluetoothMaxEntries);
  if (gRecentAdvertisementCount < kBluetoothMaxEntries) ++gRecentAdvertisementCount;
}

void buildAdvertisementMonitor() {
  for (uint8_t position = 0; position < gRecentAdvertisementCount &&
       gSnapshot.entryCount < kBluetoothMaxEntries; ++position) {
    const uint8_t index = static_cast<uint8_t>((gRecentAdvertisementHead + kBluetoothMaxEntries - 1U - position) %
                                               kBluetoothMaxEntries);
    gSnapshot.entries[gSnapshot.entryCount++] = gRecentAdvertisements[index];
  }
}

void buildVendorSummary() {
  for (uint8_t index = 0; index < kRecordCount; ++index) {
    const BleRecord& record = gRecords[index];
    if (!record.used) continue;
    uint8_t found = gSnapshot.entryCount;
    for (uint8_t entryIndex = 0; entryIndex < gSnapshot.entryCount; ++entryIndex) {
      if (std::strcmp(gSnapshot.entries[entryIndex].vendor, record.vendor) == 0) {
        found = entryIndex;
        break;
      }
    }
    if (found == gSnapshot.entryCount) {
      if (gSnapshot.entryCount >= kBluetoothMaxEntries) continue;
      BluetoothListEntry& entry = gSnapshot.entries[gSnapshot.entryCount++];
      std::snprintf(entry.name, sizeof(entry.name), "%.32s", record.vendor);
      std::snprintf(entry.vendor, sizeof(entry.vendor), "%s", record.vendor);
      entry.identityKey = fnv1a32(
          reinterpret_cast<const uint8_t*>(record.vendor), std::strlen(record.vendor));
      entry.rssi = record.rssi;
      entry.smoothedRssi = static_cast<int8_t>(std::lround(record.smoothedRssi));
      entry.observations = record.observations;
      entry.groupedAddresses = 1;
      entry.firstSeenMs = record.firstSeenMs;
      entry.lastSeenMs = record.lastSeenMs;
      std::snprintf(entry.hint, sizeof(entry.hint), "1 DEVICE // %u OBS",
                    static_cast<unsigned>(entry.observations));
    } else {
      BluetoothListEntry& entry = gSnapshot.entries[found];
      entry.observations = static_cast<uint16_t>(std::min<uint32_t>(UINT16_MAX,
          static_cast<uint32_t>(entry.observations) + record.observations));
      if (entry.groupedAddresses < UINT16_MAX) ++entry.groupedAddresses;
      if (record.rssi > entry.rssi) entry.rssi = record.rssi;
      if (record.smoothedRssi > entry.smoothedRssi) {
        entry.smoothedRssi = static_cast<int8_t>(std::lround(record.smoothedRssi));
      }
      if (record.firstSeenMs < entry.firstSeenMs) entry.firstSeenMs = record.firstSeenMs;
      if (record.lastSeenMs > entry.lastSeenMs) entry.lastSeenMs = record.lastSeenMs;
      std::snprintf(entry.hint, sizeof(entry.hint), "%u DEVICES // %u OBS",
                    static_cast<unsigned>(entry.groupedAddresses),
                    static_cast<unsigned>(entry.observations));
    }
  }
}

void buildBluetoothWaterfallRow() {
  float observed[kBluetoothWaterfallWidth] = {0.0f};
  const uint32_t now = millis();
  uint16_t activeNamed = 0;
  for (uint8_t index = 0; index < kRecordCount; ++index) {
    const BleRecord& record = gRecords[index];
    if (!record.used || now - record.lastSeenMs > kRecordExpiryMs) continue;
    const float rssi = std::max(-100.0f, std::min(-25.0f, record.smoothedRssi));
    const int16_t center = static_cast<int16_t>(
        ((rssi + 100.0f) * static_cast<float>(kBluetoothWaterfallWidth - 1U)) / 75.0f);
    const float freshness = now - record.lastSeenMs < 900U ? 1.0f : 0.45f;
    const float namedBoost = record.name[0] != '\0' ? 1.0f : 0.62f;
    if (record.name[0] != '\0') ++activeNamed;
    const float strength = (55.0f + std::max(0.0f, rssi + 95.0f) * 2.45f) * freshness * namedBoost;
    for (int16_t offset = -11; offset <= 11; ++offset) {
      const int16_t x = center + offset;
      if (x < 0 || x >= static_cast<int16_t>(kBluetoothWaterfallWidth)) continue;
      const float lobe = 1.0f - (std::abs(offset) / 12.0f);
      observed[x] += strength * lobe * lobe;
    }
  }
  const float rateGlow = std::min(58.0f,
      std::log1p(static_cast<float>(gSnapshot.advertisementsPerSecond)) * 12.0f);
  for (uint16_t x = 0; x < kBluetoothWaterfallWidth; ++x) {
    observed[x] += rateGlow * (0.22f + 0.78f * static_cast<float>(x) /
        static_cast<float>(kBluetoothWaterfallWidth - 1U));
    if (activeNamed == 0) observed[x] *= 0.72f;
    if (observed[x] > 255.0f) observed[x] = 255.0f;
    const float mix = observed[x] > gBleWaterfallIntensity[x] ? 0.58f : 0.16f;
    gBleWaterfallIntensity[x] = gBleWaterfallIntensity[x] * (1.0f - mix) + observed[x] * mix;
    if (gBleWaterfallIntensity[x] < 1.0f) gBleWaterfallIntensity[x] = 0.0f;
    gSnapshot.waterfallRow[x] = static_cast<uint8_t>(
        std::min(255.0f, gBleWaterfallIntensity[x]) + 0.5f);
  }
  ++gSnapshot.waterfallSequence;
}

void rebuildSnapshot() {
  gSnapshot.entryCount = 0;
  gSnapshot.uniqueDevices = 0;
  gSnapshot.publicAddresses = 0;
  gSnapshot.randomAddresses = 0;
  gSnapshot.namedDevices = 0;
  gSnapshot.flaggedDevices = 0;
  for (BluetoothListEntry& entry : gSnapshot.entries) entry = BluetoothListEntry{};
  const uint32_t now = millis();
  for (uint8_t index = 0; index < kRecordCount; ++index) {
    BleRecord& record = gRecords[index];
    if (record.used && now - record.lastSeenMs > kRecordExpiryMs) record = BleRecord{};
    if (!record.used) continue;
    ++gSnapshot.uniqueDevices;
    if (record.publicAddress) ++gSnapshot.publicAddresses;
    else ++gSnapshot.randomAddresses;
    if (record.name[0] != '\0') ++gSnapshot.namedDevices;
    if (record.detectFlags != BluetoothDetectNone) ++gSnapshot.flaggedDevices;
  }
  if (gSnapshot.tool == BluetoothToolId::VendorSummary) {
    buildVendorSummary();
  } else if (gSnapshot.tool == BluetoothToolId::AdvertisementMonitor) {
    buildAdvertisementMonitor();
  } else {
    for (uint8_t index = 0; index < kRecordCount && gSnapshot.entryCount < kBluetoothMaxEntries; ++index) {
      const BleRecord& record = gRecords[index];
      if (!record.used || !matchesTool(record)) continue;
      // Radar intentionally excludes anonymous advertisements. A named device
      // provides a stable, readable target while rotating unnamed payloads
      // would otherwise fill the display with meaningless dots.
      if (gSnapshot.tool == BluetoothToolId::Radar && record.name[0] == '\0') continue;
      copyEntry(record, gSnapshot.entries[gSnapshot.entryCount++]);
    }
  }
  // Keep every result list in a deterministic discovery order. RSSI changes
  // update in place but never reshuffle rows underneath the user's highlight.
  // Vendor Summary uses the aggregate's earliest member as firstSeenMs, so it
  // follows the same stable behavior as device lists.
  std::stable_sort(gSnapshot.entries, gSnapshot.entries + gSnapshot.entryCount,
                   [](const BluetoothListEntry& first, const BluetoothListEntry& second) {
    const uint32_t firstSeen = first.firstSeenMs == 0 ? UINT32_MAX : first.firstSeenMs;
    const uint32_t secondSeen = second.firstSeenMs == 0 ? UINT32_MAX : second.firstSeenMs;
    if (firstSeen != secondSeen) return firstSeen < secondSeen;
    if (first.identityKey != second.identityKey) return first.identityKey < second.identityKey;
    return std::strcmp(first.address, second.address) < 0;
  });
  gSnapshot.totalAdvertisements = gTotalAdvertisements;
  gSnapshot.droppedAdvertisements = gDropped;
  gSnapshot.freeHeap = ESP.getFreeHeap();
  gSnapshot.freePsram = ESP.getFreePsram();
  ++gSnapshot.stateVersion;
}

bool allocateBuffers() {
  if (gEvents == nullptr) gEvents = static_cast<BleEvent*>(heap_caps_calloc(
      kEventRingSize, sizeof(BleEvent), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (gRecords == nullptr) gRecords = static_cast<BleRecord*>(heap_caps_calloc(
      kRecordCount, sizeof(BleRecord), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  return gEvents != nullptr && gRecords != nullptr;
}

void clearSession(BluetoothToolId tool, uint8_t filter) {
  portENTER_CRITICAL(&gBleMux);
  if (gEvents != nullptr) {
    for (uint8_t index = 0; index < kEventRingSize; ++index) gEvents[index] = BleEvent{};
  }
  ++gSessionEpoch;
  if (gSessionEpoch == 0) gSessionEpoch = 1;
  gEventHead = 0;
  gEventTail = 0;
  gDropped = 0;
  gTotalAdvertisements = 0;
  portEXIT_CRITICAL(&gBleMux);
  if (gRecords != nullptr) {
    for (uint8_t index = 0; index < kRecordCount; ++index) gRecords[index] = BleRecord{};
  }
  gPreviousTotal = 0;
  gPreviousGraphTotal = 0;
  gRecentAdvertisementHead = 0;
  gRecentAdvertisementCount = 0;
  for (BluetoothListEntry& entry : gRecentAdvertisements) entry = BluetoothListEntry{};
  std::memset(gBleWaterfallIntensity, 0, sizeof(gBleWaterfallIntensity));
  gLastRateAt = millis();
  gLastGraphAt = gLastRateAt;
  gLastSnapshotAt = gLastRateAt;
  gSnapshot = BluetoothSnapshot{};
  gSnapshot.tool = tool;
  gSnapshot.manufacturerFilter = filter;
  std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "STARTING");
  std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail), "%s",
                tool == BluetoothToolId::Radar
                    ? "NAMED ONLY // RANGE ESTIMATE // NO BEARING"
                    : "PASSIVE BLE // NO CONNECTIONS");
}

bool waitForScanStopped(uint32_t timeoutMs) {
  if (!skull::radio::bleScannerExists()) return true;
  const uint32_t deadline = millis() + timeoutMs;
  while (skull::radio::bleScannerIsScanning() && static_cast<int32_t>(deadline - millis()) > 0) {
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  return !skull::radio::bleScannerIsScanning();
}

bool isHybridFlockRequest(BluetoothToolId tool, uint8_t filter) {
  return (tool == BluetoothToolId::FlockSniff) ||
      (tool == BluetoothToolId::ManufacturerSniff &&
       filter < bluetoothManufacturerFilterCount() &&
       bluetoothManufacturerFilterUsesWifi(filter));
}

bool retargetRunningScanner(BluetoothToolId tool, uint8_t filter) {
  if (!skull::radio::bleStackInitialized() || !skull::radio::bleScannerExists() || !skull::radio::bleScannerIsScanning()) return false;

  // Do not repeatedly stop/start NimBLE when the user moves between BLE apps
  // or manufacturer filters. The host task remains alive and only the bounded
  // cache/filter state is changed. This avoids the host_task PC=0 race seen
  // after several rapid scanner restarts.
  gRunning = false;
  // Give a callback already inside NimBLE a tiny scheduling window to finish;
  // the session epoch still rejects any late event deterministically.
  vTaskDelay(pdMS_TO_TICKS(2));
  clearSession(tool, filter);
  gHybridFlockMode = isHybridFlockRequest(tool, filter);
  if (skull::radio::bleScannerExists()) {
    skull::radio::bleScannerSetInterval(gHybridFlockMode ? 160 : 96);
    skull::radio::bleScannerSetWindow(gHybridFlockMode ? 48 : 80);
  }
  wifiSetFlockBleActive(gHybridFlockMode);
  gRunning = true;
  gSnapshot.running = true;
  gSnapshot.radioReady = true;
  std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "PASSIVE SCANNING");
  setStatusLedProfile(ledProfileForTool(tool));
  setStatusLedContext(StatusLedContext::PassiveSniffing);
  ++gSnapshot.stateVersion;
  Serial.printf("[BLE] %s: RETARGETED // scanner kept alive // filter=%s\n",
                bluetoothToolName(tool), bluetoothManufacturerFilterName(filter));
  return true;
}

bool startTool(BluetoothToolId tool, uint8_t filter) {
  setStatusLedProfile(ledProfileForTool(tool));
  if (gTransitionInProgress) {
    std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "RADIO BUSY");
    return false;
  }
  gTransitionInProgress = true;
  const bool hybridFlock = isHybridFlockRequest(tool, filter);

  // Every BLE tool except Flock owns the shared 2.4 GHz radio exclusively.
  // Flock is deliberately hybrid: WiFi promiscuous receive and low-duty BLE
  // observation remain active together with modem sleep enabled for coexistence.
  if (!skull::radio::prepareBle(hybridFlock)) {
    std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "RADIO BUSY");
    triggerStatusLedEvent(StatusLedEvent::Error);
    gTransitionInProgress = false;
    return false;
  }
  if (!allocateBuffers()) {
    std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "PSRAM ALLOC FAILED");
    triggerStatusLedEvent(StatusLedEvent::Error);
    gTransitionInProgress = false;
    return false;
  }

  // RadioManager now owns BLE stack state; if NimBLE was deinitialized
  // externally the scanner/advertiser accessors will return nullptr and the
  // re-init path below will rebuild state correctly.

  if (retargetRunningScanner(tool, filter)) {
    gTransitionInProgress = false;
    return true;
  }

  if (skull::radio::bleScannerExists() && skull::radio::bleScannerIsScanning()) {
    gRunning = false;
    skull::radio::bleScannerStop();
    if (!waitForScanStopped(kScanStopTimeoutMs)) {
      std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "SCAN STOP TIMEOUT");
      triggerStatusLedEvent(StatusLedEvent::Error);
      gTransitionInProgress = false;
      return false;
    }
  }
  gRunning = false;
  gHybridFlockMode = hybridFlock;
  wifiSetFlockBleActive(false);
  clearSession(tool, filter);
  setStatusLedContext(StatusLedContext::SnifferStarting);
  
  // BLE radio ownership has already been prepared above.
  if (!skull::radio::bleStackInitialized()) {
    if (!skull::radio::initBleSafe()) {
      std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "BLE INIT FAILED");
      triggerStatusLedEvent(StatusLedEvent::Error);
      gTransitionInProgress = false;
      return false;
    }
  }
  if (!skull::radio::bleScannerExists()) {
    std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "SCANNER MISSING");
    gTransitionInProgress = false;
    return false;
  }
  skull::radio::bleScannerSetCallbacks(&gCallbacks, true);
  skull::radio::bleScannerSetActiveScan(false);
  skull::radio::bleScannerSetInterval(hybridFlock ? 160 : 96);
  skull::radio::bleScannerSetWindow(hybridFlock ? 48 : 80);
  skull::radio::bleScannerSetMaxResults(0);
  gRunning = true;
  bool started = skull::radio::bleScannerStart(0, false);
  gRunning = started;
  gSnapshot.running = started;
  gSnapshot.radioReady = started;
  std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "%s", started ? "PASSIVE SCANNING" : "START FAILED");
  if (started) {
    if (hybridFlock) {
      const esp_err_t sleepResult = esp_bt_sleep_enable();
      if (sleepResult != ESP_OK) {
        Serial.printf("[RADIO] BLE modem sleep returned 0x%X in Flock coexist mode\n",
                      static_cast<unsigned>(sleepResult));
      }
      wifiSetFlockBleActive(true);
    }
    setStatusLedContext(StatusLedContext::PassiveSniffing);
  } else {
    gHybridFlockMode = false;
    wifiSetFlockBleActive(false);
    triggerStatusLedEvent(StatusLedEvent::Error);
  }
  ++gSnapshot.stateVersion;
  Serial.printf("[BLE] %s: %s // passive scan // filter=%s\n", bluetoothToolName(tool),
                started ? "STARTED" : "FAILED", bluetoothManufacturerFilterName(filter));
  gTransitionInProgress = false;
  return started;
}

void stopTool(bool deinitializeStack = false) {
  if (gTransitionInProgress) {
    const uint32_t deadline = millis() + 600U;
    while (gTransitionInProgress && static_cast<int32_t>(deadline - millis()) > 0) {
      vTaskDelay(pdMS_TO_TICKS(5));
    }
    if (gTransitionInProgress) {
      Serial.println("[RADIO] BLE shutdown deferred: transition timeout");
      return;
    }
  }
  gTransitionInProgress = true;
  gRunning = false;
  if (skull::radio::bleScannerExists()) {
    if (skull::radio::bleScannerIsScanning()) {
      skull::radio::bleScannerStop();
      waitForScanStopped(kScanStopTimeoutMs);
    }
    skull::radio::bleScannerClearResults();
  }
  if (deinitializeStack && skull::radio::bleStackInitialized()) {
    skull::radio::releaseBle();
    vTaskDelay(pdMS_TO_TICKS(40));
  }
  gSnapshot.running = false;
  gSnapshot.radioReady = false;
  gHybridFlockMode = false;
  wifiSetFlockBleActive(false);
  std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "STOPPED");
  setStatusLedContext(StatusLedContext::Idle);
  ++gSnapshot.stateVersion;
  gTransitionInProgress = false;
  Serial.printf("[RADIO] BLE stopped // host=%s // scan=%s\n",
                skull::radio::bleStackInitialized() ? "READY" : "OFF",
                (skull::radio::bleScannerExists() && skull::radio::bleScannerIsScanning()) ? "ACTIVE" : "OFF");
}

}  // namespace

const char* bluetoothToolName(BluetoothToolId tool) {
  const uint8_t index = static_cast<uint8_t>(tool);
  return index < static_cast<uint8_t>(BluetoothToolId::Count) ? kToolNames[index] : "BLUETOOTH TOOL";
}

const char* bluetoothManufacturerFilterName(uint8_t index) {
  return index < sizeof(kManufacturerFilters) / sizeof(kManufacturerFilters[0])
      ? kManufacturerFilters[index].label : "ALL VENDORS";
}

uint8_t bluetoothManufacturerFilterCount() {
  return sizeof(kManufacturerFilters) / sizeof(kManufacturerFilters[0]);
}

bool bluetoothManufacturerFilterUsesWifi(uint8_t index) {
  return index < bluetoothManufacturerFilterCount() && kManufacturerFilters[index].wifiDetector;
}

void beginBluetoothTools() {
  gRunning = false;
  gSnapshot = BluetoothSnapshot{};
  Serial.println("[BLE] Receive-only scanner ready: passive advertisements, stable lists, Axon aliases, hybrid Flock coexistence");
}

void shutdownBluetoothRadioForWifi() {
  stopTool(true);
  Serial.println("[RADIO] BLE fully released for WiFi");
}

bool bluetoothRadioActive() { return gRunning || skull::radio::bleStackInitialized(); }

void serviceBluetoothTools() {
  if (!gRunning || gRecords == nullptr) return;
  BleEvent event{};
  uint8_t drained = 0;
  while (drained < 24 && popEvent(event)) {
    processEvent(event);
    ++drained;
  }
  const uint32_t now = millis();
  if (now - gLastGraphAt >= kGraphIntervalMs) {
    const uint32_t elapsed = now - gLastGraphAt;
    const uint32_t total = gTotalAdvertisements;
    const uint32_t delta = total - gPreviousGraphTotal;
    const uint16_t instantRate = static_cast<uint16_t>(std::min<uint32_t>(UINT16_MAX,
        elapsed > 0 ? (delta * 1000U) / elapsed : 0));
    gPreviousGraphTotal = total;
    gLastGraphAt = now;
    std::memmove(gSnapshot.rateGraph, gSnapshot.rateGraph + 1,
                 (48U - 1U) * sizeof(gSnapshot.rateGraph[0]));
    gSnapshot.rateGraph[47] = instantRate;
    buildBluetoothWaterfallRow();
    ++gSnapshot.stateVersion;
  }
  if (now - gLastRateAt >= kRateIntervalMs) {
    const uint32_t elapsed = now - gLastRateAt;
    const uint32_t total = gTotalAdvertisements;
    const uint32_t delta = total - gPreviousTotal;
    gSnapshot.advertisementsPerSecond = static_cast<uint16_t>(std::min<uint32_t>(
        UINT16_MAX, elapsed > 0 ? (delta * 1000U) / elapsed : 0));
    gPreviousTotal = total;
    gLastRateAt = now;
    updateStatusLedWifiActivity(gSnapshot.advertisementsPerSecond, 1);
  }
  if (now - gLastSnapshotAt >= kSnapshotIntervalMs) {
    gLastSnapshotAt = now;
    rebuildSnapshot();
  }
}

bool handleBluetoothCommand(BluetoothCommand command, BluetoothToolId tool,
                            uint8_t manufacturerFilter, BluetoothSnapshot& snapshot) {
  bool ok = true;
  switch (command) {
    case BluetoothCommand::Start:
      ok = startTool(tool, manufacturerFilter);
      break;
    case BluetoothCommand::Reset:
      ok = retargetRunningScanner(tool, manufacturerFilter) ||
           startTool(tool, manufacturerFilter);
      break;
    case BluetoothCommand::Stop:
      // Stop the active scan but keep the initialized NimBLE host available
      // while the user remains inside the Bluetooth section.
      stopTool(false);
      break;
    case BluetoothCommand::Shutdown:
      stopTool(true);
      break;
    case BluetoothCommand::Snapshot:
      break;
  }
  serviceBluetoothTools();
  snapshot = gSnapshot;
  return ok;
}

}  // namespace skull
