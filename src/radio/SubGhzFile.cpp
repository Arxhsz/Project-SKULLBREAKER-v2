#include "SubGhzFile.h"
#include "StoragePaths.h"
#include <cstring>
#include <cstdlib>
#include <esp_heap_caps.h>
#include <freertos/semphr.h>

#include "SharedSpiBus.h"

namespace skull {

// The display, microSD, and both CC1101s share SPI2. All other storage paths
// use this mutex; Sub-GHz file operations must do the same so the background
// card-health worker cannot remount the card in the middle of a RAW write.
extern SemaphoreHandle_t sharedSpiMutex;

namespace subghzfile {

namespace {

class SdBusLock {
 public:
  explicit SdBusLock(TickType_t timeout = pdMS_TO_TICKS(5000)) {
    locked_ = sharedSpiMutex == nullptr ||
              xSemaphoreTake(sharedSpiMutex, timeout) == pdTRUE;
    if (locked_) sharedspi::deselectAll();
  }

  ~SdBusLock() {
    if (locked_ && sharedSpiMutex != nullptr) {
      xSemaphoreGive(sharedSpiMutex);
    }
  }

  bool locked() const { return locked_; }

 private:
  bool locked_ = false;
};

}  // namespace

void trimWhitespace(char* str) {
  if (str == nullptr) return;
  
  char* start = str;
  while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') {
    start++;
  }
  
  if (start != str) {
    memmove(str, start, strlen(start) + 1);
  }
  
