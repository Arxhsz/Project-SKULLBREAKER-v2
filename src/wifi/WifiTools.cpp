#include "WifiTools.h"

#include <WiFi.h>
#include <SD.h>
#include <esp_timer.h>
#include <esp_heap_caps.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "StatusLed.h"
#include "VendorDatabase.h"
#include "BluetoothTools.h"
#include "radio/RadioManager.h"

namespace skull {
namespace {

constexpr uint8_t kEventRingSize = 64;
constexpr uint8_t kApCacheSize = 64;
constexpr uint8_t kStationCacheSize = 48;
constexpr uint8_t kRecentEventCount = 48;
constexpr uint16_t kHopIntervalMs = 220;
constexpr uint16_t kPacketSnifferHopIntervalMs = 120;
constexpr uint16_t kChannelAnalyzerHopIntervalMs = 120;
constexpr uint16_t kFlockHopIntervalMs = 125;
constexpr uint16_t kGraphIntervalMs = 50;
constexpr uint16_t kSnapshotRefreshMs = 200;
constexpr uint32_t kStaleMs = 5000;
constexpr uint32_t kExpireMs = 15000;
constexpr uint8_t kFirstChannel = 1;
constexpr uint8_t kLastChannel = 13;
constexpr uint8_t kPcapRingSize = 128;
constexpr uint16_t kPcapSnapLen = 256;
constexpr size_t kPcapBatchBytes = 4096;
constexpr uint32_t kPcapDrainIntervalMs = 24;
constexpr uint32_t kPcapFlushIntervalMs = 3000;
constexpr uint32_t kDeauthAlertHoldMs = 5000;

#pragma pack(push, 1)
struct PcapGlobalHeader {
  uint32_t magic = 0xA1B2C3D4U;
  uint16_t versionMajor = 2;
  uint16_t versionMinor = 4;
  int32_t thisZone = 0;
  uint32_t sigFigs = 0;
  uint32_t snapLength = kPcapSnapLen;
  uint32_t linkType = 105;  // DLT_IEEE802_11
};

struct PcapPacketHeader {
  uint32_t seconds = 0;
  uint32_t microseconds = 0;
  uint32_t capturedLength = 0;
  uint32_t originalLength = 0;
};
#pragma pack(pop)

struct PcapSlot {
  PcapPacketHeader header{};
  uint8_t data[kPcapSnapLen]{};
};

enum SecurityBits : uint16_t {
  SecurityPrivacy = 1U << 0,
  SecurityWpa = 1U << 1,
  SecurityRsn = 1U << 2,
  SecurityPsk = 1U << 3,
  SecuritySae = 1U << 4,
  SecurityEnterprise = 1U << 5,
  SecurityPmfCapable = 1U << 6,
  SecurityPmfRequired = 1U << 7,
  SecurityWps = 1U << 8,
};

enum class PassiveEventKind : uint8_t {
  Probe = 0,
  Authentication,
  Association,
  Reassociation,
  Deauthentication,
  Disassociation,
  Eapol,
};

struct CapturedEvent {
  uint8_t frameType = 0;
  uint8_t subtype = 0;
  uint8_t channel = 0;
  int8_t rssi = -127;
  uint16_t length = 0;
  uint16_t reasonCode = 0;
  uint16_t securityBits = 0;
  bool toDs = false;
  bool fromDs = false;
  bool hiddenSsid = false;
  bool eapol = false;
  bool pmkidCandidate = false;
  uint8_t addr1[6] = {0};
  uint8_t addr2[6] = {0};
  uint8_t addr3[6] = {0};
  char ssid[33] = {0};
};

struct ApRecord {
  bool used = false;
  bool hidden = false;
  char ssid[33] = {0};
  uint8_t bssid[6] = {0};
  char vendor[kWifiVendorNameLength] = {0};
  uint16_t securityBits = 0;
  uint16_t channelMask = 0;
  int8_t rawRssi = -127;
  float smoothedRssi = -127.0f;
  int8_t strongestRssi = -127;
  uint8_t channel = 0;
  uint32_t firstSeenMs = 0;
  uint32_t lastSeenMs = 0;
  uint32_t observations = 0;
};

struct StationRecord {
  bool used = false;
  uint8_t mac[6] = {0};
  uint8_t ap[6] = {0};
  bool apKnown = false;
  char vendor[kWifiVendorNameLength] = {0};
  uint8_t channel = 0;
  int8_t rawRssi = -127;
  float smoothedRssi = -127.0f;
  uint32_t firstSeenMs = 0;
  uint32_t lastSeenMs = 0;
  uint32_t observations = 0;
};

struct RecentEvent {
  bool used = false;
  PassiveEventKind kind = PassiveEventKind::Probe;
  uint8_t source[6] = {0};
  uint8_t ap[6] = {0};
  bool apKnown = false;
  uint8_t channel = 0;
  int8_t rssi = -127;
  uint16_t reasonCode = 0;
  uint32_t seenAtMs = 0;
};

portMUX_TYPE gWifiMux = portMUX_INITIALIZER_UNLOCKED;
CapturedEvent gEventRing[kEventRingSize]{};
volatile uint8_t gEventHead = 0;
volatile uint8_t gEventTail = 0;
volatile uint32_t gDroppedEvents = 0;
volatile uint32_t gCounterTotal = 0;
volatile uint32_t gCounterManagement = 0;
volatile uint32_t gCounterControl = 0;
volatile uint32_t gCounterData = 0;
volatile uint32_t gCounterProbe = 0;
volatile uint32_t gCounterProbeResponse = 0;
volatile uint32_t gCounterBeacon = 0;
volatile uint32_t gCounterAuthentication = 0;
volatile uint32_t gCounterAssociation = 0;
volatile uint32_t gCounterDeauth = 0;
volatile uint32_t gCounterDisassociation = 0;
volatile uint32_t gCounterEapol = 0;
volatile uint32_t gCounterPmkid = 0;
volatile uint32_t gChannelCounters[kWifiChannelCount] = {0};
volatile uint32_t gLastFrameAt = 0;
volatile uint32_t gLastDeauthEventAt = 0;
volatile uint32_t gChannelLastSeenAt[kWifiChannelCount] = {0};
volatile WifiToolId gActiveTool = WifiToolId::ProbeRequestSniff;

PcapSlot* gPcapRing = nullptr;
uint8_t* gPcapBatchBuffer = nullptr;
volatile uint8_t gPcapHead = 0;
volatile uint8_t gPcapTail = 0;
volatile uint32_t gPcapDropped = 0;
uint32_t gPcapSaved = 0;
volatile bool gPcapLogging = false;
bool gPcapStopFailed = false;
File gPcapFile;
uint32_t gLastPcapFlushAt = 0;
uint32_t gLastPcapDrainAt = 0;
char gPcapPath[72] = {0};

WifiSnapshot gSnapshot{};
WifiListEntry gToolEntries[kWifiMaxEntries]{};
uint8_t gToolEntryCount = 0;
ApRecord gAps[kApCacheSize]{};
StationRecord gStations[kStationCacheSize]{};
RecentEvent gRecentEvents[kRecentEventCount]{};
uint8_t gRecentEventHead = 0;
uint32_t gPreviousRateTotal = 0;
uint32_t gPreviousChannelCounters[kWifiChannelCount] = {0};
float gChannelIntensity[kWifiChannelCount] = {0};
uint32_t gLastHopAt = 0;
uint32_t gChannelEnteredAt = 0;
uint32_t gLastGraphAt = 0;
uint32_t gLastSnapshotAt = 0;
uint32_t gLastCleanupAt = 0;
uint32_t gTargetCandidateSince = 0;
uint32_t gTargetChangedUntil = 0;
uint32_t gLastSignalSampleAt = 0;
uint8_t gTargetBssid[6] = {0};
uint8_t gCandidateBssid[6] = {0};
bool gTargetValid = false;
bool gCandidateValid = false;
bool gFlockBleActive = false;
uint8_t gPreviousChannel = 1;

const char* kToolNames[] = {
    "PROBE REQUEST SNIFF", "BEACON SNIFF", "CHANNEL ANALYZER",
    "DEAUTH SNIFF", "PACKET COUNT", "PACKET MONITOR", "PACKET SNIFFER",
    "EAPOL / PMKID SNIFF", "SNIFF APS", "SNIFF ALL", "RAW SNIFF",
    "SNIFF STATIONS", "SIGNAL MONITOR", "HIDDEN SSID SNIFF",
    "SECURITY SNIFF", "VENDOR SUMMARY", "FLOCK WIFI DETECT",
};

StatusLedProfile ledProfileForTool(WifiToolId tool) {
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
    case WifiToolId::VendorSummary:
    case WifiToolId::FlockDetector: return StatusLedProfile::WifiVendorSurvey;
    default: return StatusLedProfile::WifiPassive;
  }
}

// Passive Flock signatures adapted from the public research datasets and
// detection notes in colonelpanichacks/flock-you and the ESP32Marauder Flock
// Sniff documentation. This firmware uses receive-only matching; it does not
// transmit solicitation or elicitation frames.
constexpr uint8_t kFlockOui[][3] = {
    {0x70,0xC9,0x4E},{0x3C,0x91,0x80},{0xD8,0xF3,0xBC},{0x80,0x30,0x49},
    {0xB8,0x35,0x32},{0x14,0x5A,0xFC},{0x74,0x4C,0xA1},{0x08,0x3A,0x88},
    {0x9C,0x2F,0x9D},{0xC0,0x35,0x32},{0x94,0x08,0x53},{0xE4,0xAA,0xEA},
    {0xF4,0x6A,0xDD},{0xF8,0xA2,0xD6},{0x24,0xB2,0xB9},{0x00,0xF4,0x8D},
    {0xD0,0x39,0x57},{0xE8,0xD0,0xFC},{0xE0,0x4F,0x43},{0xB8,0x1E,0xA4},
    {0x70,0x08,0x94},{0x58,0x8E,0x81},{0xEC,0x1B,0xBD},{0x3C,0x71,0xBF},
    {0x58,0x00,0xE3},{0x90,0x35,0xEA},{0x5C,0x93,0xA2},{0x64,0x6E,0x69},
    {0x48,0x27,0xEA},{0xA4,0xCF,0x12},{0x82,0x6B,0xF2},
};

bool isFlockOui(const uint8_t mac[6]) {
  if (mac == nullptr) return false;
  const bool allZero = mac[0] == 0 && mac[1] == 0 && mac[2] == 0 &&
                       mac[3] == 0 && mac[4] == 0 && mac[5] == 0;
  // Reject group/broadcast addresses, but do not reject locally administered
  // addresses before checking the curated Flock list. The field-reported
  // 82:6B:F2 prefix is locally administered and would otherwise be discarded.
  if (allZero || (mac[0] & 0x01U) != 0) return false;
  for (const auto& prefix : kFlockOui) {
    if (mac[0] == prefix[0] && mac[1] == prefix[1] && mac[2] == prefix[2]) return true;
  }
  return false;
}

const uint8_t* flockAddressForEvent(const CapturedEvent& event, const char*& role) {
  if (isFlockOui(event.addr2)) {
    role = "TX";
    return event.addr2;
  }
  // Flock devices can spend much of their duty cycle asleep. Matching the
  // receiver address catches frames sent toward a sleeping camera that never
  // appears as the current transmitter.
  if (isFlockOui(event.addr1)) {
    role = "RX";
    return event.addr1;
  }
  if (isFlockOui(event.addr3)) {
    role = "BSSID";
    return event.addr3;
  }
  role = nullptr;
  return nullptr;
}

uint16_t channelBit(uint8_t channel) {
  return channel >= 1 && channel <= kWifiChannelCount
      ? static_cast<uint16_t>(1U << (channel - 1U)) : 0;
}

bool sameMac(const uint8_t first[6], const uint8_t second[6]) {
  return std::memcmp(first, second, 6) == 0;
}

bool zeroMac(const uint8_t mac[6]) {
  static constexpr uint8_t zero[6] = {0};
  return sameMac(mac, zero);
}

bool broadcastMac(const uint8_t mac[6]) {
  static constexpr uint8_t broadcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  return sameMac(mac, broadcast);
}

bool groupMac(const uint8_t mac[6]) { return (mac[0] & 0x01U) != 0; }
bool localMac(const uint8_t mac[6]) { return (mac[0] & 0x02U) != 0; }

void formatMac(const uint8_t mac[6], char* output, size_t outputSize) {
  if (output == nullptr || outputSize < 18) return;
  std::snprintf(output, outputSize, "%02X:%02X:%02X:%02X:%02X:%02X",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

bool parseMacString(const char* text, uint8_t mac[6]) {
  unsigned values[6] = {0};
  if (text == nullptr || std::sscanf(text, "%x:%x:%x:%x:%x:%x", &values[0], &values[1],
                                    &values[2], &values[3], &values[4], &values[5]) != 6) return false;
  for (uint8_t index = 0; index < 6; ++index) mac[index] = static_cast<uint8_t>(values[index]);
  return true;
}

uint16_t estimateDistanceDm(int8_t rssi) {
  if (rssi >= -20) return 1;
  if (rssi <= -100) return 999;
  const float meters = std::pow(10.0f, (-45.0f - static_cast<float>(rssi)) / 22.0f);
  const float clamped = meters < 0.1f ? 0.1f : (meters > 99.9f ? 99.9f : meters);
  return static_cast<uint16_t>(clamped * 10.0f + 0.5f);
}

void copyPrintableSsid(const uint8_t* source, uint8_t length, char* output) {
  const uint8_t safeLength = length > 32 ? 32 : length;
  for (uint8_t index = 0; index < safeLength; ++index) {
    const uint8_t value = source[index];
    output[index] = value >= 32 && value <= 126 ? static_cast<char>(value) : '.';
  }
  output[safeLength] = '\0';
}

uint16_t littleEndian16(const uint8_t* data) {
  return static_cast<uint16_t>(data[0]) | (static_cast<uint16_t>(data[1]) << 8U);
}

void inspectRsn(const uint8_t* data, uint8_t length, uint16_t& flags) {
  if (length < 8) return;
  flags |= SecurityRsn;
  size_t position = 2U + 4U;
  if (position + 2U > length) return;
  const uint16_t pairwiseCount = littleEndian16(data + position);
  position += 2U + static_cast<size_t>(pairwiseCount) * 4U;
  if (position + 2U > length) return;
  const uint16_t akmCount = littleEndian16(data + position);
  position += 2U;
  for (uint16_t index = 0; index < akmCount && position + 4U <= length; ++index, position += 4U) {
    if (data[position] == 0x00 && data[position + 1] == 0x0F && data[position + 2] == 0xAC) {
      const uint8_t suite = data[position + 3];
      if (suite == 1 || suite == 3 || suite == 5 || suite == 11 || suite == 12) flags |= SecurityEnterprise;
      if (suite == 2 || suite == 4 || suite == 6) flags |= SecurityPsk;
      if (suite == 8 || suite == 9) flags |= SecuritySae;
    }
  }
  if (position + 2U <= length) {
    const uint16_t capabilities = littleEndian16(data + position);
    if ((capabilities & (1U << 7U)) != 0) flags |= SecurityPmfCapable;
    if ((capabilities & (1U << 6U)) != 0) flags |= SecurityPmfRequired;
  }
}

void parseManagementIes(const uint8_t* frame, uint16_t length, uint8_t subtype,
                        CapturedEvent& event) {
  uint16_t offset = 0;
  if (subtype == 4) offset = 24;
  else if (subtype == 5 || subtype == 8) {
    offset = 36;
    if (length >= 36) {
      const uint16_t capabilities = littleEndian16(frame + 34);
      if ((capabilities & 0x0010U) != 0) event.securityBits |= SecurityPrivacy;
    }
  }
  if (offset == 0 || length < offset) return;
  bool sawSsid = false;
  while (offset + 2U <= length) {
    const uint8_t id = frame[offset];
    const uint8_t ieLength = frame[offset + 1U];
    offset = static_cast<uint16_t>(offset + 2U);
    if (offset + ieLength > length) return;
    const uint8_t* data = frame + offset;
    if (id == 0 && !sawSsid) {
      sawSsid = true;
      event.hiddenSsid = ieLength == 0;
      if (ieLength != 0) copyPrintableSsid(data, ieLength, event.ssid);
    } else if (id == 48) {
      inspectRsn(data, ieLength, event.securityBits);
    } else if (id == 221 && ieLength >= 4 && data[0] == 0x00 && data[1] == 0x50 && data[2] == 0xF2) {
      if (data[3] == 1) event.securityBits |= SecurityWpa;
      else if (data[3] == 4) event.securityBits |= SecurityWps;
    }
    offset = static_cast<uint16_t>(offset + ieLength);
  }
  if (!sawSsid && (subtype == 5 || subtype == 8)) event.hiddenSsid = true;
}

uint16_t dataHeaderLength(uint16_t length, uint16_t frameControl) {
  if (length < 24) return 0;
  uint16_t headerLength = 24;
  const bool toDs = (frameControl & 0x0100U) != 0;
  const bool fromDs = (frameControl & 0x0200U) != 0;
  const uint8_t subtype = static_cast<uint8_t>((frameControl >> 4U) & 0x0FU);
  if (toDs && fromDs) headerLength = static_cast<uint16_t>(headerLength + 6U);
  if ((subtype & 0x08U) != 0) headerLength = static_cast<uint16_t>(headerLength + 2U);
  return headerLength <= length ? headerLength : 0;
}

bool detectEapol(const uint8_t* frame, uint16_t length, uint16_t frameControl,
                 bool& pmkidCandidate) {
  pmkidCandidate = false;
  const uint16_t headerLength = dataHeaderLength(length, frameControl);
  if (headerLength == 0 || length < headerLength + 8U) return false;
  const uint8_t* llc = frame + headerLength;
  if (!(llc[0] == 0xAA && llc[1] == 0xAA && llc[2] == 0x03 &&
        llc[6] == 0x88 && llc[7] == 0x8E)) return false;
  // Retain only metadata. A candidate marker is inferred from the key-info
  // exchange shape; no EAPOL body, credential, key, or payload is stored.
  if (length >= headerLength + 17U) {
    const uint8_t eapolType = frame[headerLength + 9U];
    pmkidCandidate = eapolType == 3;
  }
  return true;
}

bool allocatePcapRing() {
  if (gPcapRing == nullptr) {
    gPcapRing = static_cast<PcapSlot*>(heap_caps_calloc(
        kPcapRingSize, sizeof(PcapSlot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  if (gPcapBatchBuffer == nullptr) {
    gPcapBatchBuffer = static_cast<uint8_t*>(heap_caps_malloc(
        kPcapBatchBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  return gPcapRing != nullptr && gPcapBatchBuffer != nullptr;
}

uint16_t pcapQueueDepth() {
  portENTER_CRITICAL(&gWifiMux);
  const uint8_t head = gPcapHead;
  const uint8_t tail = gPcapTail;
  portEXIT_CRITICAL(&gWifiMux);
  return head >= tail ? head - tail
                      : static_cast<uint16_t>(kPcapRingSize - tail + head);
}

void resetPcapQueue() {
  portENTER_CRITICAL(&gWifiMux);
  gPcapHead = 0;
  gPcapTail = 0;
  gPcapDropped = 0;
  portEXIT_CRITICAL(&gWifiMux);
  gPcapSaved = 0;
  gLastPcapDrainAt = 0;
}

void queuePcapPacket(const uint8_t* frame, uint16_t length, uint16_t originalLength) {
  if (!gPcapLogging || gPcapRing == nullptr || frame == nullptr || length == 0) return;
  const uint16_t captured = std::min<uint16_t>(length, kPcapSnapLen);
  const uint64_t timestampUs = static_cast<uint64_t>(esp_timer_get_time());
  portENTER_CRITICAL(&gWifiMux);
  const uint8_t next = static_cast<uint8_t>((gPcapHead + 1U) % kPcapRingSize);
  if (next == gPcapTail) {
    ++gPcapDropped;
  } else {
    PcapSlot& slot = gPcapRing[gPcapHead];
    slot.header.seconds = static_cast<uint32_t>(timestampUs / 1000000ULL);
    slot.header.microseconds = static_cast<uint32_t>(timestampUs % 1000000ULL);
    slot.header.capturedLength = captured;
    slot.header.originalLength = originalLength;
    std::memcpy(slot.data, frame, captured);
    gPcapHead = next;
  }
  portEXIT_CRITICAL(&gWifiMux);
}

bool popPcapPacket(PcapSlot& output) {
  bool available = false;
  portENTER_CRITICAL(&gWifiMux);
  if (gPcapRing != nullptr && gPcapTail != gPcapHead) {
    output = gPcapRing[gPcapTail];
    gPcapTail = static_cast<uint8_t>((gPcapTail + 1U) % kPcapRingSize);
    available = true;
  }
  portEXIT_CRITICAL(&gWifiMux);
  return available;
}

void drainPcapQueue(uint8_t budget) {
  if (!gPcapFile || !gPcapLogging || gPcapBatchBuffer == nullptr || budget == 0) return;
  const uint32_t now = millis();
  const uint16_t depth = pcapQueueDepth();
  const bool forcedDrain = budget >= 200U;
  if (!forcedDrain && depth < 12U && now - gLastPcapDrainAt < kPcapDrainIntervalMs) return;
  gLastPcapDrainAt = now;

  uint16_t remaining = budget;
  while (remaining > 0U) {
    size_t batchBytes = 0;
    uint16_t batchPackets = 0;
    PcapSlot slot{};
    while (remaining > 0U && popPcapPacket(slot)) {
      const size_t packetBytes = sizeof(slot.header) + slot.header.capturedLength;
      if (batchBytes + packetBytes > kPcapBatchBytes) {
        // Every packet is smaller than the batch buffer. This branch is only
        // reachable after a non-empty batch, so write it before continuing.
        // The popped packet is written directly to avoid re-queueing from the
        // foreground/UI task.
        if (batchBytes > 0U) {
          const size_t wrote = gPcapFile.write(gPcapBatchBuffer, batchBytes);
          if (wrote != batchBytes) {
            ++gPcapDropped;
            gPcapLogging = false;
            gPcapFile.close();
            portENTER_CRITICAL(&gWifiMux);
            gPcapTail = gPcapHead;
            portEXIT_CRITICAL(&gWifiMux);
            std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail),
                          "PCAP STOPPED // SD WRITE ERROR");
            triggerStatusLedEvent(StatusLedEvent::Error);
            return;
          }
          gPcapSaved += batchPackets;
          batchBytes = 0;
          batchPackets = 0;
        }
      }
      std::memcpy(gPcapBatchBuffer + batchBytes, &slot.header, sizeof(slot.header));
      batchBytes += sizeof(slot.header);
      std::memcpy(gPcapBatchBuffer + batchBytes, slot.data, slot.header.capturedLength);
      batchBytes += slot.header.capturedLength;
      ++batchPackets;
      --remaining;
      if (batchBytes + sizeof(PcapPacketHeader) + kPcapSnapLen > kPcapBatchBytes) break;
    }

    if (batchBytes == 0U) break;
    const size_t wrote = gPcapFile.write(gPcapBatchBuffer, batchBytes);
    if (wrote != batchBytes) {
      gPcapDropped += batchPackets;
      gPcapLogging = false;
      gPcapFile.close();
      portENTER_CRITICAL(&gWifiMux);
      gPcapTail = gPcapHead;
      portEXIT_CRITICAL(&gWifiMux);
      std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail),
                    "PCAP STOPPED // SD WRITE ERROR");
      triggerStatusLedEvent(StatusLedEvent::Error);
      return;
    }
    gPcapSaved += batchPackets;
    if (!forcedDrain) break;
  }

  if (now - gLastPcapFlushAt >= kPcapFlushIntervalMs) {
    gPcapFile.flush();
    gLastPcapFlushAt = now;
  }
}

void stopPcapCapture() {
  // drainPcapQueue() writes only while gPcapLogging is still set. Finish the
  // queued records, then treat logging as finished.
  bool failed = false;
  const bool hadFile = static_cast<bool>(gPcapFile);
  if (hadFile && gPcapLogging) {
    drainPcapQueue(255);
    if (gPcapFile && gPcapLogging && pcapQueueDepth() > 0U) {
      drainPcapQueue(255);
    }
    // A short write clears the logging flag and closes the file itself.
    if (!gPcapFile || !gPcapLogging) failed = true;
  }
  if (gPcapFile) {
    gPcapFile.flush();
    gPcapFile.close();
  }
  gPcapLogging = false;
  portENTER_CRITICAL(&gWifiMux);
  portEXIT_CRITICAL(&gWifiMux);

  gSnapshot.pcapLogging = false;
  gSnapshot.pcapSavedPackets = gPcapSaved;
  gSnapshot.pcapDroppedPackets = gPcapDropped;
  gSnapshot.pcapQueuedPackets = pcapQueueDepth();
  if (hadFile && gSnapshot.pcapQueuedPackets > 0U) {
    failed = true;
    if (std::strcmp(gSnapshot.detail, "PCAP STOPPED // SD WRITE ERROR") != 0) {
      std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail),
                    "PCAP STOPPED // %u NOT WRITTEN",
                    static_cast<unsigned>(gSnapshot.pcapQueuedPackets));
      triggerStatusLedEvent(StatusLedEvent::Error);
    }
  }
  if (failed) {
    gPcapStopFailed = true;
    std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "PCAP WRITE FAILED");
    Serial.printf("[WIFI] PCAP stop failed // saved %lu dropped %lu queued %u\n",
                  static_cast<unsigned long>(gSnapshot.pcapSavedPackets),
                  static_cast<unsigned long>(gSnapshot.pcapDroppedPackets),
                  static_cast<unsigned>(gSnapshot.pcapQueuedPackets));
  } else if (hadFile) {
    gPcapStopFailed = false;
  }
}

bool beginPcapCapture() {
  stopPcapCapture();
  resetPcapQueue();
  gPcapPath[0] = '\0';
  if (!allocatePcapRing()) {
    std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail), "PCAP OFF // PSRAM ALLOC FAILED");
    return false;
  }
  if (SD.cardType() == CARD_NONE) {
    std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail), "PCAP OFF // SD NOT MOUNTED");
    return false;
  }
  SD.mkdir("/wifi");
  SD.mkdir("/wifi/pcap");
  const unsigned long session = static_cast<unsigned long>(millis());
  bool pathAvailable = false;
  for (uint16_t sequence = 0; sequence < 1000U; ++sequence) {
    std::snprintf(gPcapPath, sizeof(gPcapPath),
                  "/wifi/pcap/sniff_%08lX_%03u.pcap", session,
                  static_cast<unsigned>(sequence));
    if (!SD.exists(gPcapPath)) {
      pathAvailable = true;
      break;
    }
  }
  if (!pathAvailable) {
    std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail),
                  "PCAP OFF // NO UNIQUE FILE NAME");
    return false;
  }
  gPcapFile = SD.open(gPcapPath, FILE_WRITE);
  if (!gPcapFile) {
    std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail), "PCAP OFF // FILE OPEN FAILED");
    return false;
  }
  const PcapGlobalHeader header{};
  if (gPcapFile.write(reinterpret_cast<const uint8_t*>(&header), sizeof(header)) != sizeof(header)) {
    gPcapFile.close();
    std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail), "PCAP OFF // HEADER WRITE FAILED");
    return false;
  }
  gPcapFile.flush();
  gLastPcapFlushAt = millis();
  gPcapLogging = true;
  gSnapshot.pcapLogging = true;
  std::snprintf(gSnapshot.pcapPath, sizeof(gSnapshot.pcapPath), "%s", gPcapPath);
  std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail), "PCAP RECORDING // 256B SNAPLEN");
  Serial.printf("[WIFI] Packet Sniffer PCAP: %s\n", gPcapPath);
  return true;
}

