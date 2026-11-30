#pragma once

#include <Arduino.h>

namespace skull {

// BLE Attack initialization
bool initBLEForAttacks();
bool bleReinitWithRandomMac();

// BLE Attack functions
void initSourApple();
void updateSourApple();
void stopSourApple();
uint32_t getSourApplePacketsSent();

void initSwiftPairSpam();
void updateSwiftPairSpam();
void stopSwiftPairSpam();
uint32_t getSwiftPairPacketsSent();

void setSwiftPairMessage(const char* message);
void getSwiftPairMessage(char* message, size_t messageSize);
void initSwiftPairMessage();
void updateSwiftPairMessage();
void stopSwiftPairMessage();
uint32_t getSwiftPairMessagePacketsSent();

void initSamsungSpam();
void updateSamsungSpam();
void stopSamsungSpam();
uint32_t getSamsungPacketsSent();

void initFastPairSpam();
void updateFastPairSpam();
void stopFastPairSpam();
uint32_t getFastPairPacketsSent();

void initBLEBeaconSpam();
void updateBLEBeaconSpam();
void stopBLEBeaconSpam();
uint32_t getBLEBeaconSpamPacketsSent();
void getBLEBeaconSpamLastName(char* out, size_t outSize);

void initBTSpamAll();
void updateBTSpamAll();
void stopBTSpamAll();
uint32_t getBTSpamAllPacketsSent();

void initBLESpoofer();
void updateBLESpoofer();
void stopBLESpoofer();
uint32_t getBLESpooferPacketsSent();

void setBLESpooferDevice(int deviceIndex);
int getBLESpooferDevice();
bool isBLESpooferMenuMode();
void setBLESpooferMenuMode(bool menuMode);
const char* getBLESpooferDeviceName(int index);
int getBLESpooferDeviceCount();

// Swift Pair Message UI state
bool isSwiftPairMessageCounterUpdated();
void clearSwiftPairMessageCounterUpdated();
bool isSwiftPairMessageSendInProgress();
uint32_t getSwiftPairMessageSuccessfulSends();
bool getSwiftPairMessageLastSendSucceeded();
void resetSwiftPairMessageCounters();

// Get attack status
bool isBLEAttackRunning();
void shutdownBLEAttacks();

}  // namespace skull