  const size_t trimmedLength = strlen(str);
  if (trimmedLength == 0U) return;
  char* end = str + trimmedLength - 1U;
  while (end >= str && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')) {
    *end = '\0';
    end--;
  }
}

bool parseHexString(const char* str, uint8_t* out, uint8_t maxLen, uint8_t& outLen) {
  outLen = 0;
  if (str == nullptr) return false;
  
  // Skip "0x" prefix if present
  if (str[0] == '0' && (str[1] == 'x' || str[1] == 'X')) {
    str += 2;
  }
  
  size_t len = strlen(str);
  if (len % 2 != 0) return false;  // Must be even number of chars
  
  for (size_t i = 0; i < len && outLen < maxLen; i += 2) {
    char high = str[i];
    char low = str[i + 1];
    
    uint8_t h = 0, l = 0;
    
    if (high >= '0' && high <= '9') h = high - '0';
    else if (high >= 'A' && high <= 'F') h = high - 'A' + 10;
    else if (high >= 'a' && high <= 'f') h = high - 'a' + 10;
    else return false;
    
    if (low >= '0' && low <= '9') l = low - '0';
    else if (low >= 'A' && low <= 'F') l = low - 'A' + 10;
    else if (low >= 'a' && low <= 'f') l = low - 'a' + 10;
    else return false;
    
    out[outLen++] = (h << 4) | l;
  }
  
  return true;
}

void bytesToHexString(const uint8_t* data, uint8_t len, char* out, size_t maxLen) {
  if (data == nullptr || out == nullptr) return;
  
  size_t outIdx = 0;
  for (uint8_t i = 0; i < len && outIdx + 2 < maxLen; i++) {
    static const char hex[] = "0123456789ABCDEF";
    out[outIdx++] = hex[(data[i] >> 4) & 0x0F];
    out[outIdx++] = hex[data[i] & 0x0F];
    if (i < len - 1) out[outIdx++] = ' ';
  }
  out[outIdx] = '\0';
}

bool parseSubFile(const char* path, SubGhzFileData& out) {
  SdBusLock lock;
  if (!lock.locked()) return false;
  File file = SD.open(path, FILE_READ);
  if (!file) return false;

  // RAW_Data can contain all 1024 signed timings on one Flipper-format line.
  // The former 256-byte buffer silently discarded every continuation chunk.
  constexpr size_t kLineCapacity = 16384U;
  char* line = static_cast<char*>(heap_caps_malloc(
      kLineCapacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (line == nullptr) {
    file.close();
    return false;
  }
  
  // Initialize output
  memset(&out, 0, sizeof(out));
  
  while (file.available()) {
    const size_t len = file.readBytesUntil('\n', line, kLineCapacity - 1U);
    line[len] = '\0';
    trimWhitespace(line);
    
    if (strlen(line) == 0 || line[0] == '#') continue;
    
    // Split key: value
    char* colon = strchr(line, ':');
    if (colon == nullptr) continue;
    
    *colon = '\0';
    char* key = line;
    char* value = colon + 1;
    trimWhitespace(key);
    trimWhitespace(value);
    
    // Parse key-value pairs
    if (strcmp(key, "Filetype") == 0) {
      strncpy(out.filetype, value, sizeof(out.filetype) - 1);
    } else if (strcmp(key, "Version") == 0) {
      out.version = atoi(value);
    } else if (strcmp(key, "Frequency") == 0) {
      out.frequencyHz = (uint32_t)atol(value);
    } else if (strcmp(key, "Preset") == 0) {
      strncpy(out.preset, value, sizeof(out.preset) - 1);
      out.isCustomPreset = (strstr(value, "Custom") != nullptr);
    } else if (strcmp(key, "Custom_preset_module") == 0) {
      strncpy(out.customPresetModule, value, sizeof(out.customPresetModule) - 1);
    } else if (strcmp(key, "Custom_preset_data") == 0) {
      parseHexString(value, out.customPresetRegs, MAX_CUSTOM_REGS, out.customPresetRegsLength);
      // Extract PATABLE from end (last 8 bytes after 00 00 marker)
      // This is simplified - real parsing would find the 00 00 marker
    } else if (strcmp(key, "Protocol") == 0) {
      strncpy(out.protocol, value, sizeof(out.protocol) - 1);
      out.isRaw = (strcmp(value, "RAW") == 0 || strcmp(value, "BinRAW") == 0);
    } else if (strcmp(key, "Bit") == 0) {
      out.bitLength = (uint8_t)atoi(value);
    } else if (strcmp(key, "Key") == 0) {
      parseHexString(value, out.keyData, MAX_KEY_DATA, out.keyLength);
    } else if (strcmp(key, "TE") == 0) {
      out.teUs = (uint16_t)atoi(value);
    } else if (strcmp(key, "RAW_Data") == 0) {
      // Parse space-separated timing values
      char* token = strtok(value, " ");
      while (token != nullptr && out.rawTimingCount < MAX_RAW_TIMINGS) {
        out.rawTimings[out.rawTimingCount++] = (int32_t)atoi(token);
        token = strtok(nullptr, " ");
      }
    }
  }
  
  file.close();
  heap_caps_free(line);
  return true;
}

bool writeSubFile(const char* path, const SubGhzFileData& data) {
  SdBusLock lock;
  if (!lock.locked()) return false;
  File file = SD.open(path, FILE_WRITE);
  if (!file) return false;
  
  // Write header
  file.println(data.isRaw ? "Filetype: Flipper SubGhz RAW File"
                          : "Filetype: Flipper SubGhz Key File");
  file.printf("Version: %d\n", data.version);
  file.printf("Frequency: %u\n", data.frequencyHz);
  
  // Write preset
  file.printf("Preset: %s\n", data.preset);
  if (data.isCustomPreset) {
    file.printf("Custom_preset_module: %s\n", data.customPresetModule);
    // Write custom preset data (simplified - would need to format properly)
    // file.printf("Custom_preset_data: ...\n");
  }
  
  // Write protocol data
  file.printf("Protocol: %s\n", data.protocol);
  
  if (!data.isRaw) {
    // Key format
    file.printf("Bit: %d\n", data.bitLength);
    
    char hexStr[MAX_KEY_DATA * 3];
    bytesToHexString(data.keyData, data.keyLength, hexStr, sizeof(hexStr));
    file.printf("Key: %s\n", hexStr);
    
    if (data.teUs > 0) {
      file.printf("TE: %d\n", data.teUs);
    }
  } else {
    // RAW format
    constexpr uint16_t kTimingsPerLine = 24U;
    for (uint16_t i = 0; i < data.rawTimingCount; i++) {
      if (i % kTimingsPerLine == 0U) {
        if (i > 0U) file.println();
        file.print("RAW_Data: ");
      } else {
        file.print(" ");
      }
      file.print(data.rawTimings[i]);
    }
    file.println();
  }
  
  file.flush();
  const bool writeOk = file.getWriteError() == 0 && file.size() > 0U;
  file.close();
  return writeOk;
}

bool listSubFiles(const char* dirPath, char (*outNames)[64], uint8_t maxCount, uint8_t& outCount) {
  outCount = 0;
  SdBusLock lock;
  if (!lock.locked()) return false;
  
  File dir = SD.open(dirPath);
  if (!dir || !dir.isDirectory()) return false;
  
  File file;
  while ((file = dir.openNextFile()) && outCount < maxCount) {
    if (!file.isDirectory()) {
      const char* name = file.name();
      // Check if it's a .sub file
      if (strstr(name, ".sub") != nullptr) {
        strncpy(outNames[outCount], name, 63);
        outNames[outCount][63] = '\0';
        outCount++;
      }
    }
    file.close();
  }
  
  dir.close();
  return true;
}

bool getNextFilename(const char* dirPath, char* outPath, uint8_t maxLen) {
  static char fileNames[64][64];  // Static to avoid stack overflow
  uint8_t count = 0;
  
  if (!listSubFiles(dirPath, fileNames, 64, count)) {
    // Directory doesn't exist, try creating it
    SdBusLock lock;
    if (!lock.locked()) return false;
    // An existing directory means listing failed for a real I/O reason; do
    // not fall back to capture_0001 and risk appending to an older capture.
    if (SD.exists(dirPath) || !SD.mkdir(dirPath)) {
      return false;
    }
    snprintf(outPath, maxLen, "%s/capture_0001.sub", dirPath);
    return true;
  }
  
  // Find next available number
  uint16_t nextNum = 1;
  for (uint8_t i = 0; i < count; i++) {
    uint16_t num = 0;
    if (sscanf(fileNames[i], "capture_%hu.sub", &num) == 1) {
      if (num >= nextNum) nextNum = num + 1;
    }
  }
  
  snprintf(outPath, maxLen, "%s/capture_%04u.sub", dirPath, nextNum);
  return true;
}

}  // namespace subghzfile
}  // namespace skull
