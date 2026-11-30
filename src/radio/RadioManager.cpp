#include "radio/RadioManager.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <WiFi.h>
#include <esp_bt.h>
#include <esp_gap_ble_api.h>
#include <esp_heap_caps.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace skull {
namespace radio {

static SemaphoreHandle_t gTxMutex = nullptr;
static unsigned long lastTxTime = 0;
static unsigned long lastWiFiModeChangeTime = 0;
static uint32_t consecutiveTxFailures = 0;
static unsigned long currentTxBackoffMs = 0;
static unsigned long txCircuitBreakerUntil = 0;
static uint32_t successfulFrames = 0;
static uint32_t droppedFrames = 0;


namespace {

static RadioMode gCurrentMode = RadioMode::None;
static RadioMode gRequestedMode = RadioMode::None;
static RadioState gCurrentState = RadioState::OFF;

static NimBLEScan* gScan = nullptr;
static NimBLEAdvertising* gAdvertising = nullptr;

static SemaphoreHandle_t gStateMutex = nullptr;
static SemaphoreHandle_t gShutdownConfirmSem = nullptr;

static TaskHandle_t gOwnerTask = nullptr;
static volatile bool gOwnerStopRequested = false;

static bool gStackInitialized = false;
static bool gWifiStackStarted = false;
static volatile bool gPromiscuousRunning = false;

static NimBLEScanCallbacks* gScanCallbacks = nullptr;
static bool gScanDeleteCallbacks = true;
static bool gScanActive = false;
static uint16_t gScanInterval = 96;
static uint16_t gScanWindow = 80;
static uint16_t gScanMaxResults = 0;

static char gLastLog[512] = {0};
static RadioMode gTransitionPrevMode = RadioMode::None;
static RadioMode gTransitionRequestedMode = RadioMode::None;
static char gTransitionStopAck[48] = "none";
static char gTransitionStopResult[96] = "none";
static uint32_t gTransitionHeapBefore = 0;

static BackgroundBleSuspendHook gBackgroundBleSuspendHook = nullptr;
static BackgroundBleResumeHook gBackgroundBleResumeHook = nullptr;
static bool gBackgroundBleResumePending = false;

bool suspendBackgroundBleForForeground() {
  if (gBackgroundBleSuspendHook == nullptr || gBackgroundBleResumePending) return true;
  const bool suspended = gBackgroundBleSuspendHook();
  if (suspended) {
    gBackgroundBleResumePending = true;
    Serial.println("[RADIO] background BLE service suspended for foreground owner");
  }
  return true;
}

void resumeBackgroundBleAfterForeground() {
  if (!gBackgroundBleResumePending) return;
  gBackgroundBleResumePending = false;
  if (gBackgroundBleResumeHook != nullptr) {
    Serial.println("[RADIO] foreground owner released radio // resuming background BLE service");
    gBackgroundBleResumeHook();
  }
}

// True when this task has dropped the foreground radio completely. The
// background lease can be released only after the state mutex is unlocked,
// because the resume hook is allowed to take that mutex again.
bool foregroundRadioFullyReleasedLocked() {
  return gOwnerTask == nullptr && gCurrentState == RadioState::OFF &&
         !gStackInitialized && !gWifiStackStarted &&
         esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE;
}

void unlockStateResumeIfAbandoned(bool abandonedStart) {
  const bool resume = abandonedStart && foregroundRadioFullyReleasedLocked();
  xSemaphoreGive(gStateMutex);
  if (resume) resumeBackgroundBleAfterForeground();
}

const char* modeName(RadioMode mode) {
  switch (mode) {
    case RadioMode::None: return "OFF";
    case RadioMode::BleExclusive: return "BLE";
    case RadioMode::WifiExclusive: return "WIFI";
    case RadioMode::HybridFlock: return "HYBRID";
  }
  return "UNKNOWN";
}

const char* stateName(RadioState state) {
  switch (state) {
    case RadioState::OFF: return "OFF";
    case RadioState::STOPPING: return "STOPPING";
    case RadioState::STARTING: return "STARTING";
    case RadioState::RUNNING: return "RUNNING";
    case RadioState::ERROR: return "ERROR";
  }
  return "UNKNOWN";
}

void ensureSyncObjects() {
  if (gStateMutex == nullptr) gStateMutex = xSemaphoreCreateMutex();
  if (gShutdownConfirmSem == nullptr) gShutdownConfirmSem = xSemaphoreCreateBinary();
  if (gTxMutex == nullptr) gTxMutex = xSemaphoreCreateMutex();
}

esp_power_level_t toEspPowerLevel(int powerDb) {
  if (powerDb <= -12) return ESP_PWR_LVL_N12;
  if (powerDb <= -9) return ESP_PWR_LVL_N9;
  if (powerDb <= -6) return ESP_PWR_LVL_N6;
  if (powerDb <= -3) return ESP_PWR_LVL_N3;
  if (powerDb <= 0) return ESP_PWR_LVL_N0;
  if (powerDb <= 3) return ESP_PWR_LVL_P3;
  if (powerDb <= 6) return ESP_PWR_LVL_P6;
  return ESP_PWR_LVL_P9;
}

bool transitionStartupActiveLocked() {
  return gCurrentState == RadioState::STARTING || gCurrentState == RadioState::STOPPING;
}

bool waitForControllerStatusLocked(esp_bt_controller_status_t expected,
                                   uint32_t timeoutMs) {
  const uint32_t deadline = millis() + timeoutMs;
  while (esp_bt_controller_get_status() != expected &&
         static_cast<int32_t>(deadline - millis()) > 0) {
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  return esp_bt_controller_get_status() == expected;
}

bool forceBleControllerIdleLocked() {
  esp_bt_controller_status_t status = esp_bt_controller_get_status();

  if (status == ESP_BT_CONTROLLER_STATUS_ENABLED) {
    const esp_err_t disableResult = esp_bt_controller_disable();
    if (disableResult != ESP_OK && disableResult != ESP_ERR_INVALID_STATE) {
      Serial.printf("[RADIO] BLE controller disable failed: 0x%X\n",
                    static_cast<unsigned>(disableResult));
      return false;
    }
    if (!waitForControllerStatusLocked(ESP_BT_CONTROLLER_STATUS_INITED, 1000U) &&
        esp_bt_controller_get_status() != ESP_BT_CONTROLLER_STATUS_IDLE) {
      Serial.printf("[RADIO] BLE controller did not leave ENABLED state; status=%d\n",
                    static_cast<int>(esp_bt_controller_get_status()));
      return false;
    }
    status = esp_bt_controller_get_status();
  }

  if (status == ESP_BT_CONTROLLER_STATUS_INITED) {
    const esp_err_t deinitResult = esp_bt_controller_deinit();
    if (deinitResult != ESP_OK && deinitResult != ESP_ERR_INVALID_STATE) {
      Serial.printf("[RADIO] BLE controller deinit failed: 0x%X\n",
                    static_cast<unsigned>(deinitResult));
      return false;
    }
  }

  if (!waitForControllerStatusLocked(ESP_BT_CONTROLLER_STATUS_IDLE, 1000U)) {
    Serial.printf("[RADIO] BLE controller failed to reach IDLE; status=%d\n",
                  static_cast<int>(esp_bt_controller_get_status()));
    return false;
  }

  return true;
}

void clearBleCachesLocked(bool clearScanCache) {
  gScan = nullptr;
  gAdvertising = nullptr;
  if (clearScanCache) {
    gScanCallbacks = nullptr;
    gScanDeleteCallbacks = true;
    gScanActive = false;
    gScanInterval = 96;
    gScanWindow = 80;
    gScanMaxResults = 0;
  }
}

void beginTransitionLocked(RadioMode requested) {
  gTransitionPrevMode = gCurrentMode;
  gTransitionRequestedMode = requested;
  gTransitionHeapBefore = esp_get_free_heap_size();
  std::snprintf(gTransitionStopAck, sizeof(gTransitionStopAck), "%s", "none");
  std::snprintf(gTransitionStopResult, sizeof(gTransitionStopResult), "%s", "none");
  gRequestedMode = requested;
}

void logTransitionLocked(const char* outcome) {
  const TaskHandle_t currentTask = xTaskGetCurrentTaskHandle();
  const esp_bt_controller_status_t controller = esp_bt_controller_get_status();
  const uint32_t heapAfter = esp_get_free_heap_size();
  std::snprintf(
      gLastLog, sizeof(gLastLog),
      "task=%p owner=%p prev=%s requested=%s state=%s ack=%s stop=%s btctl=%d "
      "ble_init=%d wifi_start=%d promis=%d heap=%u->%u outcome=%s",
      currentTask, gOwnerTask, modeName(gTransitionPrevMode), modeName(gTransitionRequestedMode),
      stateName(gCurrentState), gTransitionStopAck, gTransitionStopResult,
      static_cast<int>(controller), static_cast<int>(gStackInitialized),
      static_cast<int>(gWifiStackStarted), static_cast<int>(gPromiscuousRunning),
      static_cast<unsigned>(gTransitionHeapBefore), static_cast<unsigned>(heapAfter), outcome);
  Serial.printf("[RADIO] %s\n", gLastLog);
}

void markTransitionRunningLocked() {
  gCurrentMode = gRequestedMode;
  gCurrentState = RadioState::RUNNING;
  logTransitionLocked("SUCCESS");
}

void stopWifiInternalLocked() {
  const esp_err_t cbErr = esp_wifi_set_promiscuous_rx_cb(nullptr);
  if (cbErr != ESP_OK && cbErr != ESP_ERR_WIFI_NOT_INIT) {
    Serial.printf("[RADIO] WiFi callback clear returned 0x%X\n", static_cast<unsigned>(cbErr));
  }

  const esp_err_t promiscErr = esp_wifi_set_promiscuous(false);
  if (promiscErr != ESP_OK && promiscErr != ESP_ERR_WIFI_NOT_INIT) {
    Serial.printf("[RADIO] WiFi promiscuous disable returned 0x%X\n", static_cast<unsigned>(promiscErr));
  }
  gPromiscuousRunning = false;

  wifi_promiscuous_filter_t filter{};
  const esp_err_t filterErr = esp_wifi_set_promiscuous_filter(&filter);
  if (filterErr != ESP_OK && filterErr != ESP_ERR_WIFI_NOT_INIT) {
    Serial.printf("[RADIO] WiFi filter clear returned 0x%X\n", static_cast<unsigned>(filterErr));
  }

  WiFi.softAPdisconnect(true);
  WiFi.disconnect(true, false);
  WiFi.scanDelete();

  // disconnect(true) deinits when it disables the last interface. A later
  // esp_wifi_deinit() runs that teardown again and leaves the Arduino driver
  // flags set. WiFi.mode(OFF) is the single remaining teardown: it shuts the
  // driver down when those calls left it up, and it does not deinit again
  // when they already did.
  if (!WiFi.mode(WIFI_OFF)) {
    Serial.println("[RADIO] WiFi mode OFF failed during stop");
  }
  gWifiStackStarted = false;
  vTaskDelay(pdMS_TO_TICKS(35));
}

bool stopBleInternalLocked(bool clearScanCache) {
  bool scanStopped = true;
  bool advStopped = true;

  if (gScan != nullptr) {
    if (gScan->isScanning()) scanStopped = gScan->stop();
    gScan->clearResults();
    gScan->setScanCallbacks(nullptr, false);
  }

  if (gAdvertising != nullptr) {
    if (gAdvertising->isAdvertising()) advStopped = gAdvertising->stop();
    NimBLEAdvertisementData emptyAdv;
    NimBLEAdvertisementData emptyScan;
    gAdvertising->setAdvertisementData(emptyAdv);
    gAdvertising->setScanResponseData(emptyScan);
    gAdvertising->enableScanResponse(false);
    gAdvertising->setConnectableMode(BLE_GAP_CONN_MODE_UND);
    gAdvertising->setDiscoverableMode(BLE_GAP_DISC_MODE_GEN);
    gAdvertising->reset();
  }

  std::snprintf(gTransitionStopResult, sizeof(gTransitionStopResult),
                "scan_stop=%s adv_stop=%s",
                scanStopped ? "ok" : "fail", advStopped ? "ok" : "fail");

  bool hostStopped = true;
  if (gStackInitialized || NimBLEDevice::isInitialized()) {
    hostStopped = NimBLEDevice::deinit(true);
    if (!hostStopped) {
      Serial.println("[RADIO] NimBLE host deinit busy; retrying before controller shutdown");
      vTaskDelay(pdMS_TO_TICKS(120));
      hostStopped = NimBLEDevice::deinit(true);
    }
    if (!hostStopped) {
      Serial.println("[RADIO] NimBLE host would not stop; controller shutdown aborted safely");
      return false;
    }
    gStackInitialized = false;
  }

  // NimBLEDevice::deinit(true) normally tears down the ESP32-S3 controller as
  // well. Verify that result and finish the disable/deinit sequence explicitly
  // if a failed GAP procedure left the controller partially alive.
  const bool controllerIdle = forceBleControllerIdleLocked();
  if (!controllerIdle) return false;

  clearBleCachesLocked(clearScanCache);
  vTaskDelay(pdMS_TO_TICKS(80));
  return true;
}

void rollbackToOffLocked(const char* reason, bool stopBle, bool stopWifi, bool clearScanCache) {
  if (stopBle && gOwnerTask == nullptr) stopBleInternalLocked(clearScanCache);
  if (stopWifi && gOwnerTask == nullptr) stopWifiInternalLocked();
  gRequestedMode = RadioMode::None;
  gCurrentMode = RadioMode::None;
  gCurrentState = RadioState::OFF;
  logTransitionLocked(reason);
}

bool requestOwnerStopUnlocked(uint32_t timeoutMs) {
  ensureSyncObjects();

  TaskHandle_t taskToNotify = nullptr;
  TaskHandle_t currentTask = xTaskGetCurrentTaskHandle();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;

  taskToNotify = gOwnerTask;
  if (taskToNotify == nullptr) {
    std::snprintf(gTransitionStopAck, sizeof(gTransitionStopAck), "%s", "no-owner");
    xSemaphoreGive(gStateMutex);
    return true;
  }

  if (taskToNotify == currentTask) {
    std::snprintf(gTransitionStopAck, sizeof(gTransitionStopAck), "%s", "self-skip");
    Serial.printf("[RADIO] requestOwnerStop skipped self-stop task=%p owner=%p\n",
                  currentTask, taskToNotify);
    xSemaphoreGive(gStateMutex);
    return true;
  }

  gOwnerStopRequested = true;
  xSemaphoreTake(gShutdownConfirmSem, 0);
  xSemaphoreGive(gStateMutex);

  xTaskNotify(taskToNotify, 1, eSetValueWithOverwrite);

  if (xSemaphoreTake(gShutdownConfirmSem, pdMS_TO_TICKS(timeoutMs)) == pdTRUE) {
    if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) == pdTRUE) {
      std::snprintf(gTransitionStopAck, sizeof(gTransitionStopAck), "%s", "task-exited");
      xSemaphoreGive(gStateMutex);
    }
    return true;
  }

  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) == pdTRUE) {
    std::snprintf(gTransitionStopAck, sizeof(gTransitionStopAck), "%s", "timeout");
    gCurrentState = RadioState::ERROR;
    xSemaphoreGive(gStateMutex);
  }
  Serial.printf("[RADIO] owner stop timeout current=%p owner=%p requested=%s\n",
                currentTask, taskToNotify, modeName(gRequestedMode));
  return false;
}

