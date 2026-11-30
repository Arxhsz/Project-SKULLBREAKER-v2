#include "BluetoothCompanyDatabase.h"

#include <LittleFS.h>
#include <SD.h>
#include <esp_heap_caps.h>
#include <cstdio>
#include <cstring>

namespace skull {
namespace {

extern const uint8_t kEmbeddedBluetoothCompaniesStart[] asm("_binary_sdcard_system_bluetooth_companies_bin_start");
extern const uint8_t kEmbeddedBluetoothCompaniesEnd[] asm("_binary_sdcard_system_bluetooth_companies_bin_end");

constexpr char kMagic[8] = {'S', 'B', 'B', 'L', 'E', '0', '1', '\0'};
constexpr uint16_t kVersion = 1;
constexpr size_t kMaximumBytes = 768U * 1024U;

#pragma pack(push, 1)
struct DatabaseHeader {
  char magic[8];
  uint16_t version;
  uint16_t headerSize;
  uint32_t generationDate;
  uint32_t recordCount;
  uint32_t recordsOffset;
  uint32_t stringsOffset;
  uint32_t fileSize;
  uint32_t payloadCrc32;
};

struct DatabaseRecord {
  uint16_t companyId;
  uint16_t reserved;
  uint32_t nameOffset;
};
#pragma pack(pop)

static_assert(sizeof(DatabaseHeader) == 36, "Bluetooth company header size changed");
static_assert(sizeof(DatabaseRecord) == 8, "Bluetooth company record size changed");

struct CompiledCompany {
  uint16_t id;
  const char* name;
};

constexpr CompiledCompany kCompiledCompanies[] = {
    {0x0006, "Microsoft"}, {0x000D, "Texas Instruments"},
    {0x0030, "STMicroelectronics"}, {0x004C, "Apple"},
    {0x0059, "Nordic Semiconductor"}, {0x0075, "Samsung"},
    {0x0087, "Garmin"}, {0x00AD, "Fitbit"}, {0x00E0, "Google"},
    {0x00F8, "Bose"}, {0x012D, "Sony"}, {0x013D, "Tile"},
    {0x0157, "Xiaomi"}, {0x01AB, "Meta Platforms"},
    {0x09C8, "Xuntong Technology"}, {0xFFFF, "RESERVED"},
};

uint8_t* gDatabase = nullptr;
size_t gDatabaseSize = 0;
DatabaseHeader gHeader{};
BluetoothCompanyDatabaseStatus gStatus{};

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

void copyName(const char* source, char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0) return;
  if (source == nullptr || source[0] == '\0') source = "UNKNOWN";
  const size_t length = std::strlen(source);
  if (length < outputSize) {
    std::memcpy(output, source, length + 1U);
  } else if (outputSize > 4) {
    std::memcpy(output, source, outputSize - 4U);
    output[outputSize - 4U] = '.';
    output[outputSize - 3U] = '.';
    output[outputSize - 2U] = '.';
    output[outputSize - 1U] = '\0';
  } else {
    const size_t copyLength = outputSize - 1U;
    std::memcpy(output, source, copyLength);
    output[copyLength] = '\0';
  }
}

void releaseDatabase() {
  if (gDatabase != nullptr) free(gDatabase);
  gDatabase = nullptr;
  gDatabaseSize = 0;
  gHeader = DatabaseHeader{};
}

bool loadDatabase(fs::FS& filesystem, const char* path, const char* label) {
  if (!filesystem.exists(path)) return false;
  File file = filesystem.open(path, FILE_READ);
  if (!file || file.isDirectory()) {
    if (file) file.close();
    return false;
  }
  const size_t size = file.size();
  if (size < sizeof(DatabaseHeader) || size > kMaximumBytes) {
    file.close();
    return false;
  }
  uint8_t* bytes = static_cast<uint8_t*>(heap_caps_malloc(
      size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (bytes == nullptr) bytes = static_cast<uint8_t*>(malloc(size));
  if (bytes == nullptr) {
    file.close();
    return false;
  }
  const size_t read = file.read(bytes, size);
  file.close();
  if (read != size) {
    free(bytes);
    return false;
  }

  DatabaseHeader header{};
  std::memcpy(&header, bytes, sizeof(header));
  const uint32_t calculated = crc32(bytes + sizeof(DatabaseHeader),
                                    size - sizeof(DatabaseHeader));
  const bool valid = std::memcmp(header.magic, kMagic, sizeof(kMagic)) == 0 &&
      header.version == kVersion && header.headerSize == sizeof(DatabaseHeader) &&
      header.recordsOffset == sizeof(DatabaseHeader) &&
      header.stringsOffset == header.recordsOffset +
          header.recordCount * sizeof(DatabaseRecord) &&
      header.stringsOffset <= size && header.fileSize == size &&
      calculated == header.payloadCrc32;
  if (!valid) {
    Serial.printf("[BLE-ID] Rejected %s database: header/CRC invalid\n", label);
    free(bytes);
    return false;
  }

  releaseDatabase();
  gDatabase = bytes;
  gDatabaseSize = size;
  gHeader = header;
  gStatus.loaded = true;
  gStatus.crcValid = true;
  gStatus.recordCount = header.recordCount;
  gStatus.generationDate = header.generationDate;
  std::snprintf(gStatus.sourceLabel, sizeof(gStatus.sourceLabel), "%s", label);
  Serial.printf("[BLE-ID] %s loaded: records=%lu date=%08lu bytes=%u\n", label,
                static_cast<unsigned long>(header.recordCount),
                static_cast<unsigned long>(header.generationDate),
                static_cast<unsigned>(size));
  return true;
}

bool loadEmbeddedDatabase() {
  const size_t size = static_cast<size_t>(kEmbeddedBluetoothCompaniesEnd - kEmbeddedBluetoothCompaniesStart);
  if (size < sizeof(DatabaseHeader) || size > kMaximumBytes) return false;
  uint8_t* bytes = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (bytes == nullptr) bytes = static_cast<uint8_t*>(malloc(size));
  if (bytes == nullptr) return false;
  std::memcpy(bytes, kEmbeddedBluetoothCompaniesStart, size);
  DatabaseHeader header{};
  std::memcpy(&header, bytes, sizeof(header));
  const uint32_t calculated = crc32(bytes + sizeof(DatabaseHeader), size - sizeof(DatabaseHeader));
  const bool valid = std::memcmp(header.magic, kMagic, sizeof(kMagic)) == 0 &&
      header.version == kVersion && header.headerSize == sizeof(DatabaseHeader) &&
      header.recordsOffset == sizeof(DatabaseHeader) &&
      header.stringsOffset == header.recordsOffset + header.recordCount * sizeof(DatabaseRecord) &&
      header.stringsOffset <= size && header.fileSize == size && calculated == header.payloadCrc32;
  if (!valid) {
    free(bytes);
    Serial.println("[BLE-ID] Embedded SIG database rejected: header/CRC invalid");
    return false;
  }
  releaseDatabase();
  gDatabase = bytes;
  gDatabaseSize = size;
  gHeader = header;
  gStatus.loaded = true;
  gStatus.crcValid = true;
  gStatus.recordCount = header.recordCount;
  gStatus.generationDate = header.generationDate;
  std::snprintf(gStatus.sourceLabel, sizeof(gStatus.sourceLabel), "EMBEDDED SIG");
  Serial.printf("[BLE-ID] EMBEDDED SIG loaded: records=%lu date=%08lu bytes=%u\n",
                static_cast<unsigned long>(header.recordCount),
                static_cast<unsigned long>(header.generationDate), static_cast<unsigned>(size));
  return true;
}

const DatabaseRecord* findRecord(uint16_t id) {
  if (gDatabase == nullptr) return nullptr;
  uint32_t low = 0;
  uint32_t high = gHeader.recordCount;
  while (low < high) {
    const uint32_t middle = low + (high - low) / 2U;
    const size_t position = gHeader.recordsOffset + middle * sizeof(DatabaseRecord);
    if (position + sizeof(DatabaseRecord) > gDatabaseSize) return nullptr;
    DatabaseRecord candidate{};
    std::memcpy(&candidate, gDatabase + position, sizeof(candidate));
    if (candidate.companyId < id) low = middle + 1U;
    else high = middle;
  }
  if (low >= gHeader.recordCount) return nullptr;
  static DatabaseRecord result;
  const size_t position = gHeader.recordsOffset + low * sizeof(DatabaseRecord);
  std::memcpy(&result, gDatabase + position, sizeof(result));
  return result.companyId == id ? &result : nullptr;
}

const char* recordName(const DatabaseRecord& record) {
  const size_t position = gHeader.stringsOffset + record.nameOffset;
  if (position >= gDatabaseSize) return nullptr;
  const char* name = reinterpret_cast<const char*>(gDatabase + position);
  return std::memchr(name, '\0', gDatabaseSize - position) != nullptr ? name : nullptr;
}

}  // namespace

void beginBluetoothCompanyDatabase(bool sdMounted, bool littleFsMounted) {
  refreshBluetoothCompanyDatabase(sdMounted, littleFsMounted);
}

void refreshBluetoothCompanyDatabase(bool sdMounted, bool littleFsMounted) {
  releaseDatabase();
  gStatus = BluetoothCompanyDatabaseStatus{};
  if (sdMounted && loadDatabase(SD, "/system/bluetooth_companies.bin", "FULL SIG")) return;
  if (loadEmbeddedDatabase()) return;
  if (littleFsMounted && loadDatabase(LittleFS, "/vendor/bluetooth_companies.bin", "SIG FALLBACK")) return;
  gStatus.loaded = false;
  gStatus.crcValid = true;
  gStatus.recordCount = sizeof(kCompiledCompanies) / sizeof(kCompiledCompanies[0]);
  std::snprintf(gStatus.sourceLabel, sizeof(gStatus.sourceLabel), "COMPILED");
  Serial.printf("[BLE-ID] Compiled fallback active: records=%lu\n",
                static_cast<unsigned long>(gStatus.recordCount));
}

void endBluetoothCompanyDatabase() {
  releaseDatabase();
  gStatus = BluetoothCompanyDatabaseStatus{};
}

void lookupBluetoothCompany(uint16_t companyId, char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0) return;
  const DatabaseRecord* record = findRecord(companyId);
  if (record != nullptr) {
    copyName(recordName(*record), output, outputSize);
    return;
  }
  for (const CompiledCompany& company : kCompiledCompanies) {
    if (company.id == companyId) {
      copyName(company.name, output, outputSize);
      return;
    }
  }
  copyName("UNKNOWN", output, outputSize);
}

BluetoothCompanyDatabaseStatus bluetoothCompanyDatabaseStatus() { return gStatus; }

}  // namespace skull
