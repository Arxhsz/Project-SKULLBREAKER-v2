#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <SPI.h>
#include <SD.h>
#include <LittleFS.h>
#include <HardwareSerial.h>
#include <Preferences.h>
#include <TinyGPSPlus.h>
#include <array>
#include <algorithm>
#include <cstring>
#include <cctype>
#include <cstdio>
#include <cmath>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <ff.h>
#include <esp_task_wdt.h>
#include <esp_heap_caps.h>
#include <mbedtls/base64.h>

#include "BoardConfig.h"
#include "BatteryMonitor.h"
#include "BluetoothCompanyDatabase.h"
#include "BluetoothTools.h"
#include "FindMyLab.h"
#include "Ghz24Tools.h"
#include "SubGhzTools.h"
#include "Ghz24Jammer.h"
#include "ProtoKill.h"
#include "Nrf24Bus.h"
#include "Cc1101Bus.h"
#include "SubGhzPreset.h"
#include "SubGhzFile.h"
#include "Cc1101Jammer.h"
#include "Cc1101Replay.h"
#include "Cc1101Transmit.h"
#include "IrTools.h"
#include "tools/RubberDucky.h"
#include "StatusLed.h"
#include "StoragePaths.h"
#include "SharedSpiBus.h"
#include "RubberDuckyDemoAssets.h"
#include "VendorDatabase.h"
#include "WifiTools.h"
#include "ui/MainMenu.h"

// ===== CRITICAL: ESP32 FIRMWARE BYPASS =====
// Override ESP32 WiFi stack's frame sanity check to allow deauth/auth/assoc frames
// This MUST be at global scope in main.cpp to properly override the library function
// Without this, attacks get "unsupport frame type" errors
extern "C" int ieee80211_raw_frame_sanity_check(int32_t arg, int32_t arg2, int32_t arg3) {
    return 0;  // Always return 0 = frame is valid
}

namespace skull {

// The TFT and microSD now use the exact same Arduino SPIClass instance.
// Arduino_HWSPI honors SPI transactions, so the display driver no longer
// resets or directly reprograms the FSPI peripheral behind the SD library.
Arduino_DataBus* displayBus = new Arduino_HWSPI(
    TFT_DC,
    TFT_CS,
    TFT_SCK,
    TFT_MOSI,
    TFT_MISO,
    &SPI,
    true);

// The physical panel keeps the verified portrait rotation. Every UI screen is
// now rendered into a full 16-bit PSRAM canvas first, then committed to the
// panel only after the frame is complete. This prevents users from seeing the
// intermediate black clear that caused the previous full-screen flicker.
Arduino_GFX* physicalDisplay = new Arduino_ILI9341(
    displayBus,
    TFT_RST,
    DISPLAY_ROTATION,
    DISPLAY_INVERT_COLORS);
Arduino_Canvas* display = new Arduino_Canvas(240, 320, physicalDisplay, 0, 0, 0);

MainMenu mainMenu(*display);
uint16_t* displayTransferBuffer = nullptr;
uint16_t* transitionPreviousFrame = nullptr;
constexpr size_t DISPLAY_TRANSFER_PIXELS = 240U * 320U;
SemaphoreHandle_t sharedSpiMutex = nullptr;
bool sharedSpiStarted = false;

class SharedSpiLock {
 public:
  explicit SharedSpiLock(TickType_t timeoutTicks = pdMS_TO_TICKS(2500)) {
    if (sharedSpiMutex == nullptr) {
      locked_ = true;
      return;
    }
    locked_ = xSemaphoreTake(sharedSpiMutex, timeoutTicks) == pdTRUE;
    if (locked_) sharedspi::deselectAll();
  }

  ~SharedSpiLock() {
    if (locked_ && sharedSpiMutex != nullptr) {
      xSemaphoreGive(sharedSpiMutex);
    }
  }

  bool locked() const { return locked_; }

 private:
  bool locked_ = false;
};
HardwareSerial gpsSerial(1);
TinyGPSPlus gpsParser;
Preferences gpsPreferences;
Preferences gpsWardrivePreferences;

bool gpsUartStarted = false;
bool sdMounted = false;
bool littleFsMounted = false;
bool sdReadWriteOk = false;
bool sdMountAttempted = false;
uint32_t sdMountedFrequencyHz = 0;
uint64_t sdCachedCardBytes = 0;
uint64_t sdCachedTotalBytes = 0;
uint64_t sdCachedUsedBytes = 0;
bool sdCardRemoved = false;
uint32_t sdStateVersion = 0;
uint32_t sdLastPresencePollAt = 0;
uint8_t sdPresenceFailureCount = 0;
constexpr uint8_t kSdPresenceFailureThreshold = 2;

struct SdRecoveryRuntime {
  bool active = false;
  bool resultPending = false;
  bool mountedResult = false;
  bool automaticCycleExhausted = false;
  TaskHandle_t taskHandle = nullptr;
};

SdRecoveryRuntime sdRecovery;
portMUX_TYPE sdRecoveryMux = portMUX_INITIALIZER_UNLOCKED;

bool sdRecoveryWorkerActive() {
  portENTER_CRITICAL(&sdRecoveryMux);
  const bool active = sdRecovery.active;
  portEXIT_CRITICAL(&sdRecoveryMux);
  return active;
}

FindMyLabProfile findMyLabProfiles[kFindMyLabMaxProfiles]{};
uint8_t findMyLabProfileCount = 0;
uint8_t findMyLabProfileIndex = 0;
uint8_t findMyLabIntervalIndex = 2;
uint8_t findMyLabPowerIndex = 2;
char findMyLabPreferredProfileId[17] = {0};
bool findMyLabAutoStart = false;
bool findMyLabBackgroundPreference = true;
constexpr uint16_t kFindMyLabIntervals[] = {1000, 1250, 1500, 2000, 5000};
constexpr int8_t kFindMyLabPowers[] = {-12, -6, 0, 3, 6};

struct AsyncFormatRuntime {
  bool active = false;
  bool finished = false;
  bool success = false;
  bool refreshDatabasesPending = false;
  uint8_t progressPercent = 0;
  uint32_t totalEntries = 0;
  uint32_t processedEntries = 0;
  uint32_t indexedEntries = 0;
  uint16_t createdDirectories = 0;
  uint16_t failedEntries = 0;
  uint32_t startedAtMs = 0;
  uint32_t eraseStartedAtMs = 0;
  uint32_t elapsedMs = 0;
  uint32_t etaSeconds = 0;
  bool uiFrameRequested = false;
  bool fatFsFormatActive = false;
  uint32_t fatFsStartedAtMs = 0;
  uint32_t fatFsEstimatedMs = 0;
  uint32_t uiFrameRequestedAtMs = 0;
  uint32_t lastUiFrameAtMs = 0;
  uint16_t uiFramesPresented = 0;
  uint16_t uiFrameTimeouts = 0;
  char stage[24] = "IDLE";
  char currentItem[48] = {0};
  TaskHandle_t taskHandle = nullptr;
};

AsyncFormatRuntime asyncFormat;
portMUX_TYPE asyncFormatMux = portMUX_INITIALIZER_UNLOCKED;
void updateAsyncFormatStage(const char* stage, uint8_t progressFloor);
void updateAsyncFormatCurrentItem(const char* path);
uint32_t estimateFat32FormatMs(uint64_t cardBytes, uint32_t busHz,
                              DWORD allocationUnit);
void setFatFsFormatWindow(bool active, uint32_t estimatedMs = 0U);
bool gpsProfileCached = false;
bool gpsDetected = false;
uint8_t gpsCachedRxPin = GPS_RX;
uint32_t gpsCachedBaud = 9600;

char gpsNmeaLine[128] = {0};
size_t gpsNmeaLineLength = 0;
uint8_t gpsSatellitesInView = 0;
uint32_t gpsSatellitesInViewUpdatedAt = 0;
uint8_t gpsSatellitesUsedRaw = 0;
uint32_t gpsSatellitesUsedUpdatedAt = 0;
uint8_t gpsFixQuality = 0;
uint32_t gpsFixQualityUpdatedAt = 0;
uint8_t gpsFixType = 1;
uint32_t gpsFixTypeUpdatedAt = 0;
uint16_t gpsHdopX100 = 0;
bool gpsHdopValid = false;
uint32_t gpsHdopUpdatedAt = 0;
uint32_t gpsLastByteAt = 0;
uint32_t gpsLastUiPushAt = 0;
uint32_t gpsNmeaRateWindowAt = 0;
uint32_t gpsNmeaRateWindowBytes = 0;
uint16_t gpsNmeaBytesPerSecond = 0;

struct GpsSatelliteRecord {
  GpsSatelliteInfo info{};
  uint32_t updatedAt = 0;
};

std::array<GpsSatelliteRecord, kGpsMaxSatellites> gpsSatelliteRecords{};
std::array<uint16_t, 16> gpsUsedSatellitePrns{};
uint8_t gpsUsedSatelliteCount = 0;

struct GpsSuiteRuntime {
  GpsSuiteSnapshot snapshot{};
  File file{};
  bool settingsLoaded = false;
  uint32_t lastFlushAt = 0;
  uint32_t lastRadioSnapshotAt = 0;
  uint32_t phaseStartedAt = 0;
  WifiSnapshot* wifiSnapshot = nullptr;
  BluetoothSnapshot* bleSnapshot = nullptr;
  uint32_t* seenHashes = nullptr;
  uint16_t seenHashCapacity = 0;
  uint16_t seenHashCount = 0;
};

GpsSuiteRuntime gpsSuiteRuntime;
GpsLiveData gpsCurrentLive{};

// Formatting and display presentation share one physical SPI bus. A progress
// poll raises a short-lived display request; the core-0 worker observes it at
// every filesystem-operation boundary and waits until the TFT transfer has
// completed. This prevents repeated FAT operations from starving the UI.
void requestFormatUiFrame() {
  portENTER_CRITICAL(&asyncFormatMux);
  if (asyncFormat.active) {
    asyncFormat.uiFrameRequested = true;
    asyncFormat.uiFrameRequestedAtMs = millis();
  }
  portEXIT_CRITICAL(&asyncFormatMux);
}

void acknowledgeFormatUiFrame() {
  portENTER_CRITICAL(&asyncFormatMux);
  if (asyncFormat.uiFrameRequested) {
    asyncFormat.uiFrameRequested = false;
    asyncFormat.lastUiFrameAtMs = millis();
    if (asyncFormat.uiFramesPresented < UINT16_MAX) ++asyncFormat.uiFramesPresented;
  }
  portEXIT_CRITICAL(&asyncFormatMux);
}

bool formatWorkerActive() {
  portENTER_CRITICAL(&asyncFormatMux);
  const bool active = asyncFormat.active;
  portEXIT_CRITICAL(&asyncFormatMux);
  return active;
}

bool fatFsFormatActive() {
  portENTER_CRITICAL(&asyncFormatMux);
  const bool active = asyncFormat.fatFsFormatActive;
  portEXIT_CRITICAL(&asyncFormatMux);
  return active;
}

class IdleCoreWatchdogGuard {
 public:
  explicit IdleCoreWatchdogGuard(BaseType_t coreId)
      : idleTask_(xTaskGetIdleTaskHandleForCPU(coreId)) {
    if (idleTask_ == nullptr) {
      Serial.printf("[FORMAT-WDT] IDLE%ld handle unavailable; continuing with existing watchdog policy\n",
                    static_cast<long>(coreId));
      return;
    }

    const esp_err_t status = esp_task_wdt_status(idleTask_);
    if (status != ESP_OK) {
      Serial.printf("[FORMAT-WDT] IDLE%ld was not subscribed (status=%d)\n",
                    static_cast<long>(coreId), static_cast<int>(status));
      return;
    }

    const esp_err_t removed = esp_task_wdt_delete(idleTask_);
    removed_ = removed == ESP_OK;
    Serial.printf("[FORMAT-WDT] IDLE%ld monitoring %s for blocking f_mkfs\n",
                  static_cast<long>(coreId), removed_ ? "PAUSED" : "NOT PAUSED");
  }

  ~IdleCoreWatchdogGuard() {
    if (!removed_ || idleTask_ == nullptr) return;
    const esp_err_t restored = esp_task_wdt_add(idleTask_);
    Serial.printf("[FORMAT-WDT] IDLE0 monitoring restore=%s (%d)\n",
                  restored == ESP_OK ? "OK" : "FAILED",
                  static_cast<int>(restored));
  }

