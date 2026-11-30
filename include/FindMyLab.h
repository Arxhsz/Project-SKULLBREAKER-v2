#pragma once

#include <Arduino.h>

namespace skull {

constexpr uint8_t kFindMyLabMaxProfiles = 16;
constexpr uint8_t kFindMyAdvertisementKeyBytes = 28;

enum class FindMyLabCommand : uint8_t {
  Snapshot = 0,
  ReloadProfiles,
  PreviousProfile,
  NextProfile,
  ToggleBeacon,
  EnterBackground,
  DecreaseInterval,
  IncreaseInterval,
  DecreasePower,
  IncreasePower,
  Stop,
  Shutdown,
};

struct FindMyLabProfile {
  char name[25] = {0};
  char profileId[17] = {0};
  char sourceFile[49] = {0};
  uint8_t advertisementKey[kFindMyAdvertisementKeyBytes] = {0};
  bool authorizedUse = false;
};

struct FindMyLabSnapshot {
  bool running = false;
  bool backgroundMode = false;
  bool suspendedForRadio = false;
  bool radioReady = false;
  bool profileLoaded = false;
  bool sdMounted = false;
  bool openHaystackCompatible = false;
  uint8_t profileCount = 0;
  uint8_t selectedProfile = 0;
  uint16_t intervalMs = 1000;
  uint16_t intervalMaxMs = 2000;
  int8_t txPowerDbm = 0;
  uint32_t estimatedBroadcasts = 0;
  uint32_t remainingSeconds = 0;
  uint32_t stateVersion = 0;
  char status[28] = "IDLE";
  char detail[52] = "OWNER ACCESSORY // BROADCAST OFF";
  char profileName[25] = "NO ACCESSORY KEY";
  char profileId[17] = "----------------";
  char sourceFile[49] = "NONE";
  char deviceAddress[18] = "--:--:--:--:--:--";
};

using FindMyLabProvider = bool (*)(FindMyLabCommand command,
                                   FindMyLabSnapshot& snapshot);

void beginFindMyLab();
void serviceFindMyLab();
void setFindMyLabProfile(const FindMyLabProfile* profile);
bool startFindMyLab(uint16_t intervalMs, int8_t txPowerDbm);
void stopFindMyLab(bool deinitializeStack = true);
bool findMyLabRunning();
void setFindMyLabBackgroundMode(bool enabled);
void getFindMyLabRuntimeSnapshot(FindMyLabSnapshot& snapshot);

}  // namespace skull