bool toolNeedsEvent(WifiToolId tool, const CapturedEvent& event, uint32_t total) {
  const bool apFrame = event.frameType == 0 && (event.subtype == 5 || event.subtype == 8);
  switch (tool) {
    case WifiToolId::ProbeRequestSniff: return event.frameType == 0 && event.subtype == 4;
    case WifiToolId::BeaconSniff: return apFrame;
    case WifiToolId::ChannelAnalyzer:
    case WifiToolId::ScanAps:
    case WifiToolId::HiddenSsidSniff:
    case WifiToolId::SecuritySniff:
    case WifiToolId::VendorSummary:
    case WifiToolId::SignalMonitor: return apFrame;
    case WifiToolId::DeauthSniff: return event.frameType == 0 && (event.subtype == 10 || event.subtype == 12);
    case WifiToolId::EapolPmkidScan: return event.eapol;
    case WifiToolId::ScanAll: return true;
    case WifiToolId::PacketSniffer:
      // Counters and PCAP recording happen directly in the callback. Only
      // queue frames that feed the visible AP/station caches so high-rate
      // control traffic cannot starve the UI metadata ring.
      return event.frameType == 2 || apFrame;
    case WifiToolId::RawSniff: return (total & 0x07U) == 0;
    case WifiToolId::ScanStations: return event.frameType == 2;
    case WifiToolId::FlockDetector:
      // Flock evidence can appear in management or data frames and may be in
      // addr1 (receiver), addr2 (transmitter), or addr3 (BSSID).
      return event.frameType == 0 || event.frameType == 2;
    default: return false;
  }
}

