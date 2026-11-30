#include "VendorDatabase.h"
#include "WifiTools.h"

#include <LittleFS.h>
#include <SD.h>
#include <esp_heap_caps.h>
#include <cstdio>
#include <cstring>

namespace skull {
namespace {

extern const uint8_t kEmbeddedIeeeOuiStart[] asm("_binary_sdcard_system_ieee_oui_bin_start");
extern const uint8_t kEmbeddedIeeeOuiEnd[] asm("_binary_sdcard_system_ieee_oui_bin_end");

constexpr char kMagic[8] = {'S', 'B', 'O', 'U', 'I', '0', '1', '\0'};
constexpr uint16_t kVersion = 1;
constexpr uint8_t kPrivateFlag = 0x01;
constexpr size_t kMaxDatabaseBytes = 6U * 1024U * 1024U;
constexpr uint8_t kCacheSize = 16;

#pragma pack(push, 1)
struct DatabaseHeader {
  char magic[8];
  uint16_t version;
  uint16_t headerSize;
  uint32_t generationDate;
  uint32_t totalRecords;
  uint32_t count36;
  uint32_t count28;
  uint32_t count24;
  uint32_t offset36;
  uint32_t offset28;
  uint32_t offset24;
  uint32_t stringsOffset;
  uint32_t fileSize;
  uint32_t payloadCrc32;
  uint32_t flags;
  uint32_t reserved;
};

struct DatabaseRecord {
  uint64_t prefix;
  uint32_t nameOffset;
  uint8_t prefixBits;
  uint8_t flags;
  uint16_t reserved;
};
#pragma pack(pop)

static_assert(sizeof(DatabaseHeader) == 64, "OUI database header size changed");
static_assert(sizeof(DatabaseRecord) == 16, "OUI database record size changed");

struct CompiledOui {
  uint32_t prefix;
  const char* vendor;
};

constexpr CompiledOui kCompiledFallback[] = {
    {0x00000C, "CISCO"}, {0x000B86, "ARUBA"}, {0x000C29, "VMWARE"},
    {0x00155D, "MICROSOFT"}, {0x001CB3, "APPLE"}, {0x0025DF, "AXON ENTERPRISE"},
    {0x005056, "VMWARE"},
    {0x080027, "VIRTUALBOX"}, {0x0C47C9, "AMAZON"}, {0x204E7F, "NETGEAR"},
    {0x20DFB9, "GOOGLE"}, {0x240AC4, "ESPRESSIF"}, {0x24A43C, "UBIQUITI"},
    {0x30AEA4, "ESPRESSIF"}, {0x50C7BF, "TP-LINK"}, {0x687251, "UBIQUITI"},
    {0x74DA88, "TP-LINK"}, {0x7CDFA1, "ESPRESSIF"}, {0x98DAC4, "TP-LINK"},
    {0xA4CF12, "ESPRESSIF"}, {0xB827EB, "RASPBERRY PI"}, {0xC44F33, "ESPRESSIF"},
    {0xD8BC38, "ESPRESSIF"}, {0xDCA632, "RASPBERRY PI"}, {0xECFABC, "ESPRESSIF"},
};

struct CacheEntry {
  uint64_t mac = 0;
  uint32_t usedAt = 0;
  char vendor[kWifiVendorNameLength] = {0};
};

uint8_t* gDatabase = nullptr;
size_t gDatabaseSize = 0;
DatabaseHeader gHeader{};
VendorDatabaseStatus gStatus{};
CacheEntry gCache[kCacheSize]{};

uint32_t crc32(const uint8_t* data, size_t length) {
  uint32_t crc = 0xFFFFFFFFU;
  for (size_t index = 0; index < length; ++index) {
    crc ^= data[index];
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1U) ^ (0xEDB88320U & (0U - (crc & 1U)));
    }
  }
  return crc ^ 0xFFFFFFFFU;
}

uint64_t macValue(const uint8_t mac[6]) {
  uint64_t value = 0;
  for (uint8_t index = 0; index < 6; ++index) value = (value << 8U) | mac[index];
  return value;
}

