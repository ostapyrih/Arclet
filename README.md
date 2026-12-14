# Arclet

[![CI](https://github.com/ostapyrih/Arclet/actions/workflows/ci.yml/badge.svg)](https://github.com/ostapyrih/Arclet/actions/workflows/ci.yml)
[![Licence: GPL-3.0 / MIT](https://img.shields.io/badge/licence-GPL--3.0%20%2F%20MIT-blue)](LICENSING.md)

**Small hardware. Endless worlds.**

Arclet is an open handheld game console built on the ESP32. Games are small signed
modules (`.arc`) that the system loads and runs, without reflashing or rebooting. The engine is colour-first and
also runs on 128×64 mono screens; Arduboy games are recompiled from source through
a compatibility layer. The same game runs on every board build and in a desktop simulator.

[Українською](README.uk.md)

> **Status:** early development. Phases 0–5 are done: loader, Arduboy layer, saves, engine, SDK,
> simulator, platform layers (HAL, capabilities, multi-chip `.arc`), launcher, Wi-Fi with signed
> A/B system updates, the store with an online API for games, and Bluetooth LE gamepads (Phase 6: an Xbox Wireless Controller works, a game pauses when the gamepad drops; ESP-NOW play is still to come). Nothing is stable yet: until 1.0 the game API and `.arc` format may change and games are rebuilt with the system.

## The five parts

| Part | Folder | What it is |
| --- | --- | --- |
| **Arclet OS** | [`os/`](os/) | the console firmware: drivers, game loader, saves, launcher, updates |
| **Arclet Engine** | [`engine/`](engine/) | the game engine and the API contract games are built against; runs inside the OS and the simulator |
| **Arclet SDK** | [`sdk/`](sdk/) | what game makers get: headers, build and asset tools, template, Arduboy compatibility, docs |
| **Arclet Studio** | [`studio/`](studio/) | run and profile games in an ESP32 emulator or on a USB console |
| **Arclet Store** | [Arclet-Store](https://github.com/ostapyrih/Arclet-Store) | the game catalogue: a separate repository that builds, signs and publishes games to GitHub Pages; consoles install them over Wi-Fi |

```
              engine/include/arclet/system_api.h   (the contract)
             /                                      \
   SDK: games are built against it       Engine: implements it
                                          /                \
                                   OS (console)      Studio (emulator / USB)
   Store: serves signed .arc modules built with the SDK
```

Also in the repository: [`games/`](games/) (first-party and ported games), [`apps/`](apps/) (system
apps installed from the catalog, such as the Store),
[`third_party/`](third_party/) (Arduboy2 library, unchanged upstream), `hardware/` (board design work),
`keys/` (your local signing key, never committed).

They live in one repository while the API is still changing (the Store already has its own);
once it reaches 1.0, Studio, SDK and Engine can move to repositories of their own.

## Quick start

```bash
./arclet new games/my-game "My Game"   # a new game from the template
./arclet run games/my-game             # emulated ESP32, live firmware profiler
./arclet run --profiles                # default: breadboard-mono; select with --profile
./arclet run games/my-game --profile h1 # emulated H1 rev 1
./arclet run games/my-game --port /dev/ttyUSB0  # USB developer console, same profiler
./arclet build games/my-game           # signed module: build/games/my-game.arc
./arclet flash                         # flash the OS over USB; install games separately
./arclet test                          # signatures + every game in the simulator
```

You need Python 3 and a C++ compiler; the console build needs [PlatformIO](https://platformio.org/)
on Python 3.10+ (ESP-IDF 6.1 through pioarduino's platform; the first build downloads the toolchain
and ESP-IDF, about 15 minutes). The emulator needs Espressif QEMU; see [Studio setup](studio/README.md).

```bash
pio run -e breadboard-mono            # build the firmware
pio run -e breadboard-mono -t upload  # flash
pio device monitor                    # serial log
```

Start with the SDK documentation: [English](sdk/docs/en/README.md) · [Українською](sdk/docs/uk/README.md).

## Hardware

| Board profile | Display | Audio | Status |
| --- | --- | --- | --- |
| `breadboard-mono` | 1.3" SH1106 OLED 128×64, I²C | none | the working prototype |
| `devkit-color` | ST7789 320×240, SPI | I²S amplifier | builds; not tried on hardware |
| `gamepad-color` | ILI9341 320×240, SPI, no buttons | piezo | builds; not tried on hardware |
| `heltec-v3` | Heltec WiFi LoRa 32 V3: SSD1306 128×64, PRG = HOME, no other buttons | none | gamepad-first; being tried |
| `h1-s3-r1` | Arclet H1: ST7789 320×240, 16 buttons, sticks | I²S amplifier | builds; the board is not made yet |
| `kodeck-v05` | Kodeck v0.5: ILI9341V 320×240, analog stick and six buttons | MAX98357A I²S | hardware test pending |

**Kodeck v0.5** uses the [official pin map](https://github.com/kodeckproject/kodeck-library/blob/main/src/KodeckConfig.h)
for the ESP32-S3 board and test bench (16 MB flash, octal PSRAM).
The stick also acts as a D-pad. Hold **L + R** for 1.5 seconds for HOME.
Arclet supports the shared SPI microSD slot and battery level; touch and USB power sensing are not used.

```bash
pio run -e kodeck-v05            # build
pio run -e kodeck-v05 -t upload  # flash over USB
```

If USB upload does not enter the bootloader automatically, hold **X (BOOT)** while resetting,
then release it. Back up the existing firmware and data before the first flash: Arclet uses its own partition layout.

Breadboard prototype: ESP32-WROOM DevKit, 6 buttons to GND (internal pull-ups).

| Signal | GPIO |
| --- | --- |
| OLED SDA / SCL | 21 / 22 (3V3 power) |
| LEFT / UP / DOWN / RIGHT | 4 / 16 / 17 / 18 |
| B / A | 19 / 23 |
| HOME | hold UP+DOWN+A+B for 1.5 s |

A new board is one file in [`os/boards/`](os/boards/): display, buttons and audio output. A new chip family is a port in [`os/port/`](os/port/); the kernel and launcher stay the same.
Drivers and games never hard-code pins.

## Licence

Free and open source. The system (`os/`, `engine/`, `studio/`) is **GPL-3.0-or-later**;
the SDK and the API contract (`sdk/`, `engine/include/`) are **MIT**, so games can use any
licence, closed source included. Details and the game exception: [LICENSING.md](LICENSING.md).
Third-party code keeps its own licence: Arduboy2 (BSD-3-Clause), ArduBreakout (LGPL-2.1).
