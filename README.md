<p align="center">
  <img src="docs/skull-white.svg" width="240" alt="Skull Breaker V2 logo">
</p>

<h1 align="center">SKULL BREAKER V2</h1>

<p align="center"><strong>Portable multi-radio research &amp; diagnostics platform.</strong></p>
<p align="center">ESP32-S3 · Wi-Fi · Bluetooth LE · 2.4 GHz · Sub-GHz · GPS · Infrared</p>

<p align="center">
  <a href="https://github.com/Arxhsz/Project-SKULLBREAKER-v2/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/Arxhsz/Project-SKULLBREAKER-v2?style=for-the-badge&amp;label=firmware&amp;color=111111"></a>
  <img alt="ESP32-S3" src="https://img.shields.io/badge/MCU-ESP32--S3-333333?style=for-the-badge">
  <a href="https://platformio.org/"><img alt="PlatformIO" src="https://img.shields.io/badge/Build-PlatformIO-222222?style=for-the-badge"></a>
  <a href="https://github.com/Arxhsz/Project-SKULLBREAKER-v2/issues"><img alt="GitHub issues" src="https://img.shields.io/github/issues/Arxhsz/Project-SKULLBREAKER-v2?style=for-the-badge&amp;color=333333"></a>
</p>

<p align="center">
  <a href="https://arxhsz.github.io/Project-SKULLBREAKER-v2/"><strong>FIELD MANUAL</strong></a>
  &nbsp; / &nbsp;
  <a href="https://arxhsz.github.io/Project-SKULLBREAKER-v2/flash.html"><strong>WEB FLASHER</strong></a>
  &nbsp; / &nbsp;
  <a href="https://arxhsz.github.io/Project-SKULLBREAKER-v2/pinout.html"><strong>PINOUT</strong></a>
  &nbsp; / &nbsp;
  <a href="https://github.com/Arxhsz/Project-SKULLBREAKER-v2/releases"><strong>RELEASES</strong></a>
</p>

---

## Overview

Skull Breaker V2 is an independently developed handheld embedded-systems and radio research project. Built on the ESP32-S3 N16R8, it combines integrated wireless connectivity, four external radio modules, GPS, infrared, removable storage and a custom portrait interface in one portable device.

