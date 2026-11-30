#pragma once

#include <Arduino.h>
#include <Arduino_GFX_Library.h>

#include "WifiTools.h"
#include "BluetoothTools.h"
#include "Ghz24Tools.h"
#include "SubGhzTools.h"
#include <Ghz24Jammer.h>
#include "ProtoKill.h"
#include "Cc1101Jammer.h"
#include "Cc1101Replay.h"
#include "Cc1101Transmit.h"
#include "FindMyLab.h"
#include "IrTools.h"
#include "StatusLed.h"
#include "BatteryMonitor.h"
#include "../tools/RubberDucky.h"

namespace skull {

using BootProbe = bool (*)();
enum class StorageCommand : uint8_t {
  Snapshot,
  Mount,
  Unmount,
  FormatStart,
  FormatPoll,
  ImportSettings,
  ExportSettings,
};

enum class FileManagerCommand : uint8_t {
  ListDirectory,
  ReadTextFile,
  RenameEntry,
  DeleteEntry,
  WriteTextFile,
  AppendTextFile,
};

enum class SoundEvent : uint8_t {
  Startup,
  Selection,
  Error,
};

struct UiSettingsSnapshot {
  bool screenSaverEnabled = true;
  uint8_t screenSaverTimeoutIndex = 2;
  uint8_t screenSaverStyleIndex = 0;
  uint8_t brightnessPercent = 80;
  bool soundEnabled = true;
  uint8_t soundVolumePercent = 60;
  uint8_t startupChime = 1;
  uint8_t selectionChime = 1;
  uint8_t errorChime = 1;
  bool ledEnabled = true;
  uint8_t ledPinMode = 0;
  uint8_t ledBrightnessPercent = 30;
  uint8_t ledIdleEffect = 1;
  uint8_t ledSniffEffect = 2;
  bool ledEventFlashes = true;
  uint8_t ledStartupEffect = 1;
  uint8_t ledErrorEffect = 1;
};

using StorageProvider = bool (*)(StorageCommand command,
                                struct StorageSnapshot& snapshot,
                                UiSettingsSnapshot* settings);
using FileManagerProvider = bool (*)(FileManagerCommand command,
                                     const char* path,
                                     const char* argument,
                                     struct FileManagerSnapshot& snapshot);
using BacklightHandler = void (*)(uint8_t percent);
using SoundHandler = void (*)(SoundEvent event, uint8_t volumePercent, uint8_t profile);
using LedHandler = void (*)(const StatusLedSettings& settings, bool test);
using FramePresenter = void (*)(int16_t x, int16_t y, int16_t width, int16_t height);
using TransitionCapture = void (*)();
using TransitionPresenter = void (*)(bool forward);

struct BootDiagnostics {
  bool radio1Ok = true;
  bool radio2Ok = true;
  bool radio3Ok = true;
  bool radio4Ok = true;
  BootProbe gpsProbe = nullptr;
  BootProbe sdProbe = nullptr;
};

enum class GpsConstellation : uint8_t {
  Unknown = 0,
  Gps,
  Glonass,
  Beidou,
  Galileo,
  Qzss,
  Sbas,
};

struct GpsSatelliteInfo {
  uint16_t prn = 0;
  uint16_t azimuthDeg = 0;
  uint8_t elevationDeg = 0;
  uint8_t snrDbHz = 0;
  GpsConstellation constellation = GpsConstellation::Unknown;
  bool usedInFix = false;
};

constexpr uint8_t kGpsMaxSatellites = 32;

struct GpsLiveData {
  bool streamActive = false;
  bool locationValid = false;
  double latitude = 0.0;
  double longitude = 0.0;
  bool altitudeValid = false;
  int32_t altitudeCm = 0;
  bool speedValid = false;
  uint16_t speedKphX100 = 0;
  bool courseValid = false;
  uint16_t courseDegX100 = 0;
  bool dateValid = false;
  uint16_t year = 0;
  uint8_t month = 0;
  uint8_t day = 0;
  bool timeValid = false;
  uint8_t hour = 0;
  uint8_t minute = 0;
  uint8_t second = 0;
  uint8_t centisecond = 0;
  bool satellitesUsedValid = false;
  uint8_t satellitesUsed = 0;
  bool satellitesInViewValid = false;
  uint8_t satellitesInView = 0;
  uint8_t fixQuality = 0;
  uint8_t fixType = 1;
  bool hdopValid = false;
  uint16_t hdopX100 = 0;
  uint32_t locationAgeMs = UINT32_MAX;
  uint16_t nmeaBytesPerSecond = 0;
  uint32_t charsProcessed = 0;
  uint32_t passedChecksum = 0;
  uint32_t failedChecksum = 0;
  uint8_t satelliteCount = 0;
  GpsSatelliteInfo satellites[kGpsMaxSatellites]{};
};

enum class GpsSuiteMode : uint8_t {
  Idle = 0,
  TrackLogger,       // Legacy slot retained for source compatibility.
  WifiWardrive,
  BleWardrive,
  WifiBleWardrive,
};

enum class GpsWardriveMode : uint8_t {
  WifiOnly = 0,
  BleOnly,
  WifiBle,
};

enum class GpsWardriveFilePolicy : uint8_t {
  AppendModeFile = 0,
  NewFileEachSession,
};

enum class GpsSuiteCommand : uint8_t {
  Snapshot = 0,
  StartWardrive,
  StopWardrive,
  PreviousWardriveMode,
  NextWardriveMode,
  ToggleFilePolicy,
  // Legacy commands are retained so older UI call sites cannot break a build.
  StartTrackLogger,
  StopTrackLogger,
  StartWifiWardrive,
  StopWifiWardrive,
  StartBleWardrive,
  StopBleWardrive,
};

struct GpsSuiteSnapshot {
  GpsSuiteMode mode = GpsSuiteMode::Idle;
  GpsWardriveMode wardriveMode = GpsWardriveMode::WifiBle;
  GpsWardriveFilePolicy filePolicy =
      GpsWardriveFilePolicy::AppendModeFile;
  bool sdMounted = false;
  bool armed = false;
  bool waitingForFix = false;
  bool running = false;
  bool gpsFixValid = false;
  bool radioReady = false;
  bool wifiReady = false;
  bool bleReady = false;
  bool bothWifiPhase = true;
  uint32_t recordsWritten = 0;
  uint32_t wifiRecordsWritten = 0;
  uint32_t bleRecordsWritten = 0;
  uint32_t uniqueDevices = 0;
  uint32_t stateVersion = 0;
  char path[96] = {0};
  char status[64] = "IDLE";
};

using GpsSuiteProvider = bool (*)(GpsSuiteCommand command,
                                  GpsSuiteSnapshot& snapshot);

struct StorageSnapshot {
  bool sdMounted = false;
  bool sdMountAttempted = false;
  bool sdReadWriteOk = false;
  uint32_t sdBusHz = 0;
  uint64_t sdCardBytes = 0;
  uint64_t sdTotalBytes = 0;
  uint64_t sdUsedBytes = 0;
  bool littleFsMounted = false;
  bool sdCardRemoved = false;
  bool sdRecoveryActive = false;
  uint32_t stateVersion = 0;
  uint64_t littleFsTotalBytes = 0;
  uint64_t littleFsUsedBytes = 0;
  bool formatActive = false;
  bool formatFinished = false;
  bool formatSuccess = false;
  uint8_t formatProgressPercent = 0;
  uint32_t formatProcessedEntries = 0;
  uint32_t formatTotalEntries = 0;
  uint32_t formatIndexedEntries = 0;
  uint16_t formatCreatedDirectories = 0;
  uint16_t formatFailedEntries = 0;
  uint32_t formatElapsedMs = 0;
  uint32_t formatEtaSeconds = 0;
  char formatStage[24] = {0};
  char formatCurrentItem[48] = {0};
};

struct FileManagerEntry {
  char name[49];
  char path[241];
  bool isDirectory;
  uint64_t sizeBytes;
};

struct FileManagerSnapshot {
  bool sdMounted;
  bool operationOk;
  bool truncated;
  bool textReadable;
  bool textTruncated;
  uint64_t fileSizeBytes;
  uint8_t entryCount;
  char currentPath[241];
  char activeName[49];
  char message[48];
  FileManagerEntry entries[64];
  char text[12289];
};

class MainMenu {
 public:
  explicit MainMenu(Arduino_GFX& display);