 private:
  TaskHandle_t idleTask_ = nullptr;
  bool removed_ = false;
};

void yieldToPendingFormatUiFrame() {
  while (true) {
    bool active = false;
    bool requested = false;
    uint32_t requestedAt = 0;
    portENTER_CRITICAL(&asyncFormatMux);
    active = asyncFormat.active;
    requested = asyncFormat.uiFrameRequested;
    requestedAt = asyncFormat.uiFrameRequestedAtMs;
    portEXIT_CRITICAL(&asyncFormatMux);
    if (!active || !requested) return;
    if (millis() - requestedAt >= 3000U) {
      // Never deadlock an erase if the TFT is physically unavailable. Record
      // the missed frame and let the worker make bounded forward progress.
      portENTER_CRITICAL(&asyncFormatMux);
      if (asyncFormat.uiFrameRequested &&
          asyncFormat.uiFrameRequestedAtMs == requestedAt) {
        asyncFormat.uiFrameRequested = false;
        if (asyncFormat.uiFrameTimeouts < UINT16_MAX) ++asyncFormat.uiFrameTimeouts;
      }
      portEXIT_CRITICAL(&asyncFormatMux);
      return;
    }
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

void waitForFormatUiFrame() {
  portENTER_CRITICAL(&asyncFormatMux);
  if (asyncFormat.active) {
    asyncFormat.uiFrameRequested = true;
    asyncFormat.uiFrameRequestedAtMs = millis();
  }
  portEXIT_CRITICAL(&asyncFormatMux);
  yieldToPendingFormatUiFrame();
}

struct GsvTalkerCount {
  char talker[3] = {0, 0, 0};
  uint8_t count = 0;
  uint32_t updatedAt = 0;
};

std::array<GsvTalkerCount, 8> gpsGsvTalkers{};

constexpr uint8_t BUZZER_PWM_CHANNEL = 6;
bool subGhzDirectSpeakerMode = false;



constexpr const char* kCompactSkullLogo[] = {
    "##### #   # #   # #     #",
    "#     #  #  #   # #     #",
    "####  ###   #   # #     #",
    "    # #  #  #   # #     #",
    "####  #   #  ###  ##### #####",
};

constexpr const char* kCompactBreakerLogo[] = {
    "++++  ++++  +++++  +++  +   + +++++ ++++",
    "+   + +   + +     +   + +  +  +     +   +",
    "++++  ++++  ++++  +++++ +++   ++++  ++++",
    "+   + +  +  +     +   + +  +  +     +  +",
    "++++  +   + +++++ +   + +   + +++++ +   +",
};

constexpr const char* kCompactVLogo[] = {
    ":   :",
    ":   :",
    ":   :",
    " : :",
    "  :",
};

constexpr const char* kCompactTwoLogo[] = {
    " ...",
    ".   .",
    "   .",
    "  .",
    ".....",
};

void printCompactUartLogo() {
  // One compact five-row wordmark. Bright SKULL fades into BREAKER, then the
  // dimmer V2 tail. It stays readable while retaining the terminal fade.
  for (size_t row = 0; row < 5; ++row) {
    Serial.print("\033[97m");
    Serial.print(kCompactSkullLogo[row]);
    Serial.print("  \033[37m");
    Serial.print(kCompactBreakerLogo[row]);
    Serial.print("  \033[90m");
    Serial.print(kCompactVLogo[row]);
    Serial.print(" ");
    Serial.println(kCompactTwoLogo[row]);
  }
  Serial.print("\033[0m");
}


constexpr const char* GPS_PREF_NAMESPACE = "skull-gps";
constexpr const char* GPS_PREF_BAUD_KEY = "baud";
constexpr const char* GPS_PREF_RX_KEY = "rx";

enum class Key : uint8_t {
  Up,
  Down,
  Left,
  Right,
  Select,
  Home,
  Count
};

struct ButtonState {
  uint8_t pin = 255;
  bool pressedEvent = false;
  bool repeatEvent = false;
  bool longPressEvent = false;
};

struct InputSampleState {
  bool candidatePressed = false;
  bool stablePressed = false;
  bool directionSuppressed = false;
  bool longPressSent = false;
  uint32_t candidateChangedAt = 0;
  uint32_t pressedAt = 0;
  uint32_t nextRepeatAt = 0;
  uint8_t repeatCount = 0;
};

constexpr uint32_t INPUT_SAMPLE_MS = 4;
constexpr uint32_t INPUT_DEBOUNCE_MS = 32;
constexpr uint32_t INPUT_REPEAT_DELAY_MS = 420;
constexpr uint32_t INPUT_REPEAT_RATE_MS = 160;
constexpr uint32_t SELECT_LONG_PRESS_MS = 760;
constexpr uint32_t BOOT_LONG_PRESS_MS = 900;

std::array<ButtonState, static_cast<size_t>(Key::Count)> buttons;
std::array<InputSampleState, static_cast<size_t>(Key::Count)> inputSamples;
portMUX_TYPE inputEventMux = portMUX_INITIALIZER_UNLOCKED;
volatile uint8_t inputPressedMask = 0;
volatile uint8_t inputRepeatMask = 0;
volatile uint8_t inputLongPressMask = 0;
TaskHandle_t inputSamplerTaskHandle = nullptr;
int8_t activeDirectionKey = -1;

constexpr uint8_t keyEventBit(Key key) {
  return static_cast<uint8_t>(1U << static_cast<uint8_t>(key));
}

ButtonState& button(Key key) {
  return buttons[static_cast<size_t>(key)];
}

bool isDirectional(Key key) {
  return key == Key::Up || key == Key::Down ||
         key == Key::Left || key == Key::Right;
}

void postInputPressed(Key key) {
  portENTER_CRITICAL(&inputEventMux);
  inputPressedMask |= keyEventBit(key);
  portEXIT_CRITICAL(&inputEventMux);
}

void postInputRepeat(Key key) {
  portENTER_CRITICAL(&inputEventMux);
  inputRepeatMask |= keyEventBit(key);
  portEXIT_CRITICAL(&inputEventMux);
}

void postInputLongPress(Key key) {
  portENTER_CRITICAL(&inputEventMux);
  inputLongPressMask |= keyEventBit(key);
  portEXIT_CRITICAL(&inputEventMux);
}

void sampleInputsOnce(uint32_t now) {
  for (size_t index = 0; index < buttons.size(); ++index) {
    const Key key = static_cast<Key>(index);
    InputSampleState& sample = inputSamples[index];
    const bool rawPressed = digitalRead(buttons[index].pin) == LOW;

    if (rawPressed != sample.candidatePressed) {
      sample.candidatePressed = rawPressed;
      sample.candidateChangedAt = now;
    }

    if (sample.candidatePressed != sample.stablePressed &&
        static_cast<uint32_t>(now - sample.candidateChangedAt) >= INPUT_DEBOUNCE_MS) {
      sample.stablePressed = sample.candidatePressed;

      if (sample.stablePressed) {
        sample.pressedAt = now;
        sample.nextRepeatAt = now + INPUT_REPEAT_DELAY_MS;
        sample.repeatCount = 0;
        sample.longPressSent = false;
        sample.directionSuppressed = false;

        if (isDirectional(key)) {
          // A five-way switch can briefly close two direction contacts while
          // crossing its center. The first fully debounced direction owns the
          // gesture until it is released; every physical tap therefore
          // produces one movement instead of a diagonal burst.
          if (activeDirectionKey < 0) {
            activeDirectionKey = static_cast<int8_t>(index);
            postInputPressed(key);
          } else if (activeDirectionKey != static_cast<int8_t>(index)) {
            sample.directionSuppressed = true;
          }
        }
      } else {
        if (isDirectional(key)) {
          if (activeDirectionKey == static_cast<int8_t>(index)) {
            activeDirectionKey = -1;
          }
          sample.directionSuppressed = false;
          sample.repeatCount = 0;
        } else if (!sample.longPressSent) {
          // SELECT and BOOT are release-triggered. A held key can therefore
          // never emit both a short action and a long action.
          postInputPressed(key);
        }
      }
    }

    if (!sample.stablePressed) continue;

    if (isDirectional(key)) {
      if (!sample.directionSuppressed &&
          activeDirectionKey == static_cast<int8_t>(index) &&
          static_cast<int32_t>(now - sample.nextRepeatAt) >= 0) {
        // Repeat events are bit-coalesced. If rendering stalls, old repeats do
        // not queue up and make the highlight fly across several menu rows.
        postInputRepeat(key);
        if (sample.repeatCount < 255U) ++sample.repeatCount;
        uint32_t interval = INPUT_REPEAT_RATE_MS;
        if (sample.repeatCount > 6U) interval = 90;
        if (sample.repeatCount > 14U) interval = 55;
        if (sample.repeatCount > 24U) interval = 32;
        sample.nextRepeatAt = now + interval;
      }
      continue;
    }

    const uint32_t longPressMs = key == Key::Home
        ? BOOT_LONG_PRESS_MS : SELECT_LONG_PRESS_MS;
    if (!sample.longPressSent &&
        static_cast<uint32_t>(now - sample.pressedAt) >= longPressMs) {
      sample.longPressSent = true;
      postInputLongPress(key);
    }
  }
}

void inputSamplerTask(void*) {
  for (;;) {
    sampleInputsOnce(millis());
    vTaskDelay(pdMS_TO_TICKS(INPUT_SAMPLE_MS));
  }
}

void beginInputs() {
  button(Key::Up).pin = JOY_UP;
  button(Key::Down).pin = JOY_DOWN;
  button(Key::Left).pin = SWAP_LEFT_RIGHT ? JOY_RIGHT : JOY_LEFT;
  button(Key::Right).pin = SWAP_LEFT_RIGHT ? JOY_LEFT : JOY_RIGHT;
  button(Key::Select).pin = JOY_SELECT;
  button(Key::Home).pin = BOOT_BUTTON;

  const uint32_t now = millis();
  activeDirectionKey = -1;
  for (size_t index = 0; index < buttons.size(); ++index) {
    pinMode(buttons[index].pin, INPUT_PULLUP);
    const bool pressed = digitalRead(buttons[index].pin) == LOW;
    InputSampleState& sample = inputSamples[index];
    sample.candidatePressed = pressed;
    sample.stablePressed = pressed;
    sample.candidateChangedAt = now;
    sample.pressedAt = now;
    sample.nextRepeatAt = now + INPUT_REPEAT_DELAY_MS;
    sample.repeatCount = 0;
    sample.longPressSent = false;
    sample.directionSuppressed = false;
    if (pressed && isDirectional(static_cast<Key>(index)) && activeDirectionKey < 0) {
      activeDirectionKey = static_cast<int8_t>(index);
    }
  }

  // Input sampling runs independently from TFT, SD, Wi-Fi and BLE rendering.
  // This replaces the edge-latch ISR path that could deliver the same bounced
  // press more than once after a busy frame.
  const BaseType_t created = xTaskCreatePinnedToCore(
      inputSamplerTask,
      "skull-input",
      2048,
      nullptr,
      3,
      &inputSamplerTaskHandle,
      1);
  if (created != pdPASS) {
    inputSamplerTaskHandle = nullptr;
    Serial.println("[INPUT] Dedicated sampler unavailable; using loop polling fallback");
  } else {
    Serial.println("[INPUT] Dedicated 4 ms debounced sampler ready");
  }
}

void updateInputs() {
  for (ButtonState& state : buttons) {
    state.pressedEvent = false;
    state.repeatEvent = false;
    state.longPressEvent = false;
  }

  if (inputSamplerTaskHandle == nullptr) {
    sampleInputsOnce(millis());
  }

  uint8_t pressed = 0;
  uint8_t repeated = 0;
  uint8_t longPressed = 0;
  portENTER_CRITICAL(&inputEventMux);
  pressed = inputPressedMask;
  repeated = inputRepeatMask;
  longPressed = inputLongPressMask;
  inputPressedMask = 0;
  inputRepeatMask = 0;
  inputLongPressMask = 0;
  portEXIT_CRITICAL(&inputEventMux);

  for (size_t index = 0; index < buttons.size(); ++index) {
    const uint8_t bit = static_cast<uint8_t>(1U << index);
    ButtonState& state = buttons[index];
    state.pressedEvent = (pressed & bit) != 0U;
    // A fresh press takes priority over a coalesced repeat from the same key.
    state.repeatEvent = !state.pressedEvent && (repeated & bit) != 0U;
    state.longPressEvent = (longPressed & bit) != 0U;
  }
}

bool triggered(Key key) {
  const auto& state = button(key);
  return state.pressedEvent || state.repeatEvent;
}

void manualDisplayReset() {
  pinMode(TFT_RST, OUTPUT);
  digitalWrite(TFT_RST, HIGH);
  delay(20);
  digitalWrite(TFT_RST, LOW);
  delay(60);
  digitalWrite(TFT_RST, HIGH);
  delay(180);
}

void applyBacklightPercent(uint8_t percent) {
  if (percent > 100) percent = 100;
  const uint32_t maximum = (1U << TFT_BACKLIGHT_PWM_BITS) - 1U;
  uint32_t duty = (maximum * percent + 50U) / 100U;

  // The IRF9510 is a P-channel high-side switch, so the gate is active LOW.
  // User brightness remains intuitive: 0 = off, 100 = fully on.
  if (TFT_BACKLIGHT_ACTIVE_LOW) {
    duty = maximum - duty;
  }

  ledcWrite(TFT_BACKLIGHT_PWM_CHANNEL, duty);
}

void beginBacklight() {
  // Hold the P-channel MOSFET OFF before LEDC takes ownership of GPIO18.
  pinMode(TFT_BACKLIGHT_PIN, OUTPUT);
  digitalWrite(TFT_BACKLIGHT_PIN, TFT_BACKLIGHT_ACTIVE_LOW ? HIGH : LOW);
  delay(2);

  ledcSetup(TFT_BACKLIGHT_PWM_CHANNEL, TFT_BACKLIGHT_PWM_HZ, TFT_BACKLIGHT_PWM_BITS);
  ledcAttachPin(TFT_BACKLIGHT_PIN, TFT_BACKLIGHT_PWM_CHANNEL);
  applyBacklightPercent(100);
  Serial.printf("[BACKLIGHT] GPIO%u active-%s PWM ready at %u Hz\n",
                static_cast<unsigned>(TFT_BACKLIGHT_PIN),
                TFT_BACKLIGHT_ACTIVE_LOW ? "LOW" : "HIGH",
                static_cast<unsigned>(TFT_BACKLIGHT_PWM_HZ));
}

void playToneStep(uint16_t frequency, uint16_t durationMs, uint8_t volumePercent) {
  if (frequency == 0 || durationMs == 0 || volumePercent == 0) {
    delay(durationMs);
    return;
  }
  const uint8_t duty = static_cast<uint8_t>(6U + (volumePercent * 58U) / 100U);
  ledcWriteTone(BUZZER_PWM_CHANNEL, frequency);
  ledcWrite(BUZZER_PWM_CHANNEL, duty);
  delay(durationMs);
  ledcWrite(BUZZER_PWM_CHANNEL, 0);
  ledcWriteTone(BUZZER_PWM_CHANNEL, 0);
  delay(12);
}

bool playCustomSoundFile(uint8_t volumePercent) {
  constexpr const char* kCustomSoundPath = "/system/sounds/custom.txt";
  constexpr size_t kMaximumSteps = 64U;
  struct CustomSoundStep {
    uint16_t frequency;
    uint16_t durationMs;
  };

  CustomSoundStep steps[kMaximumSteps] = {};
  size_t stepCount = 0;
  String plainText;

  {
    SharedSpiLock lock(pdMS_TO_TICKS(1800));
    if (!lock.locked()) {
      Serial.println("[SOUND] Custom sound blocked: SPI BUS BUSY");
      return false;
    }
    digitalWrite(TFT_CS, HIGH);
    if (!SD.exists(kCustomSoundPath)) {
      Serial.printf("[SOUND] Custom sound missing: %s\n", kCustomSoundPath);
      digitalWrite(SD_CS, HIGH);
      return false;
    }

    File file = SD.open(kCustomSoundPath, FILE_READ);
    if (!file) {
      digitalWrite(SD_CS, HIGH);
      return false;
    }

    while (file.available()) {
      String line = file.readStringUntil('\n');
      line.trim();
      if (line.length() == 0 || line.startsWith("#")) continue;

      String upper = line;
      upper.toUpperCase();
      if (upper.startsWith("TONE ")) {
        unsigned frequency = 0;
        unsigned duration = 0;
        if (stepCount < kMaximumSteps &&
            std::sscanf(line.c_str() + 5, "%u %u", &frequency, &duration) == 2) {
          steps[stepCount++] = {
              static_cast<uint16_t>(std::min<unsigned>(frequency, 12000U)),
              static_cast<uint16_t>(std::min<unsigned>(duration, 1200U))};
        }
      } else if (upper.startsWith("REST ")) {
        unsigned duration = 0;
        if (stepCount < kMaximumSteps &&
            std::sscanf(line.c_str() + 5, "%u", &duration) == 1) {
          steps[stepCount++] = {
              0U,
              static_cast<uint16_t>(std::min<unsigned>(duration, 1200U))};
        }
      } else {
        if (plainText.length() > 0) plainText += ' ';
        plainText += line;
      }
    }
    file.close();
    digitalWrite(SD_CS, HIGH);
  }

  bool played = false;
  if (stepCount > 0U) {
    for (size_t index = 0; index < stepCount; ++index) {
      playToneStep(steps[index].frequency, steps[index].durationMs, volumePercent);
    }
    played = true;
  } else if (plainText.length() > 0) {
    constexpr uint16_t kScale[] = {523, 587, 659, 698, 784, 880, 988, 1047};
    const size_t limit = std::min<size_t>(plainText.length(), 56U);
    for (size_t index = 0; index < limit; ++index) {
      const unsigned char character = static_cast<unsigned char>(plainText[index]);
      if (std::isspace(character)) {
        playToneStep(0, 38, volumePercent);
      } else {
        const uint8_t note = static_cast<uint8_t>((std::toupper(character) + index) %
            (sizeof(kScale) / sizeof(kScale[0])));
        playToneStep(kScale[note], 48, volumePercent);
      }
    }
    played = true;
  }

  Serial.printf("[SOUND] Custom sound %s\n", played ? "PLAYED" : "EMPTY");
  return played;
}

void playUiTone(SoundEvent event, uint8_t volumePercent, uint8_t profile) {
  if (profile == 0 || volumePercent == 0) return;
  if (volumePercent > 100) volumePercent = 100;
  digitalWrite(BUZZER_PIN, LOW);
  subGhzDirectSpeakerMode = false;
  ledcSetup(BUZZER_PWM_CHANNEL, 2200, 8);
  ledcAttachPin(BUZZER_PIN, BUZZER_PWM_CHANNEL);

  if (profile == 7) {
    if (!playCustomSoundFile(volumePercent)) {
      playToneStep(360, 70, volumePercent);
      playToneStep(260, 90, volumePercent);
    }
  } else if (event == SoundEvent::Startup) {
    if (profile == 1) { playToneStep(880, 55, volumePercent); playToneStep(1320, 70, volumePercent); }
    else if (profile == 2) { playToneStep(660, 42, volumePercent); playToneStep(990, 42, volumePercent); playToneStep(1480, 72, volumePercent); }
    else if (profile == 3) { playToneStep(1700, 28, volumePercent); playToneStep(920, 34, volumePercent); playToneStep(2100, 48, volumePercent); }
    else if (profile == 4) { playToneStep(440, 45, volumePercent); playToneStep(660, 45, volumePercent); playToneStep(880, 45, volumePercent); playToneStep(1320, 80, volumePercent); }
    else if (profile == 5) { playToneStep(196, 55, volumePercent); playToneStep(392, 55, volumePercent); playToneStep(784, 75, volumePercent); playToneStep(1175, 95, volumePercent); }
    else { playToneStep(740, 30, volumePercent); playToneStep(1110, 30, volumePercent); playToneStep(1480, 30, volumePercent); playToneStep(2220, 70, volumePercent); }
  } else if (event == SoundEvent::Selection) {
    if (profile == 1) playToneStep(1800, 24, volumePercent);
    else if (profile == 2) playToneStep(1250, 42, volumePercent);
    else if (profile == 3) { playToneStep(2200, 18, volumePercent); playToneStep(1650, 22, volumePercent); }
    else if (profile == 4) { playToneStep(2350, 15, volumePercent); playToneStep(2700, 16, volumePercent); }
    else if (profile == 5) { playToneStep(1450, 18, volumePercent); playToneStep(1450, 18, volumePercent); }
    else { playToneStep(920, 30, volumePercent); }
  } else {
    if (profile == 1) { playToneStep(310, 90, volumePercent); playToneStep(240, 110, volumePercent); }
    else if (profile == 2) { playToneStep(520, 65, volumePercent); playToneStep(420, 65, volumePercent); playToneStep(520, 90, volumePercent); }
    else if (profile == 3) { playToneStep(920, 35, volumePercent); playToneStep(260, 95, volumePercent); playToneStep(760, 45, volumePercent); }
    else if (profile == 4) { playToneStep(680, 50, volumePercent); playToneStep(340, 70, volumePercent); playToneStep(170, 130, volumePercent); }
    else if (profile == 5) { for (uint8_t i = 0; i < 3; ++i) { playToneStep(820, 55, volumePercent); playToneStep(520, 55, volumePercent); } }
    else { playToneStep(1200, 20, volumePercent); playToneStep(180, 150, volumePercent); playToneStep(95, 180, volumePercent); }
  }
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
}

void applySubGhzReceiveAudio(bool active, uint8_t volumePercent) {
  if (!subGhzDirectSpeakerMode) {
    // Flipper's Sub-GHz sound mode mirrors the asynchronous CC1101 data
    // stream to its speaker. Release LEDC so GPIO21 follows the recovered
    // baseband level itself instead of chopping a fixed-pitch tone.
    ledcWrite(BUZZER_PWM_CHANNEL, 0);
    ledcWriteTone(BUZZER_PWM_CHANNEL, 0);
    ledcDetachPin(BUZZER_PIN);
    pinMode(BUZZER_PIN, OUTPUT);
    digitalWrite(BUZZER_PIN, LOW);
    subGhzDirectSpeakerMode = true;
  }
  // GPIO amplitude is fixed on this board; the configured volume still acts
  // as the sound-mode enable/mute control without altering pulse timing.
  digitalWrite(
      BUZZER_PIN,
      active && volumePercent > 0U ? HIGH : LOW);
}

void applyLedUiSettings(const StatusLedSettings& settings, bool test) {
  applyStatusLedSettings(settings);
  if (test) testStatusLedEffect();
}

void earlyParkCc1101Miso(uint8_t chipSelect, const char* label) {
  // Write-only recovery: perform the complete CC1101 manual-reset CS timing
  // before programming SO/GDO1 high-impedance.  SO may already be loading the
  // shared MISO line, so the recovery deliberately never depends on its level.
  sharedspi::deselectAll();
  delayMicroseconds(50U);
  SPI.beginTransaction(
      SPISettings(CC1101_PROBE_SPI_HZ, MSBFIRST, SPI_MODE0));

  // TI reset sequence: CSn low -> high, wait >= 40 us, CSn low, then SRES.
  digitalWrite(chipSelect, LOW);
  delayMicroseconds(15U);
  digitalWrite(chipSelect, HIGH);
  delayMicroseconds(50U);
  digitalWrite(chipSelect, LOW);
  delayMicroseconds(15U);
  SPI.transfer(cc1101bus::CC1101_SRES);
  sharedspi::release(chipSelect);
  SPI.endTransaction();
  delay(2U);

  sharedspi::deselectAll();
  SPI.beginTransaction(
      SPISettings(CC1101_PROBE_SPI_HZ, MSBFIRST, SPI_MODE0));
  sharedspi::selectOnly(chipSelect);
  SPI.transfer(cc1101bus::CC1101_IOCFG1);
  SPI.transfer(0x2EU);
  sharedspi::release(chipSelect);
  SPI.endTransaction();
  sharedspi::deselectAll();
  delayMicroseconds(10U);
  Serial.printf("[SPI] Early %s manual reset + SO quarantine // IOCFG1=0x2E @ %lukHz // idle MISO=%s\n",
                label,
                static_cast<unsigned long>(CC1101_PROBE_SPI_HZ / 1000UL),
                digitalRead(TFT_MISO) == HIGH ? "HIGH" : "LOW");
}

void prepareSharedSpiBus() {
  pinMode(TFT_CS, OUTPUT);
  pinMode(SD_CS, OUTPUT);
  pinMode(TFT_DC, OUTPUT);
  pinMode(TFT_MISO, INPUT_PULLUP);
  pinMode(NRF24_RADIO1_CE, INPUT_PULLDOWN);
  pinMode(NRF24_RADIO1_CSN, OUTPUT);
  pinMode(NRF24_RADIO2_CE, INPUT_PULLDOWN);
  pinMode(NRF24_RADIO2_CSN, OUTPUT);
  pinMode(CC1101_RADIO1_CS, OUTPUT);
  pinMode(CC1101_RADIO2_CS, OUTPUT);

  // Deselect every device before either SPI controller starts. The external
  // CSN pull-ups and CE pull-downs reinforce these boot-safe firmware states.
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);
  digitalWrite(NRF24_RADIO1_CSN, HIGH);
  digitalWrite(NRF24_RADIO2_CSN, HIGH);
  digitalWrite(CC1101_RADIO1_CS, HIGH);
  digitalWrite(CC1101_RADIO2_CS, HIGH);

  if (sharedSpiMutex == nullptr) {
    sharedSpiMutex = xSemaphoreCreateMutex();
  }

  // Initialize the Arduino SPI object once. Fresh SD mount attempts use
  // SD.end()/SD.begin() without repeatedly tearing down this shared bus.
  if (!sharedSpiStarted) {
    SPI.begin(TFT_SCK, TFT_MISO, TFT_MOSI, SD_CS);
    sharedSpiStarted = true;
    sharedspi::deselectAll();
    delayMicroseconds(10U);
    Serial.printf("[SPI] Pre-recovery idle MISO with every CS HIGH: %s\n",
                  digitalRead(TFT_MISO) == HIGH ? "HIGH" : "LOW");
    earlyParkCc1101Miso(CC1101_RADIO1_CS, "CC-A");
    earlyParkCc1101Miso(CC1101_RADIO2_CS, "CC-B");
  }

  Serial.printf(
      "[SPI] Shared bus ready once: SCK=%u MISO=%u MOSI=%u TFT_CS=%u SD_CS=%u; GPIO8 pull-up expected\n",
      static_cast<unsigned>(TFT_SCK),
      static_cast<unsigned>(TFT_MISO),
      static_cast<unsigned>(TFT_MOSI),
      static_cast<unsigned>(TFT_CS),
      static_cast<unsigned>(SD_CS));
}

void presentFormatRegionInterleaved(int16_t x, int16_t y, int16_t width, int16_t height) {
  if (display == nullptr || width <= 0 || height <= 0) return;
  uint16_t* framebuffer = display->getFramebuffer();
  if (framebuffer == nullptr) return;

  const int16_t screenWidth = display->width();
  const int16_t screenHeight = display->height();
  if (x < 0) { width = static_cast<int16_t>(width + x); x = 0; }
  if (y < 0) { height = static_cast<int16_t>(height + y); y = 0; }
  if (x + width > screenWidth) width = static_cast<int16_t>(screenWidth - x);
  if (y + height > screenHeight) height = static_cast<int16_t>(screenHeight - y);
  if (width <= 0 || height <= 0) return;

  uint16_t* pixels = framebuffer + static_cast<size_t>(y) * screenWidth + x;
  const size_t pixelCount = static_cast<size_t>(width) * height;
  if (x != 0 || width != screenWidth) {
    if (displayTransferBuffer == nullptr || pixelCount > DISPLAY_TRANSFER_PIXELS) return;
    for (int16_t row = 0; row < height; ++row) {
      std::memcpy(displayTransferBuffer + static_cast<size_t>(row) * width,
                  framebuffer + static_cast<size_t>(y + row) * screenWidth + x,
                  static_cast<size_t>(width) * sizeof(uint16_t));
    }
    pixels = displayTransferBuffer;
  }

  // The SD driver acquires the Arduino SPI transaction lock for every FatFs
  // disk write. Acquiring that same lock here lets one completed progress frame
  // fit safely between SD write batches without touching SD_CS mid-command.
  SPI.beginTransaction(SPISettings(DISPLAY_SPI_HZ, MSBFIRST, SPI_MODE0));
  sharedspi::selectOnly(TFT_CS);

  const uint16_t x2 = static_cast<uint16_t>(x + width - 1);
  const uint16_t y2 = static_cast<uint16_t>(y + height - 1);
  uint8_t window[4];

  digitalWrite(TFT_DC, LOW);
  SPI.write(0x2A);
  digitalWrite(TFT_DC, HIGH);
  window[0] = static_cast<uint8_t>(x >> 8);
  window[1] = static_cast<uint8_t>(x);
  window[2] = static_cast<uint8_t>(x2 >> 8);
  window[3] = static_cast<uint8_t>(x2);
  SPI.writeBytes(window, sizeof(window));

  digitalWrite(TFT_DC, LOW);
  SPI.write(0x2B);
  digitalWrite(TFT_DC, HIGH);
  window[0] = static_cast<uint8_t>(y >> 8);
  window[1] = static_cast<uint8_t>(y);
  window[2] = static_cast<uint8_t>(y2 >> 8);
  window[3] = static_cast<uint8_t>(y2);
  SPI.writeBytes(window, sizeof(window));

  digitalWrite(TFT_DC, LOW);
  SPI.write(0x2C);
  digitalWrite(TFT_DC, HIGH);
  SPI.writePixels(pixels, static_cast<uint32_t>(pixelCount * sizeof(uint16_t)));

  sharedspi::release(TFT_CS);
  digitalWrite(SD_CS, HIGH);
  SPI.endTransaction();
  acknowledgeFormatUiFrame();
}

void presentUiRegion(int16_t x, int16_t y, int16_t width, int16_t height) {
  if (fatFsFormatActive()) {
    presentFormatRegionInterleaved(x, y, width, height);
    return;
  }
  if (display == nullptr || physicalDisplay == nullptr || width <= 0 || height <= 0) return;
  uint16_t* framebuffer = display->getFramebuffer();
  if (framebuffer == nullptr) return;

  const int16_t screenWidth = display->width();
  const int16_t screenHeight = display->height();
  if (x < 0) { width = static_cast<int16_t>(width + x); x = 0; }
  if (y < 0) { height = static_cast<int16_t>(height + y); y = 0; }
  if (x + width > screenWidth) width = static_cast<int16_t>(screenWidth - x);
  if (y + height > screenHeight) height = static_cast<int16_t>(screenHeight - y);
  if (width <= 0 || height <= 0) return;

  // A slow FAT operation on a large card may hold the shared SPI bus for far
  // longer than a normal display transfer. Never let the core-1 UI loop sit
  // behind that operation for the old 2.5 second default timeout. During an
  // erase, a missed frame is harmless: the format worker sees the outstanding
  // frame request, yields at its next filesystem boundary, and the UI retries
  // on the following 200 ms tick. Outside formatting, retain the normal wait
  // used by navigation and boot screens.
  const bool backgroundStorageWorker =
      formatWorkerActive() || sdRecoveryWorkerActive();
  SharedSpiLock spiLock(backgroundStorageWorker ? pdMS_TO_TICKS(35)
                                                : pdMS_TO_TICKS(2500));
  if (!spiLock.locked()) {
    static uint32_t lastStorageSkipLogAt = 0;
    if (!backgroundStorageWorker || millis() - lastStorageSkipLogAt >= 1000U) {
      Serial.println("[SPI] Display transfer deferred: background SD worker owns shared bus");
      lastStorageSkipLogAt = millis();
    }
    return;
  }

  // Never allow the microSD card to remain selected during a TFT transfer.
  digitalWrite(SD_CS, HIGH);

  // Full-width regions are contiguous in the canvas and can be transferred in
  // one transaction. Narrow regions are staged in PSRAM and transferred as a
  // completed rectangle, preventing row-sweep artifacts.
  if (x == 0 && width == screenWidth) {
    physicalDisplay->draw16bitRGBBitmap(
        0, y, framebuffer + static_cast<size_t>(y) * screenWidth,
        screenWidth, height);
    digitalWrite(TFT_CS, HIGH);
    digitalWrite(SD_CS, HIGH);
    acknowledgeFormatUiFrame();
    return;
  }

  const size_t regionPixels = static_cast<size_t>(width) * height;
  if (displayTransferBuffer != nullptr && regionPixels <= DISPLAY_TRANSFER_PIXELS) {
    for (int16_t row = 0; row < height; ++row) {
      std::memcpy(
          displayTransferBuffer + static_cast<size_t>(row) * width,
          framebuffer + static_cast<size_t>(y + row) * screenWidth + x,
          static_cast<size_t>(width) * sizeof(uint16_t));
    }
    physicalDisplay->draw16bitRGBBitmap(x, y, displayTransferBuffer, width, height);
    digitalWrite(TFT_CS, HIGH);
    digitalWrite(SD_CS, HIGH);
    acknowledgeFormatUiFrame();
    return;
  }

  for (int16_t row = 0; row < height; ++row) {
    physicalDisplay->draw16bitRGBBitmap(
        x, static_cast<int16_t>(y + row),
        framebuffer + static_cast<size_t>(y + row) * screenWidth + x,
        width, 1);
  }
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);
  acknowledgeFormatUiFrame();
}

[[maybe_unused]] void captureUiTransitionFrame() {
  if (display == nullptr || transitionPreviousFrame == nullptr) return;
  uint16_t* framebuffer = display->getFramebuffer();
  if (framebuffer == nullptr) return;
  std::memcpy(transitionPreviousFrame, framebuffer,
              DISPLAY_TRANSFER_PIXELS * sizeof(uint16_t));
}

void presentSmoothUiTransition(bool forward) {
  (void)forward;
  // Snappy mode: the destination page is already complete in PSRAM, so commit
  // it in one 32 MHz transfer. No six-frame blend, delay, black clear or strip
  // animation is inserted between button press and the next screen.
  presentUiRegion(0, 0, 240, 320);
}
void beginDisplay() {
  sharedspi::deselectAll();
  manualDisplayReset();

  if (!display->begin(DISPLAY_SPI_HZ)) {
    Serial.println("[DISPLAY] ILI9341/canvas initialization failed");
    for (uint8_t attempt = 0; attempt < 3U; ++attempt) {
      delay(300);
      manualDisplayReset();
      if (display->begin(DISPLAY_SPI_HZ)) break;
      if (attempt == 2U) {
        Serial.println("[DISPLAY] Panel still offline; holding so the rest of boot cannot run blind");
        while (true) {
          delay(1000);
        }
      }
    }
  }

  physicalDisplay->setRotation(DISPLAY_ROTATION);
  display->setRotation(0);
  display->setTextWrap(false);
  displayTransferBuffer = static_cast<uint16_t*>(
      ps_malloc(DISPLAY_TRANSFER_PIXELS * sizeof(uint16_t)));
  transitionPreviousFrame = static_cast<uint16_t*>(
      ps_malloc(DISPLAY_TRANSFER_PIXELS * sizeof(uint16_t)));
  display->fillScreen(RGB565_BLACK);
  display->flush();

  Serial.printf(
      "[DISPLAY] Flicker-free framebuffer ready: %d x %d, panel rotation=%u, SPI=%lu Hz, PSRAM=%s, staging=%s\n",
      display->width(),
      display->height(),
      DISPLAY_ROTATION,
      static_cast<unsigned long>(DISPLAY_SPI_HZ),
      psramFound() ? "YES" : "NO",
      (displayTransferBuffer != nullptr && transitionPreviousFrame != nullptr)
          ? "READY" : "PARTIAL");
}


bool isSupportedGpsBaud(uint32_t baud) {
  constexpr uint32_t supported[] = {9600, 38400, 115200, 4800, 19200};
  for (const uint32_t value : supported) {
    if (value == baud) {
      return true;
    }
  }
  return false;
}

bool isSupportedGpsRxPin(uint8_t pin) {
  return pin == GPS_RX;
}

void loadGpsProfile() {
  gpsProfileCached = false;
  if (!gpsPreferences.begin(GPS_PREF_NAMESPACE, true)) {
    Serial.println("[GPS] No saved profile namespace");
    return;
  }

  const uint32_t savedBaud = gpsPreferences.getULong(GPS_PREF_BAUD_KEY, 0);
  const uint8_t savedRx = gpsPreferences.getUChar(GPS_PREF_RX_KEY, 255);
  gpsPreferences.end();

  if (!isSupportedGpsBaud(savedBaud) || !isSupportedGpsRxPin(savedRx)) {
    Serial.println("[GPS] No valid saved baud/pin profile; full scan required");
    return;
  }

  gpsCachedBaud = savedBaud;
  gpsCachedRxPin = savedRx;
  gpsProfileCached = true;
  Serial.printf(
      "[GPS] Saved profile loaded: ESP32 RX GPIO%u @ %lu baud\n",
      static_cast<unsigned>(gpsCachedRxPin),
      static_cast<unsigned long>(gpsCachedBaud));
}

void saveGpsProfile(uint8_t rxPin, uint32_t baud) {
  if (!isSupportedGpsBaud(baud) || !isSupportedGpsRxPin(rxPin)) {
    return;
  }

  if (gpsPreferences.begin(GPS_PREF_NAMESPACE, false)) {
    gpsPreferences.putULong(GPS_PREF_BAUD_KEY, baud);
    gpsPreferences.putUChar(GPS_PREF_RX_KEY, rxPin);
    gpsPreferences.end();
  }

  gpsCachedRxPin = rxPin;
  gpsCachedBaud = baud;
  gpsProfileCached = true;
  Serial.printf(
      "[GPS] Profile saved: ESP32 RX GPIO%u @ %lu baud. Future boots use fast detection.\n",
      static_cast<unsigned>(rxPin),
      static_cast<unsigned long>(baud));
}

void beginGpsInterface() {
  // Boot detection only consumes RX data, but the UART is opened full duplex
  // so later GPS tools can send receiver-specific configuration commands.
  // GPIO17 remains reserved for CC1101-B CSn.
  gpsSerial.setRxBufferSize(2048);
  loadGpsProfile();
  gpsUartStarted = true;
  Serial.printf(
      "[GPS] Auto-probe ready. ESP32 RX=%u // TX=%u // GPIO17 reserved for CC1101-B CSn\n",
      static_cast<unsigned>(GPS_RX), static_cast<unsigned>(GPS_TX));
}

struct GpsListenResult {
  bool detected = false;
  uint16_t bytesSeen = 0;
  uint16_t printableBytes = 0;
  bool sawSentenceStart = false;
  bool sawLineEnd = false;
  bool sawTalker = false;
  char sample[97] = {0};
};

GpsListenResult listenForGpsData(uint8_t rxPin, uint32_t baud, uint32_t listenMs) {
  GpsListenResult result;

  gpsSerial.end();
  delay(20);
  pinMode(rxPin, INPUT_PULLUP);
  gpsSerial.begin(baud, SERIAL_8N1, rxPin, GPS_TX);
  delay(45);

  // Discard bytes that may have arrived while the UART divider changed.
  while (gpsSerial.available() > 0) {
    gpsSerial.read();
  }

  const uint32_t startedAt = millis();
  size_t sampleLength = 0;
  char recent[4] = {0, 0, 0, 0};

  while (millis() - startedAt < listenMs) {
    while (gpsSerial.available() > 0) {
      const char value = static_cast<char>(gpsSerial.read());
      if (result.bytesSeen < UINT16_MAX) {
        ++result.bytesSeen;
      }

      if (value == '$') {
        result.sawSentenceStart = true;
      }
      if (value == '\n' || value == '\r') {
        result.sawLineEnd = true;
      }
      if (value >= 32 && value <= 126) {
        if (result.printableBytes < UINT16_MAX) {
          ++result.printableBytes;
        }
      }

      recent[0] = recent[1];
      recent[1] = recent[2];
      recent[2] = value;
      recent[3] = '\0';
      if ((recent[0] == '$') &&
          ((recent[1] == 'G' && (recent[2] == 'P' || recent[2] == 'N' || recent[2] == 'L' || recent[2] == 'A')) ||
           (recent[1] == 'B' && recent[2] == 'D'))) {
        result.sawTalker = true;
      }

      if (sampleLength < sizeof(result.sample) - 1) {
        if (value == '\r' || value == '\n') {
          result.sample[sampleLength++] = '|';
        } else if (value >= 32 && value <= 126) {
          result.sample[sampleLength++] = value;
        } else {
          result.sample[sampleLength++] = '.';
        }
        result.sample[sampleLength] = '\0';
      }
    }

    // Accept a normal NMEA line, or a substantial printable line in case this
    // receiver uses a non-standard talker prefix.
    const bool normalNmea = result.sawSentenceStart && result.sawTalker &&
                            result.sawLineEnd && result.bytesSeen >= 16;
    const bool genericAsciiStream = result.sawSentenceStart && result.sawLineEnd &&
                                    result.printableBytes >= 24;
    if (normalNmea || genericAsciiStream) {
      result.detected = true;
      break;
    }
    delay(4);
  }

  return result;
}

bool probeGpsModule() {
  if (!gpsUartStarted) {
    Serial.println("[GPS] Probe failed: UART not prepared");
    return false;
  }

  // The terminal text and radio POST lines already give the receiver roughly
  // one second to power up. When a working baud/pin was learned previously,
  // try that profile first instead of repeating the complete baud scan.
  if (gpsProfileCached) {
    Serial.printf(
        "[GPS] FAST START: testing saved profile GPIO%u @ %lu baud...\n",
        static_cast<unsigned>(gpsCachedRxPin),
        static_cast<unsigned long>(gpsCachedBaud));

    const GpsListenResult cachedResult =
        listenForGpsData(gpsCachedRxPin, gpsCachedBaud, 1200);
    Serial.printf(
        "[GPS] Cached profile: bytes=%u printable=%u dollar=%s line=%s talker=%s sample=\"%s\"\n",
        static_cast<unsigned>(cachedResult.bytesSeen),
        static_cast<unsigned>(cachedResult.printableBytes),
        cachedResult.sawSentenceStart ? "yes" : "no",
        cachedResult.sawLineEnd ? "yes" : "no",
        cachedResult.sawTalker ? "yes" : "no",
        cachedResult.sample[0] ? cachedResult.sample : "<none>");

    if (cachedResult.detected) {
      Serial.printf(
          "[GPS] SUCCESS: cached GPS profile confirmed at %lu baud on GPIO%u\n",
          static_cast<unsigned long>(gpsCachedBaud),
          static_cast<unsigned>(gpsCachedRxPin));
      gpsDetected = true;
      return true;
    }

    Serial.println("[GPS] Saved profile did not answer; falling back to full scan");
  } else {
    Serial.println("[GPS] First successful boot will learn and save the working baud rate");
  }

  constexpr uint32_t baudCandidates[] = {9600, 38400, 115200, 4800, 19200};
  constexpr uint8_t rxCandidates[] = {GPS_RX};

  uint32_t bestBaud = 0;
  uint8_t bestRxPin = GPS_RX;
  uint16_t bestBytes = 0;
  uint16_t bestPrintable = 0;
  char bestSample[97] = {0};

  for (uint8_t rxIndex = 0; rxIndex < sizeof(rxCandidates) / sizeof(rxCandidates[0]); ++rxIndex) {
    const uint8_t rxPin = rxCandidates[rxIndex];

    for (uint8_t baudIndex = 0; baudIndex < sizeof(baudCandidates) / sizeof(baudCandidates[0]); ++baudIndex) {
      const uint32_t baud = baudCandidates[baudIndex];

      // Do not waste another full listen window on a cached combination that
      // was already tested immediately above.
      if (gpsProfileCached && rxPin == gpsCachedRxPin && baud == gpsCachedBaud) {
        continue;
      }

      const uint32_t listenMs = (rxPin == GPS_RX && baud == 9600) ? 1600 : 850;

      Serial.printf("[GPS] Testing ESP32 RX GPIO%u at %lu baud...\n",
                    static_cast<unsigned>(rxPin),
                    static_cast<unsigned long>(baud));

      const GpsListenResult result = listenForGpsData(rxPin, baud, listenMs);
      Serial.printf(
          "[GPS] GPIO%u @ %lu: bytes=%u printable=%u dollar=%s line=%s talker=%s sample=\"%s\"\n",
          static_cast<unsigned>(rxPin),
          static_cast<unsigned long>(baud),
          static_cast<unsigned>(result.bytesSeen),
          static_cast<unsigned>(result.printableBytes),
          result.sawSentenceStart ? "yes" : "no",
          result.sawLineEnd ? "yes" : "no",
          result.sawTalker ? "yes" : "no",
          result.sample[0] ? result.sample : "<none>");

      if (result.bytesSeen > bestBytes ||
          (result.bytesSeen == bestBytes && result.printableBytes > bestPrintable)) {
        bestBytes = result.bytesSeen;
        bestPrintable = result.printableBytes;
        bestBaud = baud;
        bestRxPin = rxPin;
        strncpy(bestSample, result.sample, sizeof(bestSample) - 1);
        bestSample[sizeof(bestSample) - 1] = '\0';
      }

      if (result.detected) {
        Serial.printf(
            "[GPS] SUCCESS: NMEA detected on ESP32 RX GPIO%u at %lu baud\n",
            static_cast<unsigned>(rxPin),
            static_cast<unsigned long>(baud));
        saveGpsProfile(rxPin, baud);
        gpsDetected = true;
        return true;
      }
    }
  }

  gpsDetected = false;
  gpsSerial.end();
  const uint8_t restoreRx = gpsProfileCached ? gpsCachedRxPin : GPS_RX;
  const uint32_t restoreBaud = gpsProfileCached ? gpsCachedBaud : 9600;
  gpsSerial.begin(restoreBaud, SERIAL_8N1, restoreRx, GPS_TX);

  Serial.printf(
      "[GPS] FAILED: no valid NMEA. Best attempt GPIO%u @ %lu saw %u bytes (%u printable), sample=\"%s\"\n",
      static_cast<unsigned>(bestRxPin),
      static_cast<unsigned long>(bestBaud),
      static_cast<unsigned>(bestBytes),
      static_cast<unsigned>(bestPrintable),
      bestSample[0] ? bestSample : "<none>");
  Serial.println("[GPS] If every attempt shows 0 bytes, check GPS power, common ground, and GPS TX continuity.");
  Serial.println("[GPS] Wiring: GPS TX -> ESP32 GPIO16; ESP32 GPIO20 -> GPS RX through 1k; common ground.");
  return false;
}

uint8_t parseNmeaUnsignedField(const char* sentence, uint8_t wantedField) {
  if (sentence == nullptr) return 0;
  uint8_t field = 0;
  const char* cursor = sentence;
  while (*cursor != '\0' && *cursor != '*') {
    if (*cursor == ',') {
      ++field;
      ++cursor;
      if (field == wantedField) {
        uint16_t value = 0;
        bool sawDigit = false;
        while (*cursor >= '0' && *cursor <= '9') {
          sawDigit = true;
          value = static_cast<uint16_t>(value * 10U + static_cast<uint16_t>(*cursor - '0'));
          ++cursor;
        }
        return sawDigit ? static_cast<uint8_t>(value > 255U ? 255U : value) : 0;
      }
      continue;
    }
    ++cursor;
  }
  return 0;
}

uint16_t parseNmeaUnsigned16Field(const char* sentence,
                                  uint8_t wantedField,
                                  bool* valid = nullptr) {
  if (valid != nullptr) *valid = false;
  if (sentence == nullptr) return 0;

  uint8_t field = 0;
  const char* cursor = sentence;
  while (*cursor != '\0' && *cursor != '*') {
    if (*cursor == ',') {
      ++field;
      ++cursor;
      if (field != wantedField) continue;

      uint32_t value = 0;
      bool sawDigit = false;
      while (*cursor >= '0' && *cursor <= '9') {
        sawDigit = true;
        value = value * 10U + static_cast<uint32_t>(*cursor - '0');
        ++cursor;
      }
      if (valid != nullptr) *valid = sawDigit;
      return sawDigit
          ? static_cast<uint16_t>(std::min<uint32_t>(65535U, value))
          : 0U;
    }
    ++cursor;
  }
  return 0U;
}

GpsConstellation gpsConstellationFromTalker(char talker0, char talker1,
                                            uint16_t prn) {
  if (talker0 == 'G' && talker1 == 'P') {
    if (prn >= 120U && prn <= 158U) return GpsConstellation::Sbas;
    if (prn >= 193U && prn <= 199U) return GpsConstellation::Qzss;
    return GpsConstellation::Gps;
  }
  if (talker0 == 'G' && talker1 == 'L') return GpsConstellation::Glonass;
  if ((talker0 == 'B' && talker1 == 'D') ||
      (talker0 == 'G' && talker1 == 'B')) {
    return GpsConstellation::Beidou;
  }
  if (talker0 == 'G' && talker1 == 'A') return GpsConstellation::Galileo;
  if ((talker0 == 'G' && talker1 == 'Q') ||
      (talker0 == 'Q' && talker1 == 'Z')) {
    return GpsConstellation::Qzss;
  }
  return GpsConstellation::Unknown;
}

bool gpsSatelliteUsed(uint16_t prn) {
  for (uint8_t index = 0; index < gpsUsedSatelliteCount; ++index) {
    if (gpsUsedSatellitePrns[index] == prn) return true;
  }
  return false;
}

void updateGpsSatelliteRecord(char talker0, char talker1,
                              uint16_t prn, uint8_t elevation,
                              uint16_t azimuth, uint8_t snr,
                              uint32_t now) {
  if (prn == 0U) return;
  const GpsConstellation constellation =
      gpsConstellationFromTalker(talker0, talker1, prn);

  GpsSatelliteRecord* freeSlot = nullptr;
  GpsSatelliteRecord* oldestSlot = &gpsSatelliteRecords[0];
  for (auto& record : gpsSatelliteRecords) {
    if (record.updatedAt == 0U && freeSlot == nullptr) freeSlot = &record;
    if (record.updatedAt < oldestSlot->updatedAt) oldestSlot = &record;
    if (record.updatedAt != 0U &&
        record.info.prn == prn &&
        record.info.constellation == constellation) {
      freeSlot = &record;
      break;
    }
  }

  GpsSatelliteRecord& target =
      freeSlot != nullptr ? *freeSlot : *oldestSlot;
  target.info.prn = prn;
  target.info.elevationDeg = std::min<uint8_t>(90U, elevation);
  target.info.azimuthDeg = static_cast<uint16_t>(azimuth % 360U);
  target.info.snrDbHz = snr;
  target.info.constellation = constellation;
  target.info.usedInFix = gpsSatelliteUsed(prn);
  target.updatedAt = now;
}

void parseGpsGsvSatellites(const char* sentence, uint32_t now) {
  for (uint8_t group = 0; group < 4U; ++group) {
    const uint8_t baseField = static_cast<uint8_t>(4U + group * 4U);
    bool prnValid = false;
    const uint16_t prn =
        parseNmeaUnsigned16Field(sentence, baseField, &prnValid);
    if (!prnValid || prn == 0U) continue;

    bool elevationValid = false;
    bool azimuthValid = false;
    bool snrValid = false;
    const uint16_t elevation = parseNmeaUnsigned16Field(
        sentence, static_cast<uint8_t>(baseField + 1U), &elevationValid);
    const uint16_t azimuth = parseNmeaUnsigned16Field(
        sentence, static_cast<uint8_t>(baseField + 2U), &azimuthValid);
    const uint16_t snr = parseNmeaUnsigned16Field(
        sentence, static_cast<uint8_t>(baseField + 3U), &snrValid);

    updateGpsSatelliteRecord(
        sentence[1], sentence[2], prn,
        elevationValid ? static_cast<uint8_t>(
            std::min<uint16_t>(90U, elevation)) : 0U,
        azimuthValid ? azimuth : 0U,
        snrValid ? static_cast<uint8_t>(
            std::min<uint16_t>(99U, snr)) : 0U,
        now);
  }
}

void parseGpsGsaUsedSatellites(const char* sentence) {
  gpsUsedSatelliteCount = 0;
  for (uint8_t field = 3U; field <= 14U &&
       gpsUsedSatelliteCount < gpsUsedSatellitePrns.size(); ++field) {
    bool valid = false;
    const uint16_t prn = parseNmeaUnsigned16Field(sentence, field, &valid);
    if (!valid || prn == 0U) continue;
    gpsUsedSatellitePrns[gpsUsedSatelliteCount++] = prn;
  }

  for (auto& record : gpsSatelliteRecords) {
    if (record.updatedAt != 0U) {
      record.info.usedInFix = gpsSatelliteUsed(record.info.prn);
    }
  }
}

void copyFreshGpsSatellites(GpsLiveData& live, uint32_t now) {
  constexpr uint32_t kSatelliteFreshMs = 12000U;
  live.satelliteCount = 0;
  for (const auto& record : gpsSatelliteRecords) {
    if (record.updatedAt == 0U ||
        now - record.updatedAt > kSatelliteFreshMs ||
        live.satelliteCount >= kGpsMaxSatellites) {
      continue;
    }
    live.satellites[live.satelliteCount++] = record.info;
  }

  std::sort(live.satellites,
            live.satellites + live.satelliteCount,
            [](const GpsSatelliteInfo& left,
               const GpsSatelliteInfo& right) {
              if (left.usedInFix != right.usedInFix) {
                return left.usedInFix > right.usedInFix;
              }
              if (left.snrDbHz != right.snrDbHz) {
                return left.snrDbHz > right.snrDbHz;
              }
              return left.prn < right.prn;
            });
}

bool parseNmeaDecimalHundredths(const char* sentence, uint8_t wantedField, uint16_t& outValue) {
  if (sentence == nullptr) return false;
  uint8_t field = 0;
  const char* cursor = sentence;
  while (*cursor != '\0' && *cursor != '*') {
    if (*cursor == ',') {
      ++field;
      ++cursor;
      if (field != wantedField) continue;

      uint32_t whole = 0;
      uint32_t fraction = 0;
      uint8_t fractionDigits = 0;
      bool sawDigit = false;
      while (*cursor >= '0' && *cursor <= '9') {
        sawDigit = true;
        whole = whole * 10U + static_cast<uint32_t>(*cursor - '0');
        ++cursor;
      }
      if (*cursor == '.') {
        ++cursor;
        while (*cursor >= '0' && *cursor <= '9' && fractionDigits < 2) {
          fraction = fraction * 10U + static_cast<uint32_t>(*cursor - '0');
          ++fractionDigits;
          ++cursor;
        }
      }
      if (!sawDigit) return false;
      if (fractionDigits == 0) fraction *= 100U;
      else if (fractionDigits == 1) fraction *= 10U;
      const uint32_t combined = whole * 100U + fraction;
      outValue = static_cast<uint16_t>(combined > 65535U ? 65535U : combined);
      return true;
    }
    ++cursor;
  }
  return false;
}

void updateGsvTalkerCount(const char talker0, const char talker1, uint8_t count, uint32_t now) {
  for (auto& slot : gpsGsvTalkers) {
    if (slot.talker[0] == talker0 && slot.talker[1] == talker1) {
      slot.count = count;
      slot.updatedAt = now;
      return;
    }
  }
  for (auto& slot : gpsGsvTalkers) {
    if (slot.talker[0] == 0) {
      slot.talker[0] = talker0;
      slot.talker[1] = talker1;
      slot.talker[2] = 0;
      slot.count = count;
      slot.updatedAt = now;
      return;
    }
  }
}

void recomputeSatellitesInView(uint32_t now) {
  constexpr uint32_t kGsvFreshMs = 15000U;
  uint8_t combinedGn = 0;
  bool combinedGnFresh = false;
  uint16_t constellationSum = 0;

  for (const auto& slot : gpsGsvTalkers) {
    if (slot.talker[0] == 0 || slot.updatedAt == 0 || now - slot.updatedAt > kGsvFreshMs) continue;
    if (slot.talker[0] == 'G' && slot.talker[1] == 'N') {
      combinedGn = slot.count;
      combinedGnFresh = true;
    } else {
      constellationSum = static_cast<uint16_t>(constellationSum + slot.count);
    }
  }

  if (combinedGnFresh) {
    gpsSatellitesInView = combinedGn;
  } else {
    gpsSatellitesInView = static_cast<uint8_t>(constellationSum > 255U ? 255U : constellationSum);
  }
}

void processGpsSentence(const char* sentence) {
  if (sentence == nullptr || sentence[0] != '$') return;
  const size_t length = std::strlen(sentence);
  if (length < 7) return;

  const uint32_t now = millis();
  const bool isGsv = sentence[3] == 'G' && sentence[4] == 'S' && sentence[5] == 'V';
  const bool isGga = sentence[3] == 'G' && sentence[4] == 'G' && sentence[5] == 'A';
  const bool isGsa = sentence[3] == 'G' && sentence[4] == 'S' && sentence[5] == 'A';

  if (isGsv) {
    const uint8_t inView = parseNmeaUnsignedField(sentence, 3);
    updateGsvTalkerCount(sentence[1], sentence[2], inView, now);
    parseGpsGsvSatellites(sentence, now);
    recomputeSatellitesInView(now);
    gpsSatellitesInViewUpdatedAt = now;
  }

  if (isGga) {
    gpsFixQuality = parseNmeaUnsignedField(sentence, 6);
    gpsFixQualityUpdatedAt = now;
    gpsSatellitesUsedRaw = parseNmeaUnsignedField(sentence, 7);
    gpsSatellitesUsedUpdatedAt = now;
    gpsHdopValid = parseNmeaDecimalHundredths(sentence, 8, gpsHdopX100);
    gpsHdopUpdatedAt = now;
  }

  if (isGsa) {
    gpsFixType = parseNmeaUnsignedField(sentence, 2);
    gpsFixTypeUpdatedAt = now;
    parseGpsGsaUsedSatellites(sentence);
  }
}

void serviceGpsStream() {
  while (gpsSerial.available() > 0) {
    const char value = static_cast<char>(gpsSerial.read());
    gpsParser.encode(value);
    gpsLastByteAt = millis();
    ++gpsNmeaRateWindowBytes;

    if (value == '\n' || value == '\r') {
      if (gpsNmeaLineLength > 0) {
        gpsNmeaLine[gpsNmeaLineLength] = '\0';
        processGpsSentence(gpsNmeaLine);
        gpsNmeaLineLength = 0;
      }
      continue;
    }

    if (gpsNmeaLineLength + 1U < sizeof(gpsNmeaLine)) {
      gpsNmeaLine[gpsNmeaLineLength++] = value;
    } else {
      gpsNmeaLineLength = 0;
    }
  }

  const uint32_t now = millis();
  if (gpsNmeaRateWindowAt == 0U) gpsNmeaRateWindowAt = now;
  if (now - gpsNmeaRateWindowAt >= 1000U) {
    const uint32_t elapsed = std::max<uint32_t>(1U, now - gpsNmeaRateWindowAt);
    gpsNmeaBytesPerSecond = static_cast<uint16_t>(
        std::min<uint32_t>(65535U,
            gpsNmeaRateWindowBytes * 1000U / elapsed));
    gpsNmeaRateWindowBytes = 0;
    gpsNmeaRateWindowAt = now;
  }

  recomputeSatellitesInView(now);
  if (now - gpsLastUiPushAt < 250U) return;
  gpsLastUiPushAt = now;

  const bool rawFixFresh =
      gpsFixQualityUpdatedAt != 0 && now - gpsFixQualityUpdatedAt < 5000U;
  const bool fixTypeFresh =
      gpsFixTypeUpdatedAt != 0 && now - gpsFixTypeUpdatedAt < 5000U;
  const bool rawUsedFresh =
      gpsSatellitesUsedUpdatedAt != 0 &&
      now - gpsSatellitesUsedUpdatedAt < 5000U;

  GpsLiveData live;
  live.streamActive = gpsLastByteAt != 0 && now - gpsLastByteAt < 3000U;
  live.fixQuality = rawFixFresh ? gpsFixQuality : 0;
  live.fixType = fixTypeFresh ? gpsFixType : 1;
  live.locationValid =
      gpsParser.location.isValid() && gpsParser.location.age() < 7000U &&
      ((rawFixFresh && gpsFixQuality > 0) ||
       (fixTypeFresh && gpsFixType >= 2));
  live.latitude = live.locationValid ? gpsParser.location.lat() : 0.0;
  live.longitude = live.locationValid ? gpsParser.location.lng() : 0.0;
  live.locationAgeMs = gpsParser.location.isValid()
      ? gpsParser.location.age() : UINT32_MAX;

  live.altitudeValid = live.streamActive && gpsParser.altitude.isValid();
  if (live.altitudeValid) {
    const double centimeters = gpsParser.altitude.meters() * 100.0;
    live.altitudeCm = static_cast<int32_t>(std::lround(
        std::max<double>(-2147483647.0,
                         std::min<double>(2147483647.0, centimeters))));
  }

  live.speedValid = live.streamActive && gpsParser.speed.isValid();
  if (live.speedValid) {
    live.speedKphX100 = static_cast<uint16_t>(std::lround(
        std::max<double>(0.0,
                         std::min<double>(655.35,
                                          gpsParser.speed.kmph())) *
        100.0));
  }

  live.courseValid = live.streamActive && gpsParser.course.isValid();
  if (live.courseValid) {
    double course = gpsParser.course.deg();
    while (course < 0.0) course += 360.0;
    while (course >= 360.0) course -= 360.0;
    live.courseDegX100 = static_cast<uint16_t>(
        std::lround(course * 100.0));
  }

  live.dateValid = live.streamActive && gpsParser.date.isValid();
  if (live.dateValid) {
    live.year = gpsParser.date.year();
    live.month = gpsParser.date.month();
    live.day = gpsParser.date.day();
  }

  live.timeValid = live.streamActive && gpsParser.time.isValid();
  if (live.timeValid) {
    live.hour = gpsParser.time.hour();
    live.minute = gpsParser.time.minute();
    live.second = gpsParser.time.second();
    live.centisecond = gpsParser.time.centisecond();
  }

  if (rawUsedFresh) {
    live.satellitesUsedValid = true;
    live.satellitesUsed = gpsSatellitesUsedRaw;
  } else {
    live.satellitesUsedValid = gpsParser.satellites.isValid();
    live.satellitesUsed = live.satellitesUsedValid
        ? static_cast<uint8_t>(
              gpsParser.satellites.value() > 255U
                  ? 255U : gpsParser.satellites.value())
        : 0;
  }

  live.satellitesInViewValid =
      gpsSatellitesInViewUpdatedAt != 0 &&
      now - gpsSatellitesInViewUpdatedAt < 15000U;
  live.satellitesInView =
      live.satellitesInViewValid ? gpsSatellitesInView : 0;
  live.hdopValid = gpsHdopValid && gpsHdopUpdatedAt != 0 &&
      now - gpsHdopUpdatedAt < 5000U;
  live.hdopX100 = live.hdopValid ? gpsHdopX100 : 0;
  live.nmeaBytesPerSecond = gpsNmeaBytesPerSecond;
  live.charsProcessed = gpsParser.charsProcessed();
  live.passedChecksum = gpsParser.passedChecksum();
  live.failedChecksum = gpsParser.failedChecksum();
  copyFreshGpsSatellites(live, now);

  gpsCurrentLive = live;
  mainMenu.setGpsLiveData(live);
}

constexpr const char* kWardrivePreferencesNamespace = "skullwd";
constexpr const char* kWardriveModePreferenceKey = "mode";
constexpr const char* kWardriveFilePreferenceKey = "file";
constexpr uint32_t kWardriveBothPhaseMs = 8000U;
constexpr uint32_t kWardriveSnapshotIntervalMs = 750U;
constexpr uint32_t kWardriveFlushIntervalMs = 5000U;
constexpr uint32_t kWardriveMaximumFixAgeMs = 5000U;
constexpr const char* kWigleCsvHeader =
    "MAC,SSID,AuthMode,FirstSeen,Channel,Frequency,RSSI,"
    "CurrentLatitude,CurrentLongitude,AltitudeMeters,AccuracyMeters,"
    "RCOIs,MfgrId,Type";
constexpr const char* kWiglePreHeader =
    "WigleWifi-1.6,appRelease=96.8,model=ESP32-S3-N16R8,"
    "release=GPS-WARDRIVE-V1,device=ProjectSkullBreaker,display=240x320,"
    "board=ESP32-S3-N16R8,brand=Project SKULLBREAKER,star=Sol,body=3,subBody=0";

GpsSuiteMode gpsSuiteModeForWardrive(GpsWardriveMode mode) {
  switch (mode) {
    case GpsWardriveMode::WifiOnly: return GpsSuiteMode::WifiWardrive;
    case GpsWardriveMode::BleOnly: return GpsSuiteMode::BleWardrive;
    case GpsWardriveMode::WifiBle: return GpsSuiteMode::WifiBleWardrive;
  }
  return GpsSuiteMode::WifiBleWardrive;
}

const char* gpsSuiteModeFileName(GpsWardriveMode mode) {
  switch (mode) {
    case GpsWardriveMode::WifiOnly: return "Wifi_only.csv";
    case GpsWardriveMode::BleOnly: return "BLE_only.csv";
    case GpsWardriveMode::WifiBle: return "Wifi_BLE.csv";
  }
  return "Wifi_BLE.csv";
}

const char* gpsSuiteModeFileStem(GpsWardriveMode mode) {
  switch (mode) {
    case GpsWardriveMode::WifiOnly: return "Wifi_only";
    case GpsWardriveMode::BleOnly: return "BLE_only";
    case GpsWardriveMode::WifiBle: return "Wifi_BLE";
  }
  return "Wifi_BLE";
}

void gpsSuiteLoadSettings() {
  if (gpsSuiteRuntime.settingsLoaded) return;
  gpsSuiteRuntime.settingsLoaded = true;

  GpsWardriveMode mode = GpsWardriveMode::WifiBle;
  GpsWardriveFilePolicy policy = GpsWardriveFilePolicy::AppendModeFile;
  if (gpsWardrivePreferences.begin(kWardrivePreferencesNamespace, true)) {
    const uint8_t storedMode = gpsWardrivePreferences.getUChar(
        kWardriveModePreferenceKey,
        static_cast<uint8_t>(GpsWardriveMode::WifiBle));
    const uint8_t storedFile = gpsWardrivePreferences.getUChar(
        kWardriveFilePreferenceKey,
        static_cast<uint8_t>(GpsWardriveFilePolicy::AppendModeFile));
    gpsWardrivePreferences.end();
    if (storedMode <= static_cast<uint8_t>(GpsWardriveMode::WifiBle)) {
      mode = static_cast<GpsWardriveMode>(storedMode);
    }
    if (storedFile <=
        static_cast<uint8_t>(GpsWardriveFilePolicy::NewFileEachSession)) {
      policy = static_cast<GpsWardriveFilePolicy>(storedFile);
    }
  }

  gpsSuiteRuntime.snapshot.wardriveMode = mode;
  gpsSuiteRuntime.snapshot.filePolicy = policy;
  gpsSuiteRuntime.snapshot.mode = GpsSuiteMode::Idle;
  std::snprintf(gpsSuiteRuntime.snapshot.status,
                sizeof(gpsSuiteRuntime.snapshot.status), "%s", "READY");
  Serial.printf("[GPS-WARDRIVE] Restored mode=%u filePolicy=%u\n",
                static_cast<unsigned>(mode), static_cast<unsigned>(policy));
}

void gpsSuiteSaveSettings() {
  if (!gpsSuiteRuntime.settingsLoaded) return;
  if (gpsWardrivePreferences.begin(kWardrivePreferencesNamespace, false)) {
    gpsWardrivePreferences.putUChar(
        kWardriveModePreferenceKey,
        static_cast<uint8_t>(gpsSuiteRuntime.snapshot.wardriveMode));
    gpsWardrivePreferences.putUChar(
        kWardriveFilePreferenceKey,
        static_cast<uint8_t>(gpsSuiteRuntime.snapshot.filePolicy));
    gpsWardrivePreferences.end();
  }
}

bool gpsSuiteFixReady() {
  return gpsCurrentLive.locationValid && gpsCurrentLive.dateValid &&
      gpsCurrentLive.timeValid &&
      gpsCurrentLive.locationAgeMs != UINT32_MAX &&
      gpsCurrentLive.locationAgeMs <= kWardriveMaximumFixAgeMs;
}

uint32_t gpsSuiteHashTyped(char typePrefix, const char* textValue) {
  uint32_t hash = 2166136261UL;
  hash ^= static_cast<uint8_t>(typePrefix);
  hash *= 16777619UL;
  if (textValue != nullptr) {
    while (*textValue != '\0') {
      hash ^= static_cast<uint8_t>(*textValue++);
      hash *= 16777619UL;
    }
  }
  return hash == 0U ? 1U : hash;
}

void gpsSuiteReleaseBuffers() {
  if (gpsSuiteRuntime.wifiSnapshot != nullptr) {
    heap_caps_free(gpsSuiteRuntime.wifiSnapshot);
    gpsSuiteRuntime.wifiSnapshot = nullptr;
  }
  if (gpsSuiteRuntime.bleSnapshot != nullptr) {
    heap_caps_free(gpsSuiteRuntime.bleSnapshot);
    gpsSuiteRuntime.bleSnapshot = nullptr;
  }
  if (gpsSuiteRuntime.seenHashes != nullptr) {
    heap_caps_free(gpsSuiteRuntime.seenHashes);
    gpsSuiteRuntime.seenHashes = nullptr;
  }
  gpsSuiteRuntime.seenHashCapacity = 0;
  gpsSuiteRuntime.seenHashCount = 0;
}

bool gpsSuiteAllocateSeenHashes(uint16_t capacity = 512U) {
  gpsSuiteRuntime.seenHashes = static_cast<uint32_t*>(heap_caps_calloc(
      capacity, sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (gpsSuiteRuntime.seenHashes == nullptr) {
    gpsSuiteRuntime.seenHashes = static_cast<uint32_t*>(
        calloc(capacity, sizeof(uint32_t)));
  }
  if (gpsSuiteRuntime.seenHashes == nullptr) return false;
  gpsSuiteRuntime.seenHashCapacity = capacity;
  gpsSuiteRuntime.seenHashCount = 0;
  return true;
}

bool gpsSuiteRememberUnique(char typePrefix, const char* identity) {
  if (gpsSuiteRuntime.seenHashes == nullptr ||
      gpsSuiteRuntime.seenHashCapacity == 0U) {
    return true;
  }
  const uint32_t hash = gpsSuiteHashTyped(typePrefix, identity);
  for (uint16_t index = 0; index < gpsSuiteRuntime.seenHashCapacity; ++index) {
    if (gpsSuiteRuntime.seenHashes[index] == hash) return false;
    if (gpsSuiteRuntime.seenHashes[index] == 0U) {
      gpsSuiteRuntime.seenHashes[index] = hash;
      if (gpsSuiteRuntime.seenHashCount < UINT16_MAX) {
        ++gpsSuiteRuntime.seenHashCount;
      }
      return true;
    }
  }
  gpsSuiteRuntime.seenHashes[hash % gpsSuiteRuntime.seenHashCapacity] = hash;
  return true;
}

void gpsSuitePrintCsvEscaped(File& file, const char* value) {
  file.print('"');
  if (value != nullptr) {
    while (*value != '\0') {
      if (*value == '"') file.print('"');
      file.print(*value++);
    }
  }
  file.print('"');
}

void gpsSuiteFormatFirstSeen(char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0U) return;
  if (!gpsCurrentLive.dateValid || !gpsCurrentLive.timeValid) {
    output[0] = '\0';
    return;
  }
  std::snprintf(output, outputSize, "%04u-%02u-%02u %02u:%02u:%02u",
                static_cast<unsigned>(gpsCurrentLive.year),
                static_cast<unsigned>(gpsCurrentLive.month),
                static_cast<unsigned>(gpsCurrentLive.day),
                static_cast<unsigned>(gpsCurrentLive.hour),
                static_cast<unsigned>(gpsCurrentLive.minute),
                static_cast<unsigned>(gpsCurrentLive.second));
}

void gpsSuiteFormatSessionStamp(char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0U) return;
  if (gpsCurrentLive.dateValid && gpsCurrentLive.timeValid) {
    std::snprintf(output, outputSize, "%04u%02u%02u_%02u%02u%02u",
                  static_cast<unsigned>(gpsCurrentLive.year),
                  static_cast<unsigned>(gpsCurrentLive.month),
                  static_cast<unsigned>(gpsCurrentLive.day),
                  static_cast<unsigned>(gpsCurrentLive.hour),
                  static_cast<unsigned>(gpsCurrentLive.minute),
                  static_cast<unsigned>(gpsCurrentLive.second));
  } else {
    std::snprintf(output, outputSize, "%08lX",
                  static_cast<unsigned long>(millis()));
  }
}

uint8_t gpsSuiteWifiChannel(const WifiListEntry& entry) {
  for (uint8_t channel = 1U; channel <= 13U; ++channel) {
    if ((entry.channelMask & (1U << (channel - 1U))) != 0U) return channel;
  }
  return 0U;
}

uint16_t gpsSuiteWifiFrequency(uint8_t channel) {
  if (channel >= 1U && channel <= 13U) {
    return static_cast<uint16_t>(2407U + channel * 5U);
  }
  if (channel == 14U) return 2484U;
  return 0U;
}

void gpsSuiteFormatWifiCapabilities(const WifiListEntry& entry,
                                    char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0U) return;
  if (entry.security[0] == '\0') {
    std::snprintf(output, outputSize, "%s", "[ESS]");
  } else if (entry.security[0] == '[') {
    std::snprintf(output, outputSize, "%s", entry.security);
  } else {
    std::snprintf(output, outputSize, "[%s][ESS]", entry.security);
  }
}

