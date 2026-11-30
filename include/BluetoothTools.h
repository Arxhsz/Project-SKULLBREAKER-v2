#pragma once

#include <Arduino.h>

namespace skull {

constexpr uint8_t kBluetoothMaxEntries = 48;
constexpr uint8_t kBluetoothVendorLength = 49;
constexpr uint8_t kBluetoothNameLength = 33;
constexpr uint16_t kBluetoothWaterfallWidth = 216;

enum class BluetoothToolId : uint8_t {
  Analyzer = 0,
  Radar,
  Sniffer,
  AdvertisementMonitor,
  FlipperSniff,
  AirTagSniff,
  AirTagMonitor,
  CardSkimmerDetect,
  FlockSniff,
  MetaDetect,
  ManufacturerSniff,
  VendorSummary,
  Count,
};

enum class BluetoothCommand : uint8_t {
  Snapshot = 0,
  Start,
  Stop,
  Reset,
  Shutdown,
};

enum BluetoothDetectFlag : uint16_t {
  BluetoothDetectNone = 0,
  BluetoothDetectFlipper = 1U << 0,
  BluetoothDetectAirTag = 1U << 1,
  BluetoothDetectFindMy = 1U << 2,
  BluetoothDetectFlock = 1U << 3,
  BluetoothDetectMeta = 1U << 4,
  BluetoothDetectSkimmer = 1U << 5,
  BluetoothDetectInfrastructure = 1U << 6,
  BluetoothDetectCityInfrastructure = 1U << 7,
  BluetoothDetectAxon = 1U << 8,
};

struct BluetoothListEntry {
  char name[kBluetoothNameLength] = {0};
  char address[18] = {0};
  char vendor[kBluetoothVendorLength] = {0};
  char hint[28] = {0};
  int8_t rssi = -127;
  int8_t smoothedRssi = -127;
  int8_t txPower = 127;
  uint8_t addressType = 0;
  uint8_t advertisementType = 0;
  uint8_t payloadLength = 0;
  uint16_t companyId = 0xFFFF;
  uint16_t serviceUuid = 0;
  uint16_t detectFlags = BluetoothDetectNone;
  uint16_t observations = 0;
  uint32_t firstSeenMs = 0;
  uint32_t lastSeenMs = 0;
  bool connectable = false;
  bool scannable = false;
  bool publicAddress = false;
  uint16_t distanceDm = 0;
  uint16_t groupedAddresses = 1;
  uint32_t identityKey = 0;
};

struct BluetoothSnapshot {
  BluetoothToolId tool = BluetoothToolId::Analyzer;
  bool running = false;
  bool radioReady = false;
  uint8_t manufacturerFilter = 0;
  uint8_t entryCount = 0;
  uint16_t uniqueDevices = 0;
  uint16_t publicAddresses = 0;
  uint16_t randomAddresses = 0;
  uint16_t namedDevices = 0;
  uint16_t flaggedDevices = 0;
  uint16_t advertisementsPerSecond = 0;
  uint32_t totalAdvertisements = 0;
  uint32_t droppedAdvertisements = 0;
  uint32_t stateVersion = 0;
  uint32_t freeHeap = 0;
  uint32_t freePsram = 0;
  char status[28] = "IDLE";
  char detail[52] = "PASSIVE BLE // NO CONNECTIONS";
  uint16_t rateGraph[48] = {0};
  uint8_t waterfallRow[kBluetoothWaterfallWidth] = {0};
  uint32_t waterfallSequence = 0;
  BluetoothListEntry entries[kBluetoothMaxEntries]{};
};

using BluetoothProvider = bool (*)(BluetoothCommand command,
                                   BluetoothToolId tool,
                                   uint8_t manufacturerFilter,
                                   BluetoothSnapshot& snapshot);

void beginBluetoothTools();
void serviceBluetoothTools();
void shutdownBluetoothRadioForWifi();
bool bluetoothRadioActive();
bool handleBluetoothCommand(BluetoothCommand command,
                            BluetoothToolId tool,
                            uint8_t manufacturerFilter,
                            BluetoothSnapshot& snapshot);
const char* bluetoothToolName(BluetoothToolId tool);
const char* bluetoothManufacturerFilterName(uint8_t index);
uint8_t bluetoothManufacturerFilterCount();
bool bluetoothManufacturerFilterUsesWifi(uint8_t index);

}  // namespace skull