void wifiPromiscuousCallback(void* buffer, wifi_promiscuous_pkt_type_t packetType) {
  (void)packetType;
  if (!gSnapshot.running || !skull::radio::wifiPromiscuousRunning() || buffer == nullptr) return;
  const auto* packet = static_cast<const wifi_promiscuous_pkt_t*>(buffer);
  uint16_t length = packet->rx_ctrl.sig_len;
  if (length < 10) return;
  if (length > 1500) length = 1500;
  const uint8_t* frame = packet->payload;
  const uint16_t frameControl = littleEndian16(frame);
  const uint8_t type = static_cast<uint8_t>((frameControl >> 2U) & 0x03U);
  uint8_t subtype = static_cast<uint8_t>((frameControl >> 4U) & 0x0FU);
  // Some ESP-IDF/driver combinations have occasionally surfaced management
  // frames with inconsistent upper frame-control bits while the first byte
  // still contains the canonical subtype. Normalize deauthentication and
  // disassociation from byte zero so Packet Sniffer and Deauth Sniff share
  // exactly the same detection path.
  const uint8_t canonicalFirstByte = static_cast<uint8_t>(frame[0] & 0xFCU);
  const bool directDeauth = canonicalFirstByte == 0xC0U;
  const bool directDisassociation = canonicalFirstByte == 0xA0U;
  if (directDeauth) subtype = 12U;
  else if (directDisassociation) subtype = 10U;

  CapturedEvent event{};
  event.frameType = (directDeauth || directDisassociation) ? 0U : type;
  event.subtype = subtype;
  event.channel = packet->rx_ctrl.channel;
  event.rssi = packet->rx_ctrl.rssi;
  event.length = length;
  event.toDs = (frameControl & 0x0100U) != 0;
  event.fromDs = (frameControl & 0x0200U) != 0;
  if (length >= 10) std::memcpy(event.addr1, frame + 4, 6);
  if (length >= 16) std::memcpy(event.addr2, frame + 10, 6);
  if (length >= 22) std::memcpy(event.addr3, frame + 16, 6);
  if (event.frameType == 0 && (subtype == 4 || subtype == 5 || subtype == 8)) {
    parseManagementIes(frame, length, subtype, event);
  }
  if (event.frameType == 0 && (subtype == 10 || subtype == 12) && length >= 26) {
    event.reasonCode = littleEndian16(frame + 24);
  }
  if (event.frameType == 2) event.eapol = detectEapol(frame, length, frameControl, event.pmkidCandidate);

  portENTER_CRITICAL(&gWifiMux);
  ++gCounterTotal;
  gLastFrameAt = millis();
  if (event.frameType == 0) ++gCounterManagement;
  else if (event.frameType == 1) ++gCounterControl;
  else if (event.frameType == 2) ++gCounterData;
  if (event.channel >= 1 && event.channel <= kWifiChannelCount) {
    ++gChannelCounters[event.channel - 1U];
    gChannelLastSeenAt[event.channel - 1U] = gLastFrameAt;
  }
  if (event.frameType == 0 && subtype == 4) ++gCounterProbe;
  if (event.frameType == 0 && subtype == 5) ++gCounterProbeResponse;
  if (event.frameType == 0 && subtype == 8) ++gCounterBeacon;
  if (event.frameType == 0 && subtype == 11) ++gCounterAuthentication;
  if (event.frameType == 0 && (subtype == 0 || subtype == 2)) ++gCounterAssociation;
  if (event.frameType == 0 && subtype == 12) {
    ++gCounterDeauth;
    gLastDeauthEventAt = gLastFrameAt;
  }
  if (event.frameType == 0 && subtype == 10) {
    ++gCounterDisassociation;
    gLastDeauthEventAt = gLastFrameAt;
  }
  if (event.eapol) ++gCounterEapol;
  if (event.pmkidCandidate) ++gCounterPmkid;
  const uint32_t total = gCounterTotal;
  const WifiToolId tool = gActiveTool;
  if (toolNeedsEvent(tool, event, total)) {
    const uint8_t next = static_cast<uint8_t>((gEventHead + 1U) % kEventRingSize);
    if (next == gEventTail) ++gDroppedEvents;
    else { gEventRing[gEventHead] = event; gEventHead = next; }
  }
  portEXIT_CRITICAL(&gWifiMux);
  if (tool == WifiToolId::PacketSniffer) {
    queuePcapPacket(frame, length, packet->rx_ctrl.sig_len);
  }
}

const char* securityLabel(uint16_t flags) {
  if ((flags & SecurityEnterprise) != 0) return "ENTERPRISE";
  if ((flags & SecuritySae) != 0 && (flags & SecurityPsk) != 0) return "WPA2/WPA3";
  if ((flags & SecuritySae) != 0) return "WPA3";
  if ((flags & SecurityRsn) != 0) return "WPA2";
  if ((flags & SecurityWpa) != 0) return "WPA";
  if ((flags & SecurityPrivacy) != 0) return "WEP";
  return "OPEN";
}

void clearRuntimeState() {
  gToolEntryCount = 0;
  for (WifiListEntry& entry : gToolEntries) entry = WifiListEntry{};
  for (ApRecord& ap : gAps) ap = ApRecord{};
  for (StationRecord& station : gStations) station = StationRecord{};
  for (RecentEvent& event : gRecentEvents) event = RecentEvent{};
  gRecentEventHead = 0;
  gTargetValid = false;
  gCandidateValid = false;
  gTargetCandidateSince = 0;
  gTargetChangedUntil = 0;
  gLastSignalSampleAt = 0;
  std::memset(gTargetBssid, 0, sizeof(gTargetBssid));
  std::memset(gCandidateBssid, 0, sizeof(gCandidateBssid));
  std::memset(gChannelIntensity, 0, sizeof(gChannelIntensity));
  gChannelEnteredAt = 0;
}

void clearCounters() {
  portENTER_CRITICAL(&gWifiMux);
  gEventHead = gEventTail = 0;
  gDroppedEvents = 0;
  gCounterTotal = gCounterManagement = gCounterControl = gCounterData = 0;
  gCounterProbe = gCounterProbeResponse = gCounterBeacon = 0;
  gCounterAuthentication = gCounterAssociation = 0;
  gCounterDeauth = gCounterDisassociation = 0;
  gCounterEapol = gCounterPmkid = 0;
  gLastFrameAt = 0;
  gLastDeauthEventAt = 0;
  for (uint8_t index = 0; index < kWifiChannelCount; ++index) {
    gChannelCounters[index] = 0;
    gChannelLastSeenAt[index] = 0;
  }
  portEXIT_CRITICAL(&gWifiMux);
  gPreviousRateTotal = 0;
  std::memset(gPreviousChannelCounters, 0, sizeof(gPreviousChannelCounters));
}