bool initBleHostLocked() {
  if (gStackInitialized) {
    gScan = NimBLEDevice::getScan();
    gAdvertising = NimBLEDevice::getAdvertising();
    if (gScan != nullptr) {
      gScan->setActiveScan(gScanActive);
      gScan->setInterval(gScanInterval);
      gScan->setWindow(gScanWindow);
      gScan->setMaxResults(gScanMaxResults);
      if (gScanCallbacks != nullptr) gScan->setScanCallbacks(gScanCallbacks, gScanDeleteCallbacks);
    }
    markTransitionRunningLocked();
    return true;
  }

  if (!NimBLEDevice::init("")) {
    gCurrentState = RadioState::ERROR;
    // Init can return after the controller is enabled and before NimBLE marks
    // itself initialized. Idle that controller before the failure unwind.
    rollbackToOffLocked("ROLLBACK: BLE init failed", true, false, false);
    return false;
  }

  gStackInitialized = true;
  vTaskDelay(pdMS_TO_TICKS(150));

  gScan = NimBLEDevice::getScan();
  gAdvertising = NimBLEDevice::getAdvertising();
  if (gScan == nullptr || gAdvertising == nullptr) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: BLE engine missing", true, false, true);
    return false;
  }

  gScan->setActiveScan(gScanActive);
  gScan->setInterval(gScanInterval);
  gScan->setWindow(gScanWindow);
  gScan->setMaxResults(gScanMaxResults);
  if (gScanCallbacks != nullptr) gScan->setScanCallbacks(gScanCallbacks, gScanDeleteCallbacks);

  markTransitionRunningLocked();
  return true;
}