  void playBootSequence(const BootDiagnostics& diagnostics);
  void begin();
  void tick();
  void moveUp();
  void moveDown();
  void moveLeft();
  void moveRight();
  void activateSelection();
  void activateLongSelection();
  void back();
  void goHome();
  void resetSelection();
  uint8_t selectedIndex() const;
  bool packetSnifferManualInputActive() const;

  void setStorageProvider(StorageProvider provider);
  void setFileManagerProvider(FileManagerProvider provider);
  void setSdMounted(bool mounted);
  void setBacklightHandler(BacklightHandler handler);
  void setSoundHandler(SoundHandler handler);
  void setLedHandler(LedHandler handler);
  void setFramePresenter(FramePresenter presenter);
  void setTransitionHandlers(TransitionCapture capture, TransitionPresenter presenter);
  void setBatteryStatus(const BatterySnapshot& data);
  void setGpsStatus(bool detected, uint8_t rxPin, uint32_t baud);
  void setGpsLiveData(const GpsLiveData& data);
  bool setLocalClockFromHost(uint8_t hour, uint8_t minute, uint8_t second,
                             bool enterManual = true);
  bool syncStatusClockFromGps();
  bool localClockForHost(uint8_t& hour, uint8_t& minute, uint8_t& second,
                         bool& gpsSync, int16_t& timeZoneMinutes) const;
  void setGpsSuiteProvider(GpsSuiteProvider provider);
  void setWifiProvider(WifiProvider provider);
  void setBluetoothProvider(BluetoothProvider provider);
  void setSubGhzProvider(SubGhzProvider provider);
  void setGhz24Provider(Ghz24Provider provider);
  void setJammerProvider(JammerProvider provider);
  void setProtoKillProvider(ProtoKillProvider provider);
  void setSubGhzJammerProvider(cc1101jammer::JammerProvider provider);
  void setSubGhzReplayProvider(cc1101replay::ReplayProvider provider);
  void setSubGhzTransmitProvider(cc1101transmit::TransmitProvider provider);
  void setFindMyLabProvider(FindMyLabProvider provider);
  void setIrProvider(IrProvider provider);
  void setRubberDuckyProvider(RubberDuckyProvider provider);
  void playStartupChime();
  void runRadioStabilityTest();

 private:
  enum class Screen : uint8_t {
    Main,
    Settings,
    DisplaySettings,
    SoundSettings,
    LedSettings,
    BatterySettings,
    WifiSettings,
    WifiConfigSettings,
    WifiSSIDKeyboard,
    WifiPasswordKeyboard,
    SwiftPairMessageKeyboard,
    WifiDiagnostics,
    WifiSniffers,
    WifiAttacks,
    WifiTool,
    WifiDetail,
    BeaconSpam,
    RickRollBeacon,
    EvilPortal,
    ProbeFlood,
    DeauthFlood,
    APCloneSpam,
    BadMsg,
    ChannelSwitch,
    QuietAttack,
    AssocSleep,
    SAECommitFlood,
    BluetoothHome,
    BluetoothSniffers,
    BluetoothAttacks,
    BluetoothManufacturers,
    BluetoothTool,
    BluetoothDetail,
    BluetoothSettings,
    BLEAttackSourApple,
    BLEAttackSwiftPair,
    BLEAttackSwiftPairMessage,
    BLEAttackSamsung,
    BLEAttackBeaconSpam,
    BLEAttackSpamAll,
    BLESpooferMenu,
    SubGhzSettings,
    SubGhzHome,
    SubGhzJammer,
    SubGhzReplay,
    SubGhzSavedFiles,
    SubGhzTransmit,
    SubGhzSniffers,
    SubGhzTransmitters,
    SubGhzTool,
    Ghz24Settings,
    Ghz24Home,
    Ghz24Sniffers,
    Ghz24Attacks,
    Ghz24Tool,
    Ghz24Jammer,
    Ghz24ProtoKill,
    Tools,
    FindMyLab,
    IrTools,
    RubberDuckyHome,
    RubberDuckyPayloads,
    RubberDuckyExecute,
    IrRawView,
    GpsHome,
    GpsLive,
    GpsRadar,
    GpsTime,
    GpsDiagnostics,
    GpsTrackLogger,
    GpsWardriveMenu,
    GpsWifiWardrive,
    GpsBleWardrive,
    GpsSettings,
    AppPlaceholder,
    FileManager,
    FileViewer,
    FileActions,
    FileRenameKeyboard,
    FileDeleteConfirm,
    Storage,
    FormatConfirm,
    FormatProgress,
    About,
    RebootConfirm,
    ResetConfirm,
    ScreenSaverActive,
  };

  enum class LaunchJob : uint8_t {
    None = 0,
    WifiTool,
    WifiTargetScan,
    WifiTargetAttack,
    BeaconSpam,
    EvilPortal,
    RickRollBeacon,
    BluetoothTool,
    FlockHybrid,
    BluetoothAttack,
    FindMyLab,
    FileManager,
    IrAnalyzer,
    IrSavedRemotes,
    IrSignalGenerator,
    IrNoiseGenerator,
    IrClose,
    RubberDucky,
    SubGhzJammer,
    SubGhzTransmit,
  };

  enum class AssetPickerMode : uint8_t {
    None = 0,
    Sound,
    Led,
    ScreenSaver,
  };

  enum class ResetAction : uint8_t {
    AllSettings = 0,
    PortalHtml,
  };

  enum class IrViewMode : uint8_t {
    AnalyzerGraph = 0,
    AnalyzerRaw,
    AnalyzerDecoder,
    SaveFormat,
    RemoteNameKeyboard,
    LearnWaiting,
    LearnReview,
    ButtonNameKeyboard,
    SavedBrowser,
    RemoteButtons,
    RemoteDetails,
    SignalGenerator,
    SignalSearcher,
    NoiseGenerator,
  };