void copyVendorName(const char* source, char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0) return;
  if (source == nullptr) source = "UNKNOWN";
  // Normalize historical/current Axon naming so WiFi and BLE summaries use
  // one consistent public-safety vendor identity. IEEE may still contain
  // older TASER naming for some assignments.
  if (std::strstr(source, "TASER International") != nullptr ||
      std::strstr(source, "TASER INTERNATIONAL") != nullptr ||
      std::strstr(source, "Axon Enterprise") != nullptr ||
      std::strstr(source, "AXON ENTERPRISE") != nullptr) {
    source = "AXON ENTERPRISE / TASER";
  }
  const size_t length = std::strlen(source);
  if (length < outputSize) {
    std::memcpy(output, source, length + 1U);
    return;
  }
  if (outputSize <= 4) {
    const size_t copyLength = std::min(length, outputSize - 1U);
    std::memcpy(output, source, copyLength);
    output[copyLength] = '\0';
    return;
  }
  std::memcpy(output, source, outputSize - 4U);
  output[outputSize - 4U] = '.';
  output[outputSize - 3U] = '.';
  output[outputSize - 2U] = '.';
  output[outputSize - 1U] = '\0';
}

bool readRecord(uint32_t offset, uint32_t index, DatabaseRecord& record) {
  const uint64_t position = static_cast<uint64_t>(offset) +
                            static_cast<uint64_t>(index) * sizeof(DatabaseRecord);
  if (position + sizeof(DatabaseRecord) > gDatabaseSize) return false;
  std::memcpy(&record, gDatabase + position, sizeof(record));
  return true;
}

const DatabaseRecord* findRecord(uint8_t bits, uint64_t prefix) {
  uint32_t offset = 0;
  uint32_t count = 0;
  if (bits == 36) { offset = gHeader.offset36; count = gHeader.count36; }
  else if (bits == 28) { offset = gHeader.offset28; count = gHeader.count28; }
  else if (bits == 24) { offset = gHeader.offset24; count = gHeader.count24; }
  else return nullptr;

  static DatabaseRecord result;
  uint32_t low = 0;
  uint32_t high = count;
  while (low < high) {
    const uint32_t middle = low + (high - low) / 2U;
    DatabaseRecord candidate{};
    if (!readRecord(offset, middle, candidate)) return nullptr;
    if (candidate.prefix < prefix) low = middle + 1U;
    else high = middle;
  }
  if (low >= count || !readRecord(offset, low, result) || result.prefix != prefix) return nullptr;
  return &result;
}

const char* recordName(const DatabaseRecord& record) {
  const uint64_t position = static_cast<uint64_t>(gHeader.stringsOffset) + record.nameOffset;
  if (position >= gDatabaseSize) return nullptr;
  const char* name = reinterpret_cast<const char*>(gDatabase + position);
  if (std::memchr(name, '\0', gDatabaseSize - static_cast<size_t>(position)) == nullptr) return nullptr;
  return name;
}

void clearCache() {
  for (CacheEntry& entry : gCache) entry = CacheEntry{};
}

void releaseDatabase() {
  if (gDatabase != nullptr) free(gDatabase);
  gDatabase = nullptr;
  gDatabaseSize = 0;
  gHeader = DatabaseHeader{};
  clearCache();
}