bool coldRestartBleLocked(uint32_t offTimeMs, bool clearScanConfiguration) {
  gCurrentState = RadioState::STOPPING;
  if (!stopBleInternalLocked(clearScanConfiguration)) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: BLE host/controller shutdown failed",
                        false, false, clearScanConfiguration);
    return false;
  }

  if (esp_bt_controller_get_status() != ESP_BT_CONTROLLER_STATUS_IDLE) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: BLE controller would not power off",
                        false, false, clearScanConfiguration);
    return false;
  }

  gRequestedMode = RadioMode::None;
  gCurrentMode = RadioMode::None;
  gCurrentState = RadioState::OFF;
  logTransitionLocked("SUCCESS: BLE COLD OFF");

  const uint32_t quietMs = std::max<uint32_t>(offTimeMs, 200U);
  vTaskDelay(pdMS_TO_TICKS(quietMs));

  beginTransitionLocked(RadioMode::BleExclusive);
  gCurrentState = RadioState::STARTING;
  logTransitionLocked("BEGIN BLE COLD ON");

  if (!NimBLEDevice::init("")) {
    gStackInitialized = false;
    clearBleCachesLocked(clearScanConfiguration);
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: BLE cold init failed", true, false, false);
    return false;
  }

  gStackInitialized = true;

  // Advertising placeholders deliberately use random addresses while active.
  // Passive scanners return to the controller's public identity after the
  // cold restart so no advertising-session identity leaks into scan startup.
  if (!NimBLEDevice::setOwnAddrType(BLE_OWN_ADDR_PUBLIC)) {
    stopBleInternalLocked(clearScanConfiguration);
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: BLE passive address reset failed",
                        false, false, clearScanConfiguration);
    return false;
  }

  gScan = NimBLEDevice::getScan();
  gAdvertising = NimBLEDevice::getAdvertising();
  if (gScan == nullptr || gAdvertising == nullptr) {
    stopBleInternalLocked(clearScanConfiguration);
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: BLE cold engines missing", false, false,
                        clearScanConfiguration);
    return false;
  }

  gScan->setActiveScan(gScanActive);
  gScan->setInterval(gScanInterval);
  gScan->setWindow(gScanWindow);
  gScan->setMaxResults(gScanMaxResults);
  if (gScanCallbacks != nullptr) {
    gScan->setScanCallbacks(gScanCallbacks, gScanDeleteCallbacks);
  }

  gCurrentMode = RadioMode::BleExclusive;
  gCurrentState = RadioState::RUNNING;
  logTransitionLocked("SUCCESS: BLE COLD ON + HOST SYNC");
  return true;
}

}  // namespace

void registerBackgroundBleService(BackgroundBleSuspendHook suspendHook,
                                  BackgroundBleResumeHook resumeHook) {
  gBackgroundBleSuspendHook = suspendHook;
  gBackgroundBleResumeHook = resumeHook;
}

void clearBackgroundBleService() {
  gBackgroundBleSuspendHook = nullptr;
  gBackgroundBleResumeHook = nullptr;
  gBackgroundBleResumePending = false;
}