  void recordActivity();
  bool wakeIfScreenSaverActive();
  void navigateBack();
  void redrawCurrentScreen();
  void transitionTo(Screen target, bool forward);
  void playDirectionalTransition(bool forward);
  void enterScreenSaver(bool previewMode);
  void drawScreenSaverInitial();
  void updateScreenSaverFrame();
  uint32_t screenSaverTimeoutMs() const;
  bool screenSaverAllowedOnCurrentScreen() const;
  void loadUiPreferences();
  void saveUiPreferences();
  void applyTheme();
  void loadStatusClock();
  void saveStatusClock();
  void noteGpsClock(const GpsLiveData& data);
  bool gpsTimeReliable(const GpsLiveData& data) const;
  void bakeStatusClock(uint32_t now);
  bool statusClockNow(uint8_t& hour, uint8_t& minute) const;
  bool localStatusClock(uint8_t& hour, uint8_t& minute) const;
  void formatStatusClock(uint8_t hour24, uint8_t minute, char* out, size_t outSize) const;
  void setManualLocalTime(uint8_t localHour, uint8_t localMinute, uint8_t localSecond,
                          bool enterManual);
  bool takePcClock(uint8_t& hour, uint8_t& minute, uint8_t& second);
  bool syncStatusClock();
  void changeGpsSetting(int8_t direction, bool activate);
  void formatTimeZone(char* out, size_t outSize) const;
  void applyBrightness(uint8_t percent);
  void restoreBacklightPwmAfterIr();
  void beginAtomicRender();
  void endAtomicRender();
  void presentFull();
  void presentRegion(int16_t x, int16_t y, int16_t width, int16_t height);
  void drawHourglassLoadingFrame(uint8_t sandPhase);
  bool startLaunchJob(LaunchJob job, uint8_t argument, const char* label);
  bool performLaunchJob(LaunchJob job, uint8_t argument);
  void finishLaunchJob();
  void cancelLaunchJob();
  void cleanupCancelledLaunch(LaunchJob job, uint8_t argument);
  void serviceLaunchJob();
  bool prepareBluetoothPassiveHandoff();
  bool waitForBluetoothHandoff(uint32_t durationMs);
  void markBluetoothAttackHandoff(uint32_t settleMs);
  static void launchTaskEntry(void* context);

  void setSelection(uint8_t index);
  void drawStaticChrome();
  void drawStatusBar();
  void drawHeader();
  void drawPageChrome(const char* title, const char* subtitle);
  void drawCompactPageChrome(const char* title);
  void drawFooterHints(const char* leftText, const char* rightText);
  void drawItem(uint8_t index, bool selected);

  void drawSettingsScreen();
  void drawSettingsRow(uint8_t index, bool selected);
  void drawDisplaySettingsScreen();
  void drawDisplaySettingRow(uint8_t index, bool selected);
  void changeDisplaySetting(int8_t direction, bool activate);
  bool displaySettingEnabled(uint8_t index) const;
  bool soundSettingEnabled(uint8_t index) const;
  bool ledSettingEnabled(uint8_t index) const;
  bool wifiConfigSettingEnabled(uint8_t index) const;
  uint8_t adjacentEnabledSetting(uint8_t current, int8_t direction,
                                 uint8_t count,
                                 bool (MainMenu::*enabled)(uint8_t) const) const;
  void drawSoundSettingsScreen();
  void drawSoundSettingRow(uint8_t index, bool selected);
  void changeSoundSetting(int8_t direction, bool activate);
  void drawLedSettingsScreen();
  void drawBatterySettingsScreen();
  uint16_t batteryLevelColor(uint8_t percent) const;
  void drawLedSettingRow(uint8_t index, bool selected);
  void changeLedSetting(int8_t direction, bool activate);
  void drawWifiConfigSettingsScreen();
  void drawWifiConfigSettingRow(uint8_t index, bool selected);
  void changeWifiConfigSetting(int8_t direction, bool activate);
  void beginSSIDKeyboard();
  void drawSSIDKeyboard();
  void activateSSIDKeyboardKey();
  void beginPasswordKeyboard();
  void drawPasswordKeyboard();
  void activatePasswordKeyboardKey();
  void beginSwiftPairMessageKeyboard();
  void drawSwiftPairMessageKeyboard();
  void activateSwiftPairMessageKeyboardKey();
  StatusLedSettings currentLedSettings() const;
  void applyLedController(bool test = false);
  void drawModuleSettingsScreen(Screen moduleScreen);
  void drawWifiHomeScreen();
  void drawWifiHomeRow(uint8_t index, bool selected);
  void drawWifiDiagnosticsScreen();
  void drawWifiSnifferMenu();
  void drawWifiSnifferRow(uint8_t visibleRow, uint8_t itemIndex, bool selected);
  void drawWifiAttackMenu();
  void drawWifiAttackRow(uint8_t visibleRow, uint8_t itemIndex, bool selected);
  void drawWifiToolScreen();
  void drawWifiToolBody();
  void drawWifiDetailScreen();
  void drawBeaconSpamScreen();
  void drawBeaconSpamBody();
  void drawRickRollBeaconScreen();
  void drawRickRollBeaconBody();
  void drawEvilPortalScreen();
  void drawEvilPortalBody();
  void drawProbeFloodScreen();
  void drawProbeFloodBody();
  void drawDeauthFloodScreen();
  void drawDeauthFloodBody();
  void drawAPCloneSpamScreen();
  void drawAPCloneSpamBody();
  void drawBadMsgScreen();
  void drawBadMsgBody();
  void drawChannelSwitchScreen();
  void drawChannelSwitchBody();
  void drawQuietAttackScreen();
  void drawQuietAttackBody();
  void drawAssocSleepScreen();
  void drawAssocSleepBody();
  void drawSAECommitFloodScreen();
  void drawSAECommitFloodBody();
  void drawWifiDetailBody();
  void drawWifiEntryList(int16_t topY, uint8_t maxRows);
  void drawWifiRateGraph(int16_t x, int16_t y, int16_t width, int16_t height, bool signalMode);
  void drawWifiChannelGraph(int16_t x, int16_t y, int16_t width, int16_t height);
  void drawWifiChannelOccupancy(int16_t x, int16_t y, int16_t width, int16_t height);
  void drawWifiWaterfall(int16_t x, int16_t y, int16_t width, int16_t height);
  void drawWifiFrameCompositionBar(int16_t x, int16_t y, int16_t width, int16_t height);
  uint16_t wifiWaterfallColor(uint8_t intensity) const;
  uint8_t sampleWaterfallBilinear(const uint8_t* history, uint8_t head,
                                  uint8_t rows, uint8_t historyRows,
                                  uint16_t binCount, uint32_t x256,
                                  uint32_t age256) const;
  void drawWifiDistanceBar(int16_t x, int16_t y, int16_t width, int8_t rssi, uint16_t distanceDm);
  bool wifiToolUsesEntryList() const;
  uint8_t wifiVisibleEntryRows() const;
  void clampWifiToolSelection();
  void rememberWifiToolSelection();
  void restoreWifiToolSelection();
  void openWifiSelectedDetail();
  void updateWifiDetailEntry();
  void refreshWifiSnapshot(WifiCommand command = WifiCommand::Snapshot);
  void startSelectedWifiTool();
  void drawBluetoothHomeScreen();
  void drawBluetoothHomeRow(uint8_t index, bool selected);
  void drawBluetoothSnifferMenu();
  void drawBluetoothSnifferRow(uint8_t visibleRow, uint8_t itemIndex, bool selected);
  void drawBluetoothAttackMenu();
  void drawBluetoothAttackRow(uint8_t visibleRow, uint8_t itemIndex, bool selected);
  void drawBluetoothManufacturerMenu();
  void drawBluetoothManufacturerRow(uint8_t visibleRow, uint8_t itemIndex, bool selected);
  void drawBluetoothToolScreen();
  void drawBluetoothToolBody();
  void drawBluetoothDetailScreen();
  void drawBluetoothDetailBody();
  void drawBluetoothEntryList(int16_t topY, uint8_t maxRows);
  uint8_t bluetoothVisibleEntryRows() const;
  void drawBluetoothRateGraph(int16_t x, int16_t y, int16_t width, int16_t height);
  void drawBluetoothWaterfall(int16_t x, int16_t y, int16_t width, int16_t height);
  void drawBluetoothRadar(int16_t centerX, int16_t centerY, int16_t radius);
  uint16_t bluetoothRadarColor(const BluetoothListEntry& entry) const;
  void drawBluetoothDistanceBar(int16_t x, int16_t y, int16_t width,
                                int8_t rssi, uint16_t distanceDm,
                                bool live = true);
  void pinBluetoothDetailEntry();
  bool updatePinnedBluetoothDetailEntry();
  void rememberBluetoothToolSelection();
  void restoreBluetoothToolSelection();
  void refreshBluetoothSnapshot(BluetoothCommand command = BluetoothCommand::Snapshot);
  void startSelectedBluetoothTool();
  void openBluetoothSelectedDetail();

