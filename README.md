<p align="center">
  <img src="IMG/logo.png" width="280" alt="Skull Breaker V2">
</p>

<h1 align="center">Skull Breaker V2</h1>

<p align="center">
  Handheld firmware for the ESP32-S3 N16R8. Wi-Fi, Bluetooth, 2.4 GHz, sub-GHz, GPS, and infrared.
</p>

<p align="center">
  <a href="https://github.com/Arxhsz/Project-SKULLBREAKER-v2/releases/latest"><img alt="Download the latest release" src="https://img.shields.io/github/v/release/Arxhsz/Project-SKULLBREAKER-v2?style=for-the-badge&label=download&color=111111"></a>
  <a href="https://github.com/Arxhsz/Project-Skull-Breaker-v1"><img alt="Version 1 repository" src="https://img.shields.io/badge/previous-v1-3a3a3a?style=for-the-badge"></a>
  <a href="https://platformio.org/"><img alt="Built with PlatformIO" src="https://img.shields.io/badge/build-PlatformIO-222222?style=for-the-badge"></a>
  <a href="https://github.com/Arxhsz/Project-SKULLBREAKER-v2/issues"><img alt="Open an issue" src="https://img.shields.io/badge/questions-issues-333333?style=for-the-badge"></a>
</p>

<p align="center">
  <a href="https://arxhsz.github.io/Project-SKULLBREAKER-v2/">Manual</a>
  &nbsp;&middot;&nbsp;
  <a href="https://arxhsz.github.io/Project-SKULLBREAKER-v2/flash.html">Web flasher</a>
  &nbsp;&middot;&nbsp;
  <a href="https://arxhsz.github.io/Project-SKULLBREAKER-v2/pinout.html">Pinout</a>
  &nbsp;&middot;&nbsp;
  <a href="#hardware">Hardware</a>
  &nbsp;&middot;&nbsp;
  <a href="https://github.com/Arxhsz/Project-Skull-Breaker-v1">Version 1</a>
</p>