bool prepareBle(bool allowWifi) {
  suspendBackgroundBleForForeground();
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) { resumeBackgroundBleAfterForeground(); return false; }

  beginTransitionLocked(allowWifi ? RadioMode::HybridFlock : RadioMode::BleExclusive);
  gCurrentState = (gCurrentMode == RadioMode::None && !gWifiStackStarted)
                      ? RadioState::STARTING
                      : RadioState::STOPPING;
  logTransitionLocked("BEGIN BLE TRANSITION");
  xSemaphoreGive(gStateMutex);

  if (!requestOwnerStopUnlocked(5000)) {
    if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) == pdTRUE) {
      logTransitionLocked("ROLLBACK: owner task stop timeout");
      xSemaphoreGive(gStateMutex);
    }
    resumeBackgroundBleAfterForeground();
    return false;
  }

  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) { resumeBackgroundBleAfterForeground(); return false; }
  if (!allowWifi && gWifiStackStarted) {
    stopWifiInternalLocked();
    std::snprintf(gTransitionStopResult, sizeof(gTransitionStopResult), "%s", "wifi-stopped");
  }
  gCurrentState = RadioState::STARTING;
  xSemaphoreGive(gStateMutex);
  return true;
}

bool prepareWifi(bool allowBle) {
  suspendBackgroundBleForForeground();
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) { resumeBackgroundBleAfterForeground(); return false; }

  beginTransitionLocked(allowBle ? RadioMode::HybridFlock : RadioMode::WifiExclusive);
  gCurrentState = (gCurrentMode == RadioMode::None && !gStackInitialized)
                      ? RadioState::STARTING
                      : RadioState::STOPPING;
  logTransitionLocked("BEGIN WIFI TRANSITION");
  xSemaphoreGive(gStateMutex);

  if (!requestOwnerStopUnlocked(5000)) {
    if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) == pdTRUE) {
      logTransitionLocked("ROLLBACK: owner task stop timeout");
      xSemaphoreGive(gStateMutex);
    }
    resumeBackgroundBleAfterForeground();
    return false;
  }

  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) { resumeBackgroundBleAfterForeground(); return false; }
  if (!allowBle && gStackInitialized && !stopBleInternalLocked(true)) {
    gRequestedMode = RadioMode::None;
    gCurrentMode = gStackInitialized ? RadioMode::BleExclusive : RadioMode::None;
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: BLE controller did not stop for WiFi");
    xSemaphoreGive(gStateMutex);
    resumeBackgroundBleAfterForeground();
    return false;
  }
  gCurrentState = RadioState::STARTING;
  xSemaphoreGive(gStateMutex);
  return true;
}

bool ensureWifiMode(wifi_mode_t mode) {
  if (!prepareWifi(false)) return false;
  return wifiSetMode(mode);
}

void markWifiRunning() {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  if (gCurrentState == RadioState::STARTING) markTransitionRunningLocked();
  xSemaphoreGive(gStateMutex);
}

bool initBleSafe() {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  const bool ok = initBleHostLocked();
  // prepareBle already suspended the background service. A failed host start
  // rolls the foreground radio back to OFF and has no later release call.
  unlockStateResumeIfAbandoned(!ok);
  return ok;
}

bool stopScannersAndDeinitBle() {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  if (gOwnerTask != nullptr) {
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: BLE deinit blocked by owner task");
    xSemaphoreGive(gStateMutex);
    return false;
  }

  beginTransitionLocked(RadioMode::None);
  gCurrentState = RadioState::STOPPING;
  stopBleInternalLocked(true);
  gRequestedMode = RadioMode::None;
  gCurrentMode = RadioMode::None;
  gCurrentState = RadioState::OFF;
  logTransitionLocked("SUCCESS");
  xSemaphoreGive(gStateMutex);
  return true;
}

bool ensureBleHost() {
  if (!prepareBle(false)) return false;
  return initBleSafe();
}

bool ensureBleIdentity(const uint8_t mac[6]) {
  if (mac == nullptr) return false;
  if (!prepareBle(false)) return false;
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) {
    resumeBackgroundBleAfterForeground();
    return false;
  }

  if (gStackInitialized || NimBLEDevice::isInitialized()) {
    stopBleInternalLocked(true);
  }
  if (gWifiStackStarted) {
    stopWifiInternalLocked();
  } else {
    WiFi.mode(WIFI_OFF);
  }
  vTaskDelay(pdMS_TO_TICKS(20));

  gRequestedMode = RadioMode::BleExclusive;
  gCurrentMode = RadioMode::None;
  gCurrentState = RadioState::STARTING;
  if (!NimBLEDevice::init("")) {
    gStackInitialized = false;
    clearBleCachesLocked(true);
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: Find My BLE init failed");
    xSemaphoreGive(gStateMutex);
    resumeBackgroundBleAfterForeground();
    return false;
  }

  gStackInitialized = true;
  const bool ownTypeSet = NimBLEDevice::setOwnAddrType(BLE_OWN_ADDR_RANDOM);
  const bool ownAddrSet = NimBLEDevice::setOwnAddr(
      NimBLEAddress(mac, BLE_ADDR_RANDOM));
  if (!ownTypeSet || !ownAddrSet) {
    NimBLEDevice::deinit(true);
    gStackInitialized = false;
    clearBleCachesLocked(true);
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: Find My address rejected");
    xSemaphoreGive(gStateMutex);
    resumeBackgroundBleAfterForeground();
    return false;
  }

  gScan = NimBLEDevice::getScan();
  gAdvertising = NimBLEDevice::getAdvertising();
  if (gScan == nullptr || gAdvertising == nullptr) {
    NimBLEDevice::deinit(true);
    gStackInitialized = false;
    clearBleCachesLocked(true);
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: Find My BLE engines missing");
    xSemaphoreGive(gStateMutex);
    resumeBackgroundBleAfterForeground();
    return false;
  }

  gCurrentMode = RadioMode::BleExclusive;
  gCurrentState = RadioState::RUNNING;
  markTransitionRunningLocked();
  logTransitionLocked("SUCCESS: Find My BLE identity ready");
  xSemaphoreGive(gStateMutex);
  return true;
}

bool coldRestartBleForPassiveScan(uint32_t offTimeMs) {
  ensureSyncObjects();

  // A real cold restart is only safe after the advertising owner has exited.
  if (!requestOwnerStopUnlocked(5000U)) {
    if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) == pdTRUE) {
      beginTransitionLocked(RadioMode::None);
      gCurrentState = RadioState::ERROR;
      logTransitionLocked("ROLLBACK: BLE cold restart owner timeout");
      xSemaphoreGive(gStateMutex);
    }
    return false;
  }

  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  if (gOwnerTask != nullptr) {
    beginTransitionLocked(RadioMode::None);
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: BLE cold restart still has owner");
    xSemaphoreGive(gStateMutex);
    return false;
  }

  beginTransitionLocked(RadioMode::BleExclusive);
  const bool restarted = coldRestartBleLocked(offTimeMs, true);
  unlockStateResumeIfAbandoned(!restarted);
  return restarted;
}

