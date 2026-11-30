#include "BatteryMonitor.h"

#include <Preferences.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "BoardConfig.h"
#include "WifiTools.h"

namespace skull {
namespace {

static_assert(BATTERY_ADC_PIN == 19,
              "Battery V9 expects GPIO19 / ADC2_CH8");
static_assert(JOY_UP == 4 && JOY_DOWN == 5 && JOY_LEFT == 6 &&
                  JOY_RIGHT == 7 && JOY_SELECT == 15,
              "Battery V9 restores the original navigation GPIO map");

BatterySnapshot gSnapshot{};
Preferences gBatteryPreferences;

uint32_t gLastSampleAt = 0;
uint32_t gLastChargerSampleAt = 0;
uint32_t gTrendReferenceAt = 0;
uint32_t gLastDiagnosticAt = 0;
uint16_t gTrendReferenceMv = 0;
float gFilteredBatteryMv = 0.0f;
uint8_t gChargerChangeVotes = 0;
bool gExternalPowerStable = false;
bool gAdcHeldForWifi = false;
uint32_t gTotalRejectedBatches = 0;
uint16_t gConsecutiveRejectedBatches = 0;
uint16_t gPendingStepMv = 0;
uint8_t gPendingStepVotes = 0;
bool gPendingStepExternalPower = false;

bool gPreferencesReady = false;
bool gPersistedSocValid = false;
uint8_t gPersistedSocPercent = 0;
uint16_t gPersistedRestingMv = 0;
uint32_t gLastPersistAt = 0;

bool gChargeSessionActive = false;
bool gChargeSocValid = false;
uint8_t gChargeSocPercent = 0;
uint32_t gChargeStepAnchorAt = 0;
bool gRelaxingAfterCharge = false;
uint32_t gChargerDisconnectedAt = 0;
bool gPostUnplugSampleAccepted = false;

// State-of-charge is intentionally tracked separately from instantaneous
// terminal voltage. On battery power SOC is monotonic: the pack cannot gain
// charge while the charger-detect input is LOW. This prevents load-release,
// ADC noise, or a confirmed voltage step from jumping 5% to 24%.
bool gDischargeSocValid = false;
uint8_t gDischargeSocPercent = 0;
uint8_t gDischargeCandidatePercent = 0;
uint8_t gDischargeCandidateVotes = 0;
uint32_t gLastDischargeSocStepAt = 0;
// Identity of the accepted ADC sample already counted as a discharge
// observation. sampledAtMs is the freshness field the snapshot already has.
bool gDischargeSampleObserved = false;
uint32_t gLastDischargeObservedAt = 0;
// Fresh-sample time already counted toward the full-charge confirmation.
// A held ADC2 reading does not add to this.
uint32_t gFullConfirmAccumulatedMs = 0;
uint32_t gFullConfirmLastAccountedAt = 0;

constexpr uint32_t kBatterySampleIntervalMs = 5000U;
constexpr uint32_t kChargerSampleIntervalMs = 100U;
constexpr uint32_t kDiagnosticIntervalMs = 15000U;
constexpr uint8_t kRequiredChargerVotes = 3U;

constexpr uint8_t kBootMaximumRounds = 14U;
constexpr uint8_t kBootRequiredAgreementRounds = 3U;
constexpr uint16_t kBootAgreementMv = 18U;
constexpr uint32_t kBootRoundPauseMs = 28U;

constexpr uint8_t kSampleCount = 17U;
constexpr uint8_t kTrimEachSide = 3U;
constexpr uint16_t kMaximumBatchSpreadMv = 55U;
constexpr uint16_t kPlausibleMinimumMv = 2700U;
constexpr uint16_t kPlausibleMaximumMv = 4450U;
constexpr uint16_t kImmediateAcceptedStepMv = 140U;
constexpr uint16_t kPendingStepAgreementMv = 35U;
constexpr uint8_t kRequiredPendingStepVotes = 3U;
constexpr uint32_t kTrendWindowMs = 30000U;
constexpr uint16_t kFullEstimateMv = 4180U;
constexpr uint32_t kFullVoltageConfirmMs = 15U * 60U * 1000U;
constexpr uint32_t kPostChargeRelaxMs = 30000U;
constexpr uint32_t kPersistIntervalMs = 15U * 60U * 1000U;
constexpr uint8_t kPersistPercentDelta = 2U;
constexpr uint8_t kChargePersistPercentDelta = 5U;
constexpr uint8_t kPreferenceVersion = 2U;

// Discharge SOC policy:
// - never increase while charger detect is LOW;
// - require multiple agreeing lower estimates, each from a distinct fresh sample;
// - move by at most one percentage point per interval;
// - use the persisted SOC as the reboot continuity ceiling.
constexpr uint8_t kDischargeCandidateVotesRequired = 3U;
constexpr uint8_t kDischargeCandidateAgreementPercent = 2U;
constexpr uint32_t kDischargeSocStepMs = 15000U;
constexpr uint8_t kBootUpwardAllowancePercent = 1U;
// The battery page treats sampledAtMs older than 10 seconds as ADC2-held.
// Use that same age so a held voltage is not a new live percentage.
constexpr uint32_t kFreshReadingMaxAgeSeconds = 10U;

// A voltage-only circuit cannot measure charge current. While external power is
// present, the pre-charge state of charge is retained and advanced at a
// conservative configured rate instead of translating the charger's raised
// terminal voltage directly into a false 90-100% reading.
constexpr uint32_t kChargePercentStepMs =
    (static_cast<uint32_t>(BATTERY_CAPACITY_MAH) * 36000UL +
     BATTERY_ESTIMATED_CHARGE_MA / 2U) /
    BATTERY_ESTIMATED_CHARGE_MA;

struct SocPoint {
  uint16_t mv;
  uint8_t percent;
};

constexpr std::array<SocPoint, 21> kSocCurve{{
    {4200, 100}, {4150, 95}, {4110, 90}, {4080, 85}, {4020, 80},
    {3980, 75},  {3950, 70}, {3910, 65}, {3870, 60}, {3850, 55},
    {3840, 50},  {3820, 45}, {3800, 40}, {3790, 35}, {3770, 30},
    {3750, 25},  {3730, 20}, {3710, 15}, {3690, 10}, {3610, 5},
    {3300, 0},
}};

struct AdcBatch {
  bool valid = false;
  uint16_t rawMedian = 0;
  uint16_t nodeMv = 0;
  uint16_t spreadMv = 0;
};

struct SocState {
  bool valid;
  bool held;
  uint8_t percent;

