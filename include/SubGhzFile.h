#pragma once

#include <Arduino.h>
#include <SD.h>

namespace skull {
namespace subghzfile {

constexpr uint16_t MAX_RAW_TIMINGS = 1024;
constexpr uint8_t MAX_KEY_DATA = 128;
constexpr uint8_t MAX_CUSTOM_REGS = 128;

struct SubGhzFileData {
  // Header
  char filetype[64] = "";
  uint8_t version = 1;
  uint32_t frequencyHz = 433920000;
  
  // Preset
  char preset[64] = "";           // e.g. "FuriHalSubGhzPresetOok650Async"
  bool isCustomPreset = false;
  char customPresetModule[16] = ""; // "CC1101"
  uint8_t customPresetRegs[MAX_CUSTOM_REGS] = {}; // Decoded register+value pairs
  uint8_t customPresetRegsLength = 0;  // Length of customPresetRegs
  uint8_t customPaTable[8] = {};
  
  // Protocol data
  bool isRaw = false;
  char protocol[32] = "";
  
  // Key format fields
  uint8_t keyData[MAX_KEY_DATA] = {};
  uint8_t keyLength = 0;
  uint8_t bitLength = 0;
  uint16_t teUs = 0;
  
  // RAW format fields
  int32_t rawTimings[MAX_RAW_TIMINGS] = {};
  uint16_t rawTimingCount = 0;
  
  // Additional protocol-specific fields (key-value pairs as string)
  char extraFields[512] = "";
};

// Parse a .sub file from SD card
bool parseSubFile(const char* path, SubGhzFileData& out);

// Write a .sub file to SD card
bool writeSubFile(const char* path, const SubGhzFileData& data);

// List .sub files in a directory
bool listSubFiles(const char* dirPath, char (*outNames)[64], uint8_t maxCount, uint8_t& outCount);

// Get next available filename (e.g., "capture_0001.sub")
bool getNextFilename(const char* dirPath, char* outPath, uint8_t maxLen);

// Helper to trim whitespace
void trimWhitespace(char* str);

// Helper to parse hex string to bytes
bool parseHexString(const char* str, uint8_t* out, uint8_t maxLen, uint8_t& outLen);

// Helper to convert bytes to hex string
void bytesToHexString(const uint8_t* data, uint8_t len, char* out, size_t maxLen);

}  // namespace subghzfile
}  // namespace skull