bool reinitializeBleForOwner(const uint8_t mac[6]) {
  if (mac == nullptr) return false;
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;

  const TaskHandle_t currentTask = xTaskGetCurrentTaskHandle();
  if (gOwnerTask != currentTask) {
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: BLE owner reinit rejected");
    xSemaphoreGive(gStateMutex);
    return false;
  }

  // This is the proven V1 Swift Pair lifecycle, kept inside RadioManager so V2
  // never retains stale scan/advertising pointers after NimBLE deinitializes.
  beginTransitionLocked(RadioMode::BleExclusive);
  gCurrentState = RadioState::STOPPING;

  bool scanStopped = true;
  bool advStopped = true;
  if (gScan != nullptr) {
    if (gScan->isScanning()) scanStopped = gScan->stop();
    gScan->clearResults();
    gScan->setScanCallbacks(nullptr, false);
  }
  if (gAdvertising != nullptr && gAdvertising->isAdvertising()) {
    advStopped = gAdvertising->stop();
  }
  std::snprintf(gTransitionStopResult, sizeof(gTransitionStopResult),
                "v1_scan=%s v1_adv=%s",
                scanStopped ? "ok" : "fail", advStopped ? "ok" : "fail");

  if (gStackInitialized || NimBLEDevice::isInitialized()) {
    NimBLEDevice::deinit(true);
    gStackInitialized = false;
  }
  clearBleCachesLocked(true);
  vTaskDelay(pdMS_TO_TICKS(15));  // Exact V1 inter-host delay.

  if (gWifiStackStarted) {
    stopWifiInternalLocked();
  } else {
    WiFi.mode(WIFI_OFF);
  }

  gRequestedMode = RadioMode::BleExclusive;
  gCurrentMode = RadioMode::None;
  gCurrentState = RadioState::STARTING;

  if (!NimBLEDevice::init("")) {
    gStackInitialized = false;
    clearBleCachesLocked(true);
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: V1 BLE reinit failed");
    xSemaphoreGive(gStateMutex);
    return false;
  }

  gStackInitialized = true;

  // Exact V1 address rule: random static, locally administered, unicast.
  const bool ownTypeSet = NimBLEDevice::setOwnAddrType(BLE_OWN_ADDR_RANDOM);
  const bool ownAddrSet = NimBLEDevice::setOwnAddr(
      NimBLEAddress(mac, BLE_ADDR_RANDOM));
  if (!ownTypeSet || !ownAddrSet) {
    NimBLEDevice::deinit(true);
    gStackInitialized = false;
    clearBleCachesLocked(true);
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: V1 random address rejected");
    xSemaphoreGive(gStateMutex);
    return false;
  }

  gScan = NimBLEDevice::getScan();
  gAdvertising = NimBLEDevice::getAdvertising();
  if (gScan == nullptr || gAdvertising == nullptr) {
    NimBLEDevice::deinit(true);
    gStackInitialized = false;
    clearBleCachesLocked(true);
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: V1 BLE engines missing");
    xSemaphoreGive(gStateMutex);
    return false;
  }

  gScan->setActiveScan(gScanActive);
  gScan->setInterval(gScanInterval);
  gScan->setWindow(gScanWindow);
  gScan->setMaxResults(gScanMaxResults);
  if (gScanCallbacks != nullptr) {
    gScan->setScanCallbacks(gScanCallbacks, gScanDeleteCallbacks);
  }

  gCurrentMode = RadioMode::BleExclusive;
  markTransitionRunningLocked();
  logTransitionLocked("SUCCESS: V1 owner BLE identity reinitialized");
  xSemaphoreGive(gStateMutex);
  return true;
}

bool releaseBle() {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  if (gOwnerTask != nullptr) {
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: releaseBle blocked by owner task");
    xSemaphoreGive(gStateMutex);
    return false;
  }

  beginTransitionLocked(RadioMode::None);
  gCurrentState = RadioState::STOPPING;
  const bool stopped = stopBleInternalLocked(true);
  gRequestedMode = RadioMode::None;
  gCurrentMode = stopped ? RadioMode::None : RadioMode::BleExclusive;
  gCurrentState = stopped ? RadioState::OFF : RadioState::ERROR;
  logTransitionLocked(stopped ? "SUCCESS" : "ROLLBACK: BLE release incomplete");
  xSemaphoreGive(gStateMutex);
  if (stopped) resumeBackgroundBleAfterForeground();
  return stopped;
}

bool releaseWifi() {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  if (gOwnerTask != nullptr) {
    gCurrentState = RadioState::ERROR;
    logTransitionLocked("ROLLBACK: releaseWifi blocked by owner task");
    xSemaphoreGive(gStateMutex);
    return false;
  }

  beginTransitionLocked(RadioMode::None);
  gCurrentState = RadioState::STOPPING;
  stopWifiInternalLocked();
  gRequestedMode = RadioMode::None;
  gCurrentMode = RadioMode::None;
  gCurrentState = RadioState::OFF;
  logTransitionLocked("SUCCESS");
  xSemaphoreGive(gStateMutex);
  resumeBackgroundBleAfterForeground();
  return true;
}

bool parkOnboardRadiosForExternalScan() {
  suspendBackgroundBleForForeground();
  ensureSyncObjects();

  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) {
    resumeBackgroundBleAfterForeground();
    return false;
  }

  beginTransitionLocked(RadioMode::None);
  gCurrentState = RadioState::STOPPING;
  logTransitionLocked("BEGIN EXTERNAL 2.4GHZ QUIET MODE");
  xSemaphoreGive(gStateMutex);

  if (!requestOwnerStopUnlocked(5000U)) {
    if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) == pdTRUE) {
      gCurrentState = RadioState::ERROR;
      logTransitionLocked("ROLLBACK: external scan owner timeout");
      xSemaphoreGive(gStateMutex);
    }
    resumeBackgroundBleAfterForeground();
    return false;
  }

  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) {
    resumeBackgroundBleAfterForeground();
    return false;
  }

  bool ok = true;
  if (gStackInitialized || esp_bt_controller_get_status() != ESP_BT_CONTROLLER_STATUS_IDLE) {
    ok = stopBleInternalLocked(true) && ok;
  }

  if (gWifiStackStarted) {
    stopWifiInternalLocked();
  } else {
    WiFi.softAPdisconnect(true);
    WiFi.disconnect(true, false);
    WiFi.scanDelete();
    WiFi.mode(WIFI_OFF);
  }

  gRequestedMode = RadioMode::None;
  gCurrentMode = RadioMode::None;
  gCurrentState = ok ? RadioState::OFF : RadioState::ERROR;
  logTransitionLocked(ok ? "SUCCESS: EXTERNAL 2.4GHZ QUIET"
                         : "PARTIAL: EXTERNAL 2.4GHZ QUIET");
  xSemaphoreGive(gStateMutex);

  // The external scanner owns the quiet-mode lease even if the controller
  // reported a partial shutdown. Keeping the background service suspended is
  // safer than immediately reintroducing local 2.4 GHz traffic. The lease is
  // released explicitly when the external survey exits.
  return true;
}

