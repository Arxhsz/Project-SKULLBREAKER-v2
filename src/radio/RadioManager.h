#pragma once

#include <stdint.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <WiFi.h>
#include <NimBLEDevice.h>
#include <esp_wifi.h>

namespace skull {
namespace radio {

enum class RadioMode : uint8_t {
  None = 0,
  BleExclusive,
  WifiExclusive,
  HybridFlock,
};

enum class RadioState : uint8_t {
  OFF = 0,
  STOPPING,
  STARTING,
  RUNNING,
  ERROR,
};


// Background BLE service arbitration -----------------------------------------
// A low-priority BLE broadcaster can register here. Foreground BLE/Wi-Fi apps
// suspend it before taking the onboard radio and it is resumed after release.
using BackgroundBleSuspendHook = bool (*)();
using BackgroundBleResumeHook = void (*)();
void registerBackgroundBleService(BackgroundBleSuspendHook suspendHook,
                                  BackgroundBleResumeHook resumeHook);
void clearBackgroundBleService();

// Lifecycle control --------------------------------------------------------
bool prepareBle(bool allowWifi = false);
bool prepareWifi(bool allowBle = false);
bool ensureWifiMode(wifi_mode_t mode);
void markWifiRunning();

bool initBleSafe();
bool stopScannersAndDeinitBle();
bool ensureBleHost();
// Stop the current host, start BLE again, and apply a random static address
// before the advertising objects are created. Used by the owner-accessory
// broadcaster, which has to advertise from its key address.
bool ensureBleIdentity(const uint8_t mac[6]);
// Perform a verified controller-level BLE power cycle for the transition from
// an advertising task to a passive scanner. Transmission implementations are
// not changed; this only rebuilds the host/controller after the owner exits.
bool coldRestartBleForPassiveScan(uint32_t offTimeMs = 300);
// Reinitialize BLE from the currently registered owner task and apply a fresh
// random address before recreating scan/advertising objects.
bool reinitializeBleForOwner(const uint8_t mac[6]);

bool releaseBle();
bool releaseWifi();

// External 2.4 GHz front-end quiet mode -------------------------------------
// Stops the ESP32 onboard Wi-Fi/BLE stacks while an external receive-only
// spectrum survey owns the 2.4 GHz environment. Background BLE services are
// suspended on entry and resumed only when the external survey exits.
bool parkOnboardRadiosForExternalScan();
void releaseOnboardRadiosAfterExternalScan();

// Callers should NOT use these unless absolutely necessary.
NimBLEScan* getScan();
NimBLEAdvertising* getAdvertising();

RadioMode currentMode();
RadioState currentState();

void registerOwnerTask(TaskHandle_t handle);
void unregisterOwnerTask(TaskHandle_t handle);
bool requestOwnerStop(uint32_t timeoutMs);
void confirmShutdown();

const char* lastTransitionLog();

// State Flags Query ---------------------------------------------------------
bool bleStackInitialized();
bool wifiStackStarted();
bool wifiPromiscuousRunning();

// BLE Scanner wrappers ------------------------------------------------------
bool bleScannerIsScanning();
void bleScannerSetInterval(uint16_t interval);
void bleScannerSetWindow(uint16_t window);
void bleScannerSetMaxResults(uint16_t maxResults);
void bleScannerSetCallbacks(NimBLEScanCallbacks* cb, bool deleteCallbacks = true);
void bleScannerSetActiveScan(bool active);
bool bleScannerStart(uint32_t duration, bool is_loop = false);
bool bleScannerStop();
void bleScannerClearResults();
bool bleScannerExists();

// BLE Advertiser wrappers ---------------------------------------------------
bool bleAdvertiserStart(uint32_t duration = 0);
bool bleAdvertiserStop();
bool bleAdvertiserIsAdvertising();
void bleAdvertiserReset();
void bleAdvertiserEnableScanResponse(bool enable);
void bleAdvertiserSetConnectableMode(uint8_t mode);
void bleAdvertiserSetDiscoverableMode(uint8_t mode);
void bleAdvertiserSetMinInterval(uint16_t interval);
void bleAdvertiserSetMaxInterval(uint16_t interval);
bool bleAdvertiserSetData(NimBLEAdvertisementData& data);
bool bleAdvertiserSetScanResponseData(NimBLEAdvertisementData& data);
void bleAdvertiserRefreshData();
bool bleAdvertiserExists();

// BLE Device wrappers -------------------------------------------------------
void bleSetDeviceName(const char* name);
void bleSetPower(int powerDb, NimBLETxPowerType type = NimBLETxPowerType::All);
void bleSetOwnAddrType(uint8_t addrType);
void bleSetOwnAddr(const uint8_t mac[6], uint8_t addrType);

// Wi-Fi wrappers ------------------------------------------------------------
bool wifiSetMode(wifi_mode_t mode);
bool wifiDisconnect(bool wifioff = false, bool eraseap = false);
bool wifiStartSoftAP(const char* ssid, const char* passphrase = "", int channel = 1, int ssid_hidden = 0, int max_connection = 4);
bool wifiConfigSoftAP(IPAddress local_ip, IPAddress gateway, IPAddress subnet);
bool wifiStopSoftAP(bool wifioff = false);
uint8_t wifiGetSoftAPStationNum();
bool wifiSetChannel(uint8_t channel, wifi_second_chan_t secondChan = WIFI_SECOND_CHAN_NONE);
bool wifiGetChannel(uint8_t* primary, wifi_second_chan_t* secondary);
bool wifiSetPowerSave(wifi_ps_type_t psType);
bool wifiSetPromiscuous(bool enable);
bool wifiSetPromiscuousFilter(const wifi_promiscuous_filter_t* filter);
bool wifiSetPromiscuousRxCallback(wifi_promiscuous_cb_t cb);
bool wifiSetMaxTxPower(int8_t power);
esp_err_t wifiTx80211(wifi_interface_t ifx, const void* buffer, int len, bool en_sys_seq = false);

}  // namespace radio
}  // namespace skull