  void drawGhz24HomeScreen();
  void drawGhz24HomeRow(uint8_t index, bool selected);
  void drawGhz24SnifferMenu();
  void drawGhz24SnifferRow(uint8_t visibleRow, uint8_t itemIndex, bool selected);
  void drawGhz24AttackMenu();
  void drawGhz24JammerScreen();
  void drawGhz24JammerBody();
  void drawGhz24JammerChannelBar(int16_t x, int16_t y, int16_t width, int16_t height);
  void refreshJammerSnapshot(JammerCommand command = JammerCommand::Snapshot);
  void drawProtoKillScreen();
  void drawProtoKillBody();
  void refreshProtoKillSnapshot(ProtoKillCommand command = ProtoKillCommand::Snapshot);
  void drawSubGhzJammerScreen();
  void drawSubGhzJammerBody();
  bool refreshSubGhzJammerSnapshot(cc1101jammer::JammerCommand command = cc1101jammer::JammerCommand::Snapshot);
  void drawSubGhzReplayScreen();
  void drawSubGhzReplayBody();
  bool refreshSubGhzReplaySnapshot(cc1101replay::ReplayCommand command = cc1101replay::ReplayCommand::Snapshot);
  void drawSubGhzSavedFilesScreen();
  void drawSubGhzTransmitScreen();
  void drawSubGhzTransmitBody();
  bool refreshSubGhzTransmitSnapshot(cc1101transmit::TransmitCommand command = cc1101transmit::TransmitCommand::Snapshot);
  void drawGhz24ToolScreen();
  void drawGhz24ToolBody();
  void drawGhz24SpectrumWaterfall(int16_t x, int16_t y, int16_t width, int16_t height);
  void drawGhz24SpectrumBars(int16_t x, int16_t y, int16_t width, int16_t height,
                             const uint8_t values[kGhz24SpectrumChannelCount],
                             uint16_t color);
  void drawGhz24BandLine(int16_t x, int16_t y, int16_t width, int16_t height);
  void refreshGhz24Snapshot(Ghz24Command command = Ghz24Command::Snapshot);
  void startSelectedGhz24Tool();
  void resetGhz24Waterfall();

  void drawSubGhzHomeScreen();
  void drawSubGhzHomeRow(uint8_t index, bool selected);
  void drawSubGhzSnifferMenu();
  void drawSubGhzSnifferRow(uint8_t visibleRow, uint8_t itemIndex, bool selected);
  void drawSubGhzTransmitterMenu();
  void drawSubGhzTransmitterRow(uint8_t index, bool selected);
  void drawSubGhzToolScreen();
  void drawSubGhzToolBody();
  void drawSubGhzSpectrumPane(int16_t x, int16_t y, int16_t width, int16_t height);
  void drawSubGhzWaterfall(int16_t x, int16_t y, int16_t width, int16_t height);
  void drawSubGhzScope(int16_t x, int16_t y, int16_t width, int16_t height,
                       bool digitalThreshold);
  void drawSubGhzOokCapture(int16_t x, int16_t y, int16_t width, int16_t height);
  void refreshSubGhzSnapshot(SubGhzCommand command = SubGhzCommand::Snapshot);
  void startSelectedSubGhzTool();
  void resetSubGhzWaterfall();