void releaseOnboardRadiosAfterExternalScan() {
  resumeBackgroundBleAfterForeground();
}

NimBLEScan* getScan() {
  return gStackInitialized ? gScan : nullptr;
}

NimBLEAdvertising* getAdvertising() {
  return gStackInitialized ? gAdvertising : nullptr;
}

RadioMode currentMode() { return gCurrentMode; }
RadioState currentState() { return gCurrentState; }

void registerOwnerTask(TaskHandle_t handle) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  gOwnerTask = handle;
  gOwnerStopRequested = false;
  xSemaphoreTake(gShutdownConfirmSem, 0);
  Serial.printf("[RADIO] owner registered current=%p owner=%p mode=%s state=%s heap=%u\n",
                xTaskGetCurrentTaskHandle(), gOwnerTask, modeName(gCurrentMode),
                stateName(gCurrentState), static_cast<unsigned>(esp_get_free_heap_size()));
  xSemaphoreGive(gStateMutex);
}

void unregisterOwnerTask(TaskHandle_t handle) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  if (gOwnerTask == handle) {
    gOwnerTask = nullptr;
    gOwnerStopRequested = false;
  }
  xSemaphoreGive(gStateMutex);
}

bool requestOwnerStop(uint32_t timeoutMs) {
  return requestOwnerStopUnlocked(timeoutMs);
}

void confirmShutdown() {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) == pdTRUE) {
    Serial.printf("[RADIO] shutdown ack current=%p owner=%p requested=%s state=%s heap=%u\n",
                  xTaskGetCurrentTaskHandle(), gOwnerTask, modeName(gRequestedMode),
                  stateName(gCurrentState), static_cast<unsigned>(esp_get_free_heap_size()));
    gOwnerStopRequested = false;
    if (gOwnerTask == xTaskGetCurrentTaskHandle()) gOwnerTask = nullptr;
    xSemaphoreGive(gStateMutex);
  }
  xSemaphoreGive(gShutdownConfirmSem);
}

const char* lastTransitionLog() { return gLastLog; }

bool bleStackInitialized() { return gStackInitialized; }
bool wifiStackStarted() { return gWifiStackStarted; }
bool wifiPromiscuousRunning() { return gPromiscuousRunning; }

bool bleScannerIsScanning() {
  return gScan != nullptr && gScan->isScanning();
}

void bleScannerSetInterval(uint16_t interval) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  gScanInterval = interval;
  if (gScan != nullptr) gScan->setInterval(interval);
  xSemaphoreGive(gStateMutex);
}

void bleScannerSetWindow(uint16_t window) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  gScanWindow = window;
  if (gScan != nullptr) gScan->setWindow(window);
  xSemaphoreGive(gStateMutex);
}

void bleScannerSetMaxResults(uint16_t maxResults) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  gScanMaxResults = maxResults;
  if (gScan != nullptr) gScan->setMaxResults(maxResults);
  xSemaphoreGive(gStateMutex);
}

void bleScannerSetCallbacks(NimBLEScanCallbacks* cb, bool deleteCallbacks) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  gScanCallbacks = cb;
  gScanDeleteCallbacks = deleteCallbacks;
  if (gScan != nullptr) gScan->setScanCallbacks(cb, deleteCallbacks);
  xSemaphoreGive(gStateMutex);
}

void bleScannerSetActiveScan(bool active) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  gScanActive = active;
  if (gScan != nullptr) gScan->setActiveScan(active);
  xSemaphoreGive(gStateMutex);
}

bool bleScannerStart(uint32_t duration, bool is_loop) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  if (gScan == nullptr) {
    xSemaphoreGive(gStateMutex);
    return false;
  }

  bool started = gScan->start(duration, is_loop);
  if (started) {
    if (gCurrentState == RadioState::STARTING) markTransitionRunningLocked();
    xSemaphoreGive(gStateMutex);
    return true;
  }

  Serial.println("[RADIO] BLE scan start failed; performing verified cold restart");
  beginTransitionLocked(RadioMode::BleExclusive);
  if (!coldRestartBleLocked(350U, false)) {
    unlockStateResumeIfAbandoned(true);
    return false;
  }

  started = gScan->start(duration, is_loop);
  if (!started) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: BLE recovery start failed", true, false, true);
    unlockStateResumeIfAbandoned(true);
    return false;
  }

  if (gCurrentState == RadioState::STARTING) markTransitionRunningLocked();
  logTransitionLocked("SUCCESS: BLE scan recovery");
  xSemaphoreGive(gStateMutex);
  return true;
}

bool bleScannerStop() {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  bool ok = false;
  if (gScan != nullptr) ok = gScan->stop();
  xSemaphoreGive(gStateMutex);
  return ok;
}

void bleScannerClearResults() {
  if (gScan != nullptr) gScan->clearResults();
}

bool bleScannerExists() {
  return gScan != nullptr;
}

bool bleAdvertiserStart(uint32_t duration) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  bool ok = false;
  if (gAdvertising != nullptr) ok = gAdvertising->start(duration);
  if (ok && gCurrentState == RadioState::STARTING) markTransitionRunningLocked();
  xSemaphoreGive(gStateMutex);
  return ok;
}

bool bleAdvertiserStop() {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  bool ok = false;
  if (gAdvertising != nullptr) ok = gAdvertising->stop();
  xSemaphoreGive(gStateMutex);
  return ok;
}

bool bleAdvertiserIsAdvertising() {
  return gAdvertising != nullptr && gAdvertising->isAdvertising();
}

void bleAdvertiserReset() {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  if (gAdvertising != nullptr) {
    if (gAdvertising->isAdvertising()) gAdvertising->stop();
    NimBLEAdvertisementData emptyAdv;
    NimBLEAdvertisementData emptyScan;
    gAdvertising->setAdvertisementData(emptyAdv);
    gAdvertising->setScanResponseData(emptyScan);
    gAdvertising->enableScanResponse(false);
    gAdvertising->setConnectableMode(BLE_GAP_CONN_MODE_UND);
    gAdvertising->setDiscoverableMode(BLE_GAP_DISC_MODE_GEN);
    gAdvertising->reset();
  }
  xSemaphoreGive(gStateMutex);
}

void bleAdvertiserEnableScanResponse(bool enable) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  if (gAdvertising != nullptr) gAdvertising->enableScanResponse(enable);
  xSemaphoreGive(gStateMutex);
}

void bleAdvertiserSetConnectableMode(uint8_t mode) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  if (gAdvertising != nullptr) gAdvertising->setConnectableMode(mode);
  xSemaphoreGive(gStateMutex);
}

void bleAdvertiserSetDiscoverableMode(uint8_t mode) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  if (gAdvertising != nullptr) gAdvertising->setDiscoverableMode(mode);
  xSemaphoreGive(gStateMutex);
}