bool loadDatabase(fs::FS& filesystem, const char* path, VendorDatabaseSource source,
                  const char* label) {
  if (!filesystem.exists(path)) return false;
  File file = filesystem.open(path, FILE_READ);
  if (!file || file.isDirectory()) {
    if (file) file.close();
    return false;
  }
  const size_t size = file.size();
  if (size < sizeof(DatabaseHeader) || size > kMaxDatabaseBytes) {
    file.close();
    return false;
  }
  uint8_t* bytes = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (bytes == nullptr) bytes = static_cast<uint8_t*>(malloc(size));
  if (bytes == nullptr) {
    file.close();
    Serial.printf("[OUI] Allocation failed for %u-byte database\n", static_cast<unsigned>(size));
    return false;
  }
  const size_t read = file.read(bytes, size);
  file.close();
  if (read != size) { free(bytes); return false; }

  DatabaseHeader header{};
  std::memcpy(&header, bytes, sizeof(header));
  const uint32_t calculated = crc32(bytes + sizeof(DatabaseHeader), size - sizeof(DatabaseHeader));
  const bool headerValid = std::memcmp(header.magic, kMagic, sizeof(kMagic)) == 0 &&
      header.version == kVersion && header.headerSize == sizeof(DatabaseHeader) &&
      header.fileSize == size && header.totalRecords == header.count36 + header.count28 + header.count24 &&
      header.stringsOffset <= size &&
      header.offset36 == sizeof(DatabaseHeader) &&
      header.offset28 == header.offset36 + header.count36 * sizeof(DatabaseRecord) &&
      header.offset24 == header.offset28 + header.count28 * sizeof(DatabaseRecord) &&
      header.stringsOffset == header.offset24 + header.count24 * sizeof(DatabaseRecord);
  if (!headerValid || calculated != header.payloadCrc32) {
    Serial.printf("[OUI] Rejected %s database: header=%s crc=%s\n", label,
                  headerValid ? "OK" : "INVALID",
                  calculated == header.payloadCrc32 ? "OK" : "INVALID");
    free(bytes);
    return false;
  }

  releaseDatabase();
  gDatabase = bytes;
  gDatabaseSize = size;
  gHeader = header;
  gStatus.source = source;
  gStatus.crcValid = true;
  gStatus.recordCount = header.totalRecords;
  gStatus.generationDate = header.generationDate;
  gStatus.payloadCrc32 = header.payloadCrc32;
  std::snprintf(gStatus.sourceLabel, sizeof(gStatus.sourceLabel), "%s", label);
  Serial.printf("[OUI] %s loaded: records=%lu date=%08lu CRC=%08lX bytes=%u\n",
                label, static_cast<unsigned long>(header.totalRecords),
                static_cast<unsigned long>(header.generationDate),
                static_cast<unsigned long>(header.payloadCrc32), static_cast<unsigned>(size));
  return true;
}

bool loadEmbeddedDatabase() {
  const size_t size = static_cast<size_t>(kEmbeddedIeeeOuiEnd - kEmbeddedIeeeOuiStart);
  if (size < sizeof(DatabaseHeader) || size > kMaxDatabaseBytes) return false;
  uint8_t* bytes = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (bytes == nullptr) bytes = static_cast<uint8_t*>(malloc(size));
  if (bytes == nullptr) return false;
  std::memcpy(bytes, kEmbeddedIeeeOuiStart, size);
  DatabaseHeader header{};
  std::memcpy(&header, bytes, sizeof(header));
  const uint32_t calculated = crc32(bytes + sizeof(DatabaseHeader), size - sizeof(DatabaseHeader));
  const bool headerValid = std::memcmp(header.magic, kMagic, sizeof(kMagic)) == 0 &&
      header.version == kVersion && header.headerSize == sizeof(DatabaseHeader) &&
      header.fileSize == size && header.totalRecords == header.count36 + header.count28 + header.count24 &&
      header.stringsOffset <= size && header.offset36 == sizeof(DatabaseHeader) &&
      header.offset28 == header.offset36 + header.count36 * sizeof(DatabaseRecord) &&
      header.offset24 == header.offset28 + header.count28 * sizeof(DatabaseRecord) &&
      header.stringsOffset == header.offset24 + header.count24 * sizeof(DatabaseRecord);
  if (!headerValid || calculated != header.payloadCrc32) {
    free(bytes);
    Serial.println("[OUI] Embedded full IEEE database rejected: header/CRC invalid");
    return false;
  }
  releaseDatabase();
  gDatabase = bytes;
  gDatabaseSize = size;
  gHeader = header;
  gStatus.source = VendorDatabaseSource::EmbeddedFullIeee;
  gStatus.crcValid = true;
  gStatus.recordCount = header.totalRecords;
  gStatus.generationDate = header.generationDate;
  gStatus.payloadCrc32 = header.payloadCrc32;
  std::snprintf(gStatus.sourceLabel, sizeof(gStatus.sourceLabel), "EMBEDDED IEEE");
  Serial.printf("[OUI] EMBEDDED IEEE loaded: records=%lu date=%08lu CRC=%08lX bytes=%u\n",
                static_cast<unsigned long>(header.totalRecords),
                static_cast<unsigned long>(header.generationDate),
                static_cast<unsigned long>(header.payloadCrc32), static_cast<unsigned>(size));
  return true;
}