  // BLE Attack screens
  void drawBLEAttackSourApple();
  void drawBLEAttackSourAppleBody();
  void drawBLEAttackSwiftPair();
  void drawBLEAttackSwiftPairBody();
  void drawBLEAttackSwiftPairMessage();
  void drawBLEAttackSwiftPairMessageBody();
  void drawBLEAttackSamsung();
  void drawBLEAttackSamsungBody();
  void drawBLEAttackBeaconSpam();
  void drawBLEAttackBeaconSpamBody();
  void drawBLEAttackSpamAll();
  void drawBLEAttackSpamAllBody();
  void drawBLESpooferMenu();
  void drawBLESpooferMenuRow(uint8_t visibleRow, uint8_t itemIndex, bool selected);
  void bleSendSpooferDevice();
  bool startFlockHybridSession(uint8_t manufacturerFilter);
  void stopFlockHybridSession(const char* reason);
  void drawToolsScreen();
  void drawToolsRow(uint8_t index, bool selected);
  void drawFindMyLabScreen();
  void drawFindMyLabBody();
  void drawFindMyLabRow(uint8_t index, bool selected);
  void refreshFindMyLabSnapshot(FindMyLabCommand command = FindMyLabCommand::Snapshot);
  void changeFindMyLabSetting(int8_t direction, bool activate);
  void drawIrToolsScreen();
  void drawIrToolsBody();
  void drawIrToolsRow(uint8_t index, bool selected);
  void drawIrRawView();
  void drawIrAnalyzerGraph();
  void drawIrAnalyzerRaw();
  void drawIrAnalyzerDecoder();
  void drawIrSaveFormatDialog();
  void drawIrNameKeyboard(const char* title, const char* value);
  void drawIrLearnWaiting();
  void drawIrLearnReview();
  void drawIrSavedBrowser();
  void drawIrRemoteButtons();
  void drawIrRemoteDetails();
  void drawIrSignalGenerator();
  void drawIrSignalSearcher();
  void drawIrNoiseGenerator();
  void drawIrWaveform(int16_t x, int16_t y, int16_t width, int16_t height);
  void drawIrSaveFooter(int16_t y);
  void setIrSaveConfirmation(const char* text, bool success);
  void clearIrSaveConfirmation();
  void refreshIrSnapshot(IrCommand command = IrCommand::Snapshot);
  void executeIrAction();
  void handleIrMoveUp();
  void handleIrMoveDown();
  void handleIrMoveLeft();
  void handleIrMoveRight();
  void handleIrSelect();
  void handleIrLongSelect();
  bool handleIrBack();
  void startIrAnalyzer();
  void startIrSignalGeneratorApp();
  void startIrNoiseGeneratorApp();
  void startIrLearnRemote();
  void startIrLearnCapture();
  void openIrSavedRemotes();
  bool refreshIrBrowser(const char* path, bool preserveSelection = false);
  bool loadIrRemoteFile(const char* path);
  bool loadSelectedIrSignal();
  bool transmitSelectedIrSignal();
  void beginIrKeyboard(bool remoteName);
  void activateIrKeyboardKey();
  void commitIrRemoteName();
  void commitIrButtonName();
  void saveIrCapture();
  void resetIrCapture();
  void openPlaceholderApp(const char* title, const char* category, Screen returnScreen);
  void drawAppPlaceholderScreen();
  void drawGpsSettingsScreen();
  void drawGpsHomeScreen();
  void drawGpsHomeRow(uint8_t index, bool selected);
  void drawGpsLiveScreen();
  void drawGpsRadarScreen();
  void drawGpsTimeScreen();
  void drawGpsDiagnosticsScreen();
  void drawGpsTrackLoggerScreen();
  void drawGpsWardriveMenuScreen();
  void drawGpsWardriveRow(uint8_t index, bool selected);
  void drawGpsWardriveStatusScreen(bool wifiMode);
  void drawGpsLiveRows();
  void drawGpsSatelliteRadar();
  void refreshGpsSuiteSnapshot(GpsSuiteCommand command = GpsSuiteCommand::Snapshot);
  void toggleGpsTrackLogger();
  void toggleGpsWardrive();
  void toggleGpsWardrive(bool wifiMode);
  void changeGpsWardriveSetting(int8_t direction);
  const char* gpsConstellationLabel(GpsConstellation constellation) const;
  void drawRubberDuckyHomeScreen();
  void drawRubberDuckyHomeRow(uint8_t index, bool selected);
  void drawRubberDuckyPayloadsScreen();
  void drawRubberDuckyPayloadsRow(uint8_t visibleRow, uint8_t itemIndex, bool selected);
  void drawRubberDuckyExecuteScreen();
  void refreshRubberDuckyPayloads(bool preserveSelection = false);
  void drawInfoRow(int16_t y, const char* label, const char* value);
  void drawInfoRowColored(int16_t y, const char* label, const char* value,
                          uint16_t valueColor);
  bool refreshFileDirectory(const char* path, bool preserveSelection = false,
                            const char* preferredPath = nullptr);
  void openFileManager();
  void openAssetPicker(AssetPickerMode mode);
  bool applySelectedAssetFile(const FileManagerEntry& selected);
  const char* assetPickerFolder() const;
  const char* assetPickerTargetPath() const;
  const char* assetPickerTitle() const;
  void drawFileManagerScreen();
  void drawFileManagerRow(uint8_t visibleRow, uint8_t itemIndex, bool selected);
  void drawFileFolderIcon(int16_t x, int16_t y, bool selected);
  void drawFileDocumentIcon(int16_t x, int16_t y, const char* name, bool selected);
  void drawFlatDataSeparator(int16_t y, const char* label = nullptr);
  void clampFileManagerSelection();
  void openSelectedFileEntry();
  void openFileActions();
  void drawFileActionsScreen();
  void drawFileActionRow(uint8_t index, bool selected);
  void beginFileRename();
  void drawFileRenameKeyboard();
  void moveKeyboard(int8_t columnDelta, int8_t rowDelta);
  void redrawKeyboardKeys(uint8_t previous, uint8_t current);
  bool keyboardLowercase() const;
  void drawKeyboardField(const char* text);
  void drawKeyboardGrid();
  void drawKeyboardFooter(const char* rightStatus, uint16_t rightColor);
  void drawKeyboardKey(uint8_t index, bool selected);
  void activateKeyboardKey();
  void prepareTextPreviewLines();
  void drawFileViewerScreen();
  void drawFileViewerBody();
  void drawFileDeleteConfirmScreen();
  void redrawFileDeleteChoice(uint8_t previous, uint8_t current);
  void clearFileMarks();
  void toggleCurrentFileMark();
  bool deleteMarkedFileEntries();
  void returnToFileManager(bool refresh);
  void drawStorageScreen();
  void drawStorageActionRow(uint8_t index, bool selected);
  void executeStorageAction();
  void refreshStorageSnapshot(StorageCommand command = StorageCommand::Snapshot);
  void drawFormatConfirmScreen();
  void redrawFormatChoice(uint8_t previous, uint8_t current);
  void drawFormatProgressScreen();
  void drawFormatProgressBody();
  UiSettingsSnapshot currentSettingsSnapshot() const;
  void applyImportedSettings(const UiSettingsSnapshot& imported);
  void playSoundEvent(SoundEvent event, uint8_t profile);
  void drawAboutScreen();
  void drawAboutActionRow(uint8_t index, bool selected);
  void drawRebootConfirmScreen();
  void redrawRebootChoice(uint8_t previous, uint8_t current);
  void drawResetConfirmScreen();
  void redrawResetChoice(uint8_t previous, uint8_t current);
  void drawActionButton(int16_t x, int16_t y, int16_t width,
                        const char* label, bool selected,
                        bool destructive = false);

  void drawPacked2BitImage(int16_t x, int16_t y, uint16_t width, uint16_t height, const uint8_t* packed);
  void drawAboutAsciiSkull(int16_t x, int16_t y);
  void drawSaverAsciiSkullFrame(int16_t x, int16_t y, uint8_t frame);
  uint8_t packed2BitLevel(const uint8_t* packed, uint32_t pixelIndex) const;

  void reset3dSaverState();
  bool ensureSaverSceneBuffers();
  void clearSaverSceneBack();
  void presentSaverScene();
  void scenePixel(int16_t x, int16_t y, uint8_t level);
  void sceneLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                 uint8_t level, uint8_t thickness = 1);
  void sceneCircle(int16_t centerX, int16_t centerY, int16_t radius,
                   uint8_t level);
  void sceneTechText(int16_t x, int16_t y, const char* text, uint8_t level,
                     uint8_t scale = 1, uint8_t spacing = 1);
  void sceneCenteredTechText(int16_t centerX, int16_t y, const char* text,
                             uint8_t level, uint8_t scale = 1,
                             uint8_t spacing = 1);
  void render3dSaver(bool cycleShapes);
  void renderSkullDroneSaver();
  void renderMatrixSaver(bool whiteMode);
  void drawMatrixGlyph(int16_t x, int16_t y, uint8_t glyph, uint16_t color);
  void renderPixelDriftSaver();
  void renderRadarSaver();
  void renderStarfieldSaver();
  bool loadImportedSaver();
  void renderImportedSaver();
  void updateLedForCurrentScreen();