void bleAdvertiserSetMinInterval(uint16_t interval) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  if (gAdvertising != nullptr) gAdvertising->setMinInterval(interval);
  xSemaphoreGive(gStateMutex);
}

void bleAdvertiserSetMaxInterval(uint16_t interval) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  if (gAdvertising != nullptr) gAdvertising->setMaxInterval(interval);
  xSemaphoreGive(gStateMutex);
}

bool bleAdvertiserSetData(NimBLEAdvertisementData& data) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  bool ok = false;
  if (gAdvertising != nullptr) ok = gAdvertising->setAdvertisementData(data);
  xSemaphoreGive(gStateMutex);
  return ok;
}

bool bleAdvertiserSetScanResponseData(NimBLEAdvertisementData& data) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  bool ok = false;
  if (gAdvertising != nullptr) ok = gAdvertising->setScanResponseData(data);
  xSemaphoreGive(gStateMutex);
  return ok;
}

void bleAdvertiserRefreshData() {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  if (gAdvertising != nullptr) gAdvertising->refreshAdvertisingData();
  xSemaphoreGive(gStateMutex);
}

bool bleAdvertiserExists() {
  return gAdvertising != nullptr;
}

void bleSetDeviceName(const char* name) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  NimBLEDevice::setDeviceName(name);
  xSemaphoreGive(gStateMutex);
}

void bleSetPower(int powerDb, NimBLETxPowerType type) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  NimBLEDevice::setPower(powerDb, type);
  const esp_power_level_t level = toEspPowerLevel(powerDb);
  switch (type) {
    case NimBLETxPowerType::Advertise:
      esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_ADV, level);
      break;
    case NimBLETxPowerType::Scan:
      esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_SCAN, level);
      break;
    case NimBLETxPowerType::All:
    default:
      esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_DEFAULT, level);
      esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_ADV, level);
      esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_SCAN, level);
      break;
  }
  xSemaphoreGive(gStateMutex);
}

void bleSetOwnAddrType(uint8_t addrType) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  NimBLEDevice::setOwnAddrType(addrType);
  xSemaphoreGive(gStateMutex);
}

void bleSetOwnAddr(const uint8_t mac[6], uint8_t addrType) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return;
  NimBLEDevice::setOwnAddr(NimBLEAddress(mac, addrType));
  xSemaphoreGive(gStateMutex);
}

bool wifiSetMode(wifi_mode_t mode) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  bool ok = WiFi.mode(mode);
  bool abandonedStart = false;
  if (ok) {
    gWifiStackStarted = (mode != WIFI_OFF);
    if (mode == WIFI_OFF) {
      gRequestedMode = RadioMode::None;
      gCurrentMode = RadioMode::None;
      gCurrentState = RadioState::OFF;
      logTransitionLocked("SUCCESS");
    } else if (gCurrentState == RadioState::STARTING) {
      markTransitionRunningLocked();
    }
  } else if (transitionStartupActiveLocked()) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: WiFi.mode failed", false, true, false);
    abandonedStart = true;
  }
  unlockStateResumeIfAbandoned(abandonedStart);
  return ok;
}

bool wifiDisconnect(bool wifioff, bool eraseap) {
  return WiFi.disconnect(wifioff, eraseap);
}

bool wifiStartSoftAP(const char* ssid, const char* passphrase, int channel, int ssid_hidden,
                     int max_connection) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  bool ok = WiFi.softAP(ssid, passphrase, channel, ssid_hidden, max_connection);
  bool abandonedStart = false;
  if (ok) {
    gWifiStackStarted = true;
    if (gCurrentState == RadioState::STARTING) markTransitionRunningLocked();
  } else if (transitionStartupActiveLocked()) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: softAP start failed", false, true, false);
    abandonedStart = true;
  }
  unlockStateResumeIfAbandoned(abandonedStart);
  return ok;
}

bool wifiConfigSoftAP(IPAddress local_ip, IPAddress gateway, IPAddress subnet) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  bool ok = WiFi.softAPConfig(local_ip, gateway, subnet);
  bool abandonedStart = false;
  if (!ok && transitionStartupActiveLocked()) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: softAP config failed", false, true, false);
    abandonedStart = true;
  }
  unlockStateResumeIfAbandoned(abandonedStart);
  return ok;
}

bool wifiStopSoftAP(bool wifioff) {
  return WiFi.softAPdisconnect(wifioff);
}

uint8_t wifiGetSoftAPStationNum() {
  return WiFi.softAPgetStationNum();
}

bool wifiSetChannel(uint8_t channel, wifi_second_chan_t secondChan) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  const esp_err_t err = esp_wifi_set_channel(channel, secondChan);
  const bool ok = (err == ESP_OK);
  bool abandonedStart = false;
  if (!ok && transitionStartupActiveLocked()) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: channel set failed", false, true, false);
    abandonedStart = true;
  }
  unlockStateResumeIfAbandoned(abandonedStart);
  return ok;
}

bool wifiGetChannel(uint8_t* primary, wifi_second_chan_t* secondary) {
  return esp_wifi_get_channel(primary, secondary) == ESP_OK;
}

bool wifiSetPowerSave(wifi_ps_type_t psType) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  const esp_err_t err = esp_wifi_set_ps(psType);
  if (err != ESP_OK && transitionStartupActiveLocked()) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: power save set failed", false, true, false);
    unlockStateResumeIfAbandoned(true);
    return false;
  }
  xSemaphoreGive(gStateMutex);
  return err == ESP_OK;
}

bool wifiSetPromiscuous(bool enable) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  const esp_err_t err = esp_wifi_set_promiscuous(enable);
  bool abandonedStart = false;
  if (err == ESP_OK) {
    gPromiscuousRunning = enable;
    if (enable) {
      gWifiStackStarted = true;
      if (gCurrentState == RadioState::STARTING) markTransitionRunningLocked();
    }
  } else if (transitionStartupActiveLocked()) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: promiscuous set failed", false, true, false);
    abandonedStart = true;
  }
  unlockStateResumeIfAbandoned(abandonedStart);
  return err == ESP_OK;
}

bool wifiSetPromiscuousFilter(const wifi_promiscuous_filter_t* filter) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  const esp_err_t err = esp_wifi_set_promiscuous_filter(filter);
  if (err != ESP_OK && transitionStartupActiveLocked()) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: promiscuous filter failed", false, true, false);
    unlockStateResumeIfAbandoned(true);
    return false;
  }
  xSemaphoreGive(gStateMutex);
  return err == ESP_OK;
}

bool wifiSetPromiscuousRxCallback(wifi_promiscuous_cb_t cb) {
  ensureSyncObjects();
  if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return false;
  const esp_err_t err = esp_wifi_set_promiscuous_rx_cb(cb);
  if (err != ESP_OK && transitionStartupActiveLocked()) {
    gCurrentState = RadioState::ERROR;
    rollbackToOffLocked("ROLLBACK: promiscuous callback failed", false, true, false);
    unlockStateResumeIfAbandoned(true);
    return false;
  }
  xSemaphoreGive(gStateMutex);
  return err == ESP_OK;
}