void gpsSuiteWritePositionFields(File& file) {
  file.print(gpsCurrentLive.latitude, 8);
  file.print(',');
  file.print(gpsCurrentLive.longitude, 8);
  file.print(',');
  if (gpsCurrentLive.altitudeValid) {
    file.print(static_cast<long>(std::lround(
        static_cast<double>(gpsCurrentLive.altitudeCm) / 100.0)));
  }
  file.print(',');
  if (gpsCurrentLive.hdopValid) {
    const double accuracyMeters = std::max(
        1.0, static_cast<double>(gpsCurrentLive.hdopX100) * 0.05);
    file.print(accuracyMeters, 2);
  }
}

bool gpsSuiteBuildLogPath(char* output, size_t outputSize) {
  if (output == nullptr || outputSize == 0U) return false;
  SharedSpiLock lock(pdMS_TO_TICKS(2500));
  if (!lock.locked()) return false;
  digitalWrite(TFT_CS, HIGH);
  if (!SD.exists(storage_paths::kGpsRoot)) SD.mkdir(storage_paths::kGpsRoot);
  if (!SD.exists(storage_paths::kGpsTracks)) {
    SD.mkdir(storage_paths::kGpsTracks);
  }

  if (gpsSuiteRuntime.snapshot.filePolicy ==
      GpsWardriveFilePolicy::AppendModeFile) {
    std::snprintf(output, outputSize, "%s/%s", storage_paths::kGpsTracks,
                  gpsSuiteModeFileName(gpsSuiteRuntime.snapshot.wardriveMode));
    return true;
  }

  char stamp[28] = {0};
  gpsSuiteFormatSessionStamp(stamp, sizeof(stamp));
  for (uint16_t sequence = 0; sequence < 1000U; ++sequence) {
    if (sequence == 0U) {
      std::snprintf(output, outputSize, "%s/%s_%s.csv",
                    storage_paths::kGpsTracks,
                    gpsSuiteModeFileStem(gpsSuiteRuntime.snapshot.wardriveMode),
                    stamp);
    } else {
      std::snprintf(output, outputSize, "%s/%s_%s_%03u.csv",
                    storage_paths::kGpsTracks,
                    gpsSuiteModeFileStem(gpsSuiteRuntime.snapshot.wardriveMode),
                    stamp, static_cast<unsigned>(sequence));
    }
    if (!SD.exists(output)) return true;
  }
  output[0] = '\0';
  return false;
}