  void drawAnimationTransition(uint8_t previousFrame, uint8_t nextFrame);
  uint8_t animationFrameCount(uint8_t index) const;
  uint32_t animationIntervalMs(uint8_t index) const;
  uint32_t animationRepeatDelayMs(uint8_t index) const;
  uint8_t animationRestartFrame(uint8_t index) const;
  uint8_t animationVisualStage(uint8_t index, uint8_t frame) const;

  void drawIcon(uint8_t index, int16_t centerX, int16_t centerY, uint16_t color,
                uint16_t background, bool selected, uint8_t animationFrame);
  void drawWifiIcon(int16_t cx, int16_t cy, uint16_t color, bool selected, uint8_t animationFrame);
  void drawBluetoothIcon(int16_t cx, int16_t cy, uint16_t color, bool selected, uint8_t animationFrame);
  void drawSubGhzIcon(int16_t cx, int16_t cy, uint16_t color, bool selected, uint8_t animationFrame);
  void draw24GhzIcon(int16_t cx, int16_t cy, uint16_t color, bool selected, uint8_t animationFrame);
  void drawToolsIcon(int16_t cx, int16_t cy, uint16_t color, uint16_t background, bool selected, uint8_t animationFrame);
  void drawGpsIcon(int16_t cx, int16_t cy, uint16_t color, uint16_t background, bool selected, uint8_t animationFrame);
  void drawFilesIcon(int16_t cx, int16_t cy, uint16_t color, bool selected, uint8_t animationFrame);
  void drawSettingsIcon(int16_t cx, int16_t cy, uint16_t color, uint16_t background, bool selected, uint8_t animationFrame);

  void drawArc(int16_t cx, int16_t cy, int16_t radius, float startDegrees,
               float endDegrees, uint16_t color, uint8_t thickness = 1);
  void drawThickLine(int16_t x1, int16_t y1, int16_t x2, int16_t y2,
                     uint16_t color, uint8_t thickness = 2);
  void drawTechText(int16_t x, int16_t y, const char* text, uint16_t color,
                    uint8_t scale = 1, uint8_t spacing = 1);
  void drawFittedTechText(int16_t x, int16_t y, int16_t maxWidth,
                          const char* text, uint16_t color,
                          uint8_t scale = 1, uint8_t spacing = 1,
                          bool alignRight = false);
  void copyFittedTechText(char* dest, size_t destSize, const char* text,
                          int16_t maxWidth, uint8_t scale, uint8_t spacing) const;
  void drawCenteredTechText(int16_t centerX, int16_t y, const char* text,
                            uint16_t color, uint8_t scale = 1, uint8_t spacing = 1);
  int16_t measureTechText(const char* text, uint8_t scale = 1, uint8_t spacing = 1) const;

  Arduino_GFX& display_;
  Screen screen_ = Screen::Main;
  Screen screenBeforeSaver_ = Screen::Main;
  Screen storageReturnScreen_ = Screen::Settings;
  uint8_t selected_ = 0;
  uint8_t settingsSelected_ = 0;
  uint8_t displaySelected_ = 0;
  uint8_t soundSelected_ = 0;
  uint8_t ledSelected_ = 0;
  uint8_t wifiSettingsSelected_ = 0;
  uint8_t storageSelected_ = 0;
  uint8_t formatSelected_ = 0;
  uint8_t fileSelected_ = 0;
  uint8_t fileScroll_ = 0;
  uint8_t fileActionSelected_ = 0;
  uint8_t fileDeleteSelected_ = 0;
  uint64_t fileMarkedBits_ = 0;
  uint8_t fileMarkedCount_ = 0;
  bool fileDeleteMarkedMode_ = false;
  Screen fileDeleteReturnScreen_ = Screen::FileManager;
  uint8_t keyboardSelected_ = 0;
  uint16_t fileTextScrollLine_ = 0;
  uint8_t aboutSelected_ = 0;
  uint8_t rebootSelected_ = 0;
  uint8_t resetSelected_ = 0;
  ResetAction resetAction_ = ResetAction::AllSettings;
  Screen resetReturnScreen_ = Screen::About;
  uint8_t wifiHomeSelected_ = 0;
  uint8_t subGhzHomeSelected_ = 0;
  uint8_t subGhzSnifferSelected_ = 0;
  uint8_t subGhzSnifferScroll_ = 0;
  uint8_t subGhzTransmitterSelected_ = 0;
  uint8_t ghz24HomeSelected_ = 0;
  uint8_t ghz24SnifferSelected_ = 0;
  uint8_t ghz24SnifferScroll_ = 0;
  uint8_t ghz24AttackSelected_ = 0;
  uint8_t jammerSettingSelected_ = 0;
  JammerSnapshot jammerSnapshot_{};
  uint32_t lastJammerRefreshAt_ = 0;
  uint32_t lastJammerDrawVersion_ = 0;
  uint8_t protoKillSelected_ = 0;
  ProtoKillSnapshot protoKillSnapshot_{};
  uint32_t lastProtoKillRefreshAt_ = 0;
  uint32_t lastProtoKillDrawVersion_ = 0;
  uint8_t subGhzJammerSelected_ = 0;
  cc1101jammer::JammerSnapshot subGhzJammerSnapshot_{};
  uint32_t lastSubGhzJammerRefreshAt_ = 0;
  uint32_t lastSubGhzJammerDrawVersion_ = 0;
  uint8_t subGhzReplaySelected_ = 0;
  cc1101replay::ReplaySnapshot subGhzReplaySnapshot_{};
  uint32_t lastSubGhzReplayRefreshAt_ = 0;
  uint32_t lastSubGhzReplayDrawVersion_ = 0;
  uint8_t subGhzTransmitSelected_ = 0;
  cc1101transmit::TransmitSnapshot subGhzTransmitSnapshot_{};
  uint32_t lastSubGhzTransmitRefreshAt_ = 0;
  uint32_t lastSubGhzTransmitDrawVersion_ = 0;
  uint8_t subGhzFileSelected_ = 0;
  uint8_t subGhzFileScroll_ = 0;
  char subGhzFileNames[32][64] = {0};
  uint8_t subGhzFileCount_ = 0;
  uint8_t wifiSnifferSelected_ = 0;
  uint8_t wifiSnifferScroll_ = 0;
  uint8_t wifiAttackSelected_ = 0;
  uint8_t wifiAttackScroll_ = 0;
  bool attackTargetSelectionMode_ = false;
  uint8_t pendingAttackIndex_ = 0;
  uint8_t wifiToolSelected_ = 0;
  uint8_t wifiToolScroll_ = 0;
  uint8_t wifiToolAnchorRow_ = 0;
  uint8_t wifiDetailBssidIndex_ = 0;
  WifiListEntry wifiDetailEntry_{};
  char wifiDetailPrimary_[33] = {0};
  char wifiDetailMac_[18] = {0};
  char wifiSelectedPrimary_[33] = {0};
  char wifiSelectedMac_[18] = {0};
  uint8_t bluetoothHomeSelected_ = 0;
  uint8_t bluetoothSnifferSelected_ = 0;
  uint8_t bluetoothSnifferScroll_ = 0;
  uint8_t bluetoothAttackSelected_ = 0;
  uint8_t bluetoothAttackScroll_ = 0;
  uint8_t bluetoothManufacturerSelected_ = 0;
  uint8_t bluetoothManufacturerScroll_ = 0;
  uint8_t bluetoothToolSelected_ = 0;
  uint8_t bluetoothToolScroll_ = 0;
  uint8_t bluetoothToolAnchorRow_ = 0;
  BluetoothListEntry bluetoothDetailEntry_{};
  BluetoothListEntry bluetoothSelectedEntry_{};
  bool bluetoothSelectedEntryValid_ = false;
  char bluetoothDetailAddress_[18] = {0};
  uint32_t bluetoothSelectedIdentityKey_ = 0;
  char bluetoothSelectedAddress_[18] = {0};
  bool flockHybridActive_ = false;
  uint8_t bleSpooferSelected_ = 0;
  uint8_t bleSpooferScroll_ = 0;
  uint32_t bleSpooferSentCount_ = 0;
  uint8_t bleSpooferLastSent_ = 0;
  uint32_t lastBLEAttackRefreshAt_ = 0;
  char bleBeaconLastName_[24] = "---";
  uint8_t toolsSelected_ = 0;
  uint8_t rubberDuckyHomeSelected_ = 0;
  uint8_t rubberDuckyPayloadsSelected_ = 0;
  uint8_t rubberDuckyPayloadsScroll_ = 0;
  uint32_t lastRubberDuckyRefreshAt_ = 0;
  uint32_t lastRubberDuckyDrawVersion_ = 0;
  uint8_t findMyLabSelected_ = 0;
  FindMyLabSnapshot findMyLabSnapshot_{};
  uint32_t lastFindMyLabRefreshAt_ = 0;
  uint32_t lastFindMyLabDrawVersion_ = 0;
  uint8_t irSelected_ = 0;
  uint8_t irRawPage_ = 0;
  IrViewMode irViewMode_ = IrViewMode::AnalyzerGraph;
  IrSnapshot irSnapshot_{};
  IrRemoteIndex irRemoteIndex_{};
  IrSignal irSelectedSignal_{};
  uint32_t lastIrRefreshAt_ = 0;
  uint32_t lastIrDrawVersion_ = 0;
  uint32_t lastIrGeneratorDrawAt_ = 0;
  uint32_t irLearnBaselineSignalCount_ = 0;
  uint32_t irCaptureSequence_ = 0;
  uint8_t irAnalyzerPage_ = 0;
  uint8_t irGraphZoom_ = 1;
  uint8_t irSaveFormatSelected_ = 0;
  uint8_t irBrowserSelected_ = 0;
  uint8_t irBrowserScroll_ = 0;
  uint8_t irRemoteSelected_ = 0;
  uint8_t irRemoteScroll_ = 0;
  uint8_t irKeyboardSelected_ = 0;
  bool irKeyboardLowercase_ = false;
  bool irKeyboardForRemoteName_ = true;
  bool irRemoteLearning_ = false;
  char irBrowserPath_[241] = "/tools/ir/remotes";
  char irRemotePath_[241] = {0};
  char irRemoteFileName_[49] = {0};
  char irRemoteNameBuffer_[33] = {0};
  char irButtonNameBuffer_[33] = {0};
  char irSuiteMessage_[48] = {0};
  char irSaveConfirmation_[24] = {0};
  bool irSaveConfirmationOk_ = true;
  uint32_t lastBeaconSpamRefreshAt_ = 0;
  uint32_t lastEvilPortalRefreshAt_ = 0;
  Screen gpsReturnScreen_ = Screen::Settings;
  Screen placeholderReturnScreen_ = Screen::Main;
  char placeholderTitle_[32] = {0};
  char placeholderCategory_[24] = {0};
  uint8_t animationFrame_ = 0;
  uint32_t lastAnimationAt_ = 0;

