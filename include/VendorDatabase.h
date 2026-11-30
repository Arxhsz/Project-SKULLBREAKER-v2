#pragma once

#include <Arduino.h>

namespace skull {

enum class VendorDatabaseSource : uint8_t {
  Missing = 0,
  CompiledFallback,
  LittleFsFallback,
  EmbeddedFullIeee,
  FullIeee,
};

struct VendorDatabaseStatus {
  VendorDatabaseSource source = VendorDatabaseSource::Missing;
  bool crcValid = false;
  uint32_t recordCount = 0;
  uint32_t generationDate = 0;
  uint32_t payloadCrc32 = 0;
  char sourceLabel[20] = "MISSING";
};

// Loads the best available database into PSRAM. Files are closed immediately
// after validation, so removing the SD card can never leave a dangling handle.
void beginVendorDatabase(bool sdMounted, bool littleFsMounted);
void refreshVendorDatabase(bool sdMounted, bool littleFsMounted);
void endVendorDatabase();

// Longest-prefix lookup: 36-bit MA-S/IAB, then 28-bit MA-M, then 24-bit MA-L.
// The result is copied into caller-owned storage and is safe across tasks.
void lookupVendor(const uint8_t mac[6], char* output, size_t outputSize);
void lookupVendorString(const char* mac, char* output, size_t outputSize);
VendorDatabaseStatus vendorDatabaseStatus();

}  // namespace skull