Skull Breaker V2 is the board that followed the [version 1 proof of concept](https://github.com/Arxhsz/Project-Skull-Breaker-v1). Version 1 was a normal ESP32 on a breadboard. This one is an ESP32-S3 N16R8: 16 MB of flash, 8 MB of PSRAM, a second 2.4 GHz radio, a second sub-GHz radio, GPS, and infrared. The on-screen name is Skull Breaker V2. The current public firmware is v1.0.1. v1.0.0 remains available as the first release.

The [field manual](https://arxhsz.github.io/Project-SKULLBREAKER-v2/) walks through every module, the [pinout sheet](https://arxhsz.github.io/Project-SKULLBREAKER-v2/pinout.html) is the wiring card, and the [web flasher](https://arxhsz.github.io/Project-SKULLBREAKER-v2/flash.html) installs v1.0.1 from Chrome or Edge.

The interface is black and white, portrait, and built around a five-way pad. Hold a direction and the cursor speeds up. Boot steps backward. Hold Boot to jump home.

## Flash the release

The [v1.0.1 release](https://github.com/Arxhsz/Project-SKULLBREAKER-v2/releases/tag/v1.0.1) has the three files the chip actually needs:

| File | Flash address | What it is |
| --- | --- | --- |
| `bootloader.bin` | `0x0` | ESP32-S3 bootloader |
| `partitions.bin` | `0x8000` | 16 MB partition table |
| `skullbreaker-v1.0.1.bin` | `0x10000` | The firmware |

Use a data USB cable and the port your board shows up as. `COM5` below is only an example.

```text
esptool.py --chip esp32s3 --port COM5 --baud 460800 write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 skullbreaker-v1.0.1.bin
```

This board boots its flash in DIO. QIO loads the first piece of the bootloader and then the watchdog resets the chip. If `esptool.py` is not on your PATH, PlatformIO's copy works the same way:

```text
pio pkg exec -p tool-esptoolpy -- esptool.py --chip esp32s3 --port COM5 write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 skullbreaker-v1.0.1.bin
```

## Hardware

| Part | What this build uses |
| --- | --- |
| MCU | ESP32-S3 N16R8, 16 MB flash, 8 MB PSRAM |
| Display | ILI9341, 240 by 320, upright, colors left alone |
| 2.4 GHz | Two nRF24 radios with PA/LNA. Radio A shares the display SPI bus. Radio B has its own. |
| Sub-GHz | Two CC1101 radios on the display SPI bus, each with its own chip select |
| GPS | Serial GPS. The module TX goes to GPIO 16, and GPIO 20 talks back. |
| Infrared | Transmit on GPIO 2, receive on GPIO 39, 38 kHz carrier |
| Storage | MicroSD on the display SPI bus, plus a 1 MB filesystem in flash |
| Power | 3000 mAh pack. Voltage divider on GPIO 19. Charger sense on GPIO 38. |
| Input | Five-way pad, active low. Left and right are swapped on the installed board. |
| Light and sound | Backlight MOSFET on GPIO 18, buzzer on GPIO 21, status LED on GPIO 48 |

```text
TFT   DC 9    CS 10    MOSI 11    SCK 12    MISO 13    RST 14
SD    CS 8
Backlight 18, active low
Pad   UP 4    DOWN 5    LEFT 6    RIGHT 7    SELECT 15    BOOT 0
GPS   RX 16   TX 20
Buzzer 21
LED   48
Battery ADC 19
Charger detect 38
nRF24 A   CE 40   CSN 41
nRF24 B   SCK 45  MISO 3   MOSI 46   CE 42   CSN 47
CC1101 A  CS 1    GDO0 40
CC1101 B  CS 17   GDO0 42
IR TX 2   IR RX 39
```

Radio A, both CC1101 modules, the display, and the SD card share one SPI bus. Only one chip select is active at a time. Radio B stays on the second SPI controller so a 2.4 GHz scan does not have to fight the screen.

## What it does

The home row is Wi-Fi, Bluetooth, Sub-GHz, 2.4 GHz, Tools, Files, and Settings.

Wi-Fi and Bluetooth each open into a survey page and a transmit page. The surveys cover access points, stations, probes, channels, vendors, BLE advertisements, and Find My tags that happen to be nearby. The transmit pages are the same families version 1 already had: beacon and portal tools, deauthentication, Bluetooth popup spam, and a spoofer. Sub-GHz can watch a frequency, save a capture, replay a file you recorded, or hold a carrier. The 2.4 GHz side is a dual-radio spectrum view plus a jammer and Proto Kill.

Tools is where the extra hardware lives.

- GPS shows a live fix, a satellite view, and a wardrive log. The status-bar clock can follow GPS, and the timezone is a setting, not a footer note.
- Find My broadcasts an advertisement key you put on the SD card at `/tools/findmy/keys`. It is for a tag or item you own. The radio gives the key up when Wi-Fi or Bluetooth needs the chip, then comes back.
- Infrared learns, inspects, and replays remotes.
- Rubber Ducky runs payload files you saved, over USB HID or BLE HID.

Files is the SD browser. The first 64 marked files can be deleted together. Settings covers the display, sounds, the status LED, battery, storage, and the radio options. The display page has brightness, the screen saver, a dark or light theme, and a switch for the clock in the status bar.

Vendor names come from the IEEE OUI table and the Bluetooth company list baked into the firmware.

## Build from source

You need [PlatformIO](https://platformio.org/). From this folder:

```bash
pio run
pio run --target upload --upload-port COM5
pio device monitor --port COM5
```

`COM5` is a stand-in. Use the port the board enumerates as, and put that in `platformio.ini` if you do not want to pass it every time:

```ini
upload_port = COM5
monitor_port = COM5
```

The environment is `skullbreaker`. It pins espressif32 6.12.0, the GFX library, TinyGPSPlus, NeoPixel, NimBLE, IRremote, and RF24. The partition file is `skullbreaker_16MB.csv`. Flash mode stays DIO.

A normal build writes `.pio/build/skullbreaker/bootloader.bin`, `partitions.bin`, and `firmware.bin`. Those are the same three files as the release. `.pio/` is gitignored on purpose.

## Layout

```text
include/                 Board pins and shared headers
src/                     Firmware
data/                    Default theme and the authorized-use note
sdcard/system/           OUI tables and the custom sound, LED, and saver samples
sdcard/wifi/html/        Portal pages the firmware can load from the card
skullbreaker_16MB.csv    Partition table
platformio.ini           Build
IMG/logo.png             The skull from the about screen
```

Keys do not belong in git. Advertisement keys, `.keys` files, `auth.json`, and report databases are ignored. If a path or a login has to be written down, use a placeholder such as `COM5` or `C:/Users/build/`.

## A note on use

This is my hardware and firmware, published so the build can be flashed and read. Use it on networks, radios, and devices you own or have permission to test. Pointing it at someone else's network, tag, or remote is on you, not on this repo.

Version 1 lives at [Project-Skull-Breaker-v1](https://github.com/Arxhsz/Project-Skull-Breaker-v1). Issues and ideas for this board go in [Issues](https://github.com/Arxhsz/Project-SKULLBREAKER-v2/issues).

v2 is the current board. v3 is coming.

Made by [Arxhsz](https://github.com/Arxhsz).