void resetSnapshot(WifiToolId tool) {
  gSnapshot = WifiSnapshot{};
  gPcapStopFailed = false;
  gSnapshot.tool = tool;
  gSnapshot.automaticChannel = tool == WifiToolId::PacketSniffer;
  gSnapshot.channel = 1;
  gSnapshot.viewCount = tool == WifiToolId::ChannelAnalyzer ? 3 :
                        (tool == WifiToolId::ScanAll ? 5 : 1);
  std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "STARTING");
  std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail), "RX ONLY // AUTHORIZED USE");
  clearCounters();
  clearRuntimeState();
  gLastGraphAt = gLastSnapshotAt = gLastCleanupAt = millis();
  ++gSnapshot.stateVersion;
}

bool popEvent(CapturedEvent& event) {
  bool available = false;
  portENTER_CRITICAL(&gWifiMux);
  if (gEventTail != gEventHead) {
    event = gEventRing[gEventTail];
    gEventTail = static_cast<uint8_t>((gEventTail + 1U) % kEventRingSize);
    available = true;
  }
  portEXIT_CRITICAL(&gWifiMux);
  return available;
}

uint16_t queueDepth() {
  portENTER_CRITICAL(&gWifiMux);
  const uint8_t head = gEventHead;
  const uint8_t tail = gEventTail;
  portEXIT_CRITICAL(&gWifiMux);
  return head >= tail ? head - tail : static_cast<uint16_t>(kEventRingSize - tail + head);
}

uint32_t promiscuousMaskForTool(WifiToolId tool) {
  switch (tool) {
    case WifiToolId::ProbeRequestSniff:
    case WifiToolId::BeaconSniff:
    case WifiToolId::ChannelAnalyzer:
    case WifiToolId::DeauthSniff:
    case WifiToolId::ScanAps:
    case WifiToolId::HiddenSsidSniff:
    case WifiToolId::SecuritySniff:
    case WifiToolId::VendorSummary:
    case WifiToolId::SignalMonitor:
    case WifiToolId::FlockDetector:
      return WIFI_PROMIS_FILTER_MASK_MGMT;
    case WifiToolId::EapolPmkidScan:
    case WifiToolId::ScanStations:
      return WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA;
    default:
      return WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_CTRL |
             WIFI_PROMIS_FILTER_MASK_DATA;
  }
}

bool beginPromiscuous(uint8_t channel) {
  const bool hybridFlock = gSnapshot.tool == WifiToolId::FlockDetector;
  // Normal WiFi tools own the radio exclusively. Flock is the one deliberate
  // coexistence mode and keeps a low-duty BLE observer alive alongside WiFi.
  if (!skull::radio::prepareWifi(hybridFlock)) return false;
  if (!skull::radio::wifiSetMode(WIFI_STA)) return false;
  skull::radio::wifiDisconnect(false, false);
  // Keep modem sleep enabled. IDF explicitly requires this if the coexistence
  // controller is still completing a BLE handoff, and passive promiscuous RX
  // remains available while the station is not associated.
  skull::radio::wifiSetPowerSave(WIFI_PS_MIN_MODEM);
  uint8_t primary = 1;
  wifi_second_chan_t secondary = WIFI_SECOND_CHAN_NONE;
  if (skull::radio::wifiGetChannel(&primary, &secondary) && primary >= 1 && primary <= 13) gPreviousChannel = primary;
  wifi_promiscuous_filter_t filter{};
  filter.filter_mask = promiscuousMaskForTool(gSnapshot.tool);
  if (!skull::radio::wifiSetPromiscuous(false) ||
      !skull::radio::wifiSetPromiscuousFilter(&filter) ||
      !skull::radio::wifiSetPromiscuousRxCallback(wifiPromiscuousCallback) ||
      !skull::radio::wifiSetChannel(channel) ||
      !skull::radio::wifiSetPromiscuous(true)) return false;
  gActiveTool = gSnapshot.tool;
  gSnapshot.running = true;
  gSnapshot.radioReady = true;
  gSnapshot.channel = channel;
  gChannelEnteredAt = millis();
  gLastHopAt = gChannelEnteredAt;
  std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "%s",
                gSnapshot.tool == WifiToolId::PacketSniffer
                    ? "LISTENING // AUTO SWEEP" : "LISTENING");
  if (hybridFlock) {
    std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail),
                  "WIFI + BLE COEX // PASSIVE");
  }
  setStatusLedContext(gSnapshot.tool == WifiToolId::ChannelAnalyzer
                          ? StatusLedContext::ChannelAnalyzer
                          : (gSnapshot.tool == WifiToolId::SignalMonitor
                                 ? StatusLedContext::SignalMonitor
                                 : StatusLedContext::PassiveSniffing));
  ++gSnapshot.stateVersion;
  return true;
}

void stopRadio() {
  const bool wifiWasActive = skull::radio::wifiPromiscuousRunning() ||
                             skull::radio::wifiStackStarted();
  if (skull::radio::wifiPromiscuousRunning()) {
    skull::radio::wifiSetPromiscuous(false);
    skull::radio::wifiSetPromiscuousRxCallback(nullptr);
    skull::radio::wifiSetChannel(gPreviousChannel);
  }
  stopPcapCapture();
  if (skull::radio::wifiStackStarted()) {
    skull::radio::wifiDisconnect(true, false);
  }
  // startTool() calls this as a defensive cleanup. Do not release RadioManager
  // ownership when the active onboard radio is BLE; doing so would label a live
  // BLE controller as OFF immediately before the WiFi handoff.
  if (wifiWasActive) skull::radio::releaseWifi();
  gSnapshot.running = false;
  gSnapshot.scanning = false;
  gSnapshot.radioReady = false;
  gFlockBleActive = false;
  setStatusLedContext(StatusLedContext::Idle);
}

int findAp(const uint8_t bssid[6]) {
  for (uint8_t index = 0; index < kApCacheSize; ++index) {
    if (gAps[index].used && sameMac(gAps[index].bssid, bssid)) return index;
  }
  return -1;
}

ApRecord* allocateAp(uint32_t now) {
  ApRecord* oldest = nullptr;
  for (ApRecord& ap : gAps) {
    if (!ap.used) return &ap;
    if (oldest == nullptr || ap.lastSeenMs < oldest->lastSeenMs) oldest = &ap;
  }
  if (oldest != nullptr && now - oldest->lastSeenMs > kStaleMs) return oldest;
  return nullptr;
}

bool updateAp(const CapturedEvent& event) {
  const uint8_t* bssid = !zeroMac(event.addr3) ? event.addr3 : event.addr2;
  if (zeroMac(bssid) || broadcastMac(bssid) || groupMac(bssid)) return false;
  const uint32_t now = millis();
  int index = findAp(bssid);
  ApRecord* ap = index >= 0 ? &gAps[index] : allocateAp(now);
  if (ap == nullptr) return false;
  const bool isNew = index < 0 || !ap->used;
  if (isNew) {
    *ap = ApRecord{};
    ap->used = true;
    std::memcpy(ap->bssid, bssid, 6);
    lookupVendor(bssid, ap->vendor, sizeof(ap->vendor));
    ap->firstSeenMs = now;
    ap->smoothedRssi = event.rssi;
    ap->strongestRssi = event.rssi;
  }
  ap->hidden = event.hiddenSsid || event.ssid[0] == '\0';
  if (!ap->hidden && event.ssid[0] != '\0') std::snprintf(ap->ssid, sizeof(ap->ssid), "%s", event.ssid);
  ap->securityBits = event.securityBits;
  ap->rawRssi = event.rssi;
  ap->smoothedRssi = ap->observations == 0 ? event.rssi : ap->smoothedRssi * 0.72f + event.rssi * 0.28f;
  if (event.rssi > ap->strongestRssi) ap->strongestRssi = event.rssi;
  ap->channel = event.channel;
  ap->channelMask |= channelBit(event.channel);
  ap->lastSeenMs = now;
  ++ap->observations;
  if (isNew) triggerStatusLedEvent(StatusLedEvent::NewAccessPoint);
  return isNew;
}

int findStation(const uint8_t mac[6]) {
  for (uint8_t index = 0; index < kStationCacheSize; ++index) {
    if (gStations[index].used && sameMac(gStations[index].mac, mac)) return index;
  }
  return -1;
}

StationRecord* allocateStation(uint32_t now) {
  StationRecord* oldest = nullptr;
  for (StationRecord& station : gStations) {
    if (!station.used) return &station;
    if (oldest == nullptr || station.lastSeenMs < oldest->lastSeenMs) oldest = &station;
  }
  if (oldest != nullptr && now - oldest->lastSeenMs > kStaleMs) return oldest;
  return nullptr;
}

void updateStation(const CapturedEvent& event) {
  const uint8_t* stationMac = nullptr;
  const uint8_t* apMac = nullptr;
  if (event.toDs && !event.fromDs) { stationMac = event.addr2; apMac = event.addr1; }
  else if (!event.toDs && event.fromDs) { stationMac = event.addr1; apMac = event.addr2; }
  else return;  // Relationship is not sufficiently clear; never invent it.
  if (zeroMac(stationMac) || broadcastMac(stationMac) || groupMac(stationMac)) return;
  const uint32_t now = millis();
  int index = findStation(stationMac);
  StationRecord* station = index >= 0 ? &gStations[index] : allocateStation(now);
  if (station == nullptr) return;
  const bool isNew = index < 0 || !station->used;
  if (isNew) {
    *station = StationRecord{};
    station->used = true;
    std::memcpy(station->mac, stationMac, 6);
    lookupVendor(stationMac, station->vendor, sizeof(station->vendor));
    station->firstSeenMs = now;
    station->smoothedRssi = event.rssi;
  }
  if (!zeroMac(apMac) && !broadcastMac(apMac)) {
    std::memcpy(station->ap, apMac, 6);
    station->apKnown = true;
  }
  station->channel = event.channel;
  station->rawRssi = event.rssi;
  station->smoothedRssi = station->observations == 0 ? event.rssi
      : station->smoothedRssi * 0.72f + event.rssi * 0.28f;
  station->lastSeenMs = now;
  ++station->observations;
  if (isNew) triggerStatusLedEvent(StatusLedEvent::NewStation);
}

const char* eventName(PassiveEventKind kind) {
  switch (kind) {
    case PassiveEventKind::Probe: return "PROBE";
    case PassiveEventKind::Authentication: return "AUTH";
    case PassiveEventKind::Association: return "ASSOCIATION";
    case PassiveEventKind::Reassociation: return "REASSOCIATION";
    case PassiveEventKind::Deauthentication: return "DEAUTH";
    case PassiveEventKind::Disassociation: return "DISASSOC";
    case PassiveEventKind::Eapol: return "EAPOL";
  }
  return "EVENT";
}

void pushRecentEvent(const CapturedEvent& event, PassiveEventKind kind) {
  RecentEvent& recent = gRecentEvents[gRecentEventHead];
  recent = RecentEvent{};
  recent.used = true;
  recent.kind = kind;
  std::memcpy(recent.source, event.addr2, 6);
  if (!zeroMac(event.addr3) && !broadcastMac(event.addr3)) {
    std::memcpy(recent.ap, event.addr3, 6);
    recent.apKnown = true;
  }
  recent.channel = event.channel;
  recent.rssi = event.rssi;
  recent.reasonCode = event.reasonCode;
  recent.seenAtMs = millis();
  gRecentEventHead = static_cast<uint8_t>((gRecentEventHead + 1U) % kRecentEventCount);
}

int findToolEntry(const char* primary, const char* mac = nullptr) {
  for (uint8_t index = 0; index < gToolEntryCount; ++index) {
    if (std::strncmp(gToolEntries[index].primary, primary, sizeof(gToolEntries[index].primary)) != 0) continue;
    if (mac == nullptr || std::strncmp(gToolEntries[index].mac, mac, sizeof(gToolEntries[index].mac)) == 0) return index;
  }
  return -1;
}

WifiListEntry* appendToolEntry() {
  if (gToolEntryCount >= kWifiMaxEntries) return nullptr;
  WifiListEntry& entry = gToolEntries[gToolEntryCount++];
  entry = WifiListEntry{};
  return &entry;
}

void updateEntryChannels(WifiListEntry& entry, const char* prefix) {
  char channels[32];
  formatWifiChannels(entry.channelMask, channels, sizeof(channels));
  std::snprintf(entry.secondary, sizeof(entry.secondary), "%s // %s", prefix, channels);
}