void compiledLookup(const uint8_t mac[6], char* output, size_t outputSize) {
  const uint32_t prefix = (static_cast<uint32_t>(mac[0]) << 16U) |
                          (static_cast<uint32_t>(mac[1]) << 8U) | mac[2];
  for (const CompiledOui& entry : kCompiledFallback) {
    if (entry.prefix == prefix) { copyVendorName(entry.vendor, output, outputSize); return; }
  }
  copyVendorName("UNKNOWN", output, outputSize);
}

}  // namespace

void beginVendorDatabase(bool sdMounted, bool littleFsMounted) {
  refreshVendorDatabase(sdMounted, littleFsMounted);
}

void refreshVendorDatabase(bool sdMounted, bool littleFsMounted) {
  releaseDatabase();
  gStatus = VendorDatabaseStatus{};
  if (sdMounted && loadDatabase(SD, "/system/ieee_oui.bin", VendorDatabaseSource::FullIeee, "FULL IEEE")) return;
  if (loadEmbeddedDatabase()) return;
  if (littleFsMounted && loadDatabase(LittleFS, "/vendor/ieee_oui.bin",
                                      VendorDatabaseSource::LittleFsFallback, "FALLBACK")) return;
  gStatus.source = VendorDatabaseSource::CompiledFallback;
  gStatus.crcValid = true;
  gStatus.recordCount = sizeof(kCompiledFallback) / sizeof(kCompiledFallback[0]);
  std::snprintf(gStatus.sourceLabel, sizeof(gStatus.sourceLabel), "FALLBACK");
  Serial.printf("[OUI] Compiled fallback active: records=%lu\n",
                static_cast<unsigned long>(gStatus.recordCount));
}

void endVendorDatabase() {
  releaseDatabase();
  gStatus = VendorDatabaseStatus{};
}

void lookupVendor(const uint8_t mac[6], char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0) return;
  if (mac == nullptr) { copyVendorName("UNKNOWN", output, outputSize); return; }
  if ((mac[0] & 0x01U) != 0) { copyVendorName("GROUP / MULTICAST", output, outputSize); return; }
  if ((mac[0] & 0x02U) != 0) { copyVendorName("RANDOMIZED / LOCAL", output, outputSize); return; }

  const uint64_t value = macValue(mac);
  for (CacheEntry& entry : gCache) {
    if (entry.usedAt != 0 && entry.mac == value) {
      entry.usedAt = millis() | 1U;
      copyVendorName(entry.vendor, output, outputSize);
      return;
    }
  }

  char resolved[kWifiVendorNameLength] = "UNKNOWN";
  if (gDatabase != nullptr) {
    const uint8_t bitsOrder[] = {36, 28, 24};
    for (uint8_t bits : bitsOrder) {
      const uint64_t prefix = value >> (48U - bits);
      const DatabaseRecord* record = findRecord(bits, prefix);
      if (record == nullptr) continue;
      if ((record->flags & kPrivateFlag) != 0) copyVendorName("PRIVATE ASSIGNMENT", resolved, sizeof(resolved));
      else copyVendorName(recordName(*record), resolved, sizeof(resolved));
      break;
    }
  }
  if (std::strcmp(resolved, "UNKNOWN") == 0) compiledLookup(mac, resolved, sizeof(resolved));

  CacheEntry* oldest = &gCache[0];
  for (CacheEntry& entry : gCache) {
    if (entry.usedAt == 0) { oldest = &entry; break; }
    if (entry.usedAt < oldest->usedAt) oldest = &entry;
  }
  oldest->mac = value;
  oldest->usedAt = millis() | 1U;
  copyVendorName(resolved, oldest->vendor, sizeof(oldest->vendor));
  copyVendorName(resolved, output, outputSize);
}

void lookupVendorString(const char* text, char* output, size_t outputSize) {
  uint8_t mac[6] = {0};
  unsigned values[6] = {0};
  if (text == nullptr || std::sscanf(text, "%x:%x:%x:%x:%x:%x", &values[0], &values[1],
                                    &values[2], &values[3], &values[4], &values[5]) != 6) {
    copyVendorName("UNKNOWN", output, outputSize);
    return;
  }
  for (uint8_t index = 0; index < 6; ++index) mac[index] = static_cast<uint8_t>(values[index]);
  lookupVendor(mac, output, outputSize);
}

VendorDatabaseStatus vendorDatabaseStatus() {
  return gStatus;
}

}  // namespace skull
