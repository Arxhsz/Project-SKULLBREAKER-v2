#pragma once

#include <Arduino.h>

namespace skull {

struct BluetoothCompanyDatabaseStatus {
  bool loaded = false;
  bool crcValid = false;
  uint32_t recordCount = 0;
  uint32_t generationDate = 0;
  char sourceLabel[20] = "COMPILED";
};

void beginBluetoothCompanyDatabase(bool sdMounted, bool littleFsMounted);
void refreshBluetoothCompanyDatabase(bool sdMounted, bool littleFsMounted);
void endBluetoothCompanyDatabase();
void lookupBluetoothCompany(uint16_t companyId, char* output, size_t outputSize);
BluetoothCompanyDatabaseStatus bluetoothCompanyDatabaseStatus();

}  // namespace skull