void aggregateEventEntry(const CapturedEvent& event, const char* primary, const char* prefix,
                         const uint8_t macBytes[6], bool separateByMac) {
  char mac[18];
  formatMac(macBytes, mac, sizeof(mac));
  const int existing = findToolEntry(primary, separateByMac ? mac : nullptr);
  WifiListEntry* entry = existing >= 0 ? &gToolEntries[existing] : appendToolEntry();
  if (entry == nullptr) return;
  if (existing < 0) {
    std::snprintf(entry->primary, sizeof(entry->primary), "%s", primary);
    std::snprintf(entry->mac, sizeof(entry->mac), "%s", mac);
    lookupVendor(macBytes, entry->vendor, sizeof(entry->vendor));
    entry->firstSeenMs = millis();
    entry->rssi = event.rssi;
    entry->smoothedRssi = event.rssi;
    entry->uniqueCount = 1;
  }
  ++entry->count;
  entry->lastSeenMs = millis();
  entry->channelMask |= channelBit(event.channel);
  entry->rssi = event.rssi > entry->rssi ? event.rssi : entry->rssi;
  entry->smoothedRssi = static_cast<int8_t>((static_cast<int16_t>(entry->smoothedRssi) * 3 + event.rssi) / 4);
  entry->distanceDm = estimateDistanceDm(entry->smoothedRssi);
  entry->frameLength = event.length;
  entry->frameType = event.frameType;
  entry->frameSubtype = event.subtype;
  entry->reasonCode = event.reasonCode;
  updateEntryChannels(*entry, prefix);
}

void processEvent(const CapturedEvent& event) {
  if (event.frameType == 0 && (event.subtype == 5 || event.subtype == 8)) updateAp(event);
  if (event.frameType == 2) updateStation(event);

  if (event.frameType == 0 && event.subtype == 4) pushRecentEvent(event, PassiveEventKind::Probe);
  else if (event.frameType == 0 && event.subtype == 11) pushRecentEvent(event, PassiveEventKind::Authentication);
  else if (event.frameType == 0 && event.subtype == 0) pushRecentEvent(event, PassiveEventKind::Association);
  else if (event.frameType == 0 && event.subtype == 2) pushRecentEvent(event, PassiveEventKind::Reassociation);
  else if (event.frameType == 0 && event.subtype == 12) {
    pushRecentEvent(event, PassiveEventKind::Deauthentication);
    triggerStatusLedEvent(StatusLedEvent::DeauthObserved);
  } else if (event.frameType == 0 && event.subtype == 10) {
    pushRecentEvent(event, PassiveEventKind::Disassociation);
    triggerStatusLedEvent(StatusLedEvent::DeauthObserved);
  }
  if (event.eapol) {
    pushRecentEvent(event, PassiveEventKind::Eapol);
    triggerStatusLedEvent(StatusLedEvent::EapolObserved);
  }

  switch (gSnapshot.tool) {
    case WifiToolId::ProbeRequestSniff:
      aggregateEventEntry(event, event.ssid[0] ? event.ssid : "<WILDCARD>", "PROBE", event.addr2, false);
      break;
    case WifiToolId::BeaconSniff:
      aggregateEventEntry(event, event.hiddenSsid ? "<HIDDEN SSID>" : event.ssid,
                          "BEACON", event.addr3, event.hiddenSsid);
      break;
    case WifiToolId::DeauthSniff:
      aggregateEventEntry(event, event.subtype == 12 ? "DEAUTH FRAME" : "DISASSOC FRAME",
                          event.subtype == 12 ? "OBSERVED" : "OBSERVED", event.addr2, true);
      break;
    case WifiToolId::EapolPmkidScan:
      aggregateEventEntry(event, event.pmkidCandidate ? "PMKID CANDIDATE" : "EAPOL FRAME",
                          "METADATA ONLY", event.addr2, true);
      break;
    case WifiToolId::FlockDetector: {
      const char* role = nullptr;
      const uint8_t* matched = flockAddressForEvent(event, role);
      if (matched != nullptr) {
        const bool wildcardProbe = event.frameType == 0 && event.subtype == 4 &&
                                   (event.hiddenSsid || event.ssid[0] == '\0');
        // Keep one stable result per matched device. SSIDs and frame roles can
        // vary during a session and must not create duplicate rows.
        const char* label = "FLOCK INFRASTRUCTURE";
        char reason[32];
        if (wildcardProbe && role != nullptr && std::strcmp(role, "TX") == 0) {
          std::snprintf(reason, sizeof(reason), "HIGH CONF // WILDCARD");
        } else {
          std::snprintf(reason, sizeof(reason), "FLOCK OUI // %s", role ? role : "MAC");
        }
        aggregateEventEntry(event, label, reason, matched, true);
        char matchedText[18];
        formatMac(matched, matchedText, sizeof(matchedText));
        const int entryIndex = findToolEntry(label, matchedText);
        if (entryIndex >= 0) {
          std::snprintf(gToolEntries[entryIndex].vendor,
                        sizeof(gToolEntries[entryIndex].vendor),
                        "FLOCK SAFETY INFRASTRUCTURE");
        }
      }
      break;
    }
    case WifiToolId::RawSniff: {
      char primary[33];
      std::snprintf(primary, sizeof(primary), "%s SUBTYPE %u",
                    event.frameType == 0 ? "MGMT" : (event.frameType == 1 ? "CTRL" : "DATA"),
                    static_cast<unsigned>(event.subtype));
      aggregateEventEntry(event, primary, "FRAME METADATA", event.addr2, true);
      break;
    }
    default: break;
  }
}

void serviceEvents() {
  CapturedEvent event{};
  uint8_t processed = 0;
  while (processed < 20 && popEvent(event)) { processEvent(event); ++processed; }
}

void copyCountersToSnapshot() {
  portENTER_CRITICAL(&gWifiMux);
  gSnapshot.totalPackets = gCounterTotal;
  gSnapshot.managementPackets = gCounterManagement;
  gSnapshot.controlPackets = gCounterControl;
  gSnapshot.dataPackets = gCounterData;
  gSnapshot.probeRequests = gCounterProbe;
  gSnapshot.probeResponses = gCounterProbeResponse;
  gSnapshot.beacons = gCounterBeacon;
  gSnapshot.authenticationFrames = gCounterAuthentication;
  gSnapshot.associationFrames = gCounterAssociation;
  gSnapshot.deauthFrames = gCounterDeauth;
  gSnapshot.disassociationFrames = gCounterDisassociation;
  gSnapshot.eapolFrames = gCounterEapol;
  gSnapshot.pmkidCandidates = gCounterPmkid;
  gSnapshot.droppedEvents = gDroppedEvents;
  const uint32_t lastFrameAt = gLastFrameAt;
  const uint32_t lastDeauthAt = gLastDeauthEventAt;
  for (uint8_t index = 0; index < kWifiChannelCount; ++index) gSnapshot.channelPackets[index] = gChannelCounters[index];
  portEXIT_CRITICAL(&gWifiMux);
  gSnapshot.deauthAlertActive = lastDeauthAt != 0U &&
      static_cast<uint32_t>(millis() - lastDeauthAt) <= kDeauthAlertHoldMs;
  gSnapshot.queueDepth = queueDepth();
  gSnapshot.pcapLogging = gPcapLogging;
  gSnapshot.pcapSavedPackets = gPcapSaved;
  gSnapshot.pcapDroppedPackets = gPcapDropped;
  gSnapshot.pcapQueuedPackets = pcapQueueDepth();
  if (gPcapPath[0] != '\0') {
    std::snprintf(gSnapshot.pcapPath, sizeof(gSnapshot.pcapPath), "%s", gPcapPath);
  }
  gSnapshot.lastFrameAgeMs = lastFrameAt == 0 ? UINT32_MAX : millis() - lastFrameAt;
}

void appendGraphSample(uint16_t sample) {
  std::memmove(gSnapshot.rateGraph, gSnapshot.rateGraph + 1, 47U * sizeof(gSnapshot.rateGraph[0]));
  gSnapshot.rateGraph[47] = sample;
}

void buildWaterfallRow() {
  const uint32_t now = millis();
  const bool packetSniffer = gSnapshot.tool == WifiToolId::PacketSniffer;
  const bool channelAnalyzer = gSnapshot.tool == WifiToolId::ChannelAnalyzer;
  const bool manualPacketSniffer = packetSniffer && !gSnapshot.automaticChannel;
  const bool persistentChannelField = packetSniffer || channelAnalyzer;

  if (persistentChannelField) {
    // One ESP32 receiver still samples one channel at a time. Only the channel
    // currently being visited is refreshed; every other channel keeps its last
    // completed sample until the sweep returns to it. This produces a stable,
    // continuously updated all-channel field instead of one-channel blips.
    const uint8_t activeIndex = gSnapshot.channel >= 1U &&
                                      gSnapshot.channel <= kWifiChannelCount
                                  ? static_cast<uint8_t>(gSnapshot.channel - 1U)
                                  : 0U;
    const uint32_t lastSeen = gChannelLastSeenAt[activeIndex];
    const bool heardDuringVisit = lastSeen != 0U &&
        static_cast<int32_t>(lastSeen - gChannelEnteredAt) >= 0;
    const uint32_t visitAge = static_cast<uint32_t>(now - gChannelEnteredAt);
    const uint32_t dwellMs = packetSniffer
        ? kPacketSnifferHopIntervalMs : kChannelAnalyzerHopIntervalMs;

    if (heardDuringVisit) {
      const int16_t rssi = gSnapshot.channelRssi[activeIndex];
      const float signal = rssi > -100
          ? static_cast<float>(rssi + 100) * 2.0f : 0.0f;
      const float rate = std::log1p(
          static_cast<float>(gSnapshot.channelRate[activeIndex])) *
          (packetSniffer ? 27.0f : 23.0f);
      const float apDensity = static_cast<float>(
          gSnapshot.channelApCount[activeIndex]) *
          (packetSniffer ? 2.5f : 5.0f);
      float observed = packetSniffer
          ? rate + signal * 0.24f + apDensity
          : rate + signal + apDensity;
      if (observed > 255.0f) observed = 255.0f;

      // Fast attack and moderate release while the radio is on this channel.
      // The completed value remains fixed when the sweep moves elsewhere.
      const float blend = observed >= gChannelIntensity[activeIndex]
          ? 0.82f : 0.58f;
      gChannelIntensity[activeIndex] =
          gChannelIntensity[activeIndex] * (1.0f - blend) + observed * blend;
    } else if (visitAge >= (dwellMs * 3U) / 4U) {
      // A revisit with no traffic is itself a new measurement. Clear only this
      // channel near the end of its dwell; do not weaken channels merely
      // because the radio is currently listening somewhere else.
      gChannelIntensity[activeIndex] = 0.0f;
    }
  } else {
    float strongest = 1.0f;
    for (uint8_t channel = 0; channel < kWifiChannelCount; ++channel) {
      const uint32_t lastSeen = gChannelLastSeenAt[channel];
      const uint32_t ageMs = lastSeen == 0U ? UINT32_MAX
                                            : static_cast<uint32_t>(now - lastSeen);
      const bool fresh = lastSeen != 0U && ageMs <= 5000U;
      const int16_t rssi = gSnapshot.channelRssi[channel];
      const float signal = fresh && rssi > -100
          ? static_cast<float>(rssi + 100) * 2.0f : 0.0f;
      const float rate = std::log1p(
          static_cast<float>(gSnapshot.channelRate[channel])) * 21.0f;
      const float apDensity = fresh
          ? static_cast<float>(gSnapshot.channelApCount[channel]) * 5.0f : 0.0f;
      float observed = signal + rate + apDensity;
      if (observed > 255.0f) observed = 255.0f;
      if (observed > 1.0f) {
        gChannelIntensity[channel] =
            gChannelIntensity[channel] * 0.38f + observed * 0.62f;
      } else {
        gChannelIntensity[channel] *= 0.78f;
      }
      if (gChannelIntensity[channel] < 1.0f) gChannelIntensity[channel] = 0.0f;
      if (gChannelIntensity[channel] > strongest) strongest = gChannelIntensity[channel];
    }
  }

  float strongest = 1.0f;
  for (uint8_t channel = 0; channel < kWifiChannelCount; ++channel) {
    if (gChannelIntensity[channel] > strongest) strongest = gChannelIntensity[channel];
  }
  const float gain = strongest < 38.0f ? 2.2f :
                     (strongest < 90.0f ? 1.55f : 1.15f);
  const uint8_t activeIndex = gSnapshot.channel >= 1U &&
                                      gSnapshot.channel <= kWifiChannelCount
                                  ? static_cast<uint8_t>(gSnapshot.channel - 1U)
                                  : 0U;
  for (uint16_t x = 0; x < kWifiWaterfallWidth; ++x) {
    const float channelPosition = 1.0f + (12.0f * x) /
        static_cast<float>(kWifiWaterfallWidth - 1U);

    if (manualPacketSniffer) {
      // Manual mode is a single-channel receiver view. Keep every other
      // channel completely black and confine the selected channel to its own
      // visual slot instead of leaking a Wi-Fi lobe into neighboring slots.
      const float distance = std::fabs(
          channelPosition - static_cast<float>(activeIndex + 1U));
      if (distance >= 0.50f) {
        gSnapshot.waterfallRow[x] = 0U;
        continue;
      }
      const float normalized = distance / 0.50f;
      const float shape = 1.0f - normalized * normalized;
      float intensity = gChannelIntensity[activeIndex] * shape * gain;
      if (intensity > 255.0f) intensity = 255.0f;
      gSnapshot.waterfallRow[x] = static_cast<uint8_t>(intensity + 0.5f);
      continue;
    }

    float combined = 0.0f;
    float strongestLobe = 0.0f;
    for (uint8_t channel = 0; channel < kWifiChannelCount; ++channel) {
      const float distance = std::fabs(
          channelPosition - static_cast<float>(channel + 1U));
      if (distance >= 1.72f) continue;
      const float normalized = distance / 1.72f;
      const float weight = 1.0f - normalized * normalized;
      const float contribution =
          gChannelIntensity[channel] * weight * weight;
      combined += contribution * 0.48f;
      if (contribution > strongestLobe) strongestLobe = contribution;
    }
    float intensity = (strongestLobe + combined) * gain;
    if (intensity > 255.0f) intensity = 255.0f;
    gSnapshot.waterfallRow[x] = static_cast<uint8_t>(intensity + 0.5f);
  }
  ++gSnapshot.waterfallSequence;
}

