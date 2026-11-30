#ifndef SKULL_WIFI_ATTACKS_H
#define SKULL_WIFI_ATTACKS_H

#include <cstdint>

namespace skull {

// ===== TARGET MANAGEMENT =====
extern uint8_t attackTargetBSSIDs[32][6];
extern char attackTargetSSIDs[32][33];
extern uint8_t attackTargetChannels[32];
extern int attackTargetCount;

void clearAttackTargets();
bool addAttackTarget(const uint8_t bssid[6], const char* ssid, uint8_t channel);

// ===== CHANNEL HOPPING CONTROL (Marauder-style API) =====
void setChannelHopping(bool enabled);      // Enable/disable hopping
void setAttackChannel(uint8_t chan);       // Set specific channel (1-13)
void setChannelMode(bool useFullRange);    // false=1,6,11 (default) | true=1-13 (all)

// ===== PROBE FLOOD =====
void initProbeFlood();
void stopProbeFlood();
bool isProbeFloodActive();
void updateProbeFlood();
uint32_t getProbeFloodPacketsSent();
uint8_t getProbeFloodChannel();
int getProbeFloodTargetCount();
const char* getProbeFloodCurrentTarget();

// ===== DEAUTH FLOOD =====
void initDeauthFlood();
void stopDeauthFlood();
bool isDeauthFloodActive();
void updateDeauthFlood();
uint32_t getDeauthFloodPacketsSent();
uint8_t getDeauthFloodChannel();
int getDeauthFloodTargetCount();
const char* getDeauthFloodCurrentTarget();

// ===== AP CLONE SPAM =====
void initAPCloneSpam();
void stopAPCloneSpam();
bool isAPCloneSpamActive();
void updateAPCloneSpam();
uint32_t getAPCloneSpamPacketsSent();
uint8_t getAPCloneSpamChannel();
int getAPCloneSpamTargetCount();

// ===== BAD MSG ATTACK =====
void initBadMsg();
void stopBadMsg();
bool isBadMsgActive();
void updateBadMsg();
uint32_t getBadMsgPacketsSent();
uint8_t getBadMsgChannel();

// ===== CHANNEL SWITCH ATTACK =====
void initChannelSwitch();
void stopChannelSwitch();
bool isChannelSwitchActive();
void updateChannelSwitch();
uint32_t getChannelSwitchPacketsSent();
uint8_t getChannelSwitchChannel();

// ===== QUIET ATTACK =====
void initQuietAttack();
void stopQuietAttack();
bool isQuietAttackActive();
void updateQuietAttack();
uint32_t getQuietAttackPacketsSent();
uint8_t getQuietAttackChannel();

// ===== ASSOC SLEEP ATTACK =====
void initAssocSleep();
void stopAssocSleep();
bool isAssocSleepActive();
void updateAssocSleep();
uint32_t getAssocSleepPacketsSent();
uint8_t getAssocSleepChannel();

// ===== SAE COMMIT FLOOD (WPA3 DoS) =====
void initSAECommitFlood();
void stopSAECommitFlood();
bool isSAECommitFloodActive();
void updateSAECommitFlood();
uint32_t getSAECommitFloodPacketsSent();
uint8_t getSAECommitFloodChannel();

// Attack target management (shared across attacks)
extern uint8_t attackTargetBSSIDs[32][6];
extern char attackTargetSSIDs[32][33];
extern uint8_t attackTargetChannels[32];
extern int attackTargetCount;

void clearAttackTargets();
bool addAttackTarget(const uint8_t bssid[6], const char* ssid, uint8_t channel);

}  // namespace skull

#endif  // SKULL_WIFI_ATTACKS_H
