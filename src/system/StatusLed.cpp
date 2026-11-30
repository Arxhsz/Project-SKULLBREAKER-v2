#include "StatusLed.h"

#include <Adafruit_NeoPixel.h>
#include <algorithm>
#include <cmath>
#include <SD.h>
#include <cstring>
#include <cstdio>

#include "BoardConfig.h"

namespace skull {
namespace {

Adafruit_NeoPixel gPixel(1, RGB_DEFAULT_PIN, NEO_GRB + NEO_KHZ800);
StatusLedSettings gSettings{};
StatusLedContext gContext = StatusLedContext::Idle;
StatusLedProfile gProfile = StatusLedProfile::Default;
StatusLedEvent gEvent = StatusLedEvent::NewAccessPoint;
int8_t gActivePin = -1;
bool gReady = false;
uint16_t gPacketsPerSecond = 0;
uint8_t gChannel = 1;
int8_t gRssi = -127;
uint32_t gLastServiceAt = 0;
uint32_t gEffectStartedAt = 0;
uint32_t gEventUntil = 0;
uint32_t gEventStartedAt = 0;
uint32_t gStartupUntil = 0;
uint32_t gLastColor = 0xFFFFFFFFU;
uint32_t gTransitionFromColor = 0;
uint32_t gTransitionStartedAt = 0;
constexpr uint16_t kContextFadeMs = 280;
uint32_t gLastEventAt = 0;
uint32_t gAppActivityCounter = 0;
uint32_t gAppActivityChangedAt = 0;
uint8_t gAppProgressPercent = 255;
struct CustomLedStep { uint8_t red; uint8_t green; uint8_t blue; uint16_t durationMs; };
CustomLedStep gCustomSteps[16]{};
uint8_t gCustomStepCount = 0;
uint32_t gCustomCycleMs = 0;

uint32_t rgb(uint8_t red, uint8_t green, uint8_t blue, uint8_t intensity = 255);
uint32_t blendColor(uint32_t from, uint32_t to, uint8_t amount);
uint32_t applicationProfileColor(uint32_t elapsed);

void loadCustomAnimation() {
  gCustomStepCount = 0;
  gCustomCycleMs = 0;
  File file = SD.open("/system/led/custom.led", FILE_READ);
  if (!file) return;
  while (file.available() && gCustomStepCount < 16U) {
    String line = file.readStringUntil('\n');
    line.trim();
    if (line.length() == 0 || line.startsWith("#")) continue;
    unsigned red = 0, green = 0, blue = 0, duration = 0;
    if (std::sscanf(line.c_str(), "%u,%u,%u,%u", &red, &green, &blue, &duration) == 4) {
      CustomLedStep& step = gCustomSteps[gCustomStepCount++];
      step.red = static_cast<uint8_t>(std::min<unsigned>(red, 255U));
      step.green = static_cast<uint8_t>(std::min<unsigned>(green, 255U));
      step.blue = static_cast<uint8_t>(std::min<unsigned>(blue, 255U));
      step.durationMs = static_cast<uint16_t>(std::max<unsigned>(40U, std::min<unsigned>(duration, 5000U)));
      gCustomCycleMs += step.durationMs;
    }
  }
  file.close();
  Serial.printf("[LED] Imported %u custom animation step%s\n",
                static_cast<unsigned>(gCustomStepCount), gCustomStepCount == 1 ? "" : "s");
}

uint32_t customAnimationColor(uint32_t elapsed) {
  if (gCustomStepCount == 0 || gCustomCycleMs == 0) return 0;
  uint32_t phase = elapsed % gCustomCycleMs;
  for (uint8_t index = 0; index < gCustomStepCount; ++index) {
    if (phase < gCustomSteps[index].durationMs) {
      const CustomLedStep& step = gCustomSteps[index];
      return rgb(step.red, step.green, step.blue, 200);
    }
    phase -= gCustomSteps[index].durationMs;
  }
  return 0;
}

uint8_t selectedPin() {
  return gSettings.enabled ? RGB_DEFAULT_PIN : 255;
}

uint8_t scaleChannel(uint8_t value, uint8_t brightness) {
  return static_cast<uint8_t>((static_cast<uint16_t>(value) * brightness + 127U) / 255U);
}

uint32_t rgb(uint8_t red, uint8_t green, uint8_t blue, uint8_t intensity) {
  const uint8_t maximum = static_cast<uint8_t>((static_cast<uint16_t>(gSettings.brightnessPercent) * 255U) / 100U);
  const uint8_t brightness = scaleChannel(maximum, intensity);
  return gPixel.Color(scaleChannel(red, brightness), scaleChannel(green, brightness),
                      scaleChannel(blue, brightness));
}

void writeColor(uint32_t color) {
  if (!gReady || gActivePin < 0) return;
  if (gLastColor == 0xFFFFFFFFU) gLastColor = 0;
  if (color == gLastColor) return;

  // Apply one final hardware-level crossfade to every color change. This also
  // smooths animated stage changes and imported LED frames that would
  // otherwise jump even when their surrounding context transition is smooth.
  const auto closeChannel = [](uint8_t first, uint8_t second) {
    return std::abs(static_cast<int>(first) - static_cast<int>(second)) <= 2;
  };
  const uint8_t lr = static_cast<uint8_t>((gLastColor >> 16U) & 0xFFU);
  const uint8_t lg = static_cast<uint8_t>((gLastColor >> 8U) & 0xFFU);
  const uint8_t lb = static_cast<uint8_t>(gLastColor & 0xFFU);
  const uint8_t tr = static_cast<uint8_t>((color >> 16U) & 0xFFU);
  const uint8_t tg = static_cast<uint8_t>((color >> 8U) & 0xFFU);
  const uint8_t tb = static_cast<uint8_t>(color & 0xFFU);
  const uint32_t displayed = closeChannel(lr, tr) && closeChannel(lg, tg) &&
          closeChannel(lb, tb)
      ? color
      : blendColor(gLastColor, color, 92);
  gPixel.setPixelColor(0, displayed);
  gPixel.show();
  gLastColor = displayed;
}

void detachPixel() {
  if (gReady && gActivePin >= 0) {
    gPixel.setPixelColor(0, 0);
    gPixel.show();
    pinMode(static_cast<uint8_t>(gActivePin), INPUT);
  }
  gReady = false;
  gActivePin = -1;
  gLastColor = 0xFFFFFFFFU;
}

void attachSelectedPixel() {
  const uint8_t pin = selectedPin();
  if (pin == 255) { detachPixel(); return; }
  if (gReady && gActivePin == static_cast<int8_t>(pin)) return;
  detachPixel();
  gPixel.setPin(pin);
  gPixel.begin();
  gPixel.clear();
  gPixel.show();
  gActivePin = static_cast<int8_t>(pin);
  gReady = true;
  gLastColor = 0;
  Serial.printf("[LED] WS2812 ready on GPIO%u at %u%% brightness\n",
                static_cast<unsigned>(pin), static_cast<unsigned>(gSettings.brightnessPercent));
}

uint8_t triangleWave(uint32_t elapsed, uint16_t periodMs, uint8_t low, uint8_t high) {
  const uint16_t phase = static_cast<uint16_t>(elapsed % periodMs);
  const uint16_t half = periodMs / 2U;
  const uint16_t ramp = phase <= half ? phase : periodMs - phase;
  return static_cast<uint8_t>(low + (static_cast<uint32_t>(high - low) * ramp) / half);
}

uint8_t sawWave(uint32_t elapsed, uint16_t periodMs,
                uint8_t low, uint8_t high, bool reverse = false) {
  const uint16_t phase = static_cast<uint16_t>(elapsed % periodMs);
  const uint16_t ramp = reverse ? static_cast<uint16_t>(periodMs - 1U - phase) : phase;
  return static_cast<uint8_t>(
      low + (static_cast<uint32_t>(high - low) * ramp) /
                std::max<uint16_t>(1U, periodMs - 1U));
}

uint8_t burstWave(uint32_t elapsed, uint16_t periodMs, uint8_t pulses,
                  uint8_t low, uint8_t high) {
  const uint16_t slot = std::max<uint16_t>(80U, periodMs / std::max<uint8_t>(1U, pulses));
  const uint16_t local = static_cast<uint16_t>(elapsed % slot);
  const uint16_t attack = std::max<uint16_t>(20U, slot / 5U);
  const uint16_t release = std::max<uint16_t>(30U, slot / 3U);
  if (local < attack) {
    return static_cast<uint8_t>(
        low + (static_cast<uint32_t>(high - low) * local) / attack);
  }
  if (local < attack + release) {
    return static_cast<uint8_t>(
        high - (static_cast<uint32_t>(high - low) * (local - attack)) / release);
  }
  return low;
}

uint8_t heartbeatWave(uint32_t elapsed, uint16_t periodMs,
                      uint8_t low, uint8_t high) {
  const uint16_t phase = static_cast<uint16_t>(elapsed % periodMs);
  const auto pulse = [&](uint16_t start, uint16_t width) -> uint8_t {
    if (phase < start || phase >= start + width) return low;
    const uint16_t local = static_cast<uint16_t>(phase - start);
    const uint16_t half = std::max<uint16_t>(1U, width / 2U);
    const uint16_t ramp = local <= half ? local : width - local;
    return static_cast<uint8_t>(
        low + (static_cast<uint32_t>(high - low) * ramp) / half);
  };
  return std::max<uint8_t>(pulse(0U, 180U), pulse(260U, 125U));
}

bool isIndividualAppProfile(StatusLedProfile profile) {
  return profile >= StatusLedProfile::WifiProbeSniffer &&
         profile <= StatusLedProfile::SubGhzFileTransmit;
}

uint8_t individualAppSeed(StatusLedProfile profile) {
  const uint8_t index = static_cast<uint8_t>(profile) -
      static_cast<uint8_t>(StatusLedProfile::WifiProbeSniffer);
  return static_cast<uint8_t>(index * 47U + 11U);
}

uint32_t hueColor(uint8_t hue, uint8_t intensity) {
  const uint16_t phase = static_cast<uint16_t>(hue) * 3U;
  if (phase < 256U) {
    return rgb(static_cast<uint8_t>(255U - phase),
               static_cast<uint8_t>(phase), 0U, intensity);
  }
  if (phase < 512U) {
    const uint16_t local = phase - 256U;
    return rgb(0U, static_cast<uint8_t>(255U - local),
               static_cast<uint8_t>(local), intensity);
  }
  const uint16_t local = phase - 512U;
  return rgb(static_cast<uint8_t>(local), 0U,
             static_cast<uint8_t>(255U - local), intensity);
}

uint32_t individualAppColor(StatusLedProfile profile, uint32_t elapsed) {
  const uint8_t seed = individualAppSeed(profile);
  uint8_t energy = 120U;
  switch (seed % 6U) {
    case 0U: energy = triangleWave(elapsed, 1380U + seed, 24U, 190U); break;
    case 1U: energy = burstWave(elapsed, 920U + seed, 2U, 18U, 220U); break;
    case 2U: energy = sawWave(elapsed, 1150U + seed, 22U, 205U); break;
    case 3U: energy = heartbeatWave(elapsed, 1550U + seed, 16U, 210U); break;
    case 4U: energy = burstWave(elapsed, 1280U + seed, 3U, 15U, 205U); break;
    default: energy = triangleWave(elapsed, 2050U + seed, 18U, 175U); break;
  }
  const uint32_t primary = hueColor(seed, energy);
  const uint32_t secondary = hueColor(
      static_cast<uint8_t>(seed + 63U),
      triangleWave(elapsed + seed * 7U, 1700U + seed, 20U, 175U));
  return blendColor(primary, secondary,
      triangleWave(elapsed + seed * 5U, 1900U + seed, 18U, 210U));
}

uint32_t profileIdleColor(uint32_t elapsed) {
  if (isIndividualAppProfile(gProfile)) {
    return hueColor(individualAppSeed(gProfile),
                    triangleWave(elapsed, 2600U, 12U, 58U));
  }
  return blendColor(0U, applicationProfileColor(elapsed), 48U);
}

uint32_t profileStoppedColor(uint32_t elapsed) {
  const uint8_t seed = isIndividualAppProfile(gProfile)
      ? individualAppSeed(gProfile)
      : static_cast<uint8_t>(static_cast<uint8_t>(gProfile) * 31U + 17U);
  return hueColor(static_cast<uint8_t>(seed + 128U),
                  heartbeatWave(elapsed, 2300U, 8U, 74U));
}

uint32_t profileErrorColor(uint32_t elapsed) {
  const uint8_t seed = isIndividualAppProfile(gProfile)
      ? individualAppSeed(gProfile)
      : static_cast<uint8_t>(static_cast<uint8_t>(gProfile) * 31U + 17U);
  return blendColor(rgb(255U, 0U, 0U,
                        burstWave(elapsed, 540U, 3U, 25U, 225U)),
                    hueColor(seed, 150U), 72U);
}

uint32_t eventColor(StatusLedEvent event) {
  // Discovery flashes inherit the owning radio's palette. This makes a new
  // WiFi hit, BLE advertisement and nRF24 energy event visually distinct even
  // though they share the same smooth event envelope.
  if (event == StatusLedEvent::NewAccessPoint ||
      event == StatusLedEvent::NewStation ||
      event == StatusLedEvent::TargetChanged ||
      event == StatusLedEvent::Action) {
    if (isIndividualAppProfile(gProfile)) {
      return blendColor(individualAppColor(gProfile, millis() - gEffectStartedAt),
                        rgb(245, 250, 255, 215), 86U);
    }
    switch (gProfile) {
      case StatusLedProfile::WifiPassive:
        return event == StatusLedEvent::TargetChanged
            ? rgb(60, 255, 145) : rgb(0, 235, 255);
      case StatusLedProfile::BluetoothPassive:
        return event == StatusLedEvent::TargetChanged
            ? rgb(255, 95, 220) : rgb(132, 105, 255);
      case StatusLedProfile::SubGhzPassive:
        return rgb(255, 70, 150);
      case StatusLedProfile::Ghz24Passive:
        return rgb(255, 205, 35);
      case StatusLedProfile::RubberDucky:
        return rgb(255, 70, 205);
      case StatusLedProfile::FindMy:
        return rgb(205, 255, 30);
      default:
        break;
    }
  }
  switch (event) {
    case StatusLedEvent::NewAccessPoint: return rgb(18, 255, 70);
    case StatusLedEvent::NewStation: return rgb(0, 220, 255);
    case StatusLedEvent::DeauthObserved: return rgb(255, 70, 0);
    case StatusLedEvent::EapolObserved: return rgb(220, 0, 255);
    case StatusLedEvent::TargetChanged: return rgb(80, 255, 170);
    case StatusLedEvent::Error:
      return profileErrorColor(millis() - gEffectStartedAt);
    case StatusLedEvent::IrSignal: return rgb(36, 255, 92);
    case StatusLedEvent::Success: return rgb(30, 255, 90);
    case StatusLedEvent::Pause: return rgb(255, 176, 20);
    case StatusLedEvent::Resume: return rgb(40, 220, 255);
    case StatusLedEvent::Action: return rgb(180, 80, 255);
  }
  return 0;
}

uint32_t blendColor(uint32_t from, uint32_t to, uint8_t amount) {
  const uint16_t inverse = static_cast<uint16_t>(255U - amount);
  const uint8_t fr = static_cast<uint8_t>((from >> 16U) & 0xFFU);
  const uint8_t fg = static_cast<uint8_t>((from >> 8U) & 0xFFU);
  const uint8_t fb = static_cast<uint8_t>(from & 0xFFU);
  const uint8_t tr = static_cast<uint8_t>((to >> 16U) & 0xFFU);
  const uint8_t tg = static_cast<uint8_t>((to >> 8U) & 0xFFU);
  const uint8_t tb = static_cast<uint8_t>(to & 0xFFU);
  const uint8_t red = static_cast<uint8_t>((fr * inverse + tr * amount + 127U) / 255U);
  const uint8_t green = static_cast<uint8_t>((fg * inverse + tg * amount + 127U) / 255U);
  const uint8_t blue = static_cast<uint8_t>((fb * inverse + tb * amount + 127U) / 255U);
  return gPixel.Color(red, green, blue);
}

uint32_t rainbowColor(uint32_t elapsed, uint8_t intensity) {
  const uint16_t phase = static_cast<uint16_t>((elapsed / 12U) % 768U);
  if (phase < 256U) return rgb(255U - phase, phase, 0, intensity);
  if (phase < 512U) {
    const uint16_t local = phase - 256U;
    return rgb(0, 255U - local, local, intensity);
  }
  const uint16_t local = phase - 512U;
  return rgb(local, 0, 255U - local, intensity);
}

uint32_t applicationProfileColor(uint32_t elapsed) {
  const uint8_t slowPulse = triangleWave(elapsed, 1500, 38, 145);
  const uint8_t mediumPulse = triangleWave(elapsed, 900, 42, 165);
  const uint8_t fastPulse = triangleWave(elapsed, 520, 35, 190);
  const uint8_t paletteSweep = triangleWave(elapsed, 1800, 0, 255);

  if (isIndividualAppProfile(gProfile)) {
    return individualAppColor(gProfile, elapsed);
  }

  switch (gProfile) {
    case StatusLedProfile::WifiPassive:
      return rgb(0, 150, 255, slowPulse);
    case StatusLedProfile::BluetoothPassive:
      return rgb(92, 92, 255, slowPulse);
    case StatusLedProfile::SubGhzPassive:
      // SDR scanline: deep violet floor, hot magenta peak, cyan sweep marker.
      return blendColor(
          rgb(120, 25, 255, triangleWave(elapsed, 1700, 22, 150)),
          rgb(0, 235, 220, burstWave(elapsed, 980, 1, 18, 220)),
          sawWave(elapsed, 1700, 0, 255));
    case StatusLedProfile::Ghz24Passive:
      return blendColor(rgb(0, 220, 180, mediumPulse),
                        rgb(255, 190, 20, mediumPulse), paletteSweep);
    case StatusLedProfile::WifiBeacon:
      // Smooth cyan-to-green rotating beacon with a bright frame burst.
      return blendColor(
          rgb(0, 190, 255, sawWave(elapsed, 1250, 35, 175)),
          rgb(55, 255, 115, burstWave(elapsed, 1250, 2, 30, 215)),
          triangleWave(elapsed, 1250, 20, 235));
    case StatusLedProfile::WifiRickRoll:
      return blendColor(rgb(255, 35, 175, burstWave(elapsed, 1160, 2, 20, 215)),
                        rgb(20, 235, 255, mediumPulse),
                        triangleWave(elapsed, 1160, 0, 255));
    case StatusLedProfile::WifiPortal:
      // Captive portal: warm double heartbeat, like a waiting login prompt.
      return blendColor(rgb(255, 85, 10, heartbeatWave(elapsed, 1900, 14, 205)),
                        rgb(255, 210, 45, slowPulse),
                        heartbeatWave(elapsed, 1900, 0, 180));
    case StatusLedProfile::WifiProbeFlood:
      // Three crisp cyan/white query ripples per cycle.
      return blendColor(rgb(0, 210, 255, burstWave(elapsed, 900, 3, 18, 220)),
                        rgb(235, 245, 255, fastPulse),
                        burstWave(elapsed + 70U, 900, 3, 0, 210));
    case StatusLedProfile::WifiDeauth:
      // Fast red discharge with a slower orange recovery tail.
      return blendColor(rgb(255, 15, 0, sawWave(elapsed, 470, 25, 225, true)),
                        rgb(255, 125, 0, triangleWave(elapsed, 940, 18, 150)),
                        sawWave(elapsed, 940, 0, 205));
    case StatusLedProfile::WifiApClone:
      // Two identities cross-fade rather than hard switching.
      return blendColor(rgb(25, 205, 255, mediumPulse),
                        rgb(185, 55, 255, mediumPulse),
                        triangleWave(elapsed, 1300, 0, 255));
    case StatusLedProfile::WifiBadMsg:
      // Deliberately irregular malformed-frame glitch.
      return blendColor(
          rgb(255, 35, 145, burstWave(elapsed, 760, 4, 12, 215)),
          rgb(255, 195, 15, burstWave(elapsed + 113U, 1030, 3, 8, 190)),
          static_cast<uint8_t>((elapsed * 73U) & 0xFFU));
    case StatusLedProfile::WifiChannelSwitch:
      return rainbowColor(elapsed * 2U, mediumPulse);
    case StatusLedProfile::WifiQuiet:
      // Low stealth breathing with a narrow violet timing marker.
      return blendColor(rgb(55, 5, 95, triangleWave(elapsed, 2400, 8, 72)),
                        rgb(190, 35, 255, burstWave(elapsed, 2400, 1, 0, 115)),
                        120);
    case StatusLedProfile::WifiAssocSleep:
      // Orange energy gradually falls into a deep blue sleep state.
      return blendColor(rgb(255, 150, 20, slowPulse),
                        rgb(30, 35, 125, triangleWave(elapsed + 750U, 3000, 20, 120)),
                        sawWave(elapsed, 3000, 0, 255));
    case StatusLedProfile::WifiSae:
      // WPA3 commit bursts: three hot yellow/red impacts.
      return blendColor(rgb(255, 35, 10, burstWave(elapsed, 840, 3, 20, 225)),
                        rgb(255, 225, 30, fastPulse),
                        burstWave(elapsed + 55U, 840, 3, 0, 225));
    case StatusLedProfile::BluetoothSourApple:
      // Cool proximity bloom with a white device-card shimmer.
      return blendColor(rgb(70, 145, 255, triangleWave(elapsed, 1700, 25, 175)),
                        rgb(245, 245, 255, burstWave(elapsed, 1700, 2, 5, 200)),
                        triangleWave(elapsed, 1700, 15, 210));
    case StatusLedProfile::BluetoothSwiftPair:
      return blendColor(rgb(0, 115, 255, heartbeatWave(elapsed, 1450, 18, 200)),
                        rgb(145, 60, 255, mediumPulse),
                        triangleWave(elapsed, 1450, 25, 220));
    case StatusLedProfile::BluetoothSwiftPairMessage:
      return blendColor(rgb(45, 215, 255, burstWave(elapsed, 1750, 1, 15, 205)),
                        rgb(225, 70, 255, heartbeatWave(elapsed, 1750, 15, 190)),
                        sawWave(elapsed, 1750, 0, 255));
    case StatusLedProfile::BluetoothSamsung:
      return blendColor(rgb(30, 90, 255, mediumPulse),
                        rgb(0, 225, 245, mediumPulse),
                        triangleWave(elapsed, 1100, 0, 255));
    case StatusLedProfile::BluetoothBeacon:
      return blendColor(rgb(215, 45, 255, slowPulse),
                        rgb(60, 255, 195, mediumPulse),
                        triangleWave(elapsed, 2100, 0, 255));
    case StatusLedProfile::BluetoothSpamAll:
      return rainbowColor(elapsed * 3U, fastPulse);
    case StatusLedProfile::BluetoothSpoofer:
      return blendColor(rgb(255, 45, 190, burstWave(elapsed, 1650, 1, 18, 210)),
                        rgb(85, 60, 255, slowPulse),
                        sawWave(elapsed, 1650, 0, 255));
    case StatusLedProfile::Ghz24Jammer:
      // Rapid RF sweep: hot red ramp chased by a yellow peak.
      return blendColor(rgb(255, 25, 0, sawWave(elapsed, 430, 35, 225)),
                        rgb(255, 220, 25, burstWave(elapsed, 430, 1, 10, 230)),
                        sawWave(elapsed, 430, 10, 245));
    case StatusLedProfile::Ghz24ProtoKill:
      return blendColor(rgb(255, 0, 75, burstWave(elapsed, 620, 4, 8, 225)),
                        rgb(240, 240, 240, fastPulse),
                        burstWave(elapsed + 45U, 620, 4, 0, 235));
    case StatusLedProfile::IrReceive:
      return 0;  // IR receive timing must not be disturbed by WS2812 writes.
    case StatusLedProfile::IrSavedRemote:
      return blendColor(rgb(255, 55, 20, heartbeatWave(elapsed, 1850, 12, 185)),
                        rgb(255, 205, 45, slowPulse),
                        triangleWave(elapsed, 1850, 15, 185));
    case StatusLedProfile::IrSignalGenerator:
      return blendColor(rgb(255, 35, 15, fastPulse),
                        rgb(255, 180, 15, mediumPulse),
                        sawWave(elapsed, 700, 0, 255));
    case StatusLedProfile::IrNoiseGenerator:
      return blendColor(rgb(255, 0, 130, burstWave(elapsed, 530, 3, 12, 210)),
                        rgb(255, 85, 0, fastPulse),
                        static_cast<uint8_t>((elapsed * 47U) & 0xFFU));
    case StatusLedProfile::RubberDucky:
      if (gAppProgressPercent <= 100U) {
        return blendColor(rgb(230, 45, 190, mediumPulse),
                          rgb(40, 235, 255, mediumPulse),
                          static_cast<uint8_t>(
                              (static_cast<uint16_t>(gAppProgressPercent) * 255U) / 100U));
      }
      return rgb(230, 55, 190, mediumPulse);
    case StatusLedProfile::FindMy:
      return rgb(215, 255, 40, slowPulse);
    case StatusLedProfile::Gps:
      return rgb(30, 235, 105, slowPulse);
    case StatusLedProfile::Storage:
      return rgb(255, 112, 18, slowPulse);
    case StatusLedProfile::FileManager:
      return rgb(255, 170, 35, 58);
    case StatusLedProfile::Default:
    default:
      return rgb(255, 62, 20, mediumPulse);
  }
}

uint32_t baseColor(uint32_t now) {
  const uint32_t elapsed = now - gEffectStartedAt;
  if (gContext == StatusLedContext::Error) return profileErrorColor(elapsed);
  if (gContext == StatusLedContext::IrMonitor) {
    // Keep the WS2812 quiet while raw IR is being sampled. Arduino-IRremote
    // samples every 50 us and NeoPixel writes can mask receive interrupts.
    // A completed frame still gets the short green IrSignal event overlay.
    if (gProfile == StatusLedProfile::IrReceive) return 0;
    return applicationProfileColor(elapsed);
  }
  if (gContext == StatusLedContext::SignalMonitor) {
    int16_t strength = static_cast<int16_t>(gRssi) + 92;
    if (strength < 0) strength = 0;
    if (strength > 47) strength = 47;
    uint8_t red = 255;
    uint8_t green = 20;
    if (strength < 24) green = static_cast<uint8_t>(20 + strength * 9U);
    else {
      green = 236;
      red = static_cast<uint8_t>(255 - (strength - 24) * 10U);
    }
    return rgb(red, green, 20, 145);
  }
  if (gContext == StatusLedContext::ChannelAnalyzer && gSettings.sniffEffect == 3) {
    if (gChannel <= 4) return rgb(0, 75, 255, 125);
    if (gChannel <= 9) return rgb(0, 230, 175, 125);
    return rgb(145, 40, 255, 125);
  }
  if (gContext == StatusLedContext::SnifferStarting) {
    const uint32_t target = applicationProfileColor(elapsed);
    return blendColor(0, target, triangleWave(elapsed, 1600, 30, 190));
  }
  if (gContext == StatusLedContext::PassiveSniffing || gContext == StatusLedContext::ChannelAnalyzer) {
    if (gSettings.sniffEffect == 4) return customAnimationColor(elapsed);
    uint8_t intensity = 75;
    if (gSettings.sniffEffect == 1) intensity = triangleWave(elapsed, 1100, 45, 145);
    else if (gSettings.sniffEffect == 2) {
      const uint16_t activity = gPacketsPerSecond > 800 ? 800 : gPacketsPerSecond;
      intensity = static_cast<uint8_t>(45U + (activity * 130U) / 800U);
    }
    const uint32_t profileColor = applicationProfileColor(elapsed);
    return blendColor(0, profileColor, intensity);
  }
  if (gContext == StatusLedContext::WifiNavigation) return rgb(0, 100, 255, 55);
  if (gContext == StatusLedContext::BluetoothNavigation) return rgb(35, 105, 255, 62);
  if (gContext == StatusLedContext::Tools) return rgb(150, 65, 255, triangleWave(elapsed, 2200, 24, 78));
  if (gContext == StatusLedContext::FileManager ||
      gContext == StatusLedContext::Storage ||
      gContext == StatusLedContext::Gps ||
      gContext == StatusLedContext::FindMy ||
      gContext == StatusLedContext::RubberDucky ||
      gContext == StatusLedContext::AppActive) {
    const uint32_t base = applicationProfileColor(elapsed);
    const uint32_t activityAge = now - gAppActivityChangedAt;
    if (gAppActivityChangedAt != 0U && activityAge < 260U) {
      const uint8_t amount = static_cast<uint8_t>(
          ((260U - activityAge) * 185U) / 260U);
      const uint32_t energized = blendColor(
          applicationProfileColor(elapsed + 170U),
          rgb(245, 250, 255, 215), 82);
      return blendColor(base, energized, amount);
    }
    return base;
  }
  if (gContext == StatusLedContext::Paused) return profileStoppedColor(elapsed);
  if (gContext == StatusLedContext::Idle && gProfile != StatusLedProfile::Default) {
    return profileIdleColor(elapsed);
  }
  if (gSettings.idleEffect == 4) return customAnimationColor(elapsed);
  if (gSettings.idleEffect == 0) return 0;
  if (gSettings.idleEffect == 3) return rainbowColor(elapsed, 48);
  const uint8_t intensity = gSettings.idleEffect == 2
      ? triangleWave(elapsed, 2400, 12, 62) : 35;
  return rgb(235, 235, 235, intensity);
}

}  // namespace

void beginStatusLed() {
  gEffectStartedAt = millis();
  attachSelectedPixel();
}

void applyStatusLedSettings(const StatusLedSettings& settings) {
  gSettings = settings;
  // GPIO48 is the only status-LED output. Legacy GPIO38/OFF pin selections are
  // migrated to GPIO48; the separate enabled flag controls whether the LED is off.
  gSettings.pinMode = 0;
  if (gSettings.brightnessPercent > 100) gSettings.brightnessPercent = 30;
  if (gSettings.idleEffect > 4) gSettings.idleEffect = 1;
  if (gSettings.sniffEffect > 4) gSettings.sniffEffect = 2;
  if (gSettings.startupEffect > 5) gSettings.startupEffect = 1;
  if (gSettings.errorEffect > 4) gSettings.errorEffect = 1;
  loadCustomAnimation();
  attachSelectedPixel();
  gLastColor = 0xFFFFFFFFU;
}

StatusLedSettings statusLedSettings() { return gSettings; }

void serviceStatusLed() {
  if (!gReady) return;
  const uint32_t now = millis();
  if (now - gLastServiceAt < 40U) return;
  gLastServiceAt = now;

  const uint32_t idleColor = baseColor(now);
  uint32_t color = idleColor;
  if (gStartupUntil != 0 && static_cast<int32_t>(gStartupUntil - now) > 0) {
    const uint32_t elapsed = 1200U - (gStartupUntil - now);
    uint32_t startupColor = 0;
    if (gSettings.startupEffect == 1) {
      const uint8_t stage = static_cast<uint8_t>((elapsed / 170U) % 3U);
      startupColor = stage == 0 ? rgb(0, 100, 255, 180) :
                     (stage == 1 ? rgb(0, 230, 210, 180) : rgb(235, 235, 235, 180));
    } else if (gSettings.startupEffect == 3) {
      const uint8_t stage = static_cast<uint8_t>((elapsed / 120U) % 4U);
      startupColor = stage == 0 ? rgb(0, 60, 255, 210) :
                     (stage == 1 ? rgb(0, 190, 255, 210) :
                     (stage == 2 ? rgb(110, 70, 255, 210) : rgb(240, 240, 240, 210)));
    } else if (gSettings.startupEffect == 4) {
      const uint8_t fadeIntensity = static_cast<uint8_t>(std::min<uint32_t>(210U,
          24U + (elapsed * 186U) / 840U));
      startupColor = rgb(0, 145, 255, fadeIntensity);
    } else if (gSettings.startupEffect == 5) {
      startupColor = customAnimationColor(elapsed);
    } else {
      startupColor = rgb(0, 145, 255, triangleWave(elapsed, 700, 20, 210));
    }
    // Every boot effect now fades in from black instead of cutting on.
    if (elapsed < 240U) {
      startupColor = blendColor(0, startupColor,
          static_cast<uint8_t>((elapsed * 255U) / 240U));
    }
    // The last 360 ms cross-fades into the active idle context instead of
    // ending the boot effect on one frame and starting idle on the next.
    if (elapsed >= 840U) {
      const uint8_t blend = static_cast<uint8_t>(std::min<uint32_t>(255U,
          ((elapsed - 840U) * 255U) / 360U));
      color = blendColor(startupColor, idleColor, blend);
    } else {
      color = startupColor;
    }
  } else if (gEventUntil != 0 && static_cast<int32_t>(gEventUntil - now) > 0) {
    const uint32_t duration = gEventUntil - gEventStartedAt;
    const uint32_t elapsed = now - gEventStartedAt;
    const uint32_t remaining = gEventUntil - now;
    uint32_t eventTarget = (gEvent == StatusLedEvent::Error && gSettings.errorEffect == 4)
        ? customAnimationColor(now - gEffectStartedAt)
        : eventColor(gEvent);

    // Error pulses remain readable but use a smooth intensity envelope instead
    // of cutting directly between full color and black.
    uint8_t pulseAmount = 255;
    if (gEvent == StatusLedEvent::Error &&
        (gSettings.errorEffect == 2 || gSettings.errorEffect == 3)) {
      const uint16_t period = gSettings.errorEffect == 3 ? 120U : 190U;
      pulseAmount = triangleWave(elapsed, period, 18, 255);
    }
    eventTarget = blendColor(idleColor, eventTarget, pulseAmount);

    uint8_t overlayAmount = 255;
    constexpr uint16_t kEventFadeInMs = 100;
    constexpr uint16_t kEventFadeOutMs = 150;
    if (elapsed < kEventFadeInMs) {
      overlayAmount = static_cast<uint8_t>((elapsed * 255U) / kEventFadeInMs);
    } else if (remaining < kEventFadeOutMs) {
      overlayAmount = static_cast<uint8_t>((remaining * 255U) / kEventFadeOutMs);
    } else if (duration < kEventFadeInMs + kEventFadeOutMs) {
      overlayAmount = static_cast<uint8_t>(std::min<uint32_t>(255U,
          (std::min(elapsed, remaining) * 255U) / std::max<uint32_t>(1U, duration / 2U)));
    }
    color = blendColor(idleColor, eventTarget, overlayAmount);
  } else if (gTransitionStartedAt != 0 && now - gTransitionStartedAt < kContextFadeMs) {
    const uint8_t amount = static_cast<uint8_t>(
        ((now - gTransitionStartedAt) * 255U) / kContextFadeMs);
    color = blendColor(gTransitionFromColor, idleColor, amount);
  } else {
    gTransitionStartedAt = 0;
  }
  writeColor(color);
}

void setStatusLedContext(StatusLedContext context) {
  if (gContext == context) return;
  const uint32_t now = millis();
  gTransitionFromColor = gLastColor == 0xFFFFFFFFU ? 0U : gLastColor;
  gTransitionStartedAt = now;
  gContext = context;
  gEffectStartedAt = now;
}

void setStatusLedProfile(StatusLedProfile profile) {
  if (gProfile == profile) return;
  const uint32_t now = millis();
  gTransitionFromColor = gLastColor == 0xFFFFFFFFU ? 0U : gLastColor;
  gTransitionStartedAt = now;
  gProfile = profile;
  gEffectStartedAt = now;
  gAppActivityCounter = 0;
  gAppActivityChangedAt = 0;
  gAppProgressPercent = 255;
}

StatusLedProfile statusLedProfile() { return gProfile; }

void updateStatusLedWifiActivity(uint16_t packetsPerSecond, uint8_t channel, int8_t rssi) {
  gPacketsPerSecond = static_cast<uint16_t>((gPacketsPerSecond * 3U + packetsPerSecond) / 4U);
  gChannel = channel >= 1 && channel <= 13 ? channel : 1;
  if (rssi != -127) gRssi = static_cast<int8_t>((static_cast<int16_t>(gRssi == -127 ? rssi : gRssi) * 3 + rssi) / 4);
}

void updateStatusLedAppActivity(uint32_t activityCounter,
                                uint8_t progressPercent) {
  if (activityCounter != gAppActivityCounter) {
    gAppActivityCounter = activityCounter;
    gAppActivityChangedAt = millis();
  }
  gAppProgressPercent = progressPercent <= 100U ? progressPercent : 255U;
}

void triggerStatusLedEvent(StatusLedEvent event) {
  if (!gReady) return;
  // The dedicated error-effect setting owns error visibility. A user may turn
  // routine packet/event flashes off and still reasonably expect configured
  // hardware error indication to work.
  if (event != StatusLedEvent::Error && !gSettings.eventFlashes) return;
  const uint32_t now = millis();
  if (event != StatusLedEvent::Error && now - gLastEventAt < 180U) return;
  gLastEventAt = now;
  if (event == StatusLedEvent::Error && gSettings.errorEffect == 0) return;
  // A single bounded overlay represents an event; packet callbacks never call
  // this function and packet rate is represented by smooth brightness instead.
  gEvent = event;
  gEventStartedAt = now;
  const bool longError = event == StatusLedEvent::Error && gSettings.errorEffect >= 2;
  gEventUntil = now + (longError ? 720U : 220U);
}

void triggerStatusLedStartup() {
  if (!gReady || gSettings.startupEffect == 0) return;
  gStartupUntil = millis() + 1200U;
}

void testStatusLedEffect() {
  if (!gReady) return;
  gStartupUntil = millis() + 1200U;
}

void testStatusLedErrorEffect() {
  if (!gReady) return;
  gEvent = StatusLedEvent::Error;
  gEventStartedAt = millis();
  gEventUntil = gEventStartedAt + (gSettings.errorEffect >= 2 ? 720U : 500U);
}

}  // namespace skull