void serviceGraph() {
  const uint32_t now = millis();
  if (now - gLastGraphAt < kGraphIntervalMs) return;
  const uint32_t elapsed = now - gLastGraphAt;
  gLastGraphAt = now;
  copyCountersToSnapshot();
  const uint32_t delta = gSnapshot.totalPackets - gPreviousRateTotal;
  gPreviousRateTotal = gSnapshot.totalPackets;
  const uint32_t rate = elapsed == 0 ? 0 : (delta * 1000U) / elapsed;
  gSnapshot.packetsPerSecond = static_cast<uint16_t>(rate > 65535U ? 65535U : rate);
  if (gSnapshot.tool != WifiToolId::SignalMonitor) appendGraphSample(gSnapshot.packetsPerSecond);
  const bool holdChannelSamples =
      gSnapshot.tool == WifiToolId::PacketSniffer ||
      gSnapshot.tool == WifiToolId::ChannelAnalyzer;
  const uint8_t activeChannelIndex = gSnapshot.channel >= 1U &&
                                           gSnapshot.channel <= kWifiChannelCount
                                       ? static_cast<uint8_t>(gSnapshot.channel - 1U)
                                       : 0U;
  for (uint8_t channel = 0; channel < kWifiChannelCount; ++channel) {
    // Packet Sniffer and Channel Analyzer retain each channel's most recently
    // measured rate. Only refresh the channel the radio is currently visiting.
    if (holdChannelSamples && channel != activeChannelIndex) continue;
    const uint32_t channelDelta =
        gSnapshot.channelPackets[channel] - gPreviousChannelCounters[channel];
    gPreviousChannelCounters[channel] = gSnapshot.channelPackets[channel];
    const uint32_t channelRate = elapsed == 0
        ? 0 : (channelDelta * 1000U) / elapsed;
    gSnapshot.channelRate[channel] = static_cast<uint16_t>(
        channelRate > 65535U ? 65535U : channelRate);
    if (gSnapshot.channelRate[channel] > gSnapshot.channelPeak[channel]) {
      gSnapshot.channelPeak[channel] = gSnapshot.channelRate[channel];
    } else if (gSnapshot.channelPeak[channel] > 0 &&
               (gSnapshot.waterfallSequence & 0x0FU) == 0) {
      --gSnapshot.channelPeak[channel];
    }
  }
  buildWaterfallRow();
  updateStatusLedWifiActivity(gSnapshot.packetsPerSecond, gSnapshot.channel, gSnapshot.targetRssi);
  ++gSnapshot.stateVersion;
}

void serviceChannelHop() {
  if (!gSnapshot.running || !skull::radio::wifiPromiscuousRunning()) return;
  if (gSnapshot.tool == WifiToolId::PacketSniffer && !gSnapshot.automaticChannel) return;
  const uint32_t now = millis();
  const uint16_t dwellMs = gSnapshot.tool == WifiToolId::FlockDetector
      ? kFlockHopIntervalMs
      : (gSnapshot.tool == WifiToolId::PacketSniffer
            ? kPacketSnifferHopIntervalMs
            : (gSnapshot.tool == WifiToolId::ChannelAnalyzer
                  ? kChannelAnalyzerHopIntervalMs : kHopIntervalMs));
  if (now - gLastHopAt < dwellMs) return;
  gLastHopAt = now;
  uint8_t candidate = gSnapshot.channel;
  if (gSnapshot.tool == WifiToolId::FlockDetector) {
    static constexpr uint8_t flockChannels[] = {11, 6, 1};
    uint8_t index = 0;
    for (; index < 3; ++index) if (flockChannels[index] == gSnapshot.channel) break;
    candidate = flockChannels[(index + 1U) % 3U];
    if (skull::radio::wifiSetChannel(candidate)) gSnapshot.channel = candidate;
  } else {
    for (uint8_t attempt = 0; attempt < kLastChannel; ++attempt) {
      candidate = candidate >= kLastChannel ? kFirstChannel : static_cast<uint8_t>(candidate + 1U);
      if (skull::radio::wifiSetChannel(candidate)) {
        gSnapshot.channel = candidate;
        gChannelEnteredAt = now;
        break;
      }
    }
  }
}

void cleanupCaches() {
  const uint32_t now = millis();
  if (now - gLastCleanupAt < 1000U) return;
  gLastCleanupAt = now;
  for (ApRecord& ap : gAps) if (ap.used && now - ap.lastSeenMs > kExpireMs) ap = ApRecord{};
  for (StationRecord& station : gStations) {
    if (station.used && now - station.lastSeenMs > kExpireMs) station = StationRecord{};
  }
}

WifiListEntry* appendSnapshotEntry() {
  if (gSnapshot.entryCount >= kWifiMaxEntries) return nullptr;
  WifiListEntry& entry = gSnapshot.entries[gSnapshot.entryCount++];
  entry = WifiListEntry{};
  return &entry;
}

int findSnapshotPrimary(const char* primary) {
  for (uint8_t index = 0; index < gSnapshot.entryCount; ++index) {
    if (std::strncmp(gSnapshot.entries[index].primary, primary,
                     sizeof(gSnapshot.entries[index].primary)) == 0) return index;
  }
  return -1;
}

void mergeSecurity(WifiListEntry& entry, const char* security) {
  if (entry.security[0] == '\0') { std::snprintf(entry.security, sizeof(entry.security), "%s", security); return; }
  if (std::strcmp(entry.security, security) == 0) return;
  entry.securityMixed = true;
  const bool wpa2wpa3 = (std::strcmp(entry.security, "WPA2") == 0 && std::strcmp(security, "WPA3") == 0) ||
                        (std::strcmp(entry.security, "WPA3") == 0 && std::strcmp(security, "WPA2") == 0) ||
                        std::strcmp(entry.security, "WPA2/WPA3") == 0 || std::strcmp(security, "WPA2/WPA3") == 0;
  std::snprintf(entry.security, sizeof(entry.security), "%s", wpa2wpa3 ? "WPA2/WPA3" : "MIXED");
}

void addApToSnapshot(const ApRecord& ap, bool groupVisible) {
  char mac[18];
  formatMac(ap.bssid, mac, sizeof(mac));
  char hiddenLabel[33];
  std::snprintf(hiddenLabel, sizeof(hiddenLabel), "<HIDDEN %.8s>", mac);
  const char* primary = ap.hidden ? hiddenLabel : ap.ssid;
  int existing = -1;
  if (!ap.hidden && groupVisible) existing = findSnapshotPrimary(primary);
  WifiListEntry* entry = existing >= 0 ? &gSnapshot.entries[existing] : appendSnapshotEntry();
  if (entry == nullptr) return;
  const char* security = securityLabel(ap.securityBits);
  if (existing < 0) {
    std::snprintf(entry->primary, sizeof(entry->primary), "%s", primary);
    std::snprintf(entry->mac, sizeof(entry->mac), "%s", mac);
    std::snprintf(entry->vendor, sizeof(entry->vendor), "%.48s", ap.vendor);
    entry->rssi = static_cast<int8_t>(std::lround(ap.smoothedRssi));
    entry->smoothedRssi = entry->rssi;
    entry->firstSeenMs = ap.firstSeenMs;
    entry->hidden = ap.hidden;
  }
  ++entry->uniqueCount;
  entry->count += ap.observations;
  entry->channelMask |= ap.channelMask;
  entry->lastSeenMs = ap.lastSeenMs;
  entry->stale = millis() - ap.lastSeenMs > kStaleMs;
  entry->pmfCapable |= (ap.securityBits & SecurityPmfCapable) != 0;
  entry->pmfRequired |= (ap.securityBits & SecurityPmfRequired) != 0;
  entry->wpsPresent |= (ap.securityBits & SecurityWps) != 0;
  mergeSecurity(*entry, security);
  const int8_t smoothRssi = static_cast<int8_t>(std::lround(ap.smoothedRssi));
  if (smoothRssi > entry->rssi) {
    entry->rssi = smoothRssi;
    entry->smoothedRssi = smoothRssi;
    std::snprintf(entry->mac, sizeof(entry->mac), "%s", mac);
    std::snprintf(entry->vendor, sizeof(entry->vendor), "%.48s", ap.vendor);
  }
  entry->distanceDm = estimateDistanceDm(entry->smoothedRssi);
  updateEntryChannels(*entry, entry->security);
}

void sortSnapshotEntries(bool byCount = false) {
  (void)byCount;
  // Stable discovery ordering is intentional. Live RSSI/count values change in
  // place, but rows do not jump around and displace the highlighted identity.
  std::stable_sort(gSnapshot.entries, gSnapshot.entries + gSnapshot.entryCount,
                   [](const WifiListEntry& first, const WifiListEntry& second) {
    const uint32_t firstSeen = first.firstSeenMs == 0 ? UINT32_MAX : first.firstSeenMs;
    const uint32_t secondSeen = second.firstSeenMs == 0 ? UINT32_MAX : second.firstSeenMs;
    if (firstSeen != secondSeen) return firstSeen < secondSeen;
    const int primaryOrder = std::strcmp(first.primary, second.primary);
    if (primaryOrder != 0) return primaryOrder < 0;
    return std::strcmp(first.mac, second.mac) < 0;
  });
}

void buildApEntries(bool includeVisible, bool includeHidden, bool groupVisible) {
  for (const ApRecord& ap : gAps) {
    if (!ap.used || (ap.hidden ? !includeHidden : !includeVisible)) continue;
    addApToSnapshot(ap, groupVisible);
  }
  sortSnapshotEntries();
}