void gpsSuiteCloseFile() {
  if (!gpsSuiteRuntime.file) return;
  SharedSpiLock lock(pdMS_TO_TICKS(2500));
  if (lock.locked()) {
    digitalWrite(TFT_CS, HIGH);
    gpsSuiteRuntime.file.flush();
    gpsSuiteRuntime.file.close();
  } else {
    gpsSuiteRuntime.file.close();
  }
}

bool gpsSuiteOpenWigleFile() {
  char path[sizeof(gpsSuiteRuntime.snapshot.path)] = {0};
  if (!gpsSuiteBuildLogPath(path, sizeof(path))) {
    std::snprintf(gpsSuiteRuntime.snapshot.status,
                  sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                  "LOG PATH CREATE FAILED");
    return false;
  }

  SharedSpiLock lock(pdMS_TO_TICKS(2500));
  if (!lock.locked()) {
    std::snprintf(gpsSuiteRuntime.snapshot.status,
                  sizeof(gpsSuiteRuntime.snapshot.status), "%s", "SD BUS BUSY");
    return false;
  }
  digitalWrite(TFT_CS, HIGH);
  const bool existed = SD.exists(path);
  gpsSuiteRuntime.file = SD.open(
      path,
      gpsSuiteRuntime.snapshot.filePolicy ==
              GpsWardriveFilePolicy::AppendModeFile
          ? FILE_APPEND : FILE_WRITE);
  if (!gpsSuiteRuntime.file) {
    std::snprintf(gpsSuiteRuntime.snapshot.status,
                  sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                  "WIGLE CSV OPEN FAILED");
    return false;
  }

  const bool writeHeader = !existed || gpsSuiteRuntime.file.size() == 0U;
  if (writeHeader) {
    gpsSuiteRuntime.file.println(kWiglePreHeader);
    gpsSuiteRuntime.file.println(kWigleCsvHeader);
  }
  gpsSuiteRuntime.file.flush();
  std::snprintf(gpsSuiteRuntime.snapshot.path,
                sizeof(gpsSuiteRuntime.snapshot.path), "%s", path);
  return true;
}

bool gpsSuiteAllocateWifiSnapshot() {
  if (gpsSuiteRuntime.wifiSnapshot != nullptr) return true;
  gpsSuiteRuntime.wifiSnapshot = static_cast<WifiSnapshot*>(heap_caps_calloc(
      1, sizeof(WifiSnapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (gpsSuiteRuntime.wifiSnapshot == nullptr) {
    gpsSuiteRuntime.wifiSnapshot = static_cast<WifiSnapshot*>(
        calloc(1, sizeof(WifiSnapshot)));
  }
  return gpsSuiteRuntime.wifiSnapshot != nullptr;
}

bool gpsSuiteAllocateBleSnapshot() {
  if (gpsSuiteRuntime.bleSnapshot != nullptr) return true;
  gpsSuiteRuntime.bleSnapshot = static_cast<BluetoothSnapshot*>(
      heap_caps_calloc(1, sizeof(BluetoothSnapshot),
                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (gpsSuiteRuntime.bleSnapshot == nullptr) {
    gpsSuiteRuntime.bleSnapshot = static_cast<BluetoothSnapshot*>(
        calloc(1, sizeof(BluetoothSnapshot)));
  }
  return gpsSuiteRuntime.bleSnapshot != nullptr;
}

void gpsSuiteStopWifiRadio() {
  if (gpsSuiteRuntime.wifiSnapshot != nullptr &&
      gpsSuiteRuntime.wifiSnapshot->running) {
    handleWifiCommand(WifiCommand::Stop, WifiToolId::ScanAps,
                      *gpsSuiteRuntime.wifiSnapshot);
  }
  gpsSuiteRuntime.snapshot.wifiReady = false;
}

void gpsSuiteStopBleRadio() {
  if (gpsSuiteRuntime.bleSnapshot != nullptr &&
      gpsSuiteRuntime.bleSnapshot->running) {
    handleBluetoothCommand(BluetoothCommand::Shutdown,
                           BluetoothToolId::Sniffer, 0,
                           *gpsSuiteRuntime.bleSnapshot);
  }
  gpsSuiteRuntime.snapshot.bleReady = false;
}

bool gpsSuiteStartWifiRadio() {
  if (!gpsSuiteAllocateWifiSnapshot()) return false;
  gpsSuiteStopBleRadio();
  shutdownBluetoothRadioForWifi();
  const bool started = handleWifiCommand(
      WifiCommand::Start, WifiToolId::ScanAps,
      *gpsSuiteRuntime.wifiSnapshot);
  gpsSuiteRuntime.snapshot.wifiReady = started;
  gpsSuiteRuntime.snapshot.bleReady = false;
  gpsSuiteRuntime.snapshot.radioReady = started;
  gpsSuiteRuntime.snapshot.bothWifiPhase = true;
  gpsSuiteRuntime.phaseStartedAt = millis();
  return started;
}

bool gpsSuiteStartBleRadio() {
  if (!gpsSuiteAllocateBleSnapshot()) return false;
  gpsSuiteStopWifiRadio();
  shutdownWifiRadioForBluetooth();
  const bool started = handleBluetoothCommand(
      BluetoothCommand::Start, BluetoothToolId::Sniffer, 0,
      *gpsSuiteRuntime.bleSnapshot);
  gpsSuiteRuntime.snapshot.bleReady = started;
  gpsSuiteRuntime.snapshot.wifiReady = false;
  gpsSuiteRuntime.snapshot.radioReady = started;
  gpsSuiteRuntime.snapshot.bothWifiPhase = false;
  gpsSuiteRuntime.phaseStartedAt = millis();
  return started;
}

void gpsSuiteResetSessionSnapshot(const char* status) {
  const GpsWardriveMode mode = gpsSuiteRuntime.snapshot.wardriveMode;
  const GpsWardriveFilePolicy filePolicy = gpsSuiteRuntime.snapshot.filePolicy;
  const uint32_t nextVersion = gpsSuiteRuntime.snapshot.stateVersion + 1U;
  gpsSuiteRuntime.snapshot = GpsSuiteSnapshot{};
  gpsSuiteRuntime.snapshot.wardriveMode = mode;
  gpsSuiteRuntime.snapshot.filePolicy = filePolicy;
  gpsSuiteRuntime.snapshot.sdMounted = sdMounted;
  gpsSuiteRuntime.snapshot.gpsFixValid = gpsSuiteFixReady();
  gpsSuiteRuntime.snapshot.stateVersion = nextVersion;
  std::snprintf(gpsSuiteRuntime.snapshot.status,
                sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                status != nullptr ? status : "IDLE");
}

void gpsSuiteStopActiveMode(const char* status) {
  gpsSuiteStopWifiRadio();
  gpsSuiteStopBleRadio();
  gpsSuiteCloseFile();
  gpsSuiteReleaseBuffers();
  gpsSuiteResetSessionSnapshot(status);
}

bool gpsSuiteBeginRecording() {
  if (!sdMounted || !gpsSuiteFixReady()) return false;
  if (!gpsSuiteAllocateSeenHashes()) {
    gpsSuiteStopActiveMode("MEMORY ALLOCATION FAILED");
    return false;
  }
  if (!gpsSuiteOpenWigleFile()) {
    gpsSuiteReleaseBuffers();
    gpsSuiteRuntime.snapshot.armed = false;
    gpsSuiteRuntime.snapshot.running = false;
    return false;
  }

  bool radioStarted = false;
  switch (gpsSuiteRuntime.snapshot.wardriveMode) {
    case GpsWardriveMode::WifiOnly:
      radioStarted = gpsSuiteStartWifiRadio();
      break;
    case GpsWardriveMode::BleOnly:
      radioStarted = gpsSuiteStartBleRadio();
      break;
    case GpsWardriveMode::WifiBle:
      // The ESP32-S3 uses one 2.4 GHz RF block. Both mode alternates between
      // passive Wi-Fi and BLE windows instead of forcing two conflicting
      // high-duty scanners to own the radio simultaneously.
      radioStarted = gpsSuiteStartWifiRadio();
      break;
  }
  if (!radioStarted) {
    gpsSuiteStopActiveMode("PASSIVE RADIO START FAILED");
    return false;
  }

  gpsSuiteRuntime.snapshot.mode = gpsSuiteModeForWardrive(
      gpsSuiteRuntime.snapshot.wardriveMode);
  gpsSuiteRuntime.snapshot.armed = true;
  gpsSuiteRuntime.snapshot.waitingForFix = false;
  gpsSuiteRuntime.snapshot.running = true;
  gpsSuiteRuntime.snapshot.gpsFixValid = true;
  gpsSuiteRuntime.lastFlushAt = millis();
  gpsSuiteRuntime.lastRadioSnapshotAt = 0;
  std::snprintf(gpsSuiteRuntime.snapshot.status,
                sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                gpsSuiteRuntime.snapshot.wardriveMode == GpsWardriveMode::WifiOnly
                    ? "WIFI WARDRIVE ACTIVE"
                    : (gpsSuiteRuntime.snapshot.wardriveMode ==
                               GpsWardriveMode::BleOnly
                           ? "BLE WARDRIVE ACTIVE"
                           : "WIFI + BLE // WIFI PHASE"));
  ++gpsSuiteRuntime.snapshot.stateVersion;
  Serial.printf("[GPS-WARDRIVE] Started // mode=%u // file=%s\n",
                static_cast<unsigned>(gpsSuiteRuntime.snapshot.wardriveMode),
                gpsSuiteRuntime.snapshot.path);
  return true;
}

bool gpsSuiteArmWardrive() {
  gpsSuiteStopActiveMode("PREPARING");
  gpsSuiteRuntime.snapshot.mode = gpsSuiteModeForWardrive(
      gpsSuiteRuntime.snapshot.wardriveMode);
  gpsSuiteRuntime.snapshot.sdMounted = sdMounted;
  gpsSuiteRuntime.snapshot.gpsFixValid = gpsSuiteFixReady();

  if (!sdMounted) {
    gpsSuiteRuntime.snapshot.armed = false;
    gpsSuiteRuntime.snapshot.waitingForFix = false;
    std::snprintf(gpsSuiteRuntime.snapshot.status,
                  sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                  "INSERT MICROSD // NOT STARTED");
    ++gpsSuiteRuntime.snapshot.stateVersion;
    return false;
  }

  gpsSuiteRuntime.snapshot.armed = true;
  gpsSuiteRuntime.snapshot.waitingForFix = !gpsSuiteFixReady();
  if (gpsSuiteRuntime.snapshot.waitingForFix) {
    std::snprintf(gpsSuiteRuntime.snapshot.status,
                  sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                  "WAITING GPS FIX + UTC");
    ++gpsSuiteRuntime.snapshot.stateVersion;
    return true;
  }
  return gpsSuiteBeginRecording();
}

void gpsSuiteWriteWifiRow(const WifiListEntry& entry) {
  if (!gpsSuiteRuntime.file || !gpsSuiteFixReady()) return;
  char firstSeen[24] = {0};
  char capabilities[48] = {0};
  gpsSuiteFormatFirstSeen(firstSeen, sizeof(firstSeen));
  gpsSuiteFormatWifiCapabilities(entry, capabilities, sizeof(capabilities));
  const uint8_t channel = gpsSuiteWifiChannel(entry);
  const uint16_t frequency = gpsSuiteWifiFrequency(channel);

  gpsSuitePrintCsvEscaped(gpsSuiteRuntime.file, entry.mac);
  gpsSuiteRuntime.file.print(',');
  gpsSuitePrintCsvEscaped(gpsSuiteRuntime.file, entry.primary);
  gpsSuiteRuntime.file.print(',');
  gpsSuitePrintCsvEscaped(gpsSuiteRuntime.file, capabilities);
  gpsSuiteRuntime.file.print(',');
  gpsSuitePrintCsvEscaped(gpsSuiteRuntime.file, firstSeen);
  gpsSuiteRuntime.file.print(',');
  if (channel != 0U) gpsSuiteRuntime.file.print(channel);
  gpsSuiteRuntime.file.print(',');
  if (frequency != 0U) gpsSuiteRuntime.file.print(frequency);
  gpsSuiteRuntime.file.print(',');
  gpsSuiteRuntime.file.print(entry.rssi);
  gpsSuiteRuntime.file.print(',');
  gpsSuiteWritePositionFields(gpsSuiteRuntime.file);
  gpsSuiteRuntime.file.print(",,,WIFI\n");

  ++gpsSuiteRuntime.snapshot.recordsWritten;
  ++gpsSuiteRuntime.snapshot.wifiRecordsWritten;
}

void gpsSuiteWriteBleRow(const BluetoothListEntry& entry) {
  if (!gpsSuiteRuntime.file || !gpsSuiteFixReady()) return;
  char firstSeen[24] = {0};
  gpsSuiteFormatFirstSeen(firstSeen, sizeof(firstSeen));

  gpsSuitePrintCsvEscaped(gpsSuiteRuntime.file, entry.address);
  gpsSuiteRuntime.file.print(',');
  gpsSuitePrintCsvEscaped(gpsSuiteRuntime.file, entry.name);
  gpsSuiteRuntime.file.print(',');
  gpsSuitePrintCsvEscaped(gpsSuiteRuntime.file, "Misc [LE]");
  gpsSuiteRuntime.file.print(',');
  gpsSuitePrintCsvEscaped(gpsSuiteRuntime.file, firstSeen);
  gpsSuiteRuntime.file.print(",0,,");
  gpsSuiteRuntime.file.print(entry.rssi);
  gpsSuiteRuntime.file.print(',');
  gpsSuiteWritePositionFields(gpsSuiteRuntime.file);
  gpsSuiteRuntime.file.print(",,");
  if (entry.companyId != 0xFFFFU) {
    gpsSuiteRuntime.file.print(entry.companyId);
  }
  gpsSuiteRuntime.file.print(",BLE\n");

  ++gpsSuiteRuntime.snapshot.recordsWritten;
  ++gpsSuiteRuntime.snapshot.bleRecordsWritten;
}

void gpsSuiteServiceWifi(uint32_t now) {
  if (gpsSuiteRuntime.wifiSnapshot == nullptr ||
      now - gpsSuiteRuntime.lastRadioSnapshotAt <
          kWardriveSnapshotIntervalMs) {
    return;
  }
  gpsSuiteRuntime.lastRadioSnapshotAt = now;
  handleWifiCommand(WifiCommand::Snapshot, WifiToolId::ScanAps,
                    *gpsSuiteRuntime.wifiSnapshot);
  gpsSuiteRuntime.snapshot.wifiReady =
      gpsSuiteRuntime.wifiSnapshot->running &&
      gpsSuiteRuntime.wifiSnapshot->radioReady;
  gpsSuiteRuntime.snapshot.radioReady = gpsSuiteRuntime.snapshot.wifiReady;
  if (!gpsSuiteFixReady()) return;

  SharedSpiLock lock(pdMS_TO_TICKS(250));
  if (!lock.locked() || !gpsSuiteRuntime.file) return;
  digitalWrite(TFT_CS, HIGH);
  for (uint8_t index = 0;
       index < gpsSuiteRuntime.wifiSnapshot->entryCount; ++index) {
    const WifiListEntry& entry = gpsSuiteRuntime.wifiSnapshot->entries[index];
    if (entry.mac[0] == '\0' ||
        !gpsSuiteRememberUnique('W', entry.mac)) {
      continue;
    }
    gpsSuiteWriteWifiRow(entry);
  }
  gpsSuiteRuntime.snapshot.uniqueDevices = gpsSuiteRuntime.seenHashCount;
  ++gpsSuiteRuntime.snapshot.stateVersion;
}

void gpsSuiteServiceBle(uint32_t now) {
  if (gpsSuiteRuntime.bleSnapshot == nullptr ||
      now - gpsSuiteRuntime.lastRadioSnapshotAt <
          kWardriveSnapshotIntervalMs) {
    return;
  }
  gpsSuiteRuntime.lastRadioSnapshotAt = now;
  handleBluetoothCommand(BluetoothCommand::Snapshot,
                         BluetoothToolId::Sniffer, 0,
                         *gpsSuiteRuntime.bleSnapshot);
  gpsSuiteRuntime.snapshot.bleReady =
      gpsSuiteRuntime.bleSnapshot->running &&
      gpsSuiteRuntime.bleSnapshot->radioReady;
  gpsSuiteRuntime.snapshot.radioReady = gpsSuiteRuntime.snapshot.bleReady;
  if (!gpsSuiteFixReady()) return;

  SharedSpiLock lock(pdMS_TO_TICKS(250));
  if (!lock.locked() || !gpsSuiteRuntime.file) return;
  digitalWrite(TFT_CS, HIGH);
  for (uint8_t index = 0;
       index < gpsSuiteRuntime.bleSnapshot->entryCount; ++index) {
    const BluetoothListEntry& entry =
        gpsSuiteRuntime.bleSnapshot->entries[index];
    if (entry.address[0] == '\0' ||
        !gpsSuiteRememberUnique('B', entry.address)) {
      continue;
    }
    gpsSuiteWriteBleRow(entry);
  }
  gpsSuiteRuntime.snapshot.uniqueDevices = gpsSuiteRuntime.seenHashCount;
  ++gpsSuiteRuntime.snapshot.stateVersion;
}

void gpsSuiteSwitchBothPhase() {
  bool started = false;
  if (gpsSuiteRuntime.snapshot.bothWifiPhase) {
    started = gpsSuiteStartBleRadio();
  } else {
    started = gpsSuiteStartWifiRadio();
  }
  gpsSuiteRuntime.lastRadioSnapshotAt = 0;
  std::snprintf(gpsSuiteRuntime.snapshot.status,
                sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                started
                    ? (gpsSuiteRuntime.snapshot.bothWifiPhase
                           ? "WIFI + BLE // WIFI PHASE"
                           : "WIFI + BLE // BLE PHASE")
                    : "RADIO PHASE SWITCH FAILED");
  if (!started) {
    gpsSuiteStopActiveMode("RADIO PHASE SWITCH FAILED");
  } else {
    ++gpsSuiteRuntime.snapshot.stateVersion;
  }
}

void gpsSuiteFlushIfDue(uint32_t now) {
  if (!gpsSuiteRuntime.file ||
      now - gpsSuiteRuntime.lastFlushAt < kWardriveFlushIntervalMs) {
    return;
  }
  SharedSpiLock lock(pdMS_TO_TICKS(250));
  if (lock.locked()) {
    digitalWrite(TFT_CS, HIGH);
    gpsSuiteRuntime.file.flush();
    gpsSuiteRuntime.lastFlushAt = now;
  }
}

void serviceGpsSuite() {
  gpsSuiteLoadSettings();
  const uint32_t now = millis();
  const bool fixReady = gpsSuiteFixReady();
  gpsSuiteRuntime.snapshot.sdMounted = sdMounted;
  gpsSuiteRuntime.snapshot.gpsFixValid = fixReady;

  if (gpsSuiteRuntime.snapshot.armed &&
      !gpsSuiteRuntime.snapshot.running) {
    if (!sdMounted) {
      gpsSuiteStopActiveMode("MICROSD REMOVED // CANCELLED");
      return;
    }
    if (!fixReady) {
      gpsSuiteRuntime.snapshot.waitingForFix = true;
      return;
    }
    if (!gpsSuiteBeginRecording()) return;
  }

  if (!gpsSuiteRuntime.snapshot.running) return;
  if (!sdMounted || !gpsSuiteRuntime.file) {
    gpsSuiteStopActiveMode("MICROSD REMOVED // STOPPED");
    return;
  }

  if (!fixReady) {
    if (!gpsSuiteRuntime.snapshot.waitingForFix) {
      gpsSuiteStopWifiRadio();
      gpsSuiteStopBleRadio();
      gpsSuiteRuntime.snapshot.radioReady = false;
      gpsSuiteRuntime.snapshot.waitingForFix = true;
      std::snprintf(gpsSuiteRuntime.snapshot.status,
                    sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                    "PAUSED // WAITING GPS FIX");
      ++gpsSuiteRuntime.snapshot.stateVersion;
    }
    gpsSuiteFlushIfDue(now);
    return;
  }

  if (gpsSuiteRuntime.snapshot.waitingForFix) {
    bool resumed = false;
    switch (gpsSuiteRuntime.snapshot.wardriveMode) {
      case GpsWardriveMode::WifiOnly:
        resumed = gpsSuiteStartWifiRadio();
        break;
      case GpsWardriveMode::BleOnly:
        resumed = gpsSuiteStartBleRadio();
        break;
      case GpsWardriveMode::WifiBle:
        resumed = gpsSuiteStartWifiRadio();
        break;
    }
    if (!resumed) {
      gpsSuiteStopActiveMode("RADIO RESUME FAILED");
      return;
    }
    gpsSuiteRuntime.snapshot.waitingForFix = false;
  }

  const char* activeStatus =
      gpsSuiteRuntime.snapshot.wardriveMode == GpsWardriveMode::WifiOnly
          ? "WIFI WARDRIVE ACTIVE"
          : (gpsSuiteRuntime.snapshot.wardriveMode == GpsWardriveMode::BleOnly
                 ? "BLE WARDRIVE ACTIVE"
                 : (gpsSuiteRuntime.snapshot.bothWifiPhase
                        ? "WIFI + BLE // WIFI PHASE"
                        : "WIFI + BLE // BLE PHASE"));
  if (std::strncmp(gpsSuiteRuntime.snapshot.status, activeStatus,
                   sizeof(gpsSuiteRuntime.snapshot.status)) != 0) {
    std::snprintf(gpsSuiteRuntime.snapshot.status,
                  sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                  activeStatus);
    ++gpsSuiteRuntime.snapshot.stateVersion;
  }

  if (gpsSuiteRuntime.snapshot.wardriveMode == GpsWardriveMode::WifiBle &&
      now - gpsSuiteRuntime.phaseStartedAt >= kWardriveBothPhaseMs) {
    gpsSuiteSwitchBothPhase();
    if (!gpsSuiteRuntime.snapshot.running) return;
  }

  if (gpsSuiteRuntime.snapshot.bothWifiPhase ||
      gpsSuiteRuntime.snapshot.wardriveMode == GpsWardriveMode::WifiOnly) {
    gpsSuiteServiceWifi(now);
  } else {
    gpsSuiteServiceBle(now);
  }
  gpsSuiteFlushIfDue(now);
}

bool handleGpsSuiteCommand(GpsSuiteCommand command,
                           GpsSuiteSnapshot& snapshot) {
  gpsSuiteLoadSettings();
  bool ok = true;
  switch (command) {
    case GpsSuiteCommand::StartWardrive:
      ok = gpsSuiteArmWardrive();
      break;
    case GpsSuiteCommand::StopWardrive:
      gpsSuiteStopActiveMode("WARDRIVE STOPPED // CSV SAVED");
      break;
    case GpsSuiteCommand::PreviousWardriveMode:
    case GpsSuiteCommand::NextWardriveMode:
      if (gpsSuiteRuntime.snapshot.armed || gpsSuiteRuntime.snapshot.running) {
        ok = false;
        break;
      } else {
        int mode = static_cast<int>(gpsSuiteRuntime.snapshot.wardriveMode);
        mode += command == GpsSuiteCommand::NextWardriveMode ? 1 : -1;
        if (mode < 0) mode = 2;
        if (mode > 2) mode = 0;
        gpsSuiteRuntime.snapshot.wardriveMode =
            static_cast<GpsWardriveMode>(mode);
        gpsSuiteSaveSettings();
        std::snprintf(gpsSuiteRuntime.snapshot.status,
                      sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                      "SETTING SAVED");
        ++gpsSuiteRuntime.snapshot.stateVersion;
      }
      break;
    case GpsSuiteCommand::ToggleFilePolicy:
      if (gpsSuiteRuntime.snapshot.armed || gpsSuiteRuntime.snapshot.running) {
        ok = false;
        break;
      }
      gpsSuiteRuntime.snapshot.filePolicy =
          gpsSuiteRuntime.snapshot.filePolicy ==
                  GpsWardriveFilePolicy::AppendModeFile
              ? GpsWardriveFilePolicy::NewFileEachSession
              : GpsWardriveFilePolicy::AppendModeFile;
      gpsSuiteSaveSettings();
      std::snprintf(gpsSuiteRuntime.snapshot.status,
                    sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                    "SETTING SAVED");
      ++gpsSuiteRuntime.snapshot.stateVersion;
      break;
    case GpsSuiteCommand::StartWifiWardrive:
      gpsSuiteRuntime.snapshot.wardriveMode = GpsWardriveMode::WifiOnly;
      gpsSuiteSaveSettings();
      ok = gpsSuiteArmWardrive();
      break;
    case GpsSuiteCommand::StartBleWardrive:
      gpsSuiteRuntime.snapshot.wardriveMode = GpsWardriveMode::BleOnly;
      gpsSuiteSaveSettings();
      ok = gpsSuiteArmWardrive();
      break;
    case GpsSuiteCommand::StopWifiWardrive:
    case GpsSuiteCommand::StopBleWardrive:
      gpsSuiteStopActiveMode("WARDRIVE STOPPED // CSV SAVED");
      break;
    case GpsSuiteCommand::StartTrackLogger:
    case GpsSuiteCommand::StopTrackLogger:
      std::snprintf(gpsSuiteRuntime.snapshot.status,
                    sizeof(gpsSuiteRuntime.snapshot.status), "%s",
                    "TRACK LOGGER REMOVED");
      ok = false;
      break;
    case GpsSuiteCommand::Snapshot:
      break;
  }

  gpsSuiteRuntime.snapshot.sdMounted = sdMounted;
  gpsSuiteRuntime.snapshot.gpsFixValid = gpsSuiteFixReady();
  snapshot = gpsSuiteRuntime.snapshot;
  return ok;
}

enum class SdRootProbeResult : uint8_t {
  Present,
  Missing,
  BusBusy,
};

SdRootProbeResult probeSdRootDirectory(TickType_t timeoutTicks) {
  SharedSpiLock lock(timeoutTicks);
  if (!lock.locked()) return SdRootProbeResult::BusBusy;
  digitalWrite(TFT_CS, HIGH);
  File root = SD.open("/");
  const bool present = root && root.isDirectory();
  if (root) root.close();
  digitalWrite(SD_CS, HIGH);
  return present ? SdRootProbeResult::Present : SdRootProbeResult::Missing;
}

bool validateMountedSd(bool runWriteTest) {
  const uint8_t cardType = SD.cardType();
  if (cardType == CARD_NONE) {
    Serial.println("[SD] Controller initialized but no card was reported");
    return false;
  }

  File root = SD.open("/");
  if (!root || !root.isDirectory()) {
    Serial.println("[SD] Card initialized but FAT root directory did not open");
    if (root) root.close();
    return false;
  }
  root.close();

  sdReadWriteOk = false;
  if (runWriteTest) {
    File testFile = SD.open("/.skullbreaker_rw_test", FILE_WRITE);
    if (testFile) {
      const size_t written = testFile.print("SKULLBREAKER_SD_OK\n");
      testFile.flush();
      testFile.close();
      sdReadWriteOk = written > 0;
      SD.remove("/.skullbreaker_rw_test");
    }
  }

  return true;
}

void sendSdPowerUpClocks(uint32_t frequency) {
  // SPI-mode SD cards require at least 74 clocks with CS HIGH before CMD0.
  // This is only an idle-clock train; it does not issue a raw command or alter
  // the SD driver's state machine.
  sharedspi::deselectAll();
  SPI.beginTransaction(SPISettings(frequency, MSBFIRST, SPI_MODE0));
  for (uint8_t index = 0; index < 12; ++index) {
    SPI.transfer(0xFF);
  }
  SPI.endTransaction();
  digitalWrite(SD_CS, HIGH);
  delay(2);
}

bool beginSdAtFrequency(uint32_t frequency, bool runWriteTest,
                        bool formatIfUnrecognized = false) {
  sharedspi::deselectAll();
  delay(8);

  Serial.printf("[SD] Clean SD.begin on GPIO%u at %lu Hz...\n",
                static_cast<unsigned>(SD_CS),
                static_cast<unsigned long>(frequency));

  if (!SD.begin(SD_CS, SPI, frequency, "/sd", 8, formatIfUnrecognized)) {
    Serial.println("[SD]   SD.begin failed");
    digitalWrite(SD_CS, HIGH);
    return false;
  }

  const bool valid = validateMountedSd(runWriteTest);
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);
  return valid;
}

void ensureUiImportFoldersMounted();

bool mountAndFormatUnrecognizedSdAsync() {
  updateAsyncFormatStage("CREATING FAT32", 12U);
  updateAsyncFormatCurrentItem("SDXC / EXFAT CONVERSION");
  waitForFormatUiFrame();

  SharedSpiLock spiLock(pdMS_TO_TICKS(9000));
  if (!spiLock.locked()) {
    Serial.println("[SD] FAT32 recovery format could not acquire shared SPI bus");
    return false;
  }

  sdMountAttempted = true;
  sdMounted = false;
  sdReadWriteOk = false;
  sdMountedFrequencyHz = 0;
  constexpr uint32_t kFrequencies[] = {
      8000000U, 4000000U, 2000000U, 1000000U, 400000U};
  constexpr uint16_t kSettleMs[] = {80U, 110U, 160U, 260U, 600U};

  for (uint8_t attempt = 0;
       attempt < sizeof(kFrequencies) / sizeof(kFrequencies[0]) && !sdMounted;
       ++attempt) {
    SD.end();
    digitalWrite(TFT_CS, HIGH);
    digitalWrite(SD_CS, HIGH);
    delay(kSettleMs[attempt]);
    sendSdPowerUpClocks(kFrequencies[attempt]);
    Serial.printf("[SD] FAT32 recovery attempt %u/%u at %lu Hz\n",
                  static_cast<unsigned>(attempt + 1U),
                  static_cast<unsigned>(sizeof(kFrequencies) / sizeof(kFrequencies[0])),
                  static_cast<unsigned long>(kFrequencies[attempt]));

    // Arduino-ESP32 invokes FatFs f_mkfs from inside SD.begin() when the card
    // is present but its filesystem is unrecognized (commonly factory exFAT).
    // That call is synchronous too, so apply the same bounded watchdog policy
    // and live-TFT interleave used by the normal mounted-card formatter.
    const uint64_t estimateBytes = sdCachedCardBytes > 0U
        ? sdCachedCardBytes
        : 128ULL * 1024ULL * 1024ULL * 1024ULL;
    const uint32_t estimatedMs = estimateFat32FormatMs(
        estimateBytes, kFrequencies[attempt], 32768U);
    setFatFsFormatWindow(true, estimatedMs);
    bool mounted = false;
    {
      IdleCoreWatchdogGuard idle0Watchdog(0);
      mounted = beginSdAtFrequency(kFrequencies[attempt], false, true);
    }
    setFatFsFormatWindow(false);

    if (mounted) {
      sdMounted = true;
      sdCardRemoved = false;
      sdMountedFrequencyHz = kFrequencies[attempt];
      break;
    }
  }

  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);
  if (!sdMounted) {
    SD.end();
    ++sdStateVersion;
    Serial.println("[SD] FAT32 recovery format failed");
    return false;
  }

  ensureUiImportFoldersMounted();
  sdCachedCardBytes = SD.cardSize();
  sdCachedTotalBytes = SD.totalBytes();
  sdCachedUsedBytes = SD.usedBytes();
  ++sdStateVersion;
  Serial.printf("[SD] FAT32 recovery format mounted %llu MB\n",
                static_cast<unsigned long long>(
                    sdCachedCardBytes / (1024ULL * 1024ULL)));
  return true;
}
void writeUiImportExampleIfMissing(const char* path, const char* contents) {
  if (path == nullptr || contents == nullptr || SD.exists(path)) return;
  File file = SD.open(path, FILE_WRITE);
  if (!file) {
    Serial.printf("[SD] Could not create UI import example: %s\n", path);
    return;
  }
  file.print(contents);
  file.flush();
  file.close();
}

void ensureUiImportFoldersMounted() {
  if (!sdMounted) return;
  SD.mkdir(storage_paths::kSystemRoot);
  SD.mkdir(storage_paths::kSystemSounds);
  SD.mkdir(storage_paths::kSystemScreenSavers);
  SD.mkdir(storage_paths::kSystemLed);

  writeUiImportExampleIfMissing(
      "/system/README_CUSTOM_UI.txt",
      "PROJECT SKULLBREAKER CUSTOM UI IMPORTS\n\n"
      "SOUND: /system/sounds/custom.txt\n"
      "Use TONE <Hz> <ms>, REST <ms>, or plain text for text-to-beeps.\n\n"
      "SCREEN SAVER: /system/screensavers/custom.txt\n"
      "ASCII frames are up to 32 columns x 14 rows. Separate frames with ---.\n\n"
      "LED: /system/led/custom.led\n"
      "Use R,G,B,DURATION_MS lines, up to 16 steps.\n");
  writeUiImportExampleIfMissing(
      "/system/sounds/custom.txt",
      "# TONE frequency_hz duration_ms / REST duration_ms\n"
      "TONE 523 60\nTONE 659 60\nTONE 784 80\nREST 40\nTONE 1047 120\n");
  writeUiImportExampleIfMissing(
      "/system/screensavers/custom.txt",
      "# ASCII frames separated by ---\n"
      "      [ SKB ]\n   SYSTEM IDLE\n   .---------.\n   |  READY  |\n   '---------'\n"
      "---\n"
      "      [ SKB ]\n   SYSTEM IDLE\n   .---------.\n   | SCAN... |\n   '---------'\n");
  writeUiImportExampleIfMissing(
      "/system/led/custom.led",
      "# R,G,B,DURATION_MS\n0,70,255,180\n0,210,180,180\n170,70,255,180\n230,230,230,220\n");
}

bool mountSdCardQuickBoot() {
  SharedSpiLock spiLock(pdMS_TO_TICKS(2500));
  if (!spiLock.locked()) {
    Serial.println("[SD] Quick boot mount deferred: shared-bus mutex timeout");
    sdMountAttempted = true;
    return false;
  }

  sdMountAttempted = true;
  sdMounted = false;
  sdReadWriteOk = false;
  sdMountedFrequencyHz = 0;

  constexpr uint16_t kQuickSettleMs[] = {60, 260};
  for (uint8_t attempt = 0; attempt < 2 && !sdMounted; ++attempt) {
    SD.end();
    digitalWrite(TFT_CS, HIGH);
    digitalWrite(SD_CS, HIGH);
    Serial.printf("[SD] Quick boot attempt %u/2: settle=%u ms, init=400000 Hz\n",
                  static_cast<unsigned>(attempt + 1),
                  static_cast<unsigned>(kQuickSettleMs[attempt]));
    delay(kQuickSettleMs[attempt]);
    sendSdPowerUpClocks(400000);
    if (beginSdAtFrequency(400000, false)) {
      sdMounted = true;
      sdCardRemoved = false;
      ++sdStateVersion;
      sdMountedFrequencyHz = 400000;
      break;
    }
  }

  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);

  if (!sdMounted) {
    SD.end();
    ++sdStateVersion;
    Serial.println("[SD] Quick boot mount deferred; full retry remains available in Storage");
    return false;
  }

  ensureUiImportFoldersMounted();
  sdCachedCardBytes = SD.cardSize();
  sdCachedTotalBytes = SD.totalBytes();
  sdCachedUsedBytes = SD.usedBytes();
  const uint64_t sizeMb = sdCachedCardBytes / (1024ULL * 1024ULL);
  Serial.printf("[SD] Quick boot mount succeeded: %llu MB at 400000 Hz\n",
                static_cast<unsigned long long>(sizeMb));
  return true;
}


bool mountSdCardClean(bool forceRemount) {
  if (sdMounted && !forceRemount) {
    File root = SD.open("/");
    const bool stillReadable = root && root.isDirectory();
    if (root) root.close();
    digitalWrite(SD_CS, HIGH);
    if (stillReadable) {
      ensureUiImportFoldersMounted();
      return true;
    }
    Serial.println("[SD] Existing mount became unreadable; performing clean remount");
  }

  SharedSpiLock spiLock(pdMS_TO_TICKS(9000));
  if (!spiLock.locked()) {
    Serial.println("[SD] Mount aborted: shared-bus mutex timeout");
    sdMountAttempted = true;
    return false;
  }

  sdMountAttempted = true;
  sdMounted = false;
  sdReadWriteOk = false;
  sdMountedFrequencyHz = 0;

  // Arduino_HWSPI and SD now share the same SPIClass and transaction lock.
  // Keep the verified external 10k pull-up from GPIO8/CS to 3.3V installed.
  Serial.println("[SD] Shared driver mode: TFT + SD use the same SPIClass instance");

  constexpr uint32_t kFrequencies[] = {400000, 400000, 250000};
  constexpr uint16_t kSettleMs[] = {120, 400, 1000};

  for (uint8_t attempt = 0; attempt < 3 && !sdMounted; ++attempt) {
    digitalWrite(TFT_CS, HIGH);
    digitalWrite(SD_CS, HIGH);
    SD.end();

    Serial.printf("[SD] Attempt %u/3: settle=%u ms, init=%lu Hz\n",
                  static_cast<unsigned>(attempt + 1),
                  static_cast<unsigned>(kSettleMs[attempt]),
                  static_cast<unsigned long>(kFrequencies[attempt]));
    delay(kSettleMs[attempt]);
    sendSdPowerUpClocks(kFrequencies[attempt]);

    if (beginSdAtFrequency(kFrequencies[attempt], true)) {
      sdMounted = true;
      sdCardRemoved = false;
      ++sdStateVersion;
      sdMountedFrequencyHz = kFrequencies[attempt];
      break;
    }

    SD.end();
    digitalWrite(TFT_CS, HIGH);
    digitalWrite(SD_CS, HIGH);
  }

  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);

  if (!sdMounted) {
    SD.end();
    ++sdStateVersion;
    Serial.println("[SD] All shared-driver initialization attempts failed");
    Serial.println("[SD] Different failure delays indicate different cards reach different initialization stages");
    return false;
  }

  ensureUiImportFoldersMounted();
  sdCachedCardBytes = SD.cardSize();
  sdCachedTotalBytes = SD.totalBytes();
  sdCachedUsedBytes = SD.usedBytes();
  const uint64_t sizeMb = sdCachedCardBytes / (1024ULL * 1024ULL);
  Serial.printf("[SD] Mounted: %llu MB, bus=%lu Hz, read/write=%s\n",
                static_cast<unsigned long long>(sizeMb),
                static_cast<unsigned long>(sdMountedFrequencyHz),
                sdReadWriteOk ? "PASS" : "READ-ONLY/FAILED");
  return true;
}


void publishSdRecoveryResult(bool mounted) {
  portENTER_CRITICAL(&sdRecoveryMux);
  sdRecovery.mountedResult = mounted;
  sdRecovery.resultPending = true;
  sdRecovery.active = false;
  sdRecovery.automaticCycleExhausted = !mounted;
  sdRecovery.taskHandle = nullptr;
  portEXIT_CRITICAL(&sdRecoveryMux);
  ++sdStateVersion;
}

void sdRecoveryTask(void*) {
  constexpr uint32_t kFrequencies[] = {400000U, 400000U, 250000U};
  constexpr uint16_t kSettleMs[] = {35U, 100U, 250U};
  bool mounted = false;

  sdMountAttempted = true;
  Serial.println("[SD-RECOVERY] Background three-attempt recovery started on core 0");

  for (uint8_t attempt = 0; attempt < 3U && !mounted; ++attempt) {
    // Settle outside the shared-bus mutex so the TFT remains responsive.
    vTaskDelay(pdMS_TO_TICKS(kSettleMs[attempt]));

    Serial.printf("[SD-RECOVERY] Attempt %u/3: settle=%u ms, init=%lu Hz\n",
                  static_cast<unsigned>(attempt + 1U),
                  static_cast<unsigned>(kSettleMs[attempt]),
                  static_cast<unsigned long>(kFrequencies[attempt]));

    SharedSpiLock spiLock(pdMS_TO_TICKS(700));
    if (!spiLock.locked()) {
      Serial.println("[SD-RECOVERY] Shared SPI busy; moving to next attempt");
      continue;
    }

    digitalWrite(TFT_CS, HIGH);
    digitalWrite(SD_CS, HIGH);
    SD.end();
    sendSdPowerUpClocks(kFrequencies[attempt]);

    mounted = beginSdAtFrequency(kFrequencies[attempt], true);
    if (mounted) {
      sdMounted = true;
      // validateMountedSd() already recorded the real write-test result.
      sdCardRemoved = false;
      sdMountedFrequencyHz = kFrequencies[attempt];
      ensureUiImportFoldersMounted();
      sdCachedCardBytes = SD.cardSize();
      sdCachedTotalBytes = SD.totalBytes();
      sdCachedUsedBytes = SD.usedBytes();
      ++sdStateVersion;
      Serial.printf("[SD-RECOVERY] Card restored: %llu MB at %lu Hz\n",
                    static_cast<unsigned long long>(
                        sdCachedCardBytes / (1024ULL * 1024ULL)),
                    static_cast<unsigned long>(sdMountedFrequencyHz));
    } else {
      SD.end();
      digitalWrite(TFT_CS, HIGH);
      digitalWrite(SD_CS, HIGH);
    }

    // Give the UI and input loop a scheduling window between attempts.
    vTaskDelay(pdMS_TO_TICKS(20));
  }

  if (!mounted) {
    sdMounted = false;
    sdReadWriteOk = false;
    sdMountedFrequencyHz = 0;
    Serial.println("[SD-RECOVERY] Three attempts failed; automatic recovery stopped");
    Serial.println("[SD-RECOVERY] Use Storage to retry manually after reinserting the card");
  }

  publishSdRecoveryResult(mounted);
  vTaskDelete(nullptr);
}

bool startSdRecoveryTask() {
  portENTER_CRITICAL(&sdRecoveryMux);
  if (sdRecovery.active) {
    portEXIT_CRITICAL(&sdRecoveryMux);
    return true;
  }
  sdRecovery.active = true;
  sdRecovery.resultPending = false;
  portEXIT_CRITICAL(&sdRecoveryMux);

  TaskHandle_t handle = nullptr;
  const BaseType_t created = xTaskCreatePinnedToCore(
      sdRecoveryTask, "sd-recovery", 6144, nullptr, 1, &handle, 0);
  if (created != pdPASS) {
    portENTER_CRITICAL(&sdRecoveryMux);
    sdRecovery.active = false;
    sdRecovery.automaticCycleExhausted = true;
    portEXIT_CRITICAL(&sdRecoveryMux);
    Serial.println("[SD-RECOVERY] Could not create background recovery task");
    return false;
  }

  portENTER_CRITICAL(&sdRecoveryMux);
  sdRecovery.taskHandle = handle;
  portEXIT_CRITICAL(&sdRecoveryMux);
  ++sdStateVersion;
  return true;
}

bool consumeSdRecoveryResult(bool& mounted) {
  portENTER_CRITICAL(&sdRecoveryMux);
  if (!sdRecovery.resultPending) {
    portEXIT_CRITICAL(&sdRecoveryMux);
    return false;
  }
  mounted = sdRecovery.mountedResult;
  sdRecovery.resultPending = false;
  portEXIT_CRITICAL(&sdRecoveryMux);
  return true;
}

void markSdRemovedFast(const char* reason) {
  // Change the global state before any remount work. All providers immediately
  // stop touching SD, while the blocking driver retries happen on core 0.
  sdMounted = false;
  sdReadWriteOk = false;
  sdMountedFrequencyHz = 0;
  sdCachedCardBytes = 0;
  sdCachedTotalBytes = 0;
  sdCachedUsedBytes = 0;
  sdCardRemoved = true;
  portENTER_CRITICAL(&sdRecoveryMux);
  sdRecovery.automaticCycleExhausted = false;
  portEXIT_CRITICAL(&sdRecoveryMux);
  ++sdStateVersion;
  Serial.printf("[SD] Global state set to REMOVED: %s\n",
                reason != nullptr ? reason : "presence probe failed");
}

void unmountSdCardInternal(bool removed, const char* reason) {
  if (sdMounted) SD.end();
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);
  sdMounted = false;
  sdReadWriteOk = false;
  sdMountedFrequencyHz = 0;
  sdCachedCardBytes = 0;
  sdCachedTotalBytes = 0;
  sdCachedUsedBytes = 0;
  sdCardRemoved = removed;
  ++sdStateVersion;
  Serial.printf("[SD] Unmounted: %s\n", reason != nullptr ? reason : "requested");
}