  StorageProvider storageProvider_ = nullptr;
  FileManagerProvider fileManagerProvider_ = nullptr;
  WifiProvider wifiProvider_ = nullptr;
  BluetoothProvider bluetoothProvider_ = nullptr;
  SubGhzProvider subGhzProvider_ = nullptr;
  Ghz24Provider ghz24Provider_ = nullptr;
  JammerProvider jammerProvider_ = nullptr;
  ProtoKillProvider protoKillProvider_ = nullptr;
  cc1101jammer::JammerProvider subGhzJammerProvider_ = nullptr;
  cc1101replay::ReplayProvider subGhzReplayProvider_ = nullptr;
  cc1101transmit::TransmitProvider subGhzTransmitProvider_ = nullptr;
  FindMyLabProvider findMyLabProvider_ = nullptr;
  IrProvider irProvider_ = nullptr;
  RubberDuckyProvider rubberDuckyProvider_ = nullptr;
  GpsSuiteProvider gpsSuiteProvider_ = nullptr;
  StorageSnapshot storage_;
  FileManagerSnapshot fileManager_{};
  bool sdMounted_ = false;
  BacklightHandler backlightHandler_ = nullptr;
  SoundHandler soundHandler_ = nullptr;
  LedHandler ledHandler_ = nullptr;
  FramePresenter framePresenter_ = nullptr;
  TransitionCapture transitionCapture_ = nullptr;
  TransitionPresenter transitionPresenter_ = nullptr;
  uint8_t atomicRenderDepth_ = 0;
  bool presentationSuppressed_ = false;
  bool transitionActive_ = false;
  bool suppressNextBootAction_ = false;
  volatile bool launchActive_ = false;
  volatile bool launchFinished_ = false;
  volatile bool launchSucceeded_ = false;
  volatile bool launchCancelRequested_ = false;
  volatile bool launchCleanupDone_ = false;
  bool launchHourglassVisible_ = false;
  bool launchForceHourglass_ = false;
  bool launchCancelScreenRestored_ = false;
  LaunchJob launchJob_ = LaunchJob::None;
  uint8_t launchArgument_ = 0;
  uint8_t launchHourglassFrame_ = 0;
  uint32_t launchStartedAt_ = 0;
  uint32_t launchLastFrameAt_ = 0;
  uint32_t launchMinimumVisibleUntil_ = 0;
  TaskHandle_t launchTaskHandle_ = nullptr;
  char launchLabel_[32] = {0};

