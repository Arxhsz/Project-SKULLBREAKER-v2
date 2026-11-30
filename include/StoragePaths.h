#pragma once

namespace skull::storage_paths {

inline constexpr const char* kWifiRoot = "/wifi";
inline constexpr const char* kWifiCaptures = "/wifi/captures";
inline constexpr const char* kWifiLogs = "/wifi/logs";
inline constexpr const char* kWifiHtml = "/wifi/html";
inline constexpr const char* kBleRoot = "/ble";
inline constexpr const char* kBleCaptures = "/ble/captures";
inline constexpr const char* kBleLogs = "/ble/logs";
inline constexpr const char* kSubGhzRoot = "/subghz";
inline constexpr const char* kSubGhzCaptures = "/subghz/captures";
inline constexpr const char* kSubGhzProfiles = "/subghz/profiles";
inline constexpr const char* kGpsRoot = "/gps";
inline constexpr const char* kGpsTracks = "/gps/tracks";
inline constexpr const char* kGpsLogs = "/gps/logs";
inline constexpr const char* kSystemRoot = "/system";
inline constexpr const char* kSystemSounds = "/system/sounds";
inline constexpr const char* kSystemScreenSavers = "/system/screensavers";
inline constexpr const char* kSystemLed = "/system/led";
inline constexpr const char* kToolsRoot = "/tools";
inline constexpr const char* kToolsGpsRoot = "/tools/gps";
inline constexpr const char* kToolsGpsTracks = "/tools/gps/tracks";
inline constexpr const char* kToolsGpsLogs = "/tools/gps/logs";
inline constexpr const char* kFindMyRoot = "/tools/findmy";
inline constexpr const char* kFindMyKeys = "/tools/findmy/keys";
inline constexpr const char* kIrRoot = "/tools/ir";
inline constexpr const char* kIrRemotes = "/tools/ir/remotes";
inline constexpr const char* kIrCaptures = "/tools/ir/captures";
inline constexpr const char* kRubberDuckyRoot = "/tools/rubberducky";
inline constexpr const char* kRubberDuckyPayloads = "/tools/rubberducky/payloads";
inline constexpr const char* kRubberDuckyDemos = "/tools/rubberducky/payloads/demo";
inline constexpr const char* kRubberDuckyDemoWindows = "/tools/rubberducky/payloads/demo/windows";
inline constexpr const char* kRubberDuckyDemoLinux = "/tools/rubberducky/payloads/demo/linux";
inline constexpr const char* kRubberDuckyDemoMacOs = "/tools/rubberducky/payloads/demo/macos";
inline constexpr const char* kRubberDuckyDemoAndroid = "/tools/rubberducky/payloads/demo/android";
inline constexpr const char* kRubberDuckyDemoIos = "/tools/rubberducky/payloads/demo/ios";
inline constexpr const char* kRubberDuckyLogs = "/tools/rubberducky/logs";

inline constexpr const char* kDefaultLayout[] = {
    kWifiRoot,
    kWifiCaptures,
    kWifiLogs,
    kWifiHtml,
    kBleRoot,
    kBleCaptures,
    kBleLogs,
    kSubGhzRoot,
    kSubGhzCaptures,
    kSubGhzProfiles,
    kGpsRoot,
    kGpsTracks,
    kGpsLogs,
    kSystemRoot,
    kSystemSounds,
    kSystemScreenSavers,
    kSystemLed,
    kToolsRoot,
    kToolsGpsRoot,
    kToolsGpsTracks,
    kToolsGpsLogs,
    kFindMyRoot,
    kFindMyKeys,
    kIrRoot,
    kIrRemotes,
    kIrCaptures,
    kRubberDuckyRoot,
    kRubberDuckyPayloads,
    kRubberDuckyDemos,
    kRubberDuckyDemoWindows,
    kRubberDuckyDemoLinux,
    kRubberDuckyDemoMacOs,
    kRubberDuckyDemoAndroid,
    kRubberDuckyDemoIos,
    kRubberDuckyLogs,
};

inline constexpr unsigned kDefaultLayoutCount =
    sizeof(kDefaultLayout) / sizeof(kDefaultLayout[0]);

}  // namespace skull::storage_paths