bool buildSdEntryPath(const char* parent, const char* entryName,
                      char* output, size_t outputSize) {
  if (parent == nullptr || entryName == nullptr || output == nullptr || outputSize < 2) return false;
  const char* baseName = std::strrchr(entryName, '/');
  baseName = baseName != nullptr ? baseName + 1 : entryName;
  if (baseName[0] == '\0') return false;
  if (std::strcmp(parent, "/") == 0) {
    return std::snprintf(output, outputSize, "/%s", baseName) > 0 &&
           std::strlen(output) < outputSize;
  }
  return std::snprintf(output, outputSize, "%s/%s", parent, baseName) > 0 &&
         std::strlen(output) < outputSize;
}

void updateAsyncFormatStage(const char* stage, uint8_t progressFloor = 0U) {
  portENTER_CRITICAL(&asyncFormatMux);
  std::snprintf(asyncFormat.stage, sizeof(asyncFormat.stage), "%s",
                stage != nullptr ? stage : "WORKING");
  if (asyncFormat.progressPercent < progressFloor) {
    asyncFormat.progressPercent = progressFloor;
  }
  asyncFormat.elapsedMs = millis() - asyncFormat.startedAtMs;
  portEXIT_CRITICAL(&asyncFormatMux);
}

void updateAsyncFormatCurrentItem(const char* path) {
  const char* item = path != nullptr ? std::strrchr(path, '/') : nullptr;
  item = item != nullptr ? item + 1 : path;
  if (item == nullptr || item[0] == '\0') item = path != nullptr ? path : "/";
  portENTER_CRITICAL(&asyncFormatMux);
  const size_t length = std::strlen(item);
  if (length <= 43U) {
    std::snprintf(asyncFormat.currentItem, sizeof(asyncFormat.currentItem), "%s", item);
  } else {
    std::snprintf(asyncFormat.currentItem, sizeof(asyncFormat.currentItem), "...%s", item + length - 40U);
  }
  asyncFormat.elapsedMs = millis() - asyncFormat.startedAtMs;
  portEXIT_CRITICAL(&asyncFormatMux);
}

bool createDefaultSdLayoutAsync() {
  updateAsyncFormatStage("BUILDING WORKSPACE", 90U);
  for (unsigned index = 0; index < storage_paths::kDefaultLayoutCount; ++index) {
    const char* path = storage_paths::kDefaultLayout[index];
    updateAsyncFormatCurrentItem(path);
    bool ok = false;
    {
      yieldToPendingFormatUiFrame();
      SharedSpiLock lock(pdMS_TO_TICKS(4000));
      if (!lock.locked()) return false;
      digitalWrite(TFT_CS, HIGH);
      ok = SD.exists(path) || SD.mkdir(path);
    }
    if (!ok) {
      portENTER_CRITICAL(&asyncFormatMux);
      if (asyncFormat.failedEntries < UINT16_MAX) ++asyncFormat.failedEntries;
      portEXIT_CRITICAL(&asyncFormatMux);
      return false;
    }
    portENTER_CRITICAL(&asyncFormatMux);
    if (asyncFormat.createdDirectories < UINT16_MAX) ++asyncFormat.createdDirectories;
    asyncFormat.progressPercent = static_cast<uint8_t>(90U +
        ((index + 1U) * 7U) / storage_paths::kDefaultLayoutCount);
    portEXIT_CRITICAL(&asyncFormatMux);
    vTaskDelay(pdMS_TO_TICKS(2));
  }
  return true;
}

bool writeRubberDuckyDemoIfMissing(const char* path, const String& script) {
  if (path == nullptr || path[0] == '\0') return false;
  updateAsyncFormatCurrentItem(path);
  yieldToPendingFormatUiFrame();
  SharedSpiLock lock(pdMS_TO_TICKS(4000));
  if (!lock.locked()) return false;
  digitalWrite(TFT_CS, HIGH);
  if (SD.exists(path)) return true;
  File file = SD.open(path, FILE_WRITE);
  if (!file) return false;
  const size_t written = file.print(script);
  file.flush();
  file.close();
  return written == script.length();
}

bool createRubberDuckyDemoPayloadsAsync() {
  updateAsyncFormatStage("ADDING DUCKY DEMOS", 97U);
  const char* encoded = rubber_ducky_demo::kDocumentGzipBase64;

  String windows;
  windows.reserve(1900);
  windows =
      "REM PROJECT SKULLBREAKER V2 // WINDOWS NOTEPAD ART DEMO\n"
      "REM Opens a local text document containing the project credit and reference art.\n"
      "DELAY 1800\n"
      "GUI r\n"
      "DELAY 1200\n"
      "STRING powershell -NoProfile -NoLogo\n"
      "DELAY 350\n"
      "ENTER\n"
      "DELAY 3000\n"
      "STRING "
      "$m=[IO.MemoryStream]::new([Convert]::FromBase64String('";
  windows += encoded;
  windows +=
      "'));$g=[IO.Compression.GzipStream]::new($m,"
      "[IO.Compression.CompressionMode]::Decompress);"
      "$o=Join-Path $env:TEMP 'ProjectSkullBreakerV2.txt';"
      "$f=[IO.File]::Create($o);$g.CopyTo($f);$f.Close();$g.Close();"
      "Start-Process notepad.exe $o\n"
      "DELAY 350\n"
      "ENTER\n";

  String linux;
  linux.reserve(1900);
  linux =
      "REM PROJECT SKULLBREAKER V2 // LINUX TEXT EDITOR ART DEMO\n"
      "DELAY 1800\n"
      "CTRL ALT t\n"
      "DELAY 700\n"
      "STRING printf '%s' '";
  linux += encoded;
  linux +=
      "' | base64 -d | gzip -dc > /tmp/ProjectSkullBreakerV2.txt"
      " && xdg-open /tmp/ProjectSkullBreakerV2.txt\n"
      "ENTER\n";

  String macos;
  macos.reserve(1900);
  macos =
      "REM PROJECT SKULLBREAKER V2 // MACOS TEXTEDIT ART DEMO\n"
      "DELAY 1800\n"
      "GUI SPACE\n"
      "DELAY 500\n"
      "STRING Terminal\n"
      "ENTER\n"
      "DELAY 900\n"
      "STRING printf '%s' '";
  macos += encoded;
  macos +=
      "' | base64 -d | gzip -dc > /tmp/ProjectSkullBreakerV2.txt"
      " && open -a TextEdit /tmp/ProjectSkullBreakerV2.txt\n"
      "ENTER\n";

  String ios;
  ios.reserve(360);
  ios =
      "REM PROJECT SKULLBREAKER V2 // IOS SAFARI DEMO\n"
      "DELAY 1800\n"
      "GUI SPACE\n"
      "DELAY 600\n"
      "STRING Safari\n"
      "ENTER\n"
      "DELAY 1200\n"
      "GUI l\n"
      "DELAY 250\n"
      "STRING ";
  ios += rubber_ducky_demo::kProjectUrl;
  ios += "\nENTER\n";

  String android;
  android.reserve(420);
  android =
      "REM PROJECT SKULLBREAKER V2 // ANDROID BROWSER DEMO\n"
      "DELAY 1800\n"
      "GUI b\n"
      "DELAY 900\n"
      "CTRL l\n"
      "DELAY 300\n"
      "STRING ";
  android += rubber_ducky_demo::kProjectUrl;
  android += "\nENTER\n";

  String readme =
      "PROJECT SKULLBREAKER V2 RUBBER DUCKY DEMOS\n\n"
      "Windows, Linux, and macOS demos open a local text document containing\n"
      "the project credit and bundled Unicode reference art. Android and iOS\n"
      "demos open the Project SKULLBREAKER v2 GitHub page in the default browser.\n\n"
      "Use only on devices you own or are explicitly authorized to operate.\n";

  struct DemoFile {
    const char* path;
    const String* contents;
  };
  const DemoFile demos[] = {
      {"/tools/rubberducky/payloads/DEMO_WINDOWS_ART.txt", &windows},
      {"/tools/rubberducky/payloads/DEMO_LINUX_ART.txt", &linux},
      {"/tools/rubberducky/payloads/DEMO_MACOS_ART.txt", &macos},
      {"/tools/rubberducky/payloads/DEMO_IOS_GITHUB.txt", &ios},
      {"/tools/rubberducky/payloads/DEMO_ANDROID_GITHUB.txt", &android},
      {"/tools/rubberducky/payloads/demo/windows/SkullBreaker_Art.txt", &windows},
      {"/tools/rubberducky/payloads/demo/linux/SkullBreaker_Art.txt", &linux},
      {"/tools/rubberducky/payloads/demo/macos/SkullBreaker_Art.txt", &macos},
      {"/tools/rubberducky/payloads/demo/ios/Open_Project_Page.txt", &ios},
      {"/tools/rubberducky/payloads/demo/android/Open_Project_Page.txt", &android},
      {"/tools/rubberducky/payloads/demo/README.txt", &readme},
  };

  for (const DemoFile& demo : demos) {
    if (!writeRubberDuckyDemoIfMissing(demo.path, *demo.contents)) {
      portENTER_CRITICAL(&asyncFormatMux);
      if (asyncFormat.failedEntries < UINT16_MAX) ++asyncFormat.failedEntries;
      portEXIT_CRITICAL(&asyncFormatMux);
      Serial.printf("[SD] Could not create Rubber Ducky demo: %s\n", demo.path);
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(2));
  }
  return true;
}

bool remountSdForQuickFormatAsync(uint32_t& selectedFrequencyHz) {
  // Formatting a large FAT32 allocation table at the 400 kHz initialization
  // clock can take several minutes. Once the card is awake, negotiate the
  // fastest stable SPI clock and keep that exact mount active for f_mkfs().
  constexpr uint32_t kFormatFrequencies[] = {
      8000000U, 4000000U, 2000000U, 1000000U, 400000U};
  constexpr uint16_t kSettleMs[] = {45U, 65U, 90U, 130U, 220U};

  selectedFrequencyHz = 0U;
  for (uint8_t attempt = 0U;
       attempt < sizeof(kFormatFrequencies) / sizeof(kFormatFrequencies[0]);
       ++attempt) {
    updateAsyncFormatStage("NEGOTIATING SPI", 8U);
    char speedText[48] = {0};
    if (kFormatFrequencies[attempt] >= 1000000U) {
      std::snprintf(speedText, sizeof(speedText), "TRYING %lu MHZ SD BUS",
                    static_cast<unsigned long>(kFormatFrequencies[attempt] / 1000000U));
    } else {
      std::snprintf(speedText, sizeof(speedText), "TRYING %lu KHZ SD BUS",
                    static_cast<unsigned long>(kFormatFrequencies[attempt] / 1000U));
    }
    updateAsyncFormatCurrentItem(speedText);
    waitForFormatUiFrame();

    bool mounted = false;
    {
      SharedSpiLock spiLock(pdMS_TO_TICKS(5000));
      if (!spiLock.locked()) {
        Serial.println("[SD] Quick-format speed probe skipped: SPI mutex timeout");
        continue;
      }
      SD.end();
      sdMounted = false;
      sdReadWriteOk = false;
      digitalWrite(TFT_CS, HIGH);
      digitalWrite(SD_CS, HIGH);
      vTaskDelay(pdMS_TO_TICKS(kSettleMs[attempt]));
      sendSdPowerUpClocks(kFormatFrequencies[attempt]);
      mounted = beginSdAtFrequency(kFormatFrequencies[attempt], false, false);
    }

    if (mounted) {
      selectedFrequencyHz = kFormatFrequencies[attempt];
      sdMounted = true;
      sdCardRemoved = false;
      sdMountedFrequencyHz = selectedFrequencyHz;
      Serial.printf("[SD] Quick-format bus selected: %lu Hz\n",
                    static_cast<unsigned long>(selectedFrequencyHz));
      return true;
    }
  }

  SD.end();
  sdMounted = false;
  sdReadWriteOk = false;
  sdMountedFrequencyHz = 0U;
  Serial.println("[SD] No stable SPI clock available for FAT32 quick format");
  return false;
}

uint32_t estimateFat32FormatMs(uint64_t cardBytes, uint32_t busHz, DWORD allocationUnit) {
  if (busHz == 0U || allocationUnit == 0U) return 60000U;
  const uint64_t clusterCount = (cardBytes + allocationUnit - 1ULL) / allocationUnit;
  const uint64_t oneFatBytes = ((clusterCount + 2ULL) * 4ULL + 511ULL) & ~511ULL;
  const uint64_t bytesWritten = oneFatBytes * 2ULL + 2ULL * 1024ULL * 1024ULL;
  // Measured SPI/FatFs throughput is well below wire speed because every
  // multi-sector batch waits for SD flash-program completion. Use a cautious
  // 34% efficiency estimate and clamp it so the displayed ETA never claims an
  // unrealistically short format on 64-128 GB media, including the 400 kHz
  // fallback bus.
  const uint64_t effectiveBytesPerSecond = std::max<uint64_t>(
      8ULL * 1024ULL, (static_cast<uint64_t>(busHz) / 8ULL) * 34ULL / 100ULL);
  uint64_t estimate = bytesWritten * 1000ULL / effectiveBytesPerSecond;
  estimate += 8000ULL;
  if (estimate < 18000ULL) estimate = 18000ULL;
  if (estimate > 45ULL * 60ULL * 1000ULL) estimate = 45ULL * 60ULL * 1000ULL;
  return static_cast<uint32_t>(estimate);
}

void setFatFsFormatWindow(bool active, uint32_t estimatedMs) {
  portENTER_CRITICAL(&asyncFormatMux);
  asyncFormat.fatFsFormatActive = active;
  if (active) {
    asyncFormat.fatFsStartedAtMs = millis();
    asyncFormat.fatFsEstimatedMs = estimatedMs;
    asyncFormat.etaSeconds = (estimatedMs + 999U) / 1000U;
  } else {
    asyncFormat.fatFsFormatActive = false;
    asyncFormat.fatFsStartedAtMs = 0U;
    asyncFormat.fatFsEstimatedMs = 0U;
    asyncFormat.etaSeconds = 0U;
  }
  portEXIT_CRITICAL(&asyncFormatMux);
}