void buildVendorEntries() {
  for (const ApRecord& ap : gAps) {
    if (!ap.used) continue;
    int existing = findSnapshotPrimary(ap.vendor);
    WifiListEntry* entry = existing >= 0 ? &gSnapshot.entries[existing] : appendSnapshotEntry();
    if (entry == nullptr) continue;
    if (existing < 0) {
      std::snprintf(entry->primary, sizeof(entry->primary), "%.32s", ap.vendor);
      std::snprintf(entry->vendor, sizeof(entry->vendor), "%.48s", ap.vendor);
      formatMac(ap.bssid, entry->mac, sizeof(entry->mac));
      entry->rssi = static_cast<int8_t>(std::lround(ap.smoothedRssi));
      entry->smoothedRssi = entry->rssi;
      entry->firstSeenMs = ap.firstSeenMs;
      entry->lastSeenMs = ap.lastSeenMs;
    } else {
      if (ap.firstSeenMs < entry->firstSeenMs) entry->firstSeenMs = ap.firstSeenMs;
      if (ap.lastSeenMs > entry->lastSeenMs) entry->lastSeenMs = ap.lastSeenMs;
      const int8_t currentRssi = static_cast<int8_t>(std::lround(ap.smoothedRssi));
      if (currentRssi > entry->rssi) {
        entry->rssi = currentRssi;
        entry->smoothedRssi = currentRssi;
        formatMac(ap.bssid, entry->mac, sizeof(entry->mac));
      }
    }
    ++entry->count;
    entry->channelMask |= ap.channelMask;
    if (localMac(ap.bssid)) ++gSnapshot.localMacCount;
    updateEntryChannels(*entry, localMac(ap.bssid) ? "LOCAL" : "APS");
  }
  sortSnapshotEntries(true);
}

void buildStationEntries() {
  for (const StationRecord& station : gStations) {
    if (!station.used) continue;
    WifiListEntry* entry = appendSnapshotEntry();
    if (entry == nullptr) break;
    formatMac(station.mac, entry->primary, sizeof(entry->primary));
    formatMac(station.mac, entry->mac, sizeof(entry->mac));
    std::snprintf(entry->vendor, sizeof(entry->vendor), "%s", station.vendor);
    entry->rssi = static_cast<int8_t>(std::lround(station.smoothedRssi));
    entry->smoothedRssi = entry->rssi;
    entry->channelMask = channelBit(station.channel);
    entry->count = station.observations;
    entry->firstSeenMs = station.firstSeenMs;
    entry->lastSeenMs = station.lastSeenMs;
    entry->distanceDm = estimateDistanceDm(entry->rssi);
    char ap[18] = "UNKNOWN AP";
    if (station.apKnown) formatMac(station.ap, ap, sizeof(ap));
    std::snprintf(entry->secondary, sizeof(entry->secondary), "AP %.17s // CH %u", ap,
                  static_cast<unsigned>(station.channel));
    if (localMac(station.mac)) ++gSnapshot.localMacCount;
  }
  sortSnapshotEntries();
}

void buildRecentEventEntries() {
  for (uint8_t position = 0; position < kRecentEventCount; ++position) {
    const uint8_t index = static_cast<uint8_t>((gRecentEventHead + kRecentEventCount - 1U - position) % kRecentEventCount);
    const RecentEvent& recent = gRecentEvents[index];
    if (!recent.used) continue;
    WifiListEntry* entry = appendSnapshotEntry();
    if (entry == nullptr) break;
    std::snprintf(entry->primary, sizeof(entry->primary), "%s", eventName(recent.kind));
    formatMac(recent.source, entry->mac, sizeof(entry->mac));
    lookupVendor(recent.source, entry->vendor, sizeof(entry->vendor));
    entry->rssi = recent.rssi;
    entry->smoothedRssi = recent.rssi;
    entry->channelMask = channelBit(recent.channel);
    entry->lastSeenMs = recent.seenAtMs;
    entry->reasonCode = recent.reasonCode;
    const uint32_t age = (millis() - recent.seenAtMs) / 1000U;
    std::snprintf(entry->secondary, sizeof(entry->secondary), "%luS AGO // CH %u",
                  static_cast<unsigned long>(age), static_cast<unsigned>(recent.channel));
  }
}

void updateChannelApSummary() {
  const uint32_t now = millis();
  gSnapshot.apCount = 0;
  gSnapshot.stationCount = 0;
  for (uint8_t channel = 0; channel < kWifiChannelCount; ++channel) {
    gSnapshot.channelRssi[channel] = -127;
    gSnapshot.channelSsid[channel][0] = '\0';
    gSnapshot.channelApCount[channel] = 0;
  }
  for (const ApRecord& ap : gAps) {
    if (!ap.used || static_cast<uint32_t>(now - ap.lastSeenMs) > kStaleMs) continue;
    ++gSnapshot.apCount;
    if (ap.channel < 1 || ap.channel > kWifiChannelCount) continue;
    const uint8_t index = ap.channel - 1U;
    if (gSnapshot.channelApCount[index] < 255) ++gSnapshot.channelApCount[index];
    const int8_t rssi = static_cast<int8_t>(std::lround(ap.smoothedRssi));
    if (rssi > gSnapshot.channelRssi[index]) {
      gSnapshot.channelRssi[index] = rssi;
      std::snprintf(gSnapshot.channelSsid[index], sizeof(gSnapshot.channelSsid[index]), "%.12s",
                    ap.hidden ? "HIDDEN" : ap.ssid);
    }
  }
  for (const StationRecord& station : gStations) {
    if (station.used && static_cast<uint32_t>(now - station.lastSeenMs) <= kStaleMs) {
      ++gSnapshot.stationCount;
    }
  }
}

ApRecord* strongestAp() {
  ApRecord* strongest = nullptr;
  const uint32_t now = millis();
  for (ApRecord& ap : gAps) {
    if (!ap.used || now - ap.lastSeenMs > kStaleMs) continue;
    if (strongest == nullptr || ap.smoothedRssi > strongest->smoothedRssi) strongest = &ap;
  }
  return strongest;
}

void commitSignalTarget(ApRecord& ap, bool changed) {
  if (changed) {
    std::memcpy(gTargetBssid, ap.bssid, 6);
    gTargetValid = true;
    std::memset(gSnapshot.rateGraph, 0, sizeof(gSnapshot.rateGraph));
    gTargetChangedUntil = millis() + 1500U;
    triggerStatusLedEvent(StatusLedEvent::TargetChanged);
  }
  std::snprintf(gSnapshot.targetSsid, sizeof(gSnapshot.targetSsid), "%s", ap.hidden ? "<HIDDEN SSID>" : ap.ssid);
  formatMac(ap.bssid, gSnapshot.targetBssid, sizeof(gSnapshot.targetBssid));
  std::snprintf(gSnapshot.targetVendor, sizeof(gSnapshot.targetVendor), "%s", ap.vendor);
  std::snprintf(gSnapshot.targetSecurity, sizeof(gSnapshot.targetSecurity), "%s", securityLabel(ap.securityBits));
  gSnapshot.targetRssi = static_cast<int8_t>(std::lround(ap.smoothedRssi));
  gSnapshot.targetChannel = ap.channel;
  gSnapshot.targetChannelMask = ap.channelMask;
  gSnapshot.targetDistanceDm = estimateDistanceDm(gSnapshot.targetRssi);
  gSnapshot.targetLastSeenMs = ap.lastSeenMs;
  gSnapshot.targetChanged = static_cast<int32_t>(gTargetChangedUntil - millis()) > 0;
  std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "%s",
                gSnapshot.targetChanged ? "TARGET CHANGED" : "TRACKING STRONGEST");
}

void serviceSignalTarget() {
  if (gSnapshot.tool != WifiToolId::SignalMonitor) return;
  ApRecord* current = gTargetValid && findAp(gTargetBssid) >= 0 ? &gAps[findAp(gTargetBssid)] : nullptr;
  ApRecord* strongest = strongestAp();
  const uint32_t now = millis();
  if (current == nullptr || now - current->lastSeenMs > kStaleMs) {
    if (strongest != nullptr) commitSignalTarget(*strongest, true);
    else {
      gTargetValid = false;
      std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "SEARCHING // NO CURRENT AP");
    }
    gCandidateValid = false;
  } else {
    if (strongest != nullptr && !sameMac(strongest->bssid, current->bssid) &&
        strongest->smoothedRssi >= current->smoothedRssi + 6.0f) {
      if (!gCandidateValid || !sameMac(gCandidateBssid, strongest->bssid)) {
        std::memcpy(gCandidateBssid, strongest->bssid, 6);
        gCandidateValid = true;
        gTargetCandidateSince = now;
      } else if (now - gTargetCandidateSince >= 2000U) {
        commitSignalTarget(*strongest, true);
        current = strongest;
        gCandidateValid = false;
      }
    } else {
      gCandidateValid = false;
    }
    if (current != nullptr) commitSignalTarget(*current, false);
  }
  if (gTargetValid && now - gLastSignalSampleAt >= kGraphIntervalMs) {
    gLastSignalSampleAt = now;
    appendGraphSample(static_cast<uint16_t>((gSnapshot.targetRssi <= -100 ? 0 : gSnapshot.targetRssi + 100) * 10));
  }
}

void populateFocusedDetails() {
  if (!gSnapshot.focusActive) return;
  gSnapshot.bssidDetailCount = 0;
  gSnapshot.targetSsid[0] = '\0';
  gSnapshot.targetBssid[0] = '\0';
  gSnapshot.targetVendor[0] = '\0';
  gSnapshot.targetSecurity[0] = '\0';
  gSnapshot.targetRssi = -127;
  gSnapshot.targetChannelMask = 0;
  uint16_t combinedChannels = 0;
  uint8_t requestedMac[6] = {0};
  const bool macValid = parseMacString(gSnapshot.focusMac, requestedMac);
  for (const ApRecord& ap : gAps) {
    if (!ap.used) continue;
    const bool primaryMatch = gSnapshot.focusPrimary[0] != '\0' && !ap.hidden &&
        std::strncmp(ap.ssid, gSnapshot.focusPrimary, sizeof(ap.ssid)) == 0;
    const bool macMatch = macValid && sameMac(ap.bssid, requestedMac);
    if (!primaryMatch && !macMatch) continue;
    combinedChannels |= ap.channelMask;
    if (gSnapshot.bssidDetailCount < kWifiMaxBssidDetails) {
      WifiBssidDetail& detail = gSnapshot.bssidDetails[gSnapshot.bssidDetailCount++];
      formatMac(ap.bssid, detail.bssid, sizeof(detail.bssid));
      std::snprintf(detail.vendor, sizeof(detail.vendor), "%s", ap.vendor);
      std::snprintf(detail.security, sizeof(detail.security), "%s", securityLabel(ap.securityBits));
      detail.rssi = static_cast<int8_t>(std::lround(ap.smoothedRssi));
      detail.channel = ap.channel;
      detail.distanceDm = estimateDistanceDm(detail.rssi);
      detail.pmfCapable = (ap.securityBits & SecurityPmfCapable) != 0;
      detail.pmfRequired = (ap.securityBits & SecurityPmfRequired) != 0;
      detail.wpsPresent = (ap.securityBits & SecurityWps) != 0;
    }
    if (gSnapshot.targetSsid[0] == '\0' || ap.smoothedRssi > gSnapshot.targetRssi) {
      std::snprintf(gSnapshot.targetSsid, sizeof(gSnapshot.targetSsid), "%s", ap.hidden ? "<HIDDEN SSID>" : ap.ssid);
      formatMac(ap.bssid, gSnapshot.targetBssid, sizeof(gSnapshot.targetBssid));
      std::snprintf(gSnapshot.targetVendor, sizeof(gSnapshot.targetVendor), "%s", ap.vendor);
      std::snprintf(gSnapshot.targetSecurity, sizeof(gSnapshot.targetSecurity), "%s", securityLabel(ap.securityBits));
      gSnapshot.targetRssi = static_cast<int8_t>(std::lround(ap.smoothedRssi));
      gSnapshot.targetChannel = ap.channel;
      gSnapshot.targetChannelMask = ap.channelMask;
      gSnapshot.targetDistanceDm = estimateDistanceDm(gSnapshot.targetRssi);
      gSnapshot.targetLastSeenMs = ap.lastSeenMs;
    }
  }
  gSnapshot.targetChannelMask = combinedChannels;
}