  bool screenSaverEnabled_ = true;
  bool screenSaverPreview_ = false;
  uint8_t screenSaverTimeoutIndex_ = 2;
  uint8_t screenSaverStyleIndex_ = 0;
  uint16_t screenSaverFrame_ = 0;
  uint32_t lastActivityAt_ = 0;
  uint32_t lastScreenSaverFrameAt_ = 0;
  uint8_t brightnessPercent_ = 80;
  bool lightTheme_ = false;
  bool showStatusClock_ = true;
  bool gpsClockSync_ = true;
  bool gpsTimeWaiting_ = false;
  bool militaryTime_ = true;
  int16_t timeZoneMinutes_ = 0;
  uint8_t gpsSettingsSelected_ = 0;
  uint8_t gpsSettingsScroll_ = 0;
  uint8_t manualTimeField_ = 0;
  uint8_t clockSyncResult_ = 0;
  bool clockValid_ = false;
  uint8_t clockHour_ = 0;
  uint8_t clockMinute_ = 0;
  uint8_t clockSecond_ = 0;
  uint32_t clockBaseMs_ = 0;
  uint32_t clockSavedAt_ = 0;
  uint8_t drawnClockMinute_ = 0xFF;
  bool soundEnabled_ = true;
  uint8_t soundVolumePercent_ = 60;
  uint8_t startupChime_ = 1;
  uint8_t selectionChime_ = 1;
  uint8_t errorChime_ = 1;
  bool ledEnabled_ = true;
  uint8_t ledPinMode_ = 0;
  uint8_t ledBrightnessPercent_ = 30;
  uint8_t ledIdleEffect_ = 1;
  uint8_t ledSniffEffect_ = 2;
  bool ledEventFlashes_ = true;
  uint8_t ledStartupEffect_ = 1;
  uint8_t ledErrorEffect_ = 1;
  uint32_t lastStorageRefreshAt_ = 0;
  Screen wifiReturnScreen_ = Screen::Main;
  WifiSnapshot wifiSnapshot_{};
  uint32_t lastWifiRefreshAt_ = 0;
  uint32_t lastWifiDrawVersion_ = 0;
  uint32_t lastWifiVisualDrawAt_ = 0;
  bool wifiListFocusActive_ = false;
  uint8_t* wifiWaterfallHistory_ = nullptr;
  uint32_t wifiWaterfallSequence_ = 0;
  uint8_t wifiWaterfallHead_ = 0;
  uint8_t wifiWaterfallRows_ = 0;
  WifiToolId wifiWaterfallTool_ = WifiToolId::ProbeRequestSniff;
  bool wifiWaterfallAutomatic_ = true;
  uint8_t wifiWaterfallChannel_ = 0;
  bool wifiWaterfallInitialized_ = false;
  BluetoothSnapshot bluetoothSnapshot_{};
  SubGhzSnapshot subGhzSnapshot_{};
  uint32_t lastSubGhzRefreshAt_ = 0;
  uint32_t lastExternalRadioPresenceProbeAt_ = 0;
  uint32_t lastSubGhzDrawVersion_ = 0;
  uint32_t lastSubGhzWaterfallSequence_ = 0;
  uint8_t* subGhzWaterfallHistory_ = nullptr;
  uint8_t subGhzWaterfallHead_ = 0;
  uint8_t subGhzWaterfallRows_ = 0;
  uint8_t subGhzOokZoom_ = 1;
  Ghz24Snapshot ghz24Snapshot_{};
  uint32_t lastGhz24RefreshAt_ = 0;
  uint32_t lastGhz24DrawVersion_ = 0;
  uint32_t lastGhz24WaterfallSequence_ = 0;
  uint8_t* ghz24WaterfallHistory_ = nullptr;
  uint8_t ghz24WaterfallHead_ = 0;
  uint8_t ghz24WaterfallRows_ = 0;
  uint16_t ghz24LedBurstCount_ = 0;
  uint32_t lastBluetoothRefreshAt_ = 0;
  uint32_t lastBluetoothDrawVersion_ = 0;
  uint32_t lastBluetoothRadarFrameAt_ = 0;
  uint32_t lastBluetoothDetailFrameAt_ = 0;
  uint8_t* bluetoothWaterfallHistory_ = nullptr;
  uint32_t bluetoothWaterfallSequence_ = 0;
  uint8_t bluetoothWaterfallHead_ = 0;
  uint8_t bluetoothWaterfallRows_ = 0;
  BluetoothToolId bluetoothWaterfallTool_ = BluetoothToolId::Analyzer;
  bool bluetoothWaterfallInitialized_ = false;
  volatile bool bluetoothAttackHandoffPending_ = false;
  volatile uint32_t bluetoothHandoffReadyAt_ = 0;
  char storageMessage_[40] = {0};
  AssetPickerMode assetPickerMode_ = AssetPickerMode::None;
  Screen assetPickerReturnScreen_ = Screen::Settings;
  uint32_t storageMessageUntil_ = 0;
  char fileCurrentPath_[241] = "/";
  char fileSelectedPath_[241] = {0};
  char fileSelectedName_[49] = {0};
  char fileRenameBuffer_[49] = {0};
  bool fileRenameLowercase_ = false;
  char ssidKeyboardBuffer_[33] = {0};
  bool ssidKeyboardLowercase_ = false;
  char passwordKeyboardBuffer_[33] = {0};
  bool passwordKeyboardLowercase_ = false;
  char swiftPairMessageBuffer_[33] = {0};
  bool swiftPairMessageLowercase_ = false;
  uint32_t lastSwiftPairMessageRefreshAt_ = 0;
  uint16_t fileTextLineOffsets_[256]{};
  uint8_t fileTextLineLengths_[256]{};
  uint16_t fileTextLineCount_ = 0;
  uint32_t lastFormatPollAt_ = 0;
  uint8_t formatSpinnerFrame_ = 0;
  uint32_t formatFinishedAt_ = 0;
  bool formatStartPending_ = false;
  uint32_t formatProgressShownAt_ = 0;
  uint32_t formatPreparingFrameAt_ = 0;
  uint32_t formatTraceAt_ = 0;

  BatterySnapshot battery_{};
  bool batteryDirty_ = true;
  uint32_t lastBatteryStatusDrawAt_ = 0;

  bool gpsDetected_ = false;
  uint8_t gpsRxPin_ = 16;
  uint32_t gpsBaud_ = 9600;
  GpsLiveData gpsLive_{};
  GpsSuiteSnapshot gpsSuite_{};
  uint8_t gpsHomeSelected_ = 0;
  uint8_t gpsWardriveSelected_ = 0;
  bool gpsLiveDirty_ = true;
  uint32_t lastGpsLiveDrawAt_ = 0;
  uint32_t lastGpsSuiteRefreshAt_ = 0;
  uint32_t lastGpsSuiteDrawVersion_ = 0;

  int16_t moireAx_ = 12;
  int16_t moireAy_ = 44;
  int16_t moireBx_ = 224;
  int16_t moireBy_ = 286;
  int8_t moireAdx_ = 1;
  int8_t moireAdy_ = 1;
  int8_t moireBdx_ = -1;
  int8_t moireBdy_ = -1;
  bool moireErasePhase_ = false;
  uint8_t moireHue_ = 0;
  uint16_t moireFrameCounter_ = 0;

  bool saverAsciiFrameValid_ = false;
  uint8_t saverAsciiPreviousFrame_ = 0;

  uint8_t* saverSceneFront_ = nullptr;
  uint8_t* saverSceneBack_ = nullptr;
  bool saverSceneFrameValid_ = false;
  uint16_t saver3dShapeFrame_ = 0;
  uint16_t saverDroneFrame_ = 0;
  int16_t saverMatrixY_[30]{};
  uint8_t saverMatrixSpeed_[30]{};
  uint8_t saverMatrixGlyph_[30]{};
  uint8_t saverMatrixTail_[30]{};
  int16_t saverDriftX_[40]{};
  int16_t saverDriftY_[40]{};
  int8_t saverDriftDx_[40]{};
  int8_t saverDriftDy_[40]{};
  uint8_t saverImportedFrameCount_ = 0;
  uint8_t saverImportedRows_[6]{};
  char saverImportedFrames_[6][14][33]{};
};

}  // namespace skull