bool quickFormatMountedFat32Async() {
  if (!sdMounted) return false;

  uint64_t cardBytes = SD.cardSize();
  constexpr uint64_t kGiB = 1024ULL * 1024ULL * 1024ULL;
  constexpr uint64_t kMaxSupportedBytes = 128ULL * kGiB;
  if (cardBytes == 0U || cardBytes > kMaxSupportedBytes) {
    updateAsyncFormatStage(cardBytes > kMaxSupportedBytes
                               ? "CARD OVER 128 GB"
                               : "CARD SIZE ERROR",
                           8U);
    updateAsyncFormatCurrentItem("SUPPORTED RANGE: 512 MB-128 GB");
    return false;
  }

  uint32_t formatFrequencyHz = 0U;
  if (!remountSdForQuickFormatAsync(formatFrequencyHz)) {
    updateAsyncFormatStage("SPI SPEED FAILED", 8U);
    updateAsyncFormatCurrentItem("CHECK SD WIRING / RETRY");
    return false;
  }
  {
    SharedSpiLock spiLock(pdMS_TO_TICKS(3000));
    if (!spiLock.locked()) return false;
    cardBytes = SD.cardSize();
  }

  // Keep FAT32 cluster counts inside an interoperable range. Cap allocation
  // units at 32 KiB for broad Windows/macOS/Linux compatibility while still
  // keeping the FAT small enough for practical 64-128 GB quick formats.
  DWORD allocationUnit = 4096U;
  if (cardBytes > 32ULL * kGiB) allocationUnit = 32768U;
  else if (cardBytes > 16ULL * kGiB) allocationUnit = 16384U;
  else if (cardBytes > 4ULL * kGiB) allocationUnit = 8192U;

  char mediaLabel[48] = {0};
  if (formatFrequencyHz >= 1000000U) {
    std::snprintf(mediaLabel, sizeof(mediaLabel), "%llu GB // %lu MHZ // %luK",
                  static_cast<unsigned long long>((cardBytes + kGiB - 1ULL) / kGiB),
                  static_cast<unsigned long>(formatFrequencyHz / 1000000U),
                  static_cast<unsigned long>(allocationUnit / 1024U));
  } else {
    std::snprintf(mediaLabel, sizeof(mediaLabel), "%llu GB // %lu KHZ // %luK",
                  static_cast<unsigned long long>((cardBytes + kGiB - 1ULL) / kGiB),
                  static_cast<unsigned long>(formatFrequencyHz / 1000U),
                  static_cast<unsigned long>(allocationUnit / 1024U));
  }
  updateAsyncFormatStage("FORMATTING FAT32", 18U);
  updateAsyncFormatCurrentItem(mediaLabel);
  waitForFormatUiFrame();

  // A larger FatFs work area lets f_mkfs zero the FAT in bigger multi-sector
  // writes. 32 KiB is small relative to the available heap but materially
  // reduces format time on 16-128 GB cards.
  constexpr UINT kWorkBufferBytes = 32768U;
  BYTE* workBuffer = static_cast<BYTE*>(std::malloc(kWorkBufferBytes));
  if (workBuffer == nullptr) {
    updateAsyncFormatStage("FORMAT MEMORY ERROR", 18U);
    return false;
  }

  bool ok = false;
  FRESULT formatResult = FR_NOT_READY;
  FRESULT remountResult = FR_NOT_READY;
  BYTE drive = 0xFF;
  FATFS* mountedFileSystem = nullptr;
  char driveName[3] = {0, ':', '\0'};

  {
    SharedSpiLock spiLock(pdMS_TO_TICKS(9000));
    if (spiLock.locked()) {
      digitalWrite(TFT_CS, HIGH);
      for (BYTE candidate = 0; candidate < FF_VOLUMES; ++candidate) {
        char candidateName[3] = {
            static_cast<char>('0' + candidate), ':', '\0'};
        DWORD freeClusters = 0;
        FATFS* candidateFileSystem = nullptr;
        if (f_getfree(candidateName, &freeClusters, &candidateFileSystem) == FR_OK &&
            candidateFileSystem != nullptr) {
          drive = candidate;
          mountedFileSystem = candidateFileSystem;
          break;
        }
      }

      if (drive != 0xFF && mountedFileSystem != nullptr) {
        driveName[0] = static_cast<char>('0' + drive);
        const FRESULT unmountResult = f_mount(nullptr, driveName, 0);
        if (unmountResult != FR_OK) {
          Serial.printf("[SD] FAT32 unmount failed: %u\n",
                        static_cast<unsigned>(unmountResult));
          drive = 0xFF;
        }
      }
    }
  }

  if (drive != 0xFF && mountedFileSystem != nullptr) {
    const uint32_t estimatedMs =
        estimateFat32FormatMs(cardBytes, formatFrequencyHz, allocationUnit);
    setFatFsFormatWindow(true, estimatedMs);
    Serial.printf("[SD] f_mkfs begin: estimated=%lu ms, live TFT interleave=YES\n",
                  static_cast<unsigned long>(estimatedMs));

    // f_mkfs is synchronous and can spend well beyond the configured 35 s
    // task-watchdog period inside SD sector writes. Pause only IDLE0 monitoring
    // for this bounded formatter call, then restore it immediately afterward.
    // The SD and TFT still serialize through the Arduino SPI transaction lock,
    // allowing progress frames between FatFs write batches.
    {
      IdleCoreWatchdogGuard idle0Watchdog(0);
      formatResult = f_mkfs(driveName, FM_FAT32, allocationUnit,
                            workBuffer, kWorkBufferBytes);
    }

    if (formatResult == FR_OK) {
      remountResult = f_mount(mountedFileSystem, driveName, 1);
      ok = remountResult == FR_OK;
    }
    setFatFsFormatWindow(false);
    Serial.printf("[SD] f_mkfs end: format=%u remount=%u\n",
                  static_cast<unsigned>(formatResult),
                  static_cast<unsigned>(remountResult));
  }

  std::free(workBuffer);

  if (!ok) {
    Serial.printf("[SD] FAT32 f_mkfs failed: format=%u remount=%u\n",
                  static_cast<unsigned>(formatResult),
                  static_cast<unsigned>(remountResult));
    if (remountResult != FR_OK) {
      SD.end();
      sdMounted = false;
      sdReadWriteOk = false;
      sdMountedFrequencyHz = 0U;
    }
    return false;
  }

  sdMounted = true;
  sdCardRemoved = false;
  sdMountedFrequencyHz = formatFrequencyHz;
  sdCachedCardBytes = SD.cardSize();
  sdCachedTotalBytes = SD.totalBytes();
  sdCachedUsedBytes = SD.usedBytes();
  portENTER_CRITICAL(&asyncFormatMux);
  asyncFormat.progressPercent = 88U;
  asyncFormat.totalEntries = 0U;
  asyncFormat.processedEntries = 0U;
  asyncFormat.indexedEntries = 0U;
  portEXIT_CRITICAL(&asyncFormatMux);
  updateAsyncFormatStage("FAT32 READY", 88U);
  updateAsyncFormatCurrentItem("CREATING WORKSPACE");
  Serial.printf("[SD] FAT32 quick format complete: %llu MB, bus=%lu Hz, cluster=%lu KB\n",
                static_cast<unsigned long long>(cardBytes / (1024ULL * 1024ULL)),
                static_cast<unsigned long>(formatFrequencyHz),
                static_cast<unsigned long>(allocationUnit / 1024U));
  return true;
}

void asyncFormatTask(void*) {
  Serial.printf("[FORMAT-WORKER] Entered on core %d; mounted=%s\n",
                xPortGetCoreID(), sdMounted ? "YES" : "NO");
  // Release optional SD-backed vendor databases before SD.end()/f_mkfs. The
  // embedded databases remain available and are refreshed after formatting.
  endVendorDatabase();
  endBluetoothCompanyDatabase();
  bool ok = true;
  bool formattedDuringRecoveryMount = false;
  if (!sdMounted) {
    updateAsyncFormatStage("PROBING SD MEDIA", 4U);
    updateAsyncFormatCurrentItem("CHECKING CARD");
    waitForFormatUiFrame();
    if (!mountSdCardClean(false)) {
      // An unmounted factory SDXC card may be exFAT. Ask Arduino-ESP32 to
      // create a FAT volume directly; never walk or index the old directory
      // tree just to erase it.
      formattedDuringRecoveryMount = mountAndFormatUnrecognizedSdAsync();
      ok = formattedDuringRecoveryMount;
    }
  }

  if (ok && !formattedDuringRecoveryMount) {
    // Always perform a real FAT32 quick format. This rewrites the filesystem
    // metadata in time proportional to the FAT size, not the number of files.
    // A card with 100,000 photos therefore takes about the same time as an
    // empty card of the same capacity.
    ok = quickFormatMountedFat32Async();
  } else if (ok) {
    updateAsyncFormatStage("FAT32 READY", 88U);
    updateAsyncFormatCurrentItem("CREATING WORKSPACE");
  }

  if (ok) ok = createDefaultSdLayoutAsync();
  if (ok) ok = createRubberDuckyDemoPayloadsAsync();

  if (ok) {
    updateAsyncFormatStage("VERIFYING DRIVE", 98U);
    updateAsyncFormatCurrentItem("VERIFYING CARD ACCESS");
    yieldToPendingFormatUiFrame();
    SharedSpiLock lock(pdMS_TO_TICKS(5000));
    if (!lock.locked()) {
      ok = false;
    } else {
      digitalWrite(TFT_CS, HIGH);
      sdReadWriteOk = validateMountedSd(true);
      ok = sdReadWriteOk;
      if (ok) {
        sdCachedCardBytes = SD.cardSize();
        sdCachedTotalBytes = SD.totalBytes();
        sdCachedUsedBytes = SD.usedBytes();
      }
    }
  }

  ++sdStateVersion;
  portENTER_CRITICAL(&asyncFormatMux);
  asyncFormat.active = false;
  asyncFormat.finished = true;
  asyncFormat.success = ok;
  asyncFormat.progressPercent = ok ? 100U : asyncFormat.progressPercent;
  asyncFormat.elapsedMs = millis() - asyncFormat.startedAtMs;
  asyncFormat.etaSeconds = 0;
  asyncFormat.refreshDatabasesPending = true;
  std::snprintf(asyncFormat.stage, sizeof(asyncFormat.stage), "%s",
                ok ? "FORMAT COMPLETE" : "FORMAT FAILED");
  std::snprintf(asyncFormat.currentItem, sizeof(asyncFormat.currentItem), "%s",
                ok ? "WORKSPACE READY" : "CHECK UART LOG");
  asyncFormat.taskHandle = nullptr;
  portEXIT_CRITICAL(&asyncFormatMux);

  Serial.printf("[SD] Asynchronous format/erase %s: %lu entries, %u folders created, %u failures in %lu ms // UI frames=%u timeouts=%u\n",
                ok ? "complete" : "failed",
                static_cast<unsigned long>(asyncFormat.processedEntries),
                static_cast<unsigned>(asyncFormat.createdDirectories),
                static_cast<unsigned>(asyncFormat.failedEntries),
                static_cast<unsigned long>(asyncFormat.elapsedMs),
                static_cast<unsigned>(asyncFormat.uiFramesPresented),
                static_cast<unsigned>(asyncFormat.uiFrameTimeouts));
  if (ok) {
    Serial.println("[SD] Workspace ready: /wifi /ble /subghz /gps /system /tools/{gps,findmy,ir,rubberducky}");
  }
  vTaskDelete(nullptr);
}

bool startAsyncFormat() {
  Serial.printf("[FORMAT-WORKER] startAsyncFormat called on core %d; mounted=%s\n",
                xPortGetCoreID(), sdMounted ? "YES" : "NO");
  portENTER_CRITICAL(&asyncFormatMux);
  if (asyncFormat.active) {
    portEXIT_CRITICAL(&asyncFormatMux);
    return true;
  }
  asyncFormat = AsyncFormatRuntime{};
  asyncFormat.active = true;
  asyncFormat.startedAtMs = millis();
  asyncFormat.lastUiFrameAtMs = asyncFormat.startedAtMs;
  std::snprintf(asyncFormat.stage, sizeof(asyncFormat.stage), "%s", "PREPARING");
  portEXIT_CRITICAL(&asyncFormatMux);

  TaskHandle_t handle = nullptr;
  // Keep formatting off the UI core. The blocking f_mkfs window explicitly
  // pauses only IDLE0 task-watchdog monitoring and restores it immediately
  // afterward; all setup, workspace, and verification stages still yield.
  constexpr BaseType_t kFormatWorkerCore = 0;
  constexpr UBaseType_t kFormatWorkerPriority = 1;
  const BaseType_t created = xTaskCreatePinnedToCore(
      asyncFormatTask, "sd-format", 12288, nullptr, kFormatWorkerPriority,
      &handle, kFormatWorkerCore);
  if (created != pdPASS) {
    portENTER_CRITICAL(&asyncFormatMux);
    asyncFormat.active = false;
    asyncFormat.finished = true;
    asyncFormat.success = false;
    std::snprintf(asyncFormat.stage, sizeof(asyncFormat.stage), "%s", "TASK START FAILED");
    portEXIT_CRITICAL(&asyncFormatMux);
    return false;
  }
  portENTER_CRITICAL(&asyncFormatMux);
  asyncFormat.taskHandle = handle;
  portEXIT_CRITICAL(&asyncFormatMux);
  Serial.println("[SD] FAT32 quick-format task started on core 0 at priority 1");
  return true;
}

enum class SettingsField : uint8_t { Missing, Accepted, Invalid };

bool jsonValueBoundary(char c) {
  return c == '\0' || c == ',' || c == '}' || c == ' ' || c == '\t' ||
         c == '\r' || c == '\n';
}

bool settingsObjectComplete(const char* json, size_t count) {
  if (json == nullptr || count == 0U) return false;
  size_t begin = 0;
  while (begin < count) {
    const char c = json[begin];
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
    ++begin;
  }
  if (begin >= count || json[begin] != '{') return false;
  size_t end = count;
  while (end > begin) {
    const char c = json[end - 1U];
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
    --end;
  }
  if (end <= begin || json[end - 1U] != '}') return false;

  int depth = 0;
  bool inString = false;
  bool escape = false;
  for (size_t index = begin; index < end; ++index) {
    const char c = json[index];
    if (inString) {
      if (escape) {
        escape = false;
        continue;
      }
      if (c == '\\') {
        escape = true;
        continue;
      }
      if (c == '"') inString = false;
      continue;
    }
    if (c == '"') {
      inString = true;
      continue;
    }
    if (c == '{') {
      ++depth;
      continue;
    }
    if (c != '}') continue;
    --depth;
    if (depth < 0) return false;
    if (depth == 0) {
      for (size_t rest = index + 1U; rest < end; ++rest) {
        const char next = json[rest];
        if (next != ' ' && next != '\t' && next != '\r' && next != '\n') return false;
      }
      return true;
    }
  }
  return false;
}

SettingsField findSettingsValue(const char* json, const char* key, const char*& value) {
  char pattern[48];
  const int wrote = std::snprintf(pattern, sizeof(pattern), "\"%s\"", key);
  if (wrote <= 2 || static_cast<size_t>(wrote) >= sizeof(pattern)) {
    return SettingsField::Invalid;
  }
  const char* found = std::strstr(json, pattern);
  if (found == nullptr) return SettingsField::Missing;
  const char* cursor = found + static_cast<size_t>(wrote);
  while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n') ++cursor;
  if (*cursor != ':') return SettingsField::Invalid;
  ++cursor;
  while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n') ++cursor;
  value = cursor;
  return SettingsField::Accepted;
}

SettingsField readSettingsBool(const char* json, const char* key, bool& value) {
  const char* text = nullptr;
  const SettingsField located = findSettingsValue(json, key, text);
  if (located != SettingsField::Accepted) return located;
  if (std::strncmp(text, "true", 4) == 0 && jsonValueBoundary(text[4])) {
    value = true;
    return SettingsField::Accepted;
  }
  if (std::strncmp(text, "false", 5) == 0 && jsonValueBoundary(text[5])) {
    value = false;
    return SettingsField::Accepted;
  }
  return SettingsField::Invalid;
}

SettingsField readSettingsUint8(const char* json, const char* key, uint8_t& value,
                                uint8_t minValue, uint8_t maxValue) {
  const char* text = nullptr;
  const SettingsField located = findSettingsValue(json, key, text);
  if (located != SettingsField::Accepted) return located;
  char* end = nullptr;
  const long parsed = std::strtol(text, &end, 10);
  if (end == text || !jsonValueBoundary(*end)) return SettingsField::Invalid;
  if (parsed < static_cast<long>(minValue) || parsed > static_cast<long>(maxValue)) {
    return SettingsField::Invalid;
  }
  value = static_cast<uint8_t>(parsed);
  return SettingsField::Accepted;
}

bool keepSettingsField(SettingsField field, bool& sawField) {
  if (field == SettingsField::Invalid) return false;
  if (field == SettingsField::Accepted) sawField = true;
  return true;
}

bool importSettingsJson(UiSettingsSnapshot& settings) {
  if (!sdMounted) return false;
  constexpr size_t kMax = 2048;
  char json[kMax + 1];
  size_t count = 0;
  bool truncated = false;
  {
    // handleStorageCommand does not hold the SPI mutex. Take it once here.
    SharedSpiLock lock(pdMS_TO_TICKS(5000));
    if (!lock.locked()) return false;
    digitalWrite(TFT_CS, HIGH);
    File file = SD.open("/settings.json", FILE_READ);
    if (!file || file.isDirectory()) {
      if (file) file.close();
      digitalWrite(SD_CS, HIGH);
      return false;
    }
    while (count < kMax) {
      const int byte = file.read();
      if (byte < 0) break;
      json[count++] = static_cast<char>(byte);
    }
    if (count == kMax) {
      const int extra = file.read();
      truncated = extra >= 0;
    }
    file.close();
    digitalWrite(SD_CS, HIGH);
  }

  if (truncated || count == 0U || std::memchr(json, '\0', count) != nullptr ||
      !settingsObjectComplete(json, count)) {
    Serial.println("[SETTINGS] Import rejected: empty, truncated, or incomplete");
    return false;
  }
  json[count] = '\0';

  // Start from the caller's snapshot so keys absent from older files stay put.
  UiSettingsSnapshot parsed = settings;
  bool sawField = false;
  constexpr uint8_t kSaverTimeoutMax = 4;      // 30s, 1m, 2m, 5m, 10m
  constexpr uint8_t kSaverStyleMax = 13;       // 14 styles, including IMPORTED
  constexpr uint8_t kChimeMax = 7;             // 8 profiles, including CUSTOM
  constexpr uint8_t kLegacyLedPinModeMax = 2;  // GPIO48, GPIO38, OFF
  constexpr uint8_t kLedEffectMax = 4;
  constexpr uint8_t kLedStartupMax = 5;
  const bool fieldsOk =
      keepSettingsField(readSettingsBool(json, "screenSaverEnabled", parsed.screenSaverEnabled), sawField) &&
      keepSettingsField(readSettingsUint8(json, "screenSaverTimeoutIndex", parsed.screenSaverTimeoutIndex, 0, kSaverTimeoutMax), sawField) &&
      keepSettingsField(readSettingsUint8(json, "screenSaverStyleIndex", parsed.screenSaverStyleIndex, 0, kSaverStyleMax), sawField) &&
      keepSettingsField(readSettingsUint8(json, "brightnessPercent", parsed.brightnessPercent, 10, 100), sawField) &&
      keepSettingsField(readSettingsBool(json, "soundEnabled", parsed.soundEnabled), sawField) &&
      keepSettingsField(readSettingsUint8(json, "soundVolumePercent", parsed.soundVolumePercent, 0, 100), sawField) &&
      keepSettingsField(readSettingsUint8(json, "startupChime", parsed.startupChime, 0, kChimeMax), sawField) &&
      keepSettingsField(readSettingsUint8(json, "selectionChime", parsed.selectionChime, 0, kChimeMax), sawField) &&
      keepSettingsField(readSettingsUint8(json, "errorChime", parsed.errorChime, 0, kChimeMax), sawField) &&
      keepSettingsField(readSettingsBool(json, "ledEnabled", parsed.ledEnabled), sawField) &&
      keepSettingsField(readSettingsUint8(json, "ledPinMode", parsed.ledPinMode, 0, kLegacyLedPinModeMax), sawField) &&
      keepSettingsField(readSettingsUint8(json, "ledBrightnessPercent", parsed.ledBrightnessPercent, 0, 100), sawField) &&
      keepSettingsField(readSettingsUint8(json, "ledIdleEffect", parsed.ledIdleEffect, 0, kLedEffectMax), sawField) &&
      keepSettingsField(readSettingsUint8(json, "ledSniffEffect", parsed.ledSniffEffect, 0, kLedEffectMax), sawField) &&
      keepSettingsField(readSettingsBool(json, "ledEventFlashes", parsed.ledEventFlashes), sawField) &&
      keepSettingsField(readSettingsUint8(json, "ledStartupEffect", parsed.ledStartupEffect, 0, kLedStartupMax), sawField) &&
      keepSettingsField(readSettingsUint8(json, "ledErrorEffect", parsed.ledErrorEffect, 0, kLedEffectMax), sawField);
  if (!fieldsOk || !sawField) {
    Serial.println("[SETTINGS] Import rejected: incomplete or out of range");
    return false;
  }
  settings = parsed;
  Serial.println("[SETTINGS] Import accepted from /settings.json");
  return true;
}

bool exportSettingsJson(const UiSettingsSnapshot& settings) {
  if (!sdMounted) return false;
  char body[768];
  const int length = std::snprintf(
      body, sizeof(body),
      "{\n"
      "  \"screenSaverEnabled\": %s,\n"
      "  \"screenSaverTimeoutIndex\": %u,\n"
      "  \"screenSaverStyleIndex\": %u,\n"
      "  \"brightnessPercent\": %u,\n"
      "  \"soundEnabled\": %s,\n"
      "  \"soundVolumePercent\": %u,\n"
      "  \"startupChime\": %u,\n"
      "  \"selectionChime\": %u,\n"
      "  \"errorChime\": %u,\n"
      "  \"ledEnabled\": %s,\n"
      "  \"ledPinMode\": %u,\n"
      "  \"ledBrightnessPercent\": %u,\n"
      "  \"ledIdleEffect\": %u,\n"
      "  \"ledSniffEffect\": %u,\n"
      "  \"ledEventFlashes\": %s,\n"
      "  \"ledStartupEffect\": %u,\n"
      "  \"ledErrorEffect\": %u\n"
      "}\n",
      settings.screenSaverEnabled ? "true" : "false",
      static_cast<unsigned>(settings.screenSaverTimeoutIndex),
      static_cast<unsigned>(settings.screenSaverStyleIndex),
      static_cast<unsigned>(settings.brightnessPercent),
      settings.soundEnabled ? "true" : "false",
      static_cast<unsigned>(settings.soundVolumePercent),
      static_cast<unsigned>(settings.startupChime),
      static_cast<unsigned>(settings.selectionChime),
      static_cast<unsigned>(settings.errorChime),
      settings.ledEnabled ? "true" : "false",
      static_cast<unsigned>(settings.ledPinMode),
      static_cast<unsigned>(settings.ledBrightnessPercent),
      static_cast<unsigned>(settings.ledIdleEffect),
      static_cast<unsigned>(settings.ledSniffEffect),
      settings.ledEventFlashes ? "true" : "false",
      static_cast<unsigned>(settings.ledStartupEffect),
      static_cast<unsigned>(settings.ledErrorEffect));
  if (length < 4 || static_cast<size_t>(length) >= sizeof(body) ||
      body[0] != '{' || body[static_cast<size_t>(length) - 2U] != '}' ||
      body[static_cast<size_t>(length) - 1U] != '\n') {
    Serial.println("[SETTINGS] Export failed before opening /settings.json");
    return false;
  }

  // The original file moves only after the temporary file reads back identically.
  SharedSpiLock lock(pdMS_TO_TICKS(5000));
  if (!lock.locked()) return false;
  digitalWrite(TFT_CS, HIGH);
  constexpr const char* kTempPath = "/settings.json.tmp";
  constexpr const char* kBackupPath = "/settings.json.bak";
  constexpr const char* kFinalPath = "/settings.json";

  auto discardTemp = [&](const char* message) {
    SD.remove(kTempPath);
    digitalWrite(SD_CS, HIGH);
    Serial.println(message);
    return false;
  };

  if (SD.exists(kTempPath) && !SD.remove(kTempPath)) {
    digitalWrite(SD_CS, HIGH);
    Serial.println("[SETTINGS] Export failed; /settings.json was not replaced");
    return false;
  }

  File file = SD.open(kTempPath, FILE_WRITE);
  if (!file || file.isDirectory()) {
    if (file) file.close();
    return discardTemp("[SETTINGS] Export failed; /settings.json was not replaced");
  }
  const size_t wrote = file.write(reinterpret_cast<const uint8_t*>(body),
                                  static_cast<size_t>(length));
  file.flush();
  file.close();
  if (wrote != static_cast<size_t>(length)) {
    return discardTemp("[SETTINGS] Export failed; /settings.json was not replaced");
  }

  bool matches = false;
  File verify = SD.open(kTempPath, FILE_READ);
  if (verify && !verify.isDirectory() && verify.size() == static_cast<size_t>(length)) {
    matches = true;
    size_t offset = 0;
    uint8_t chunk[64];
    while (offset < static_cast<size_t>(length)) {
      const size_t want = std::min(sizeof(chunk), static_cast<size_t>(length) - offset);
      const size_t got = verify.read(chunk, want);
      if (got != want || std::memcmp(chunk, body + offset, want) != 0) {
        matches = false;
        break;
      }
      offset += got;
    }
  }
  if (verify) verify.close();
  if (!matches) {
    return discardTemp("[SETTINGS] Export failed; /settings.json was not replaced");
  }

  const bool hadOriginal = SD.exists(kFinalPath);
  if (hadOriginal) {
    if (SD.exists(kBackupPath) && !SD.remove(kBackupPath)) {
      return discardTemp("[SETTINGS] Export failed; /settings.json was not replaced");
    }
    if (!SD.rename(kFinalPath, kBackupPath)) {
      return discardTemp("[SETTINGS] Export failed; /settings.json was not replaced");
    }
  }
  if (!SD.rename(kTempPath, kFinalPath)) {
    const bool restored = !hadOriginal || SD.rename(kBackupPath, kFinalPath);
    SD.remove(kTempPath);
    digitalWrite(SD_CS, HIGH);
    Serial.println(restored
                       ? "[SETTINGS] Export failed; /settings.json was not replaced"
                       : "[SETTINGS] Export failed; previous settings left at /settings.json.bak");
    return false;
  }
  if (SD.exists(kBackupPath)) SD.remove(kBackupPath);
  digitalWrite(SD_CS, HIGH);
  Serial.println("[SETTINGS] Exported /settings.json");
  return true;
}

void populateStorageSnapshot(StorageSnapshot& snapshot) {
  snapshot = StorageSnapshot{};
  snapshot.sdMounted = sdMounted;
  snapshot.sdMountAttempted = sdMountAttempted;
  snapshot.sdReadWriteOk = sdReadWriteOk;
  snapshot.sdBusHz = sdMountedFrequencyHz;
  snapshot.sdCardRemoved = sdCardRemoved;
  snapshot.sdRecoveryActive = sdRecoveryWorkerActive();
  snapshot.stateVersion = sdStateVersion;
  snapshot.littleFsMounted = littleFsMounted;
  portENTER_CRITICAL(&asyncFormatMux);
  const bool formatting = asyncFormat.active;
  portEXIT_CRITICAL(&asyncFormatMux);
  if (sdMounted) {
    if (!formatting) {
      SharedSpiLock lock(pdMS_TO_TICKS(800));
      if (lock.locked()) {
        digitalWrite(TFT_CS, HIGH);
        sdCachedCardBytes = SD.cardSize();
        sdCachedTotalBytes = SD.totalBytes();
        sdCachedUsedBytes = SD.usedBytes();
      }
    }
    snapshot.sdCardBytes = sdCachedCardBytes;
    snapshot.sdTotalBytes = sdCachedTotalBytes;
    snapshot.sdUsedBytes = sdCachedUsedBytes;
  }
  if (littleFsMounted) {
    snapshot.littleFsTotalBytes = LittleFS.totalBytes();
    snapshot.littleFsUsedBytes = LittleFS.usedBytes();
  }
  portENTER_CRITICAL(&asyncFormatMux);
  snapshot.formatActive = asyncFormat.active;
  snapshot.formatFinished = asyncFormat.finished;
  snapshot.formatSuccess = asyncFormat.success;
  snapshot.formatProgressPercent = asyncFormat.progressPercent;
  snapshot.formatElapsedMs = asyncFormat.active
      ? millis() - asyncFormat.startedAtMs
      : asyncFormat.elapsedMs;
  if (asyncFormat.fatFsFormatActive && asyncFormat.fatFsEstimatedMs > 0U) {
    const uint32_t fatElapsed = millis() - asyncFormat.fatFsStartedAtMs;
    const uint32_t capped = std::min(fatElapsed, asyncFormat.fatFsEstimatedMs);
    const uint8_t estimatedProgress = static_cast<uint8_t>(
        18U + (static_cast<uint64_t>(capped) * 68ULL) /
                  asyncFormat.fatFsEstimatedMs);
    if (estimatedProgress > snapshot.formatProgressPercent) {
      snapshot.formatProgressPercent = std::min<uint8_t>(estimatedProgress, 86U);
    }
    snapshot.formatEtaSeconds = fatElapsed >= asyncFormat.fatFsEstimatedMs
        ? 0U
        : (asyncFormat.fatFsEstimatedMs - fatElapsed + 999U) / 1000U;
  } else {
    snapshot.formatEtaSeconds = asyncFormat.etaSeconds;
  }
  snapshot.formatProcessedEntries = asyncFormat.processedEntries;
  snapshot.formatTotalEntries = asyncFormat.totalEntries;
  snapshot.formatIndexedEntries = asyncFormat.indexedEntries;
  snapshot.formatCreatedDirectories = asyncFormat.createdDirectories;
  snapshot.formatFailedEntries = asyncFormat.failedEntries;
  std::snprintf(snapshot.formatStage, sizeof(snapshot.formatStage), "%s", asyncFormat.stage);
  std::snprintf(snapshot.formatCurrentItem, sizeof(snapshot.formatCurrentItem), "%s", asyncFormat.currentItem);
  portEXIT_CRITICAL(&asyncFormatMux);
}