void rebuildSnapshotEntries() {
  gSnapshot.entryCount = 0;
  gSnapshot.localMacCount = 0;
  for (WifiListEntry& entry : gSnapshot.entries) entry = WifiListEntry{};
  updateChannelApSummary();
  switch (gSnapshot.tool) {
    case WifiToolId::ChannelAnalyzer: buildApEntries(true, true, false); break;
    case WifiToolId::ScanAps: buildApEntries(true, false, true); break;
    case WifiToolId::HiddenSsidSniff: buildApEntries(false, true, false); break;
    case WifiToolId::SecuritySniff: buildApEntries(true, true, true); break;
    case WifiToolId::VendorSummary: buildVendorEntries(); break;
    case WifiToolId::ScanStations: buildStationEntries(); break;
    case WifiToolId::ScanAll:
      if (gSnapshot.viewIndex == 1) buildApEntries(true, true, true);
      else if (gSnapshot.viewIndex == 2) buildStationEntries();
      else if (gSnapshot.viewIndex == 3) buildRecentEventEntries();
      break;
    case WifiToolId::ProbeRequestSniff:
    case WifiToolId::BeaconSniff:
    case WifiToolId::DeauthSniff:
    case WifiToolId::EapolPmkidScan:
    case WifiToolId::RawSniff:
    case WifiToolId::FlockDetector:
      gSnapshot.entryCount = gToolEntryCount;
      std::memcpy(gSnapshot.entries, gToolEntries, sizeof(gToolEntries));
      break;
    default: break;
  }
  if (gSnapshot.focusActive) populateFocusedDetails();
}

bool startTool(WifiToolId tool) {
  setStatusLedProfile(ledProfileForTool(tool));
  stopRadio();
  resetSnapshot(tool);
  gActiveTool = tool;
  setStatusLedContext(StatusLedContext::SnifferStarting);
  const bool started = beginPromiscuous(tool == WifiToolId::FlockDetector ? 11 : 1);
  if (started && tool == WifiToolId::PacketSniffer) {
    beginPcapCapture();
  }
  if (!started) {
    gSnapshot.running = false;
    gSnapshot.radioReady = false;
    gSnapshot.finished = true;
    std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "START FAILED");
    triggerStatusLedEvent(StatusLedEvent::Error);
    ++gSnapshot.stateVersion;
  }
  return started;
}

void focusEntry(const WifiSnapshot& request) {
  std::snprintf(gSnapshot.focusPrimary, sizeof(gSnapshot.focusPrimary), "%s", request.focusPrimary);
  std::snprintf(gSnapshot.focusMac, sizeof(gSnapshot.focusMac), "%s", request.focusMac);
  gSnapshot.focusActive = true;
  gSnapshot.targetSsid[0] = '\0';
  gSnapshot.targetRssi = -127;
  populateFocusedDetails();
  ++gSnapshot.stateVersion;
}

}  // namespace

void formatWifiChannels(uint16_t channelMask, char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0) return;
  std::snprintf(output, outputSize, "CH ");
  bool first = true;
  for (uint8_t channel = 1; channel <= kWifiChannelCount; ++channel) {
    if ((channelMask & channelBit(channel)) == 0) continue;
    char number[5];
    std::snprintf(number, sizeof(number), "%s%u", first ? "" : ",", channel);
    if (std::strlen(output) + std::strlen(number) + 1U >= outputSize) break;
    std::strcat(output, number);
    first = false;
  }
  if (first) std::snprintf(output, outputSize, "CH --");
}

const char* wifiVendorForMacString(const char* macText) {
  static char result[kWifiVendorNameLength];
  lookupVendorString(macText, result, sizeof(result));
  return result;
}

const char* wifiToolName(WifiToolId tool) {
  const uint8_t index = static_cast<uint8_t>(tool);
  return index < static_cast<uint8_t>(WifiToolId::Count) ? kToolNames[index] : "WIFI TOOL";
}

void beginWifiTools() {
  gSnapshot = WifiSnapshot{};
  std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "IDLE");
  std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail), "RX ONLY // AUTHORIZED USE");
  Serial.println("[WIFI] Passive engine ready: live graphs, named caches, and bounded Packet Sniffer PCAP");
}

void shutdownWifiRadioForBluetooth() {
  stopRadio();
  Serial.println("[RADIO] WiFi fully released for BLE");
}

bool wifiRadioActive() { return skull::radio::wifiPromiscuousRunning() || skull::radio::wifiStackStarted(); }

bool wifiFlockHybridActive() {
  return skull::radio::wifiPromiscuousRunning() && gSnapshot.tool == WifiToolId::FlockDetector;
}

void wifiSetFlockBleActive(bool active) {
  gFlockBleActive = active;
  if (gSnapshot.tool == WifiToolId::FlockDetector) {
    std::snprintf(gSnapshot.detail, sizeof(gSnapshot.detail), "%s",
                  active ? "WIFI + BLE COEX // PASSIVE"
                         : "WIFI ACTIVE // BLE DEGRADED");
    ++gSnapshot.stateVersion;
  }
}

void wifiSubmitFlockBleObservation(const char* name, const char* address,
                                   const char* vendor, int8_t rssi,
                                   uint16_t observations, uint32_t lastSeenMs) {
  if (!wifiFlockHybridActive() || !gFlockBleActive || address == nullptr ||
      address[0] == '\0') return;

  const char* primary = (name != nullptr && name[0] != '\0') ? name : "FLOCK BLE";
  int existing = -1;
  for (uint8_t index = 0; index < gToolEntryCount; ++index) {
    if (std::strncmp(gToolEntries[index].mac, address,
                     sizeof(gToolEntries[index].mac)) == 0) {
      existing = index;
      break;
    }
  }
  WifiListEntry* entry = existing >= 0 ? &gToolEntries[existing] : appendToolEntry();
  if (entry == nullptr) return;
  if (existing < 0) {
    std::snprintf(entry->primary, sizeof(entry->primary), "%.32s", primary);
    std::snprintf(entry->mac, sizeof(entry->mac), "%s", address);
    std::snprintf(entry->vendor, sizeof(entry->vendor), "%s",
                  vendor != nullptr && vendor[0] != '\0'
                      ? vendor : "FLOCK SAFETY / BLE");
    entry->firstSeenMs = lastSeenMs;
    entry->uniqueCount = 1;
    entry->rssi = rssi;
    entry->smoothedRssi = rssi;
    triggerStatusLedEvent(StatusLedEvent::NewAccessPoint);
  }
  entry->rssi = rssi;
  entry->smoothedRssi = static_cast<int8_t>(
      (static_cast<int16_t>(entry->smoothedRssi) * 3 + rssi) / 4);
  entry->distanceDm = estimateDistanceDm(entry->smoothedRssi);
  entry->count = observations;
  entry->lastSeenMs = lastSeenMs;
  std::snprintf(entry->secondary, sizeof(entry->secondary),
                "BLE ADVERTISEMENT // %d DBM", static_cast<int>(entry->smoothedRssi));
}

void resetPacketSnifferField() {
  std::memset(gChannelIntensity, 0, sizeof(gChannelIntensity));
  std::memset(gSnapshot.waterfallRow, 0, sizeof(gSnapshot.waterfallRow));
  portENTER_CRITICAL(&gWifiMux);
  for (uint8_t index = 0; index < kWifiChannelCount; ++index) {
    gPreviousChannelCounters[index] = gChannelCounters[index];
    gSnapshot.channelRate[index] = 0;
  }
  portEXIT_CRITICAL(&gWifiMux);
}

void serviceWifiTools() {
  if (!gSnapshot.running || !skull::radio::wifiPromiscuousRunning()) return;
  const uint32_t startedAt = micros();
  serviceEvents();
  if (gSnapshot.tool == WifiToolId::PacketSniffer) drainPcapQueue(12);
  cleanupCaches();
  // Commit the current channel's newest counters and waterfall intensity
  // before moving the receiver. This prevents the final part of a dwell from
  // being attributed to the next visit when the sweep wraps around.
  serviceGraph();
  serviceChannelHop();
  serviceSignalTarget();
  const uint32_t now = millis();
  if (now - gLastSnapshotAt >= kSnapshotRefreshMs) {
    gLastSnapshotAt = now;
    copyCountersToSnapshot();
    rebuildSnapshotEntries();
    gSnapshot.freeHeap = ESP.getFreeHeap();
    gSnapshot.freePsram = ESP.getFreePsram();
    gSnapshot.serviceLoopMicros = micros() - startedAt;
    ++gSnapshot.stateVersion;
  }
}

bool handleWifiCommand(WifiCommand command, WifiToolId tool, WifiSnapshot& snapshot) {
  bool ok = true;
  switch (command) {
    case WifiCommand::Start: ok = startTool(tool); break;
    case WifiCommand::Stop:
      stopRadio();
      if (gPcapStopFailed) {
        ok = false;
        std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "PCAP WRITE FAILED");
      } else {
        std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "STOPPED");
      }
      gSnapshot.finished = true;
      ++gSnapshot.stateVersion;
      break;
    case WifiCommand::Rescan:
    case WifiCommand::Reset:
      ok = startTool(tool);
      break;
    case WifiCommand::FocusEntry: focusEntry(snapshot); break;
    case WifiCommand::ClearFocus:
      gSnapshot.focusActive = false;
      gSnapshot.focusPrimary[0] = '\0';
      gSnapshot.focusMac[0] = '\0';
      gSnapshot.bssidDetailCount = 0;
      ++gSnapshot.stateVersion;
      break;
    case WifiCommand::NextView:
      if (gSnapshot.viewCount > 1) {
        gSnapshot.viewIndex = static_cast<uint8_t>((gSnapshot.viewIndex + 1U) % gSnapshot.viewCount);
        rebuildSnapshotEntries();
        ++gSnapshot.stateVersion;
      }
      break;
    case WifiCommand::PreviousView:
      if (gSnapshot.viewCount > 1) {
        gSnapshot.viewIndex = gSnapshot.viewIndex == 0
            ? static_cast<uint8_t>(gSnapshot.viewCount - 1U)
            : static_cast<uint8_t>(gSnapshot.viewIndex - 1U);
        rebuildSnapshotEntries();
        ++gSnapshot.stateVersion;
      }
      break;
    case WifiCommand::NextChannel:
    case WifiCommand::PreviousChannel:
      if (gSnapshot.tool == WifiToolId::PacketSniffer && gSnapshot.running) {
        // Direct channel movement is a manual-mode action. This prevents the
        // automatic hopper from immediately moving away from the channel the
        // user selected.
        gSnapshot.automaticChannel = false;
        uint8_t channel = gSnapshot.channel;
        if (command == WifiCommand::NextChannel) {
          channel = channel >= kLastChannel ? kFirstChannel : static_cast<uint8_t>(channel + 1U);
        } else {
          channel = channel <= kFirstChannel ? kLastChannel : static_cast<uint8_t>(channel - 1U);
        }
        bool channelChanged = skull::radio::wifiSetChannel(channel);
        if (!channelChanged) {
          // A channel change can briefly collide with a callback/PCAP service
          // pass. Retry once without restarting or relinquishing the radio.
          delay(2);
          channelChanged = skull::radio::wifiSetChannel(channel);
        }
        if (channelChanged) {
          gSnapshot.channel = channel;
          gLastHopAt = millis();
          gChannelEnteredAt = gLastHopAt;
          resetPacketSnifferField();
          std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "LISTENING // MANUAL CH");
          triggerStatusLedEvent(StatusLedEvent::Action);
          ++gSnapshot.stateVersion;
        } else {
          Serial.printf("[WIFI] Manual channel change failed // requested CH %u\n",
                        static_cast<unsigned>(channel));
        }
      }
      break;
    case WifiCommand::ToggleChannelMode:
      if (gSnapshot.tool == WifiToolId::PacketSniffer && gSnapshot.running) {
        gSnapshot.automaticChannel = !gSnapshot.automaticChannel;
        gLastHopAt = millis();
        gChannelEnteredAt = gLastHopAt;
        resetPacketSnifferField();
        std::snprintf(gSnapshot.status, sizeof(gSnapshot.status), "%s",
                      gSnapshot.automaticChannel
                          ? "LISTENING // AUTO SWEEP"
                          : "LISTENING // MANUAL CH");
        triggerStatusLedEvent(StatusLedEvent::Action);
        ++gSnapshot.stateVersion;
      }
      break;
    case WifiCommand::Snapshot: break;
  }
  serviceWifiTools();
  snapshot = gSnapshot;
  return ok;
}

}  // namespace skull