V2 is the successor to the [original ESP32 breadboard proof of concept](https://github.com/Arxhsz/Project-Skull-Breaker-v1). It introduces more memory, additional radios, new peripherals and a dedicated hardware configuration.

**Hardware revision:** V2  
**First public firmware release:** v1.0.0  
**Current firmware:** [Latest stable GitHub release](https://github.com/Arxhsz/Project-SKULLBREAKER-v2/releases/latest)  
**Development:** Ongoing

The [web flasher](https://arxhsz.github.io/Project-SKULLBREAKER-v2/flash.html) installs the firmware version bundled in its manifest from Chrome or Edge. `COM5` in the command below is only an example port. This board must be flashed in DIO mode. The filenames and command below use v1.0.3 as an example; for newer versions, use the matching application filename and accompanying binaries from the [latest release](https://github.com/Arxhsz/Project-SKULLBREAKER-v2/releases/latest).

| File | Flash address | What it is |
| --- | --- | --- |
| `bootloader.bin` | `0x0` | ESP32-S3 bootloader |
| `partitions.bin` | `0x8000` | 16 MB partition table |
| `skullbreaker-v1.0.3.bin` | `0x10000` | The firmware |

```text
esptool.py --chip esp32s3 --port COM5 --baud 460800 write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 skullbreaker-v1.0.3.bin
```

> **Authorized use only:** This project is intended for education, electronics research, defensive diagnostics and controlled testing on equipment you own or have explicit permission to test. Some firmware functions can affect nearby systems. Follow applicable radio regulations, privacy laws and testing restrictions. Do not use the device to disrupt communications or access third-party systems.

## Platform capabilities

| Module | Diagnostic and research capabilities |
| --- | --- |
| Wi-Fi | Network surveys, channel activity, frame statistics, security configuration observations and signal monitoring |
| Bluetooth LE | Advertisement surveys, manufacturer identification and device observations |
| 2.4 GHz | Dual-radio channel activity visualization and interference observations |
| Sub-GHz | Frequency surveys, RSSI visualization and signal inspection |
| GPS | Live position, satellite view, time synchronization and location logging |
| Infrared | Remote-control signal inspection and owner-device experimentation |
| Files | On-device microSD file browser |
| Settings | Display, themes, screensavers, audio, LED, battery and storage configuration |

The external nRF24 radios measure threshold-based activity rather than raw IQ samples. Skull Breaker is a multi-radio diagnostic platform, not a calibrated spectrum analyzer or a general-purpose SDR.

See the [field manual](https://arxhsz.github.io/Project-SKULLBREAKER-v2/) for the documented interface and module overview.

## Hardware

| Component | V2 configuration |
| --- | --- |
| Microcontroller | ESP32-S3 N16R8 |
| Flash / PSRAM | 16 MB / 8 MB |
| Display | ILI9341, 240 × 320, portrait |
| Integrated wireless | 2.4 GHz Wi-Fi and Bluetooth LE |
| External 2.4 GHz | 2 × nRF24 PA/LNA modules |
| Sub-GHz | 2 × CC1101 modules |
| GPS | UART GPS module |
| Infrared | 38 kHz transmitter and demodulated receiver |
| Storage | MicroSD + 1 MB internal LittleFS partition |
| Battery | 3,000 mAh pack with voltage and charger sensing |
| Controls | Five-way navigation pad and Boot button |
| Indicators | Backlight, buzzer and WS2812 status LED |

### Hardware reference

The display, microSD, nRF24 Radio A and both CC1101 modules share the primary SPI bus. nRF24 Radio B uses a separate SPI controller. The firmware manages shared peripheral ownership.

Use the [V2 pinout reference](https://arxhsz.github.io/Project-SKULLBREAKER-v2/pinout.html) and [BoardConfig.h](include/BoardConfig.h) for the existing board's wiring and electrical configuration. V2 firmware is specific to this hardware revision.

## Interface

The interface is designed for a compact 240 × 320 screen, with a monochrome aesthetic, a persistent status bar and direct physical navigation.

| Control | Action |
| --- | --- |
| Up / Down | Navigate menu items and scroll |
| Left / Right | Change applicable settings or views |
| Select | Open the selected item or confirm an action |
| Boot | Return to the previous screen |
| Hold Boot | Return to the home screen |
| Hold a direction | Accelerated navigation |

The home screen contains Wi-Fi, Bluetooth, Sub-GHz, 2.4 GHz, Tools, Files and Settings.

[Interface documentation](https://arxhsz.github.io/Project-SKULLBREAKER-v2/interface.html)

## Documentation

| Section | Reference |
| --- | --- |
| Getting started | [Field manual](https://arxhsz.github.io/Project-SKULLBREAKER-v2/) |
| Hardware | [Pinout](https://arxhsz.github.io/Project-SKULLBREAKER-v2/pinout.html) |
| Navigation | [Interface](https://arxhsz.github.io/Project-SKULLBREAKER-v2/interface.html) |
| Configuration | [System](https://arxhsz.github.io/Project-SKULLBREAKER-v2/system.html) |
| Firmware | [Releases](https://github.com/Arxhsz/Project-SKULLBREAKER-v2/releases) |

The public release and development source may differ while improvements are being tested. Refer to the release notes for version-specific information.

## Customize your device

[Custom imports guide](https://arxhsz.github.io/Project-SKULLBREAKER-v2/custom-imports.html) — supported tone files, ASCII screensaver frames, RGB LED animations and settings JSON, with downloadable examples.

## Source structure

```text
Project-SKULLBREAKER-v2/
├── include/                 Board configuration and shared interfaces
├── src/
│   ├── bluetooth/           Bluetooth subsystem
│   ├── radio/               External radios and resource management
│   ├── system/              Battery and status LED services
│   ├── ui/                  Interface, rendering and navigation
│   ├── wifi/                Wi-Fi subsystem
│   └── main.cpp             Application initialization and services
├── data/                    Default configuration and theme assets
├── sdcard/                  On-device assets and reference databases
├── docs/                    GitHub Pages documentation
├── IMG/                     Project branding
├── platformio.ini           PlatformIO configuration
└── skullbreaker_16MB.csv     Flash partition layout
```

### Development environment

- PlatformIO, environment `skullbreaker`
- Espressif32 6.12.0
- Arduino framework and C++17
- Pinned GFX, TinyGPSPlus, NeoPixel, NimBLE, IRremote and RF24 dependencies
- DIO flash mode and OPI PSRAM

The authoritative build settings are in [platformio.ini](platformio.ini). Do not assume firmware for another ESP32-S3 board is compatible with the V2 hardware.

## Project evolution

| Generation | Status | Description |
| --- | --- | --- |
| V1 | Previous generation | Original ESP32 proof of concept |
| V2 | Current hardware | ESP32-S3, four external radios, GPS, IR and custom UI |
| V3 | Planned | Next-generation hardware and interface; specifications are not final |

The focus for V2 development is stability, maintainability, interface consistency and reliable hardware operation. Planned improvements are not part of the current public firmware until released.

## Acknowledgments

Special thanks to the developers of these projects for inspiring SKULLBREAKER V2 and their contributions to the embedded radio research community:

- **[ESP32 Marauder](https://github.com/justcallmekoko/ESP32Marauder)** — [@justcallmekoko](https://github.com/justcallmekoko).
- **[ESP32-DIV](https://github.com/cifertech/ESP32-DIV)** — [@cifertech](https://github.com/cifertech).

These credits acknowledge inspiration, not endorsement or a claim of code provenance. Any reused source remains subject to its applicable license and attribution requirements.

See the [detailed firmware release history](https://arxhsz.github.io/Project-SKULLBREAKER-v2/releases.html).

## Issues and contributions

Have a bug report or a suggestion? Open an [issue](https://github.com/Arxhsz/Project-SKULLBREAKER-v2/issues).

For reproducible bug reports, include the firmware version, hardware revision, affected screen or subsystem, expected behavior, actual behavior and relevant sanitized logs. Do not submit private captures, credentials, device identifiers or keys.

Review the repository's licensing status before redistributing or incorporating its source into another project.

---

<p align="center"><strong>SKULL BREAKER V2</strong><br>
Designed and developed by <a href="https://github.com/Arxhsz">Arxhsz</a>.<br>
<sub>V1 was the proof of concept. V2 is the current platform. V3 is coming.</sub></p>