bool handleStorageCommand(StorageCommand command, StorageSnapshot& snapshot,
                          UiSettingsSnapshot* settings) {
  bool ok = true;
  const bool recoveryBusy = sdRecoveryWorkerActive();
  if (recoveryBusy && command != StorageCommand::Snapshot &&
      command != StorageCommand::FormatPoll) {
    Serial.println("[SD] Manual storage command deferred: background recovery active");
    populateStorageSnapshot(snapshot);
    return false;
  }
  if (command == StorageCommand::Mount) {
    ok = mountSdCardClean(true);
    if (ok) { sdCardRemoved = false; ++sdStateVersion; }
  } else if (command == StorageCommand::Unmount) {
    portENTER_CRITICAL(&asyncFormatMux);
    const bool busy = asyncFormat.active;
    portEXIT_CRITICAL(&asyncFormatMux);
    ok = sdMounted && !busy;
    if (ok) unmountSdCardInternal(false, "manual request");
  } else if (command == StorageCommand::FormatStart) {
    ok = startAsyncFormat();
  } else if (command == StorageCommand::FormatPoll) {
    requestFormatUiFrame();
    ok = true;
  } else if (command == StorageCommand::ImportSettings) {
    ok = settings != nullptr && importSettingsJson(*settings);
  } else if (command == StorageCommand::ExportSettings) {
    ok = settings != nullptr && exportSettingsJson(*settings);
  }

  bool refreshDatabases = command == StorageCommand::Mount || command == StorageCommand::Unmount;
  portENTER_CRITICAL(&asyncFormatMux);
  if (asyncFormat.refreshDatabasesPending) {
    asyncFormat.refreshDatabasesPending = false;
    refreshDatabases = true;
  }
  portEXIT_CRITICAL(&asyncFormatMux);
  if (refreshDatabases) {
    refreshVendorDatabase(sdMounted, littleFsMounted);
    refreshBluetoothCompanyDatabase(sdMounted, littleFsMounted);
  }
  populateStorageSnapshot(snapshot);
  return ok;
}


bool safeSdPath(const char* path) {
  // "." and ".." are rejected only as whole segments, so "my..notes.txt" stays valid.
  if (path == nullptr || path[0] != '/' || std::strlen(path) >= 241U) return false;
  if (std::strchr(path, '\\') != nullptr) return false;
  const char* cursor = path;
  while (*cursor != '\0') {
    while (*cursor == '/') ++cursor;
    const char* start = cursor;
    while (*cursor != '\0' && *cursor != '/') ++cursor;
    const size_t length = static_cast<size_t>(cursor - start);
    if (length == 0U) continue;
    if ((length == 1U && start[0] == '.') ||
        (length == 2U && start[0] == '.' && start[1] == '.')) {
      return false;
    }
  }
  return true;
}

const char* pathBaseName(const char* path) {
  if (path == nullptr) return "";
  const char* slash = std::strrchr(path, '/');
  return slash != nullptr ? slash + 1 : path;
}

bool pathParent(const char* path, char* output, size_t outputSize) {
  if (!safeSdPath(path) || output == nullptr || outputSize < 2) return false;
  if (std::strcmp(path, "/") == 0) {
    std::snprintf(output, outputSize, "%s", "/");
    return true;
  }
  std::snprintf(output, outputSize, "%s", path);
  char* slash = std::strrchr(output, '/');
  if (slash == nullptr || slash == output) {
    std::snprintf(output, outputSize, "%s", "/");
  } else {
    *slash = '\0';
  }
  return true;
}

int asciiCaseCompare(const char* left, const char* right) {
  if (left == nullptr) left = "";
  if (right == nullptr) right = "";
  while (*left != '\0' && *right != '\0') {
    const int a = std::tolower(static_cast<unsigned char>(*left));
    const int b = std::tolower(static_cast<unsigned char>(*right));
    if (a != b) return a - b;
    ++left;
    ++right;
  }
  return static_cast<unsigned char>(*left) - static_cast<unsigned char>(*right);
}

bool fileEntryComesBefore(const FileManagerEntry& left, const FileManagerEntry& right) {
  if (left.isDirectory != right.isDirectory) return left.isDirectory;
  return asciiCaseCompare(left.name, right.name) < 0;
}

void sortFileManagerEntries(FileManagerSnapshot& snapshot) {
  for (uint8_t i = 1; i < snapshot.entryCount; ++i) {
    FileManagerEntry value = snapshot.entries[i];
    uint8_t j = i;
    while (j > 0 && fileEntryComesBefore(value, snapshot.entries[j - 1])) {
      snapshot.entries[j] = snapshot.entries[j - 1];
      --j;
    }
    snapshot.entries[j] = value;
  }
}

bool validFileName(const char* name) {
  if (name == nullptr) return false;
  const size_t length = std::strlen(name);
  if (length == 0 || length > 48 || std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0) return false;
  for (size_t i = 0; i < length; ++i) {
    const unsigned char c = static_cast<unsigned char>(name[i]);
    if (c < 32 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
        c == '"' || c == '<' || c == '>' || c == '|') return false;
  }
  return true;
}

bool deleteSdPathRecursive(const char* path, uint8_t depth) {
  if (!safeSdPath(path) || std::strcmp(path, "/") == 0 || depth > 20U) return false;
  File entry;
  {
    SharedSpiLock lock(pdMS_TO_TICKS(4000));
    if (!lock.locked()) return false;
    digitalWrite(TFT_CS, HIGH);
    entry = SD.open(path);
  }
  if (!entry) return false;
  const bool isDirectory = entry.isDirectory();
  entry.close();
  if (!isDirectory) {
    SharedSpiLock lock(pdMS_TO_TICKS(4000));
    if (!lock.locked()) return false;
    digitalWrite(TFT_CS, HIGH);
    return SD.remove(path);
  }

  File directory;
  {
    SharedSpiLock lock(pdMS_TO_TICKS(4000));
    if (!lock.locked()) return false;
    digitalWrite(TFT_CS, HIGH);
    directory = SD.open(path);
  }
  if (!directory || !directory.isDirectory()) return false;
  while (true) {
    File child;
    char childPath[256] = {0};
    {
      SharedSpiLock lock(pdMS_TO_TICKS(4000));
      if (!lock.locked()) { directory.close(); return false; }
      digitalWrite(TFT_CS, HIGH);
      child = directory.openNextFile();
      if (!child) { directory.close(); break; }
      if (!buildSdEntryPath(path, child.name(), childPath, sizeof(childPath))) {
        child.close(); directory.close(); return false;
      }
      child.close();
    }
    if (!deleteSdPathRecursive(childPath, static_cast<uint8_t>(depth + 1U))) return false;
    vTaskDelay(pdMS_TO_TICKS(10)); // Increased delay to prevent watchdog timeout
  }
  SharedSpiLock lock(pdMS_TO_TICKS(4000));
  if (!lock.locked()) return false;
  digitalWrite(TFT_CS, HIGH);
  return SD.rmdir(path);
}

bool listSdDirectory(const char* path, FileManagerSnapshot& snapshot) {
  if (!sdMounted || !safeSdPath(path)) return false;

  constexpr uint8_t kDirectoryReadAttempts = 3;
  for (uint8_t attempt = 0; attempt < kDirectoryReadAttempts; ++attempt) {
    std::memset(&snapshot, 0, sizeof(snapshot));
    snapshot.sdMounted = sdMounted;
    std::snprintf(snapshot.currentPath, sizeof(snapshot.currentPath), "%s", path);

    bool openedDirectory = false;
    {
      SharedSpiLock lock(pdMS_TO_TICKS(5000));
      if (!lock.locked()) {
        std::snprintf(snapshot.message, sizeof(snapshot.message), "%s", "SPI BUS BUSY");
      } else {
        digitalWrite(TFT_CS, HIGH);
        File directory = SD.open(path);
        if (directory && directory.isDirectory()) {
          openedDirectory = true;
          while (true) {
            File entry = directory.openNextFile();
            if (!entry) break;
            if (snapshot.entryCount >= static_cast<uint8_t>(
                    sizeof(snapshot.entries) / sizeof(snapshot.entries[0]))) {
              snapshot.truncated = true;
              entry.close();
              continue;
            }
            FileManagerEntry& output = snapshot.entries[snapshot.entryCount];
            const char* baseName = pathBaseName(entry.name());
            if (baseName[0] == '\0') {
              entry.close();
              continue;
            }
            std::snprintf(output.name, sizeof(output.name), "%s", baseName);
            if (!buildSdEntryPath(path, entry.name(), output.path,
                                  sizeof(output.path))) {
              entry.close();
              continue;
            }
            output.isDirectory = entry.isDirectory();
            output.sizeBytes = output.isDirectory
                ? 0ULL : static_cast<uint64_t>(entry.size());
            ++snapshot.entryCount;
            entry.close();
          }
          directory.close();
        } else {
          if (directory) directory.close();
          std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                        "DIRECTORY UNAVAILABLE");
        }
        digitalWrite(SD_CS, HIGH);
      }
    }

    if (openedDirectory) {
      sortFileManagerEntries(snapshot);
      snapshot.operationOk = true;
      std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                    snapshot.truncated ? "SHOWING FIRST 64 ITEMS" : "READY");
      if (attempt > 0) {
        Serial.printf("[SD] Directory recovered on retry %u: %s\n",
                      static_cast<unsigned>(attempt + 1U), path);
      }
      return true;
    }

    Serial.printf("[SD] Directory read retry %u/%u failed: %s // %s\n",
                  static_cast<unsigned>(attempt + 1U),
                  static_cast<unsigned>(kDirectoryReadAttempts), path,
                  snapshot.message);
    if (attempt + 1U < kDirectoryReadAttempts) {
      vTaskDelay(pdMS_TO_TICKS(35U * (attempt + 1U)));
    }
  }

  snapshot.operationOk = false;
  std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                "SD READ RETRY FAILED");
  return false;
}

bool readSdTextFile(const char* path, FileManagerSnapshot& snapshot) {
  if (!sdMounted || !safeSdPath(path)) return false;

  constexpr uint8_t kFileReadAttempts = 3;
  for (uint8_t attempt = 0; attempt < kFileReadAttempts; ++attempt) {
    std::memset(&snapshot, 0, sizeof(snapshot));
    snapshot.sdMounted = sdMounted;
    std::snprintf(snapshot.activeName, sizeof(snapshot.activeName), "%s",
                  pathBaseName(path));
    pathParent(path, snapshot.currentPath, sizeof(snapshot.currentPath));

    bool openedFile = false;
    {
      SharedSpiLock lock(pdMS_TO_TICKS(5000));
      if (!lock.locked()) {
        std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                      "SPI BUS BUSY");
      } else {
        digitalWrite(TFT_CS, HIGH);
        File file = SD.open(path, FILE_READ);
        if (file && !file.isDirectory()) {
          openedFile = true;
          snapshot.fileSizeBytes = file.size();
          size_t writeAt = 0;
          size_t nonText = 0;
          size_t inspected = 0;
          while (file.available() && writeAt < sizeof(snapshot.text) - 1U) {
            const int value = file.read();
            if (value < 0) break;
            const unsigned char c = static_cast<unsigned char>(value);
            ++inspected;
            if (c == '\r') continue;
            if (c == '\n' || c == '\t' || (c >= 32U && c <= 126U)) {
              snapshot.text[writeAt++] = c == '\t' ? ' ' : static_cast<char>(c);
            } else if (c >= 128U) {
              snapshot.text[writeAt++] = '?';
            } else {
              ++nonText;
              snapshot.text[writeAt++] = '.';
            }
          }
          snapshot.text[writeAt] = '\0';
          snapshot.textTruncated = file.available();
          file.close();
          snapshot.textReadable = inspected == 0 || nonText * 8U <= inspected;
          snapshot.operationOk = true;
          std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                        snapshot.textTruncated ? "TEXT PREVIEW TRUNCATED" : "READY");
        } else {
          if (file) file.close();
          std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                        "FILE UNAVAILABLE");
        }
        digitalWrite(SD_CS, HIGH);
      }
    }

    if (openedFile) {
      if (attempt > 0) {
        Serial.printf("[SD] File recovered on retry %u: %s\n",
                      static_cast<unsigned>(attempt + 1U), path);
      }
      return true;
    }

    Serial.printf("[SD] File read retry %u/%u failed: %s // %s\n",
                  static_cast<unsigned>(attempt + 1U),
                  static_cast<unsigned>(kFileReadAttempts), path,
                  snapshot.message);
    if (attempt + 1U < kFileReadAttempts) {
      vTaskDelay(pdMS_TO_TICKS(35U * (attempt + 1U)));
    }
  }

  snapshot.operationOk = false;
  std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                "SD READ RETRY FAILED");
  return false;
}

bool renameSdEntry(const char* path, const char* newName, FileManagerSnapshot& snapshot) {
  if (!sdMounted || !safeSdPath(path) || !validFileName(newName)) return false;
  char parent[241] = {0};
  if (!pathParent(path, parent, sizeof(parent))) return false;
  char destination[256] = {0};
  if (std::strcmp(parent, "/") == 0) std::snprintf(destination, sizeof(destination), "/%s", newName);
  else std::snprintf(destination, sizeof(destination), "%s/%s", parent, newName);
  if (!safeSdPath(destination) || std::strlen(destination) >= 241U) return false;

  SharedSpiLock lock(pdMS_TO_TICKS(5000));
  if (!lock.locked()) return false;
  digitalWrite(TFT_CS, HIGH);
  if (SD.exists(destination)) return false;
  const bool ok = SD.rename(path, destination);
  if (ok) ++sdStateVersion;
  std::memset(&snapshot, 0, sizeof(snapshot));
  snapshot.sdMounted = sdMounted;
  snapshot.operationOk = ok;
  std::snprintf(snapshot.currentPath, sizeof(snapshot.currentPath), "%s", parent);
  std::snprintf(snapshot.message, sizeof(snapshot.message), "%s", ok ? "RENAMED" : "RENAME FAILED");
  return ok;
}

bool deleteSdEntry(const char* path, FileManagerSnapshot& snapshot) {
  if (!sdMounted || !safeSdPath(path) || std::strcmp(path, "/") == 0) return false;
  char parent[241] = {0};
  pathParent(path, parent, sizeof(parent));
  const bool ok = deleteSdPathRecursive(path, 0);
  if (ok) ++sdStateVersion;
  std::memset(&snapshot, 0, sizeof(snapshot));
  snapshot.sdMounted = sdMounted;
  snapshot.operationOk = ok;
  std::snprintf(snapshot.currentPath, sizeof(snapshot.currentPath), "%s", parent);
  std::snprintf(snapshot.message, sizeof(snapshot.message), "%s", ok ? "DELETED" : "DELETE FAILED");
  return ok;
}

bool ensureSdDirectoryPath(const char* path) {
  if (path == nullptr || path[0] != '/' || std::strlen(path) >= 241U) return false;
  if (std::strcmp(path, "/") == 0) return true;

  char current[241] = {0};
  std::snprintf(current, sizeof(current), "%s", path);
  for (char* separator = current + 1; *separator != '\0'; ++separator) {
    if (*separator != '/') continue;
    *separator = '\0';
    const bool segmentOk = SD.exists(current) || SD.mkdir(current);
    *separator = '/';
    if (!segmentOk) return false;
  }
  return SD.exists(current) || SD.mkdir(current);
}

bool writeSdTextFile(const char* path, const char* text, bool append,
                     FileManagerSnapshot& snapshot) {
  if (!sdMounted || !safeSdPath(path) || text == nullptr ||
      std::strcmp(path, "/") == 0) return false;

  char parent[241] = {0};
  if (!pathParent(path, parent, sizeof(parent))) return false;

  SharedSpiLock lock(pdMS_TO_TICKS(7000));
  if (!lock.locked()) return false;
  digitalWrite(TFT_CS, HIGH);

  if (!ensureSdDirectoryPath(parent)) {
    digitalWrite(SD_CS, HIGH);
    std::memset(&snapshot, 0, sizeof(snapshot));
    snapshot.sdMounted = sdMounted;
    std::snprintf(snapshot.message, sizeof(snapshot.message), "%s", "PARENT CREATE FAILED");
    return false;
  }

  if (!append && SD.exists(path) && !SD.remove(path)) {
    std::memset(&snapshot, 0, sizeof(snapshot));
    snapshot.sdMounted = sdMounted;
    std::snprintf(snapshot.message, sizeof(snapshot.message), "%s", "REPLACE FAILED");
    return false;
  }

  File file = SD.open(path, append ? FILE_APPEND : FILE_WRITE);
  if (!file || file.isDirectory()) {
    if (file) file.close();
    std::memset(&snapshot, 0, sizeof(snapshot));
    snapshot.sdMounted = sdMounted;
    std::snprintf(snapshot.message, sizeof(snapshot.message), "%s", "WRITE OPEN FAILED");
    return false;
  }

  const size_t length = std::strlen(text);
  const size_t written = file.write(
      reinterpret_cast<const uint8_t*>(text), length);
  file.flush();
  file.close();
  digitalWrite(SD_CS, HIGH);

  const bool ok = written == length;
  if (ok) ++sdStateVersion;
  std::memset(&snapshot, 0, sizeof(snapshot));
  snapshot.sdMounted = sdMounted;
  snapshot.operationOk = ok;
  snapshot.fileSizeBytes = length;
  std::snprintf(snapshot.activeName, sizeof(snapshot.activeName), "%s", pathBaseName(path));
  std::snprintf(snapshot.currentPath, sizeof(snapshot.currentPath), "%s", parent);
  std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                ok ? (append ? "APPENDED" : "SAVED") : "WRITE FAILED");
  return ok;
}

bool handleFileManagerCommand(FileManagerCommand command, const char* path,
                              const char* argument, FileManagerSnapshot& snapshot) {
  portENTER_CRITICAL(&asyncFormatMux);
  const bool formatting = asyncFormat.active;
  portEXIT_CRITICAL(&asyncFormatMux);

  const bool recoverableRead =
      command == FileManagerCommand::ListDirectory ||
      command == FileManagerCommand::ReadTextFile;

  if (formatting) {
    std::memset(&snapshot, 0, sizeof(snapshot));
    snapshot.sdMounted = sdMounted;
    std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                  "SD FORMAT IN PROGRESS");
    return false;
  }

  if (!sdMounted && recoverableRead) {
    Serial.println("[SD] File browser requested automatic remount");
    if (mountSdCardClean(false)) {
      sdCardRemoved = false;
      sdPresenceFailureCount = 0;
      mainMenu.setSdMounted(true);
      Serial.println("[SD] Automatic file-browser remount succeeded");
    }
  }

  if (!sdMounted) {
    std::memset(&snapshot, 0, sizeof(snapshot));
    snapshot.sdMounted = false;
    std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                  "SD CARD NOT MOUNTED");
    return false;
  }

  // The Saved Remotes root is part of the standard workspace. Recreate only
  // this known root if an older/formatted card is mounted without it.
  if (command == FileManagerCommand::ListDirectory && path != nullptr &&
      std::strcmp(path, storage_paths::kIrRemotes) == 0) {
    SharedSpiLock lock(pdMS_TO_TICKS(3000));
    if (lock.locked()) {
      digitalWrite(TFT_CS, HIGH);
      if (!ensureSdDirectoryPath(storage_paths::kIrRemotes)) {
        Serial.println("[SD] Could not recreate /tools/ir/remotes");
      }
      digitalWrite(SD_CS, HIGH);
    }
  }

  auto dispatch = [&]() -> bool {
    if (command == FileManagerCommand::ListDirectory) {
      return listSdDirectory(path, snapshot);
    }
    if (command == FileManagerCommand::ReadTextFile) {
      return readSdTextFile(path, snapshot);
    }
    if (command == FileManagerCommand::RenameEntry) {
      return renameSdEntry(path, argument, snapshot);
    }
    if (command == FileManagerCommand::DeleteEntry) {
      return deleteSdEntry(path, snapshot);
    }
    if (command == FileManagerCommand::WriteTextFile) {
      return writeSdTextFile(path, argument, false, snapshot);
    }
    if (command == FileManagerCommand::AppendTextFile) {
      return writeSdTextFile(path, argument, true, snapshot);
    }
    return false;
  };

  bool ok = dispatch();
  if (ok || !recoverableRead) return ok;

  const SdRootProbeResult rootProbe = probeSdRootDirectory(pdMS_TO_TICKS(1200));
  if (rootProbe == SdRootProbeResult::Present) {
    // The mount is alive. The requested path genuinely failed after its own
    // bounded retries, so do not tear down a healthy card.
    return false;
  }
  if (rootProbe == SdRootProbeResult::BusBusy) {
    std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                  "SPI BUS BUSY - RETRY");
    return false;
  }

  Serial.println("[SD] File read lost root; attempting one clean recovery mount");
  if (!mountSdCardClean(true)) {
    std::memset(&snapshot, 0, sizeof(snapshot));
    snapshot.sdMounted = false;
    std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                  "SD RECOVERY FAILED");
    mainMenu.setSdMounted(false);
    return false;
  }

  sdCardRemoved = false;
  sdPresenceFailureCount = 0;
  mainMenu.setSdMounted(true);
  Serial.println("[SD] Recovery mount succeeded; retrying file operation");
  ok = dispatch();
  if (!ok && snapshot.message[0] == '\0') {
    std::snprintf(snapshot.message, sizeof(snapshot.message), "%s",
                  "SD RETRY FAILED");
  }
  return ok;
}


bool endsWithIgnoreCase(const char* value, const char* suffix) {
  if (value == nullptr || suffix == nullptr) return false;
  const size_t valueLength = std::strlen(value);
  const size_t suffixLength = std::strlen(suffix);
  if (suffixLength > valueLength) return false;
  const char* start = value + valueLength - suffixLength;
  for (size_t index = 0; index < suffixLength; ++index) {
    if (std::tolower(static_cast<unsigned char>(start[index])) !=
        std::tolower(static_cast<unsigned char>(suffix[index]))) {
      return false;
    }
  }
  return true;
}

bool parseHexBytes(const String& text, uint8_t* output, size_t outputLength) {
  if (output == nullptr || text.length() != outputLength * 2U) return false;
  auto nibble = [](char value) -> int8_t {
    if (value >= '0' && value <= '9') return static_cast<int8_t>(value - '0');
    if (value >= 'a' && value <= 'f') return static_cast<int8_t>(value - 'a' + 10);
    if (value >= 'A' && value <= 'F') return static_cast<int8_t>(value - 'A' + 10);
    return -1;
  };
  for (size_t index = 0; index < outputLength; ++index) {
    const int8_t high = nibble(text[index * 2U]);
    const int8_t low = nibble(text[index * 2U + 1U]);
    if (high < 0 || low < 0) return false;
    output[index] = static_cast<uint8_t>((high << 4U) | low);
  }
  return true;
}

bool parseBase64Bytes(const String& text, uint8_t* output, size_t outputLength) {
  if (output == nullptr || text.length() == 0) return false;
  size_t decodedLength = 0;
  const int result = mbedtls_base64_decode(
      output, outputLength, &decodedLength,
      reinterpret_cast<const unsigned char*>(text.c_str()), text.length());
  return result == 0 && decodedLength == outputLength;
}

bool parseFindMyLabKeyFile(File& file, const char* sourceName,
                           FindMyLabProfile& profile) {
  bool formatValid = false;
  bool versionValid = false;
  bool profileIdValid = false;
  bool advertisementKeyValid = false;
  bool authorizedUseValid = false;
  profile = FindMyLabProfile{};

  while (file.available()) {
    String line = file.readStringUntil('\n');
    line.trim();
    if (line.length() == 0 || line.startsWith("#")) continue;
    const int separator = line.indexOf(':');
    if (separator <= 0) continue;
    String key = line.substring(0, separator);
    String value = line.substring(separator + 1);
    key.trim();
    value.trim();
    key.toUpperCase();

    if (key == "FORMAT") {
      formatValid = value == "SKULLBREAKER_OPENHAYSTACK";
    } else if (key == "VERSION") {
      versionValid = value.toInt() == 1;
    } else if (key == "NAME") {
      std::snprintf(profile.name, sizeof(profile.name), "%s", value.c_str());
    } else if (key == "PROFILE ID") {
      value.toUpperCase();
      uint8_t idBytes[8] = {0};
      profileIdValid = parseHexBytes(value, idBytes, sizeof(idBytes));
      if (profileIdValid) {
        std::snprintf(profile.profileId, sizeof(profile.profileId), "%s", value.c_str());
      }
    } else if (key == "ADVERTISEMENT KEY" || key == "PUBLIC KEY" ||
               key == "ADVERTISEMENT KEY (HEX)" || key == "ADV KEY") {
      String compact = value;
      compact.replace(" ", "");
      compact.replace("-", "");
      advertisementKeyValid =
          parseHexBytes(compact, profile.advertisementKey,
                        sizeof(profile.advertisementKey)) ||
          parseBase64Bytes(value, profile.advertisementKey,
                           sizeof(profile.advertisementKey));
    } else if (key == "AUTHORIZED USE") {
      value.toUpperCase();
      authorizedUseValid = value == "USER_OWNED_DEVICE" ||
                           value == "AUTHORIZED_TEST" || value == "YES";
      profile.authorizedUse = authorizedUseValid;
    }
  }

  if (profile.name[0] == '\0') {
    char fallback[25] = {0};
    std::snprintf(fallback, sizeof(fallback), "%s",
                  sourceName != nullptr ? sourceName : "FIND MY ACCESSORY");
    char* extension = std::strrchr(fallback, '.');
    if (extension != nullptr) *extension = '\0';
    std::snprintf(profile.name, sizeof(profile.name), "%s", fallback);
  }
  if (advertisementKeyValid && !profileIdValid) {
    std::snprintf(profile.profileId, sizeof(profile.profileId),
                  "%02X%02X%02X%02X%02X%02X%02X%02X",
                  profile.advertisementKey[0], profile.advertisementKey[1],
                  profile.advertisementKey[2], profile.advertisementKey[3],
                  profile.advertisementKey[4], profile.advertisementKey[5],
                  profile.advertisementKey[6], profile.advertisementKey[7]);
    profileIdValid = true;
  }
  if (advertisementKeyValid && !authorizedUseValid) {
    profile.authorizedUse = true;
    authorizedUseValid = true;
  }
  std::snprintf(profile.sourceFile, sizeof(profile.sourceFile), "%s",
                sourceName != nullptr ? sourceName : "UNKNOWN.OHKEYS");
  return advertisementKeyValid && profileIdValid && profile.authorizedUse;
}

void loadFindMyLabPreferences() {
  Preferences preferences;
  // Open read/write so a first boot (or Reset All Settings) creates the
  // namespace quietly instead of logging NVS_NOT_FOUND from read-only open.
  preferences.begin("findmy-lab", false);
  findMyLabIntervalIndex = preferences.getUChar("interval", 2);
  findMyLabPowerIndex = preferences.getUChar("power", 2);
  findMyLabAutoStart = preferences.getBool("auto", false);
  findMyLabBackgroundPreference = preferences.getBool("background", true);
  String profileId;
  if (preferences.isKey("profile")) {
    profileId = preferences.getString("profile", "");
  }
  preferences.end();
  if (findMyLabIntervalIndex >= sizeof(kFindMyLabIntervals) / sizeof(kFindMyLabIntervals[0])) {
    findMyLabIntervalIndex = 2;
  }
  if (findMyLabPowerIndex >= sizeof(kFindMyLabPowers) / sizeof(kFindMyLabPowers[0])) {
    findMyLabPowerIndex = 2;
  }
  std::snprintf(findMyLabPreferredProfileId, sizeof(findMyLabPreferredProfileId),
                "%.16s", profileId.c_str());
  Serial.printf("[FIND-MY] Restored profile=%s interval=%u power=%d auto=%s background=%s\n",
                findMyLabPreferredProfileId[0] != '\0' ? findMyLabPreferredProfileId : "AUTO",
                static_cast<unsigned>(kFindMyLabIntervals[findMyLabIntervalIndex]),
                static_cast<int>(kFindMyLabPowers[findMyLabPowerIndex]),
                findMyLabAutoStart ? "ON" : "OFF",
                findMyLabBackgroundPreference ? "ON" : "OFF");
}