  SocState(bool validValue, bool heldValue, uint8_t percentValue)
      : valid(validValue), held(heldValue), percent(percentValue) {}
};

// Status-bar fill width is (19 * percent + 99) / 100. percent >= 101 paints
// past the 19px interior of the battery glyph. An out-of-range value is not
// a valid percentage; the stored value still cannot exceed 100.
SocState publishSoc(bool valid, bool held, uint8_t percent) {
  if (percent > 100U) {
    return SocState{false, held, 100U};
  }
  return SocState{valid, held, percent};
}

bool readingIsFresh(uint32_t now) {
  if (!gSnapshot.valid) return false;
  return (now - gSnapshot.sampledAtMs) / 1000U <= kFreshReadingMaxAgeSeconds;
}

// One accepted ADC sample may update discharge SOC once. The 100ms charger
// poll and a held ADC2 reading must not replay that sample as a new estimate.
bool takeFreshDischargeSample(uint32_t now) {
  if (!readingIsFresh(now)) return false;
  if (gDischargeSampleObserved &&
      gLastDischargeObservedAt == gSnapshot.sampledAtMs) {
    return false;
  }
  gDischargeSampleObserved = true;
  gLastDischargeObservedAt = gSnapshot.sampledAtMs;
  return true;
}

uint8_t voltageToPercent(uint16_t mv) {
  if (mv >= kSocCurve.front().mv) return 100U;
  if (mv <= kSocCurve.back().mv) return 0U;

  for (size_t index = 1; index < kSocCurve.size(); ++index) {
    const SocPoint& high = kSocCurve[index - 1U];
    const SocPoint& low = kSocCurve[index];
    if (mv > high.mv || mv < low.mv) continue;

    const uint16_t spanMv = static_cast<uint16_t>(high.mv - low.mv);
    const uint8_t spanPercent = static_cast<uint8_t>(high.percent - low.percent);
    const uint16_t aboveLow = static_cast<uint16_t>(mv - low.mv);
    return static_cast<uint8_t>(
        low.percent +
        (static_cast<uint32_t>(aboveLow) * spanPercent + spanMv / 2U) /
            spanMv);
  }
  return 0U;
}

bool readChargerPresent() {
  const bool pinHigh = digitalRead(CHARGER_DETECT_PIN) == HIGH;
  return CHARGER_DETECT_ACTIVE_HIGH ? pinHigh : !pinHigh;
}

float batteryMillivoltsFromDivider(uint16_t nodeMv) {
  const float dividerMultiplier =
      (BATTERY_DIVIDER_TOP_OHMS + BATTERY_DIVIDER_BOTTOM_OHMS) /
      BATTERY_DIVIDER_BOTTOM_OHMS;
  return static_cast<float>(nodeMv) * dividerMultiplier *
      BATTERY_VOLTAGE_CALIBRATION;
}

const char* adcBackendLabel() {
  return "ARDUINO-ADC2";
}

void configureBatteryAdc2() {
  pinMode(BATTERY_ADC_PIN, INPUT);
  analogReadResolution(12);
  analogSetPinAttenuation(BATTERY_ADC_PIN, ADC_11db);

  for (uint8_t index = 0; index < 6U; ++index) {
    (void)analogRead(BATTERY_ADC_PIN);
    delayMicroseconds(500);
    (void)analogReadMilliVolts(BATTERY_ADC_PIN);
    delayMicroseconds(1800);
  }
}

uint16_t approximateMillivoltsFromRaw(uint16_t raw) {
  constexpr uint32_t kApproximateFullScaleMv = 3100U;
  return static_cast<uint16_t>(
      (static_cast<uint32_t>(raw) * kApproximateFullScaleMv + 2047U) / 4095U);
}

AdcBatch readBatteryBatch() {
  std::array<uint16_t, kSampleCount> rawSamples{};
  std::array<uint16_t, kSampleCount> millivoltSamples{};

  delayMicroseconds(3000);
  for (uint8_t sample = 0; sample < kSampleCount; ++sample) {
    const uint16_t raw = analogRead(BATTERY_ADC_PIN);
    delayMicroseconds(500);
    uint32_t measuredMv = analogReadMilliVolts(BATTERY_ADC_PIN);

    if (measuredMv == 0U && raw > 0U) {
      measuredMv = approximateMillivoltsFromRaw(raw);
    }
    if (measuredMv > 3300U) return AdcBatch{};

    rawSamples[sample] = raw;
    millivoltSamples[sample] = static_cast<uint16_t>(measuredMv);
    delayMicroseconds(1800);
  }

  std::sort(rawSamples.begin(), rawSamples.end());
  std::sort(millivoltSamples.begin(), millivoltSamples.end());

  const uint8_t first = kTrimEachSide;
  const uint8_t lastExclusive =
      static_cast<uint8_t>(kSampleCount - kTrimEachSide);
  uint32_t trimmedRawTotal = 0;
  uint32_t trimmedMvTotal = 0;
  for (uint8_t index = first; index < lastExclusive; ++index) {
    trimmedRawTotal += rawSamples[index];
    trimmedMvTotal += millivoltSamples[index];
  }

  const uint8_t trimmedCount = static_cast<uint8_t>(lastExclusive - first);
  const uint16_t trimmedRaw = static_cast<uint16_t>(
      (trimmedRawTotal + trimmedCount / 2U) / trimmedCount);
  const uint16_t nodeMv = static_cast<uint16_t>(
      (trimmedMvTotal + trimmedCount / 2U) / trimmedCount);
  const uint16_t lowMv = millivoltSamples[first];
  const uint16_t highMv = millivoltSamples[lastExclusive - 1U];

  AdcBatch result;
  result.rawMedian = trimmedRaw;
  result.nodeMv = nodeMv;
  result.spreadMv = highMv >= lowMv
      ? static_cast<uint16_t>(highMv - lowMv) : 0U;
  result.valid = nodeMv >= 500U && nodeMv <= 2800U &&
      result.spreadMv <= kMaximumBatchSpreadMv;
  return result;
}

void clearPendingStep() {
  gPendingStepMv = 0;
  gPendingStepVotes = 0;
  gPendingStepExternalPower = gExternalPowerStable;
}

void loadPersistedSoc() {
  gPreferencesReady = gBatteryPreferences.begin("skullbat", false);
  if (!gPreferencesReady) {
    Serial.println("[BATTERY] NVS unavailable; charge-session SOC cannot survive reboot");
    return;
  }

  const uint8_t version = gBatteryPreferences.getUChar("ver", 0U);
  const uint8_t percent = gBatteryPreferences.getUChar("soc", 255U);
  const uint16_t restingMv = gBatteryPreferences.getUShort("mv", 0U);
  if (version == kPreferenceVersion && percent <= 100U &&
      restingMv >= kPlausibleMinimumMv && restingMv <= kPlausibleMaximumMv) {
    gPersistedSocValid = true;
    gPersistedSocPercent = percent;
    gPersistedRestingMv = restingMv;
    Serial.printf("[BATTERY] Restored trusted SOC baseline: %u%% @ %.3fV\n",
                  static_cast<unsigned>(percent),
                  static_cast<double>(restingMv) / 1000.0);
  }
}

void persistSoc(uint32_t now, uint8_t percent, uint16_t restingMv,
                bool force, uint8_t minimumDelta) {
  if (!gPreferencesReady || percent > 100U ||
      restingMv < kPlausibleMinimumMv || restingMv > kPlausibleMaximumMv) {
    return;
  }

  const uint8_t delta = gPersistedSocValid
      ? static_cast<uint8_t>(std::abs(static_cast<int>(percent) -
                                      static_cast<int>(gPersistedSocPercent)))
      : 100U;
  const bool timeDue = !gPersistedSocValid ||
      now - gLastPersistAt >= kPersistIntervalMs;
  if (!force && delta < minimumDelta && !timeDue) return;
  if (gPersistedSocValid && percent == gPersistedSocPercent &&
      restingMv == gPersistedRestingMv) {
    gLastPersistAt = now;
    return;
  }

  gBatteryPreferences.putUChar("ver", kPreferenceVersion);
  gBatteryPreferences.putUChar("soc", percent);
  gBatteryPreferences.putUShort("mv", restingMv);
  gPersistedSocValid = true;
  gPersistedSocPercent = percent;
  gPersistedRestingMv = restingMv;
  gLastPersistAt = now;
}

void startChargeSession(uint32_t now) {
  gChargeSessionActive = true;
  gRelaxingAfterCharge = false;
  gPostUnplugSampleAccepted = false;
  gFullConfirmAccumulatedMs = 0;
  gFullConfirmLastAccountedAt = 0;
  gChargeStepAnchorAt = now;

  if (gDischargeSocValid && gDischargeSocPercent <= 100U) {
    gChargeSocValid = true;
    gChargeSocPercent = gDischargeSocPercent;
    const uint16_t referenceMv = gSnapshot.valid
        ? gSnapshot.batteryMv
        : (gPersistedSocValid ? gPersistedRestingMv : 3700U);
    persistSoc(now, gChargeSocPercent, referenceMv, true,
               kPersistPercentDelta);
  } else if (gSnapshot.percentValid && !gSnapshot.percentHeld &&
             gSnapshot.percent <= 100U) {
    gChargeSocValid = true;
    gChargeSocPercent = gSnapshot.percent;
    persistSoc(now, gSnapshot.percent, gSnapshot.batteryMv, true,
               kPersistPercentDelta);
  } else if (gPersistedSocValid) {
    gChargeSocValid = true;
    gChargeSocPercent = gPersistedSocPercent;
  } else {
    gChargeSocValid = false;
    gChargeSocPercent = 0;
  }

  if (gChargeSocValid) {
    Serial.printf("[BATTERY] Charger connected // SOC baseline=HELD %u%%\n",
                  static_cast<unsigned>(gChargeSocPercent));
  } else {
    Serial.println("[BATTERY] Charger connected // SOC baseline=UNKNOWN; unplug once to establish it");
  }
}

void stopChargeSession(uint32_t now) {
  gChargeSessionActive = false;
  gRelaxingAfterCharge = true;
  gChargerDisconnectedAt = now;
  gPostUnplugSampleAccepted = false;
  gFullConfirmAccumulatedMs = 0;
  gFullConfirmLastAccountedAt = 0;

  // The charge-session estimate becomes the discharge ceiling. After the
  // terminal voltage relaxes, voltage can only move this estimate downward.
  if (gChargeSocValid && gChargeSocPercent <= 100U) {
    gDischargeSocValid = true;
    gDischargeSocPercent = gChargeSocPercent;
    gLastDischargeSocStepAt = now;
    gDischargeCandidateVotes = 0;
  }

  Serial.println("[BATTERY] Charger removed // holding SOC during 30s voltage relaxation");
}

bool updateChargerState(bool sample, uint32_t now) {
  if (sample == gExternalPowerStable) {
    gChargerChangeVotes = 0;
    return false;
  }

  if (++gChargerChangeVotes < kRequiredChargerVotes) return false;

  gChargerChangeVotes = 0;
  if (sample) {
    startChargeSession(now);
  } else {
    stopChargeSession(now);
  }
  gExternalPowerStable = sample;
  clearPendingStep();
  return true;
}

void advanceChargeEstimate(uint32_t now) {
  if (!gExternalPowerStable || !gChargeSessionActive || !gChargeSocValid) {
    return;
  }

  if (gChargeSocPercent < 99U && kChargePercentStepMs > 0U) {
    const uint32_t elapsed = now - gChargeStepAnchorAt;
    const uint32_t steps = elapsed / kChargePercentStepMs;
    if (steps > 0U) {
      const uint8_t oldPercent = gChargeSocPercent;
      const uint32_t advanced = static_cast<uint32_t>(gChargeSocPercent) + steps;
      gChargeSocPercent = static_cast<uint8_t>(std::min<uint32_t>(99U, advanced));
      gChargeStepAnchorAt += steps * kChargePercentStepMs;
      if (gChargeSocPercent != oldPercent) {
        const uint16_t referenceMv = gPersistedSocValid
            ? gPersistedRestingMv
            : (gSnapshot.valid ? gSnapshot.batteryMv : 3700U);
        persistSoc(now, gChargeSocPercent, referenceMv, false,
                   kChargePersistPercentDelta);
      }
    }
  }

  // Only a fresh terminal voltage may count toward full. The gap after an
  // ADC2 hold is not evidence, including across the millis() wrap.
  if (!readingIsFresh(now)) {
    gFullConfirmLastAccountedAt = 0U;
    return;
  }

  if (gSnapshot.batteryMv >= kFullEstimateMv) {
    if (gFullConfirmLastAccountedAt != 0U) {
      const uint32_t delta = now - gFullConfirmLastAccountedAt;
      if (delta <= kFreshReadingMaxAgeSeconds * 1000U) {
        gFullConfirmAccumulatedMs += delta;
      }
    }
    gFullConfirmLastAccountedAt = now;
    if (gFullConfirmAccumulatedMs >= kFullVoltageConfirmMs) {
      gChargeSocPercent = 100U;
      const uint16_t referenceMv = gPersistedSocValid
          ? gPersistedRestingMv : 4200U;
      persistSoc(now, 100U, referenceMv, true, kChargePersistPercentDelta);
    }
  } else {
    gFullConfirmAccumulatedMs = 0U;
    gFullConfirmLastAccountedAt = 0U;
  }
}


void initializeDischargeSoc(uint32_t now, uint8_t voltagePercent) {
  uint8_t initial = voltagePercent;

  if (gPersistedSocValid) {
    // A battery can discharge while the unit is off, so a lower live estimate
    // is accepted immediately. A higher estimate is capped to the persisted
    // value plus one point; this is the reboot fix for 5% -> 24% jumps.
    if (voltagePercent > gPersistedSocPercent) {
      initial = static_cast<uint8_t>(std::min<unsigned>(
          100U,
          static_cast<unsigned>(gPersistedSocPercent) +
              kBootUpwardAllowancePercent));
    }
  }

  if (initial > 100U) {
    gDischargeSocValid = false;
    gDischargeSocPercent = 0U;
    gDischargeCandidateVotes = 0U;
    return;
  }

  gDischargeSocValid = true;
  gDischargeSocPercent = initial;
  gDischargeCandidatePercent = initial;
  gDischargeCandidateVotes = 0;
  gLastDischargeSocStepAt = now;
}

void updateDischargeSoc(uint32_t now, uint16_t liveBatteryMv) {
  if (!takeFreshDischargeSample(now)) return;

  const uint8_t voltagePercent = voltageToPercent(liveBatteryMv);

  if (!gDischargeSocValid) {
    initializeDischargeSoc(now, voltagePercent);
    return;
  }

  // Stored energy cannot increase while external power is absent. Ignore all
  // upward voltage-derived candidates; they are recovery/noise, not charging.
  if (voltagePercent >= gDischargeSocPercent) {
    gDischargeCandidateVotes = 0;
    gDischargeCandidatePercent = gDischargeSocPercent;
    return;
  }

  const int candidateDelta = std::abs(
      static_cast<int>(voltagePercent) -
      static_cast<int>(gDischargeCandidatePercent));
  if (gDischargeCandidateVotes > 0U &&
      candidateDelta <= static_cast<int>(kDischargeCandidateAgreementPercent)) {
    gDischargeCandidatePercent = static_cast<uint8_t>(
        (static_cast<unsigned>(gDischargeCandidatePercent) +
         static_cast<unsigned>(voltagePercent) + 1U) / 2U);
    if (gDischargeCandidateVotes < 255U) ++gDischargeCandidateVotes;
  } else {
    gDischargeCandidatePercent = voltagePercent;
    gDischargeCandidateVotes = 1U;
  }

  if (gDischargeCandidateVotes < kDischargeCandidateVotesRequired) return;
  if (now - gLastDischargeSocStepAt < kDischargeSocStepMs) return;

  // One point at a time avoids a load transient turning into a visible cliff.
  if (gDischargeSocPercent > gDischargeCandidatePercent) {
    --gDischargeSocPercent;
    gLastDischargeSocStepAt = now;
    gDischargeCandidateVotes = 0;

    const uint16_t referenceMv = gSnapshot.valid
        ? gSnapshot.batteryMv : liveBatteryMv;
    persistSoc(now, gDischargeSocPercent, referenceMv, false, 1U);
  }
}

SocState resolveSoc(uint32_t now, uint16_t liveBatteryMv) {
  if (gExternalPowerStable) {
    advanceChargeEstimate(now);
    return publishSoc(gChargeSocValid, true, gChargeSocPercent);
  }

  if (gRelaxingAfterCharge) {
    const bool relaxed = now - gChargerDisconnectedAt >= kPostChargeRelaxMs;
    if (!relaxed || !gPostUnplugSampleAccepted) {
      return publishSoc(gChargeSocValid, true, gChargeSocPercent);
    }
    gRelaxingAfterCharge = false;
    gChargeSocValid = false;
  }

  updateDischargeSoc(now, liveBatteryMv);
  return publishSoc(gDischargeSocValid, false, gDischargeSocPercent);
}

void updateSnapshotSocOnly(uint32_t now) {
  if (!gSnapshot.valid) {
    gSnapshot.externalPower = gExternalPowerStable;
    gSnapshot.chargingEstimate = gExternalPowerStable;
    gSnapshot.fullEstimate = false;
    // No accepted measurement: do not leave a percent that the status bar
    // can treat as a live state of charge.
    gSnapshot.percentValid = false;
    if (gSnapshot.percent > 100U) gSnapshot.percent = 100U;
    return;
  }

  const SocState soc = resolveSoc(now, gSnapshot.batteryMv);
  const bool full = gExternalPowerStable && soc.valid && soc.percent >= 100U;
  const bool charging = gExternalPowerStable && !full;
  const uint16_t remaining = soc.valid
      ? static_cast<uint16_t>(
            (static_cast<uint32_t>(BATTERY_CAPACITY_MAH) * soc.percent + 50U) /
            100U)
      : 0U;

  const bool changed =
      gSnapshot.percent != soc.percent ||
      gSnapshot.percentValid != soc.valid ||
      gSnapshot.percentHeld != soc.held ||
      gSnapshot.externalPower != gExternalPowerStable ||
      gSnapshot.chargingEstimate != charging ||
      gSnapshot.fullEstimate != full ||
      gSnapshot.estimatedRemainingMah != remaining;

  gSnapshot.percent = soc.percent;
  gSnapshot.percentValid = soc.valid;
  gSnapshot.percentHeld = soc.held;
  gSnapshot.externalPower = gExternalPowerStable;
  gSnapshot.chargingEstimate = charging;
  gSnapshot.fullEstimate = full;
  gSnapshot.estimatedRemainingMah = remaining;
  if (changed) ++gSnapshot.stateVersion;
}

void recordRejectedBatch(uint32_t now, const char* reason,
                         const AdcBatch& batch) {
  ++gConsecutiveRejectedBatches;
  ++gTotalRejectedBatches;

  if (gConsecutiveRejectedBatches == 1U ||
      now - gLastDiagnosticAt >= kDiagnosticIntervalMs) {
    Serial.printf(
        "[BATTERY] ADC2 batch rejected (%s) // raw=%u node=%umV spread=%umV // keeping last=%s %.3fV %s%u%% // rejected=%lu\n",
        reason,
        static_cast<unsigned>(batch.rawMedian),
        static_cast<unsigned>(batch.nodeMv),
        static_cast<unsigned>(batch.spreadMv),
        gSnapshot.valid ? "VALID" : "NONE",
        static_cast<double>(gSnapshot.batteryMv) / 1000.0,
        gSnapshot.percentValid ? "" : "--/",
        static_cast<unsigned>(gSnapshot.percent),
        static_cast<unsigned long>(gTotalRejectedBatches));
    gLastDiagnosticAt = now;
  }
}

void applyAcceptedMeasurement(uint32_t now, const AdcBatch& batch,
                              uint16_t measuredBatteryMv,
                              bool bootBaseline) {
  if (gConsecutiveRejectedBatches > 0U) {
    Serial.printf(
        "[BATTERY] ADC2 recovered after %u rejected batch(es) // node=%umV\n",
        static_cast<unsigned>(gConsecutiveRejectedBatches),
        static_cast<unsigned>(batch.nodeMv));
  }
  gConsecutiveRejectedBatches = 0;
  clearPendingStep();

  if (!gSnapshot.valid || bootBaseline || gFilteredBatteryMv <= 0.0f) {
    gFilteredBatteryMv = static_cast<float>(measuredBatteryMv);
  } else {
    constexpr float kFilterOldWeight = 0.82f;
    constexpr float kFilterNewWeight = 0.18f;
    gFilteredBatteryMv = gFilteredBatteryMv * kFilterOldWeight +
        static_cast<float>(measuredBatteryMv) * kFilterNewWeight;
  }

  int roundedBatteryMv = static_cast<int>(std::lround(gFilteredBatteryMv));
  roundedBatteryMv = std::max<int>(0, std::min<int>(65535, roundedBatteryMv));
  const uint16_t batteryMv = static_cast<uint16_t>(roundedBatteryMv);

  int16_t trendMvPerMinute = gSnapshot.trendMvPerMinute;
  if (!gSnapshot.valid || gTrendReferenceAt == 0U) {
    gTrendReferenceAt = now;
    gTrendReferenceMv = batteryMv;
    trendMvPerMinute = 0;
  } else if (now - gTrendReferenceAt >= kTrendWindowMs) {
    const int32_t deltaMv = static_cast<int32_t>(batteryMv) -
        static_cast<int32_t>(gTrendReferenceMv);
    const uint32_t elapsed = std::max<uint32_t>(1U, now - gTrendReferenceAt);
    const int32_t perMinute =
        deltaMv * 60000L / static_cast<int32_t>(elapsed);
    trendMvPerMinute = static_cast<int16_t>(std::max<int32_t>(
        -32768, std::min<int32_t>(32767, perMinute)));
    gTrendReferenceAt = now;
    gTrendReferenceMv = batteryMv;
  }

  gSnapshot.valid = true;
  gSnapshot.batteryMv = batteryMv;
  gSnapshot.adcPinMv = batch.nodeMv;
  gSnapshot.adcRaw = batch.rawMedian;
  gSnapshot.trendMvPerMinute = trendMvPerMinute;
  gSnapshot.sampledAtMs = now;

  if (!gExternalPowerStable && gRelaxingAfterCharge) {
    gPostUnplugSampleAccepted = true;
  }

  const SocState soc = resolveSoc(now, batteryMv);
  gSnapshot.percent = soc.percent;
  gSnapshot.percentValid = soc.valid;
  gSnapshot.percentHeld = soc.held;
  gSnapshot.externalPower = gExternalPowerStable;
  gSnapshot.fullEstimate = gExternalPowerStable && soc.valid &&
      soc.percent >= 100U;
  gSnapshot.chargingEstimate = gExternalPowerStable &&
      !gSnapshot.fullEstimate;
  gSnapshot.estimatedRemainingMah = soc.valid
      ? static_cast<uint16_t>(
            (static_cast<uint32_t>(BATTERY_CAPACITY_MAH) * soc.percent + 50U) /
            100U)
      : 0U;
  ++gSnapshot.stateVersion;

  if (!gExternalPowerStable && !soc.held && soc.valid) {
    persistSoc(now, soc.percent, batteryMv, bootBaseline,
               kPersistPercentDelta);
  }
}

bool validateAndApplyBatch(uint32_t now, const AdcBatch& batch,
                           bool bootBaseline) {
  if (!batch.valid) {
    recordRejectedBatch(now, "UNSTABLE_OR_OUT_OF_RANGE_BATCH", batch);
    return false;
  }

  const int measuredBatteryMv = static_cast<int>(std::lround(
      batteryMillivoltsFromDivider(batch.nodeMv)));
  if (measuredBatteryMv < static_cast<int>(kPlausibleMinimumMv) ||
      measuredBatteryMv > static_cast<int>(kPlausibleMaximumMv)) {
    recordRejectedBatch(now, "IMPLAUSIBLE_CELL_VOLTAGE", batch);
    return false;
  }

  if (gSnapshot.valid && !bootBaseline) {
    const int delta = std::abs(
        measuredBatteryMv - static_cast<int>(gSnapshot.batteryMv));
    if (delta > static_cast<int>(kImmediateAcceptedStepMv)) {
      const uint16_t measured = static_cast<uint16_t>(measuredBatteryMv);
      const bool candidateMatches = gPendingStepVotes > 0U &&
          gPendingStepExternalPower == gExternalPowerStable &&
          std::abs(static_cast<int>(measured) -
                   static_cast<int>(gPendingStepMv)) <=
              static_cast<int>(kPendingStepAgreementMv);

      if (candidateMatches) {
        gPendingStepMv = static_cast<uint16_t>(
            (static_cast<uint32_t>(gPendingStepMv) + measured + 1U) / 2U);
        ++gPendingStepVotes;
      } else {
        gPendingStepMv = measured;
        gPendingStepVotes = 1U;
        gPendingStepExternalPower = gExternalPowerStable;
      }

      if (gPendingStepVotes < kRequiredPendingStepVotes) {
        recordRejectedBatch(now, "LARGE_STEP_PENDING_CONFIRMATION", batch);
        return false;
      }

      // The voltage step is real, but the state-of-charge estimator remains
      // charge-session based. Only the live voltage display follows this step.
      gFilteredBatteryMv = static_cast<float>(gPendingStepMv);
    }
  }

  applyAcceptedMeasurement(now, batch,
                           static_cast<uint16_t>(measuredBatteryMv),
                           bootBaseline);
  return true;
}

bool acquireBootBaseline() {
  uint16_t lastNodeMv = 0;
  uint8_t agreementVotes = 0;
  AdcBatch agreedBatch{};

  for (uint8_t round = 0; round < kBootMaximumRounds; ++round) {
    const AdcBatch batch = readBatteryBatch();
    if (!batch.valid) {
      agreementVotes = 0;
      delay(kBootRoundPauseMs);
      continue;
    }

    const int batteryMv = static_cast<int>(std::lround(
        batteryMillivoltsFromDivider(batch.nodeMv)));
    if (batteryMv < static_cast<int>(kPlausibleMinimumMv) ||
        batteryMv > static_cast<int>(kPlausibleMaximumMv)) {
      agreementVotes = 0;
      delay(kBootRoundPauseMs);
      continue;
    }

    if (agreementVotes > 0U &&
        std::abs(static_cast<int>(batch.nodeMv) -
                 static_cast<int>(lastNodeMv)) <=
            static_cast<int>(kBootAgreementMv)) {
      ++agreementVotes;
    } else {
      agreementVotes = 1U;
    }

    lastNodeMv = batch.nodeMv;
    agreedBatch = batch;
    if (agreementVotes >= kBootRequiredAgreementRounds) {
      return validateAndApplyBatch(millis(), agreedBatch, true);
    }
    delay(kBootRoundPauseMs);
  }

  recordRejectedBatch(millis(), "BOOT_BASELINE_NOT_STABLE", agreedBatch);
  return false;
}

void sampleRuntime() {
  const uint32_t now = millis();

  // GPIO19 is ADC2_CH8. Espressif documents that ADC2 can be unavailable while
  // Wi-Fi is active. Never stop, restart, or reconfigure Wi-Fi here; simply
  // hold the last trustworthy reading and resume after the radio releases ADC2.
  if (wifiRadioActive()) {
    gAdcHeldForWifi = true;
    updateSnapshotSocOnly(now);
    return;
  }

  if (gAdcHeldForWifi) {
    gAdcHeldForWifi = false;
    configureBatteryAdc2();
    Serial.println("[BATTERY] Wi-Fi released ADC2; live voltage sampling resumed");
  } else if (gConsecutiveRejectedBatches > 0U &&
             (gConsecutiveRejectedBatches % 3U) == 0U) {
    configureBatteryAdc2();
  }

  (void)validateAndApplyBatch(now, readBatteryBatch(), false);
}

void logPeriodicStatus(uint32_t now) {
  if (now - gLastDiagnosticAt < kDiagnosticIntervalMs) return;
  gLastDiagnosticAt = now;

  const uint32_t ageMs = gSnapshot.sampledAtMs == 0U
      ? 0U : now - gSnapshot.sampledAtMs;
  const char* adcState = gAdcHeldForWifi
      ? "HELD-WIFI"
      : (gConsecutiveRejectedBatches > 0U ? "RETRY" : "OK");
  const char* socState = !gSnapshot.percentValid
      ? "UNKNOWN"
      : (gSnapshot.percentHeld ? "HELD-CHARGE" : "LIVE-RESTING");

  Serial.printf(
      "[BATTERY] live // ADC2 GPIO%u raw=%u node=%umV // %.3fV // %s%u%% // charger=%s // SOC=%s // ADC2=%s // lastGoodAge=%lums // rejected=%lu\n",
      static_cast<unsigned>(BATTERY_ADC_PIN),
      static_cast<unsigned>(gSnapshot.adcRaw),
      static_cast<unsigned>(gSnapshot.adcPinMv),
      static_cast<double>(gSnapshot.batteryMv) / 1000.0,
      gSnapshot.percentValid ? "" : "--/",
      static_cast<unsigned>(gSnapshot.percent),
      gSnapshot.externalPower ? "CONNECTED" : "OFF",
      socState,
      adcState,
      static_cast<unsigned long>(ageMs),
      static_cast<unsigned long>(gTotalRejectedBatches));
}

}  // namespace

void beginBatteryMonitor() {
  pinMode(CHARGER_DETECT_PIN, INPUT);
  gSnapshot = BatterySnapshot{};
  gFilteredBatteryMv = 0.0f;
  gChargerChangeVotes = 0;
  gExternalPowerStable = readChargerPresent();
  gAdcHeldForWifi = false;
  gConsecutiveRejectedBatches = 0;
  gTotalRejectedBatches = 0;
  gPersistedSocValid = false;
  gPersistedSocPercent = 0;
  gPersistedRestingMv = 0;
  gChargeSessionActive = false;
  gChargeSocValid = false;
  gChargeSocPercent = 0;
  gRelaxingAfterCharge = false;
  gPostUnplugSampleAccepted = false;
  gDischargeSocValid = false;
  gDischargeSocPercent = 0;
  gDischargeCandidatePercent = 0;
  gDischargeCandidateVotes = 0;
  gLastDischargeSocStepAt = 0;
  gDischargeSampleObserved = false;
  gLastDischargeObservedAt = 0;
  gFullConfirmAccumulatedMs = 0;
  gFullConfirmLastAccountedAt = 0;
  clearPendingStep();

  gLastSampleAt = millis();
  gLastChargerSampleAt = gLastSampleAt;
  gLastDiagnosticAt = gLastSampleAt;
  gTrendReferenceAt = 0;
  gTrendReferenceMv = 0;

  loadPersistedSoc();
  if (gExternalPowerStable) {
    startChargeSession(millis());
  }

  configureBatteryAdc2();
  delay(60);
  const bool acquired = acquireBootBaseline();

  gLastSampleAt = millis();
  gLastChargerSampleAt = gLastSampleAt;
  gLastDiagnosticAt = gLastSampleAt;

  Serial.printf(
      "[BATTERY] V9 GPIO19 MONOTONIC-SOC monitor ready // FIRST HARDWARE READ // GPIO%u/ADC2_CH8 raw=%u node=%umV // charger GPIO%u=%s // %.3fV // %s%u%% // backend=%s // SOC=%s // baseline=%s\n",
      static_cast<unsigned>(BATTERY_ADC_PIN),
      static_cast<unsigned>(gSnapshot.adcRaw),
      static_cast<unsigned>(gSnapshot.adcPinMv),
      static_cast<unsigned>(CHARGER_DETECT_PIN),
      gSnapshot.externalPower ? "CONNECTED" : "OFF",
      static_cast<double>(gSnapshot.batteryMv) / 1000.0,
      gSnapshot.percentValid ? "" : "--/",
      static_cast<unsigned>(gSnapshot.percent),
      adcBackendLabel(),
      gSnapshot.percentValid
          ? (gSnapshot.percentHeld ? "HELD-CHARGE" : "LIVE-RESTING")
          : "UNKNOWN-BOOT-UNPLUGGED-ONCE",
      acquired ? "STABLE" : "PENDING");
}

void serviceBatteryMonitor() {
  const uint32_t now = millis();

  if (now - gLastChargerSampleAt >= kChargerSampleIntervalMs) {
    gLastChargerSampleAt = now;
    const bool changed = updateChargerState(readChargerPresent(), now);
    updateSnapshotSocOnly(now);
    if (changed) ++gSnapshot.stateVersion;
  }

  if (now - gLastSampleAt >= kBatterySampleIntervalMs) {
    gLastSampleAt = now;
    sampleRuntime();
  }

  logPeriodicStatus(now);
}

BatterySnapshot batterySnapshot() {
  return gSnapshot;
}

}  // namespace skull