bool wifiSetMaxTxPower(int8_t power) {
  return esp_wifi_set_max_tx_power(power) == ESP_OK;
}

esp_err_t wifiTx80211(wifi_interface_t ifx, const void* buffer, int len, bool en_sys_seq) {
    ensureSyncObjects();

    // Static constants
    static const unsigned long TX_MIN_INTERVAL_MS = 10;
    static const unsigned long WIFI_STARTUP_DELAY_MS = 250;

    const int MAX_SCHEDULER_RETRIES = 10; // Max number of times to re-evaluate scheduling conditions
    const unsigned long MAX_SCHEDULER_TOTAL_WAIT_MS = 2000; // Max cumulative wait before giving up
    int schedulerRetries = 0;
    unsigned long schedulerTotalWaitMs = 0;

    // Main loop for transmission attempt and re-evaluation after delays
    while (true) {
        // 1. Acquire gStateMutex
        if (xSemaphoreTake(gStateMutex, pdMS_TO_TICKS(5000)) != pdTRUE) {
            return ESP_ERR_TIMEOUT; // Failed to get state mutex
        }

        // 2. Validate Wi-Fi state while holding gStateMutex
        if (gCurrentMode != RadioMode::WifiExclusive && gCurrentMode != RadioMode::HybridFlock) {
            xSemaphoreGive(gStateMutex);
            return ESP_ERR_WIFI_NOT_STARTED;
        }
        if (gCurrentState != RadioState::RUNNING || !gWifiStackStarted) {
            xSemaphoreGive(gStateMutex);
            return ESP_ERR_WIFI_NOT_STARTED;
        }

        // Check startup delay. This value is protected by gStateMutex.
        unsigned long wifiReadyTime = lastWiFiModeChangeTime + WIFI_STARTUP_DELAY_MS;
        unsigned long now = millis();
        unsigned long delayNeeded = 0;

        // Handle startup delay (still holding gStateMutex)
        if (now < wifiReadyTime) {
            delayNeeded = wifiReadyTime - now;
            // Check retry limits before delaying
            schedulerRetries++;
            schedulerTotalWaitMs += delayNeeded;
            if (schedulerRetries > MAX_SCHEDULER_RETRIES || schedulerTotalWaitMs > MAX_SCHEDULER_TOTAL_WAIT_MS) {
                xSemaphoreGive(gStateMutex); // Release before returning
                return ESP_ERR_TIMEOUT; // Give up after too many retries/total wait
            }
            xSemaphoreGive(gStateMutex); // Release gStateMutex before delaying
            vTaskDelay(pdMS_TO_TICKS(delayNeeded));
            continue; // Re-evaluate all conditions after delay
        }

        // 3. Acquire gTxMutex while gStateMutex is still held
        if (xSemaphoreTake(gTxMutex, pdMS_TO_TICKS(5000)) != pdTRUE) {
            xSemaphoreGive(gStateMutex); // Release gStateMutex before returning
            return ESP_ERR_TIMEOUT; // Failed to get TX mutex
        }

        // 4. Release gStateMutex
        xSemaphoreGive(gStateMutex);

        // From here, only gTxMutex is held.

        // 5. Check circuit breaker. If active, release mutex and return busy.
        now = millis(); // Re-read time after potential startup delay and mutex acquisition
        if (now < txCircuitBreakerUntil) {
            xSemaphoreGive(gTxMutex);
            return ESP_ERR_TIMEOUT; // Return temporary-busy error
        }

        // 6. Handle rate limiting. If needed, release mutex, delay, and re-acquire.
        if (now - lastTxTime < TX_MIN_INTERVAL_MS) {
            delayNeeded = TX_MIN_INTERVAL_MS - (now - lastTxTime);
            // Check retry limits before delaying
            schedulerRetries++;
            schedulerTotalWaitMs += delayNeeded;
            if (schedulerRetries > MAX_SCHEDULER_RETRIES || schedulerTotalWaitMs > MAX_SCHEDULER_TOTAL_WAIT_MS) {
                xSemaphoreGive(gTxMutex); // Release mutex before returning
                return ESP_ERR_TIMEOUT; // Give up after too many retries/total wait
            }
            xSemaphoreGive(gTxMutex); // Release gTxMutex before delaying
            vTaskDelay(pdMS_TO_TICKS(delayNeeded));
            continue; // Re-evaluate all conditions after delay
        }

        // 7. Handle exponential backoff. If needed, release mutex, delay, and re-acquire.
        if (currentTxBackoffMs > 0) {
            delayNeeded = currentTxBackoffMs;
            currentTxBackoffMs = 0; // Reset before delay
            // Check retry limits before delaying
            schedulerRetries++;
            schedulerTotalWaitMs += delayNeeded;
            if (schedulerRetries > MAX_SCHEDULER_RETRIES || schedulerTotalWaitMs > MAX_SCHEDULER_TOTAL_WAIT_MS) {
                xSemaphoreGive(gTxMutex); // Release mutex before returning
                return ESP_ERR_TIMEOUT; // Give up after too many retries/total wait
            }
            xSemaphoreGive(gTxMutex); // Release gTxMutex before delaying
            vTaskDelay(pdMS_TO_TICKS(delayNeeded));
            continue; // Re-evaluate all conditions after delay
        }

        // If we reach here, all conditions are met, proceed with transmission
        // Transmit while holding only gTxMutex
        esp_err_t err = esp_wifi_80211_tx(ifx, buffer, len, en_sys_seq);
        now = millis(); // Update time after transmission attempt

        // Handle result and reserve next TX slot atomically
        if (err == ESP_OK) {
            lastTxTime = now; // Reserve next TX slot
            consecutiveTxFailures = 0;
            successfulFrames++;
        } else {
            droppedFrames++;
            consecutiveTxFailures++;
            if (err == ESP_ERR_NO_MEM) {
                int backoffDelay = 5 * (1 << (consecutiveTxFailures - 1)); // Exponential backoff
                if (backoffDelay > 250) backoffDelay = 250;

                if (consecutiveTxFailures >= 5) {
                    txCircuitBreakerUntil = now + 150; // Break for 150ms
                    // No specific backoffDelay to apply here, circuit breaker takes precedence
                }
                currentTxBackoffMs = backoffDelay; // Store for next transmission attempt
            }

            // Rate-limited logging
            static uint32_t lastTxFailLogAt = 0;
            if (now - lastTxFailLogAt >= 1000U) {
                lastTxFailLogAt = now;
                Serial.printf("[RADIO] WiFi TX failed err=0x%X streak=%d backoff=%lu\n",
                              static_cast<unsigned>(err), consecutiveTxFailures, currentTxBackoffMs);
            }
        }

        xSemaphoreGive(gTxMutex); // Release gTxMutex
        return err; // Return result of this transmission attempt
    }
}

}  // namespace radio
}  // namespace skull