void saveFindMyLabPreferences(bool autoStart) {
  Preferences preferences;
  preferences.begin("findmy-lab", false);
  preferences.putUChar("interval", findMyLabIntervalIndex);
  preferences.putUChar("power", findMyLabPowerIndex);
  preferences.putBool("auto", autoStart);
  preferences.putBool("background", findMyLabBackgroundPreference);
  if (findMyLabProfileCount > 0 && findMyLabProfileIndex < findMyLabProfileCount) {
    preferences.putString("profile", findMyLabProfiles[findMyLabProfileIndex].profileId);
    std::snprintf(findMyLabPreferredProfileId, sizeof(findMyLabPreferredProfileId), "%s",
                  findMyLabProfiles[findMyLabProfileIndex].profileId);
  }
  preferences.end();
  findMyLabAutoStart = autoStart;
}

void selectFindMyLabProfile(uint8_t index) {
  if (findMyLabProfileCount == 0) {
    findMyLabProfileIndex = 0;
    setFindMyLabProfile(nullptr);
    return;
  }
  findMyLabProfileIndex = static_cast<uint8_t>(index % findMyLabProfileCount);
  setFindMyLabProfile(&findMyLabProfiles[findMyLabProfileIndex]);
}

void installBuiltinFindMyProfile() {
  // Public advertisement key only. The private key stays off the ESP32.
  static const uint8_t kBuiltinAdvertisementKey[28] = {
      0x57, 0xED, 0x65, 0x69, 0xA3, 0x00, 0x3B, 0x6B,
      0x4B, 0x23, 0xA7, 0xCF, 0x2B, 0xDF, 0x5C, 0x55,
      0xD0, 0xC5, 0x01, 0x02, 0xE1, 0x88, 0xD6, 0x65,
      0xAF, 0x2F, 0x58, 0xD5};
  FindMyLabProfile profile{};
  std::memcpy(profile.advertisementKey, kBuiltinAdvertisementKey,
              sizeof(profile.advertisementKey));
  std::snprintf(profile.name, sizeof(profile.name), "FINDMY ACCESSORY");
  std::snprintf(profile.profileId, sizeof(profile.profileId), "57ED6569A3003B6B");
  std::snprintf(profile.sourceFile, sizeof(profile.sourceFile), "BUILT-IN");
  profile.authorizedUse = true;
  findMyLabProfiles[0] = profile;
  findMyLabProfileCount = 1;
  selectFindMyLabProfile(0);
  Serial.println("[FIND-MY] Using built-in owner advertisement key");
}

bool loadFindMyLabProfiles() {
  findMyLabProfileCount = 0;
  findMyLabProfileIndex = 0;
  for (FindMyLabProfile& profile : findMyLabProfiles) profile = FindMyLabProfile{};

  if (!sdMounted) {
    installBuiltinFindMyProfile();
    Serial.println("[FIND-MY] SD card not mounted; built-in accessory key is ready");
    return true;
  }

  const SdRootProbeResult rootProbe =
      probeSdRootDirectory(pdMS_TO_TICKS(1200));
  if (rootProbe == SdRootProbeResult::Missing) {
    Serial.println("[FIND-MY] SD root unavailable; attempting one clean remount");
    if (!mountSdCardClean(true)) {
      installBuiltinFindMyProfile();
      Serial.println("[FIND-MY] SD recovery failed; built-in accessory key is ready");
      return true;
    }
    mainMenu.setSdMounted(true);
  }

  SharedSpiLock lock(pdMS_TO_TICKS(2000));
  if (!lock.locked()) {
    installBuiltinFindMyProfile();
    Serial.println("[FIND-MY] Shared SPI timeout; built-in accessory key is ready");
    return true;
  }
  digitalWrite(TFT_CS, HIGH);
  if (!ensureSdDirectoryPath(storage_paths::kFindMyKeys)) {
    digitalWrite(SD_CS, HIGH);
    installBuiltinFindMyProfile();
    Serial.println("[FIND-MY] Could not create /tools/findmy/keys; built-in key is ready");
    return true;
  }

  File directory = SD.open(storage_paths::kFindMyKeys);
  if (!directory || !directory.isDirectory()) {
    if (directory) directory.close();
    digitalWrite(SD_CS, HIGH);
    installBuiltinFindMyProfile();
    Serial.println("[FIND-MY] Key folder unavailable; built-in accessory key is ready");
    return true;
  }

  File entry = directory.openNextFile();
  while (entry && findMyLabProfileCount < kFindMyLabMaxProfiles) {
    if (!entry.isDirectory() && (endsWithIgnoreCase(entry.name(), ".ohkeys") ||
                                 endsWithIgnoreCase(entry.name(), ".keys"))) {
      FindMyLabProfile candidate{};
      if (parseFindMyLabKeyFile(entry, entry.name(), candidate)) {
        findMyLabProfiles[findMyLabProfileCount++] = candidate;
      } else {
        Serial.printf("[FIND-MY] Ignored invalid or unauthorized key profile: %s\n",
                      entry.name());
      }
    }
    entry.close();
    entry = directory.openNextFile();
  }
  if (entry) entry.close();
  directory.close();
  digitalWrite(SD_CS, HIGH);

  std::sort(findMyLabProfiles, findMyLabProfiles + findMyLabProfileCount,
            [](const FindMyLabProfile& left, const FindMyLabProfile& right) {
              return std::strcmp(left.name, right.name) < 0;
            });
  uint8_t restoredProfile = 0;
  if (findMyLabPreferredProfileId[0] != '\0') {
    for (uint8_t index = 0; index < findMyLabProfileCount; ++index) {
      if (strcasecmp(findMyLabProfiles[index].profileId, findMyLabPreferredProfileId) == 0) {
        restoredProfile = index;
        break;
      }
    }
  }
  selectFindMyLabProfile(restoredProfile);
  if (findMyLabProfileCount == 0) {
    installBuiltinFindMyProfile();
  }
  Serial.printf("[FIND-MY] Loaded %u OpenHaystack owner profile%s from %s\n",
                static_cast<unsigned>(findMyLabProfileCount),
                findMyLabProfileCount == 1 ? "" : "s", storage_paths::kFindMyKeys);
  return findMyLabProfileCount > 0;
}

void fillFindMyLabSnapshot(FindMyLabSnapshot& snapshot) {
  getFindMyLabRuntimeSnapshot(snapshot);
  snapshot.sdMounted = sdMounted;
  snapshot.profileCount = findMyLabProfileCount;
  snapshot.selectedProfile = findMyLabProfileIndex;
  snapshot.intervalMs = kFindMyLabIntervals[findMyLabIntervalIndex];
  snapshot.intervalMaxMs = static_cast<uint16_t>(std::min<uint32_t>(
      10240U, static_cast<uint32_t>(snapshot.intervalMs) * 2U));
  snapshot.txPowerDbm = kFindMyLabPowers[findMyLabPowerIndex];
  if (findMyLabProfileCount == 0) {
    snapshot.profileLoaded = false;
    std::snprintf(snapshot.profileName, sizeof(snapshot.profileName), "%s", "NO ACCESSORY KEY");
    std::snprintf(snapshot.profileId, sizeof(snapshot.profileId), "%s", "----------------");
    std::snprintf(snapshot.sourceFile, sizeof(snapshot.sourceFile), "%s", "NONE");
    if (!sdMounted) {
      std::snprintf(snapshot.status, sizeof(snapshot.status), "%s", "SD NOT MOUNTED");
      std::snprintf(snapshot.detail, sizeof(snapshot.detail), "%s", "MOUNT SD AND RELOAD KEYS");
    } else {
      std::snprintf(snapshot.status, sizeof(snapshot.status), "%s", "NO ACCESSORY KEYS");
      std::snprintf(snapshot.detail, sizeof(snapshot.detail), "%s", "COPY .OHKEYS TO /TOOLS/FINDMY/KEYS");
    }
  }
}

bool restartFindMyLabIfRunning(bool wasRunning) {
  if (!wasRunning) return true;
  return startFindMyLab(kFindMyLabIntervals[findMyLabIntervalIndex],
                        kFindMyLabPowers[findMyLabPowerIndex]);
}

bool handleFindMyLabCommand(FindMyLabCommand command, FindMyLabSnapshot& snapshot) {
  bool result = true;
  const bool wasRunning = findMyLabRunning();

  switch (command) {
    case FindMyLabCommand::Snapshot:
      break;

    case FindMyLabCommand::ReloadProfiles:
      if (wasRunning) stopFindMyLab(true);
      result = loadFindMyLabProfiles();
      if (wasRunning && result) result = restartFindMyLabIfRunning(true);
      break;

    case FindMyLabCommand::PreviousProfile:
      if (findMyLabProfileCount == 0) {
        result = false;
        break;
      }
      if (wasRunning) stopFindMyLab(true);
      selectFindMyLabProfile(findMyLabProfileIndex == 0
                                 ? findMyLabProfileCount - 1
                                 : findMyLabProfileIndex - 1);
      result = restartFindMyLabIfRunning(wasRunning);
      saveFindMyLabPreferences(wasRunning && result);
      break;

    case FindMyLabCommand::NextProfile:
      if (findMyLabProfileCount == 0) {
        result = false;
        break;
      }
      if (wasRunning) stopFindMyLab(true);
      selectFindMyLabProfile(static_cast<uint8_t>(
          (findMyLabProfileIndex + 1U) % findMyLabProfileCount));
      result = restartFindMyLabIfRunning(wasRunning);
      saveFindMyLabPreferences(wasRunning && result);
      break;

    case FindMyLabCommand::ToggleBeacon:
      if (wasRunning) {
        stopFindMyLab(true);
        saveFindMyLabPreferences(false);
      } else {
        result = startFindMyLab(kFindMyLabIntervals[findMyLabIntervalIndex],
                                kFindMyLabPowers[findMyLabPowerIndex]);
        saveFindMyLabPreferences(result);
      }
      break;

    case FindMyLabCommand::EnterBackground:
      if (!wasRunning) {
        result = false;
      } else {
        setFindMyLabBackgroundMode(true);
        findMyLabBackgroundPreference = true;
        saveFindMyLabPreferences(true);
      }
      break;

    case FindMyLabCommand::DecreaseInterval:
      if (wasRunning) stopFindMyLab(true);
      if (findMyLabIntervalIndex > 0) --findMyLabIntervalIndex;
      result = restartFindMyLabIfRunning(wasRunning);
      saveFindMyLabPreferences(wasRunning && result);
      break;

    case FindMyLabCommand::IncreaseInterval:
      if (wasRunning) stopFindMyLab(true);
      if (findMyLabIntervalIndex + 1U <
          sizeof(kFindMyLabIntervals) / sizeof(kFindMyLabIntervals[0])) {
        ++findMyLabIntervalIndex;
      }
      result = restartFindMyLabIfRunning(wasRunning);
      saveFindMyLabPreferences(wasRunning && result);
      break;

    case FindMyLabCommand::DecreasePower:
      if (wasRunning) stopFindMyLab(true);
      if (findMyLabPowerIndex > 0) --findMyLabPowerIndex;
      result = restartFindMyLabIfRunning(wasRunning);
      saveFindMyLabPreferences(wasRunning && result);
      break;

    case FindMyLabCommand::IncreasePower:
      if (wasRunning) stopFindMyLab(true);
      if (findMyLabPowerIndex + 1U <
          sizeof(kFindMyLabPowers) / sizeof(kFindMyLabPowers[0])) {
        ++findMyLabPowerIndex;
      }
      result = restartFindMyLabIfRunning(wasRunning);
      saveFindMyLabPreferences(wasRunning && result);
      break;

    case FindMyLabCommand::Stop:
    case FindMyLabCommand::Shutdown:
      stopFindMyLab(true);
      saveFindMyLabPreferences(false);
      break;
  }

  fillFindMyLabSnapshot(snapshot);
  return result;
}

void serviceSdCardPresence() {
  bool recoveredMounted = false;
  if (consumeSdRecoveryResult(recoveredMounted)) {
    mainMenu.setSdMounted(recoveredMounted);
    refreshVendorDatabase(recoveredMounted, littleFsMounted);
    refreshBluetoothCompanyDatabase(recoveredMounted, littleFsMounted);
    if (recoveredMounted) {
      sdPresenceFailureCount = 0;
      Serial.println("[SD] Global state restored to MOUNTED");
    }
  }

  portENTER_CRITICAL(&asyncFormatMux);
  const bool formatting = asyncFormat.active;
  portEXIT_CRITICAL(&asyncFormatMux);
  if (formatting) return;

  if (!sdMounted) {
    bool active = false;
    bool automaticCycleExhausted = false;
    portENTER_CRITICAL(&sdRecoveryMux);
    active = sdRecovery.active;
    automaticCycleExhausted = sdRecovery.automaticCycleExhausted;
    portEXIT_CRITICAL(&sdRecoveryMux);

    if (sdCardRemoved && !active && !automaticCycleExhausted) {
      startSdRecoveryTask();
    }
    return;
  }

  // Fast mounted-card health check. A busy shared bus is ignored and never
  // counted as a removal. Two actual root failures (~700 ms total) mark the
  // global state offline; the original three mount attempts then run on core 0.
  if (millis() - sdLastPresencePollAt < 350U) return;
  sdLastPresencePollAt = millis();

  const SdRootProbeResult probe = probeSdRootDirectory(pdMS_TO_TICKS(90));
  if (probe == SdRootProbeResult::BusBusy) return;

  if (probe == SdRootProbeResult::Present) {
    if (sdPresenceFailureCount > 0) {
      Serial.printf("[SD] Presence probe recovered after %u transient failure(s)\n",
                    static_cast<unsigned>(sdPresenceFailureCount));
    }
    sdPresenceFailureCount = 0;
    return;
  }

  if (sdPresenceFailureCount < UINT8_MAX) ++sdPresenceFailureCount;
  Serial.printf("[SD] Presence probe failed %u/%u\n",
                static_cast<unsigned>(sdPresenceFailureCount),
                static_cast<unsigned>(kSdPresenceFailureThreshold));
  if (sdPresenceFailureCount < kSdPresenceFailureThreshold) return;

  markSdRemovedFast("root directory unavailable");
  sdPresenceFailureCount = 0;
  mainMenu.setSdMounted(false);
  refreshVendorDatabase(false, littleFsMounted);
  refreshBluetoothCompanyDatabase(false, littleFsMounted);
  startSdRecoveryTask();
}


void beginInternalStorage() {
  // Arduino-ESP32 2.x looks for the partition label "spiffs" even when the
  // selected filesystem implementation is LittleFS. The v24 partition table
  // now uses that expected label and this call names it explicitly.
  littleFsMounted = LittleFS.begin(false, "/littlefs", 10, "spiffs");
  if (!littleFsMounted) {
    Serial.println("[LITTLEFS] Blank or invalid filesystem; formatting the dedicated LittleFS partition once");
    littleFsMounted = LittleFS.begin(true, "/littlefs", 10, "spiffs");
  }

  if (littleFsMounted) {
    Serial.printf(
        "[LITTLEFS] Mounted: total=%llu bytes used=%llu bytes\n",
        static_cast<unsigned long long>(LittleFS.totalBytes()),
        static_cast<unsigned long long>(LittleFS.usedBytes()));
  } else {
    Serial.println("[LITTLEFS] Mount failed after format attempt");
  }
}

void handleMainMenuInput() {
  // Deliver at most one directional event per loop. Vertical navigation keeps
  // priority in list menus; Packet Sniffer still receives LEFT/RIGHT normally
  // because UP/DOWN are idle on that screen.
  if (triggered(Key::Up)) {
    mainMenu.moveUp();
  } else if (triggered(Key::Down)) {
    mainMenu.moveDown();
  } else if (triggered(Key::Left)) {
    mainMenu.moveLeft();
  } else if (triggered(Key::Right)) {
    mainMenu.moveRight();
  }

  if (button(Key::Home).longPressEvent) {
    mainMenu.goHome();
    return;
  }

  if (button(Key::Select).longPressEvent) {
    mainMenu.activateLongSelection();
  } else if (button(Key::Select).pressedEvent) {
    mainMenu.activateSelection();
  }

  if (button(Key::Home).pressedEvent) {
    mainMenu.back();
  }
}

void setupProject() {
  Serial.begin(115200);
  const uint32_t serialStart = millis();
  while (!Serial && millis() - serialStart < 800) {
    delay(10);
  }

  Serial.println();
  printCompactUartLogo();
  Serial.println("PROJECT SKULLBREAKER V2 - DUAL-CONTROLLER NRF24 V96.8");
  Serial.println("[BOOT] Starting POST, storage, GPS, passive WiFi/BLE, dual nRF24 2.4GHz surveys, file manager, Find My, IR, and authorized modules v96.8");

  beginBatteryMonitor();
  beginInputs();
  beginStatusLed();
  beginBacklight();
  prepareSharedSpiBus();

  Serial.println("[SD] Quick mount will run during the visible boot POST");

  beginDisplay();
  beginInternalStorage();
  beginGpsInterface();
  beginWifiTools();
  beginBluetoothTools();
  nrf24bus::begin();
  cc1101bus::begin();
  beginSubGhzTools();
  beginGhz24Tools();
  beginGhz24Jammer();
  beginProtoKill();
  cc1101jammer::beginJammer();
  cc1101replay::beginReplay();
  cc1101transmit::beginTransmit();
  beginFindMyLab();
  loadFindMyLabPreferences();
  beginIrTools();
  mainMenu.setFramePresenter(presentUiRegion);
  mainMenu.setTransitionHandlers(nullptr, presentSmoothUiTransition);
  mainMenu.setStorageProvider(handleStorageCommand);
  mainMenu.setFileManagerProvider(handleFileManagerCommand);
  mainMenu.setWifiProvider(handleWifiCommand);
  mainMenu.setBluetoothProvider(handleBluetoothCommand);
  mainMenu.setSubGhzProvider(handleSubGhzCommand);
  setSubGhzAudioHandler(applySubGhzReceiveAudio);
  mainMenu.setGhz24Provider(handleGhz24Command);
  mainMenu.setJammerProvider(handleJammerCommand);
  mainMenu.setProtoKillProvider(handleProtoKillCommand);
  mainMenu.setSubGhzJammerProvider(cc1101jammer::handleJammerCommand);
  mainMenu.setSubGhzReplayProvider(cc1101replay::handleReplayCommand);
  mainMenu.setSubGhzTransmitProvider(cc1101transmit::handleTransmitCommand);
  mainMenu.setFindMyLabProvider(handleFindMyLabCommand);
  mainMenu.setIrProvider(handleIrCommand);
  mainMenu.setRubberDuckyProvider(handleRubberDuckyCommand);
  mainMenu.setBacklightHandler(applyBacklightPercent);
  mainMenu.setSoundHandler(playUiTone);
  mainMenu.setLedHandler(applyLedUiSettings);
  mainMenu.setBatteryStatus(batterySnapshot());

  BootDiagnostics diagnostics;
  // All four external-radio POST indicators now report real register probes.
  diagnostics.radio1Ok = ghz24Radio1Present();
  diagnostics.radio2Ok = ghz24Radio2Present();
  diagnostics.radio3Ok = subGhzRadio1Present();
  diagnostics.radio4Ok = subGhzRadio2Present();
  diagnostics.gpsProbe = probeGpsModule;
  diagnostics.sdProbe = mountSdCardQuickBoot;

  Serial.printf("[2.4GHZ] Boot probes // NRF-A=%s // NRF-B=%s\n",
                diagnostics.radio1Ok ? "READY" : "MISSING",
                diagnostics.radio2Ok ? "READY" : "MISSING");
  Serial.printf("[SUB-GHZ] Boot probes // CC-A=%s // CC-B=%s\n",
                diagnostics.radio3Ok ? "READY" : "MISSING",
                diagnostics.radio4Ok ? "READY" : "MISSING");
  mainMenu.playBootSequence(diagnostics);
  beginVendorDatabase(sdMounted, littleFsMounted);
  beginBluetoothCompanyDatabase(sdMounted, littleFsMounted);
  mainMenu.setSdMounted(sdMounted);
  FindMyLabSnapshot findMyLabBootSnapshot{};
  handleFindMyLabCommand(FindMyLabCommand::ReloadProfiles, findMyLabBootSnapshot);
  if (findMyLabAutoStart && findMyLabProfileCount > 0) {
    if (startFindMyLab(kFindMyLabIntervals[findMyLabIntervalIndex],
                       kFindMyLabPowers[findMyLabPowerIndex])) {
      setFindMyLabBackgroundMode(findMyLabBackgroundPreference);
      fillFindMyLabSnapshot(findMyLabBootSnapshot);
      Serial.println("[FIND-MY] Restored saved broadcast after reboot");
    } else {
      Serial.println("[FIND-MY] Saved broadcast could not restart");
    }
  }
  mainMenu.setGpsStatus(gpsDetected, gpsCachedRxPin, gpsCachedBaud);
  gpsSuiteLoadSettings();
  mainMenu.setGpsSuiteProvider(handleGpsSuiteCommand);
  Serial.println("[GPS-SUITE] Live position, satellite radar, and WiGLE 1.6 WiFi/BLE wardriving ready");
  mainMenu.setBatteryStatus(batterySnapshot());
  serviceGpsStream();
  mainMenu.begin();
  setupRubberDucky(*display);
  // The 25-cycle radio/navigation stress test is a manual diagnostics tool.
  // Never run it during normal boot because it deliberately opens sniffers
  // and placeholder screens before returning to the main menu.
  triggerStatusLedStartup();
  mainMenu.playStartupChime();

  Serial.println("[BOOT] Main menu rendered");
  Serial.println("[INPUT] D-pad navigates; SELECT opens; BOOT: Back // HOLD BOOT: Main Menu");
  Serial.println("[UI] Full-screen and partial updates use the PSRAM framebuffer; black-clear flicker removed");
  Serial.println("[UI] Page changes use an instant one-frame PSRAM commit; WiFi lists scroll without item eviction");
  Serial.println("[SD] Storage supports file management, direct FAT32 quick format, and automatic workspace folders");
  Serial.println("[SOUND] Enabled state, volume, startup/select/error profiles persist in NVS");
  const VendorDatabaseStatus oui = vendorDatabaseStatus();
  const BluetoothCompanyDatabaseStatus btCompanies = bluetoothCompanyDatabaseStatus();
  const StatusLedSettings led = statusLedSettings();
  Serial.printf("[MEMORY] Free heap=%u bytes // free PSRAM=%u bytes\n",
                static_cast<unsigned>(ESP.getFreeHeap()), static_cast<unsigned>(ESP.getFreePsram()));
  Serial.printf("[OUI] Source=%s records=%lu date=%08lu CRC=%s\n", oui.sourceLabel,
                static_cast<unsigned long>(oui.recordCount),
                static_cast<unsigned long>(oui.generationDate), oui.crcValid ? "VALID" : "INVALID");
  Serial.printf("[BLE-ID] Source=%s records=%lu date=%08lu CRC=%s\n", btCompanies.sourceLabel,
                static_cast<unsigned long>(btCompanies.recordCount),
                static_cast<unsigned long>(btCompanies.generationDate),
                btCompanies.crcValid ? "VALID" : "INVALID");
  Serial.printf("[LED] Enabled=%s fixedGPIO=%u // GPIO38 reserved for charger detect\n",
                led.enabled ? "YES" : "NO",
                static_cast<unsigned>(RGB_DEFAULT_PIN));
  const BatterySnapshot batteryBoot = batterySnapshot();
  Serial.printf("[BATTERY] %.3fV // %s%u%% // charger=%s // SOC=%s // remaining=%u mAh estimated\n",
                static_cast<double>(batteryBoot.batteryMv) / 1000.0,
                batteryBoot.percentValid ? "" : "--/",
                static_cast<unsigned>(batteryBoot.percent),
                batteryBoot.externalPower ? "CONNECTED" : "OFF",
                batteryBoot.percentValid
                    ? (batteryBoot.percentHeld ? "HELD-CHARGE" : "LIVE-RESTING")
                    : "UNKNOWN",
                static_cast<unsigned>(batteryBoot.estimatedRemainingMah));
  Serial.println("[TIME] Host clock command: TIME HH:MM[:SS]");
  Serial.println("[TIME] Sync button asks USB first, then GPS");
}

void formatHostTimeZone(char* out, size_t outSize, int16_t minutes) {
  if (out == nullptr || outSize == 0U) return;
  if (minutes == 0) {
    std::snprintf(out, outSize, "UTC");
    return;
  }
  const char sign = minutes < 0 ? '-' : '+';
  const int absolute = minutes < 0 ? -minutes : minutes;
  const int hours = absolute / 60;
  const int remain = absolute % 60;
  if (remain == 0) {
    std::snprintf(out, outSize, "UTC%c%d", sign, hours);
  } else {
    std::snprintf(out, outSize, "UTC%c%d:%02d", sign, hours, remain);
  }
}

void printHostClock(const char* verb) {
  uint8_t hour = 0;
  uint8_t minute = 0;
  uint8_t second = 0;
  bool gpsSync = true;
  int16_t zoneMinutes = 0;
  const bool valid = mainMenu.localClockForHost(
      hour, minute, second, gpsSync, zoneMinutes);
  char zoneText[16] = {0};
  formatHostTimeZone(zoneText, sizeof(zoneText), zoneMinutes);
  if (!valid) {
    Serial.printf("[TIME] %s --:--:-- %s %s\n", verb,
                  gpsSync ? "GPS SYNC" : "MANUAL", zoneText);
    return;
  }
  Serial.printf("[TIME] %s %02u:%02u:%02u %s %s\n",
                verb,
                static_cast<unsigned>(hour),
                static_cast<unsigned>(minute),
                static_cast<unsigned>(second),
                gpsSync ? "GPS SYNC" : "MANUAL",
                zoneText);
}

bool readHostClockNumber(const char*& cursor, unsigned& value, unsigned maximum) {
  if (!std::isdigit(static_cast<unsigned char>(*cursor))) return false;
  unsigned parsed = 0;
  int digits = 0;
  while (std::isdigit(static_cast<unsigned char>(*cursor)) && digits < 2) {
    parsed = parsed * 10U + static_cast<unsigned>(*cursor - '0');
    ++cursor;
    ++digits;
  }
  if (digits == 0 || parsed > maximum) return false;
  value = parsed;
  return true;
}

void handleHostTimeLine(char* line) {
  char* cursor = line;
  while (*cursor == ' ' || *cursor == '\t') ++cursor;
  if (std::toupper(static_cast<unsigned char>(cursor[0])) != 'T' ||
      std::toupper(static_cast<unsigned char>(cursor[1])) != 'I' ||
      std::toupper(static_cast<unsigned char>(cursor[2])) != 'M' ||
      std::toupper(static_cast<unsigned char>(cursor[3])) != 'E') {
    return;
  }
  cursor += 4;
  if (*cursor == '?') ++cursor;
  while (*cursor == ' ' || *cursor == '\t') ++cursor;
  if (*cursor == '\0') {
    printHostClock("NOW");
    return;
  }

  const char* number = cursor;
  unsigned hour = 0;
  unsigned minute = 0;
  unsigned second = 0;
  bool parsed = readHostClockNumber(number, hour, 23U) && *number == ':';
  if (parsed) {
    ++number;
    parsed = readHostClockNumber(number, minute, 59U);
  }
  if (parsed && *number == ':') {
    ++number;
    parsed = readHostClockNumber(number, second, 59U);
  }
  if (!parsed) {
    Serial.println("[TIME] ERR USE TIME HH:MM[:SS]");
    return;
  }
  while (*number == ' ' || *number == '\t') ++number;
  if (*number != '\0' ||
      !mainMenu.setLocalClockFromHost(static_cast<uint8_t>(hour),
                                      static_cast<uint8_t>(minute),
                                      static_cast<uint8_t>(second))) {
    Serial.println("[TIME] ERR USE TIME HH:MM[:SS]");
    return;
  }
  printHostClock("SET");
}

void serviceHostTimeCommand() {
  static char line[48];
  static uint8_t used = 0;
  while (Serial.available() > 0) {
    const int raw = Serial.read();
    if (raw < 0) break;
    const char value = static_cast<char>(raw);
    if (value == '\r') continue;
    if (value != '\n') {
      if (used < sizeof(line) - 1U) {
        line[used++] = value;
      } else {
        used = static_cast<uint8_t>(sizeof(line));
      }
      continue;
    }
    if (used >= sizeof(line)) {
      used = 0;
      continue;
    }
    line[used] = '\0';
    used = 0;
    handleHostTimeLine(line);
  }
}

void loopProject() {
  serviceHostTimeCommand();
  // Consume the independently sampled controls before radio, SD and display
  // service work. A pending tap therefore acts on the very next loop instead
  // of waiting behind another potentially expensive waterfall frame.
  updateInputs();
  handleMainMenuInput();
  serviceBatteryMonitor();
  mainMenu.setBatteryStatus(batterySnapshot());
  serviceGpsStream();
  serviceWifiTools();
  serviceBluetoothTools();
  serviceGpsSuite();
  serviceGhz24Tools();
  serviceGhz24Jammer();
  serviceProtoKill();
  cc1101jammer::serviceJammer();
  cc1101replay::serviceReplay();
  cc1101transmit::serviceTransmit();
  serviceFindMyLab();
  serviceIrTools();
  serviceSdCardPresence();
  mainMenu.tick();
  loopRubberDucky();
  serviceStatusLed();
  yield();
}

}  // namespace skull

void setup() {
  skull::setupProject();
}

void loop() {
  skull::loopProject();
}
