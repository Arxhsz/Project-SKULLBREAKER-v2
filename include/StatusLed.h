#pragma once

#include <Arduino.h>

namespace skull {

enum class StatusLedContext : uint8_t {
  Idle = 0,
  WifiNavigation,
  SnifferStarting,
  PassiveSniffing,
  ChannelAnalyzer,
  SignalMonitor,
  Error,
  IrMonitor,
  BluetoothNavigation,
  Tools,
  FileManager,
  Storage,
  Gps,
  FindMy,
  RubberDucky,
  AppActive,
  Paused,
};

// A profile identifies the application that owns the LED while Context
// identifies its current phase (navigation, scanning, active, paused, etc.).
// Keeping these separate prevents WiFi, BLE and external 2.4 GHz tools from
// collapsing into the same generic blue scan or orange transmit animation.
enum class StatusLedProfile : uint8_t {
  Default = 0,
  WifiPassive,
  BluetoothPassive,
  SubGhzPassive,
  Ghz24Passive,
  // Individual passive-tool profiles. These stay contiguous so the LED
  // engine can give every app a unique palette and motion signature without
  // duplicating the animation engine for every menu entry.
  WifiProbeSniffer,
  WifiBeaconSniffer,
  WifiChannelAnalyzer,
  WifiDeauthSniffer,
  WifiPacketSniffer,
  WifiHandshakeSniffer,
  WifiApSurvey,
  WifiAllSurvey,
  WifiRawSniffer,
  WifiStationSniffer,
  WifiSignalTracker,
  WifiHiddenSsid,
  WifiSecuritySurvey,
  WifiVendorSurvey,
  BluetoothAnalyzer,
  BluetoothRadar,
  BluetoothSniffer,
  BluetoothAdvMonitor,
  BluetoothAirTagMonitor,
  BluetoothManufacturer,
  BluetoothVendor,
  SubGhzFrequencyAnalyzer,
  SubGhzSignalHunter,
  SubGhzPulseScope,
  SubGhzBandSurvey,
  SubGhzRawMonitor,
  Ghz24SpectrumAnalyzer,
  Ghz24Interference,
  Ghz24Occupancy,
  Ghz24BurstMonitor,
  Ghz24QuietChannels,
  SubGhzJammer,
  SubGhzReplay,
  SubGhzFileTransmit,
  WifiBeacon,
  WifiRickRoll,
  WifiPortal,
  WifiProbeFlood,
  WifiDeauth,
  WifiApClone,
  WifiBadMsg,
  WifiChannelSwitch,
  WifiQuiet,
  WifiAssocSleep,
  WifiSae,
  BluetoothSourApple,
  BluetoothSwiftPair,
  BluetoothSwiftPairMessage,
  BluetoothSamsung,
  BluetoothBeacon,
  BluetoothSpamAll,
  BluetoothSpoofer,
  Ghz24Jammer,
  Ghz24ProtoKill,
  IrReceive,
  IrSavedRemote,
  IrSignalGenerator,
  IrNoiseGenerator,
  RubberDucky,
  FindMy,
  Gps,
  Storage,
  FileManager,
};

enum class StatusLedEvent : uint8_t {
  NewAccessPoint = 0,
  NewStation,
  DeauthObserved,
  EapolObserved,
  TargetChanged,
  Error,
  IrSignal,
  Success,
  Pause,
  Resume,
  Action,
};

struct StatusLedSettings {
  bool enabled = true;
  uint8_t pinMode = 0;  // Compatibility field; GPIO48 is fixed, LED enable controls OFF
  uint8_t brightnessPercent = 30;
  uint8_t idleEffect = 1;     // 0=OFF, 1=SOLID, 2=BREATHE, 3=RAINBOW, 4=CUSTOM
  uint8_t sniffEffect = 2;    // 0=SOLID, 1=PULSE, 2=ACTIVITY, 3=CHANNEL, 4=CUSTOM
  bool eventFlashes = true;
  uint8_t startupEffect = 1;  // 0=OFF, 1=BOOT, 2=PULSE, 3=CHASE, 4=FADE, 5=CUSTOM
  uint8_t errorEffect = 1;    // 0=OFF, 1=RED, 2=TRIPLE, 3=STROBE, 4=CUSTOM
};

void beginStatusLed();
void applyStatusLedSettings(const StatusLedSettings& settings);
StatusLedSettings statusLedSettings();
void serviceStatusLed();
void setStatusLedContext(StatusLedContext context);
void setStatusLedProfile(StatusLedProfile profile);
StatusLedProfile statusLedProfile();
void updateStatusLedWifiActivity(uint16_t packetsPerSecond, uint8_t channel,
                                 int8_t rssi = -127);
// Feed a monotonic per-app activity counter from the UI refresh loop. A
// changed counter produces a short profile-colored energy ripple without
// writing the WS2812 from timing-sensitive packet callbacks.
void updateStatusLedAppActivity(uint32_t activityCounter,
                                uint8_t progressPercent = 255);
void triggerStatusLedEvent(StatusLedEvent event);
void triggerStatusLedStartup();
void testStatusLedEffect();
void testStatusLedErrorEffect();

}  // namespace skull
