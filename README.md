# Arclet

[![CI](https://github.com/ostapyrih/Arclet/actions/workflows/ci.yml/badge.svg)](https://github.com/ostapyrih/Arclet/actions/workflows/ci.yml)
[![Licence: GPL-3.0 / MIT](https://img.shields.io/badge/licence-GPL--3.0%20%2F%20MIT-blue)](LICENSING.md)

**Small hardware. Endless worlds.**

Arclet is an open handheld game console built on the ESP32. Games are small signed
modules (`.arc`) that the system loads and runs, without reflashing or rebooting. The engine is colour-first and
also runs on 128×64 mono screens; Arduboy games are recompiled from source through
a compatibility layer. The same game runs on every board build and in a desktop simulator.
An experimental Java ME runtime also runs a subset of old `.jar` phone games.

[Українською](README.uk.md) · [Website](https://arclet.ostapyrih.com/) · [Developer documentation](https://ostapyrih.github.io/Arclet-Docs/)

> **Status:** early development. Phases 0–5 are done: loader, Arduboy layer, saves, engine, SDK,
> simulator, platform layers (HAL, capabilities, multi-chip `.arc`), launcher, Wi-Fi with signed
> A/B system updates, the store with an online API for games, and Bluetooth LE gamepads (Phase 6: an Xbox Wireless Controller works, a game pauses when the gamepad drops; ESP-NOW play is still to come). The native game ABI is frozen at 0.1 and grows only by appending, so games built for it keep working ([policy](os/native-game-abi.md)). The SDK helpers and tools may still change before 1.0.

## Components

| Part | Location | What it is |
| --- | --- | --- |
| **Arclet OS** | [`os/`](os/) | the console firmware: drivers, game loader, saves, launcher, updates |
| **Arclet Engine** | [`engine/`](engine/) | the engine implementation of the SDK's game API; runs inside the OS and the simulator |
| **Arclet SDK** | [Arclet-SDK](https://github.com/ostapyrih/Arclet-SDK) | versioned game headers, runtime, asset tools and compiler driver |
| **Arclet CLI** | [Arclet-CLI](https://github.com/ostapyrih/Arclet-CLI) | SDK installation, project creation, builds and Network commands |
| **Arclet Studio** | [Arclet-Studio](https://github.com/ostapyrih/Arclet-Studio) | optional Studio Core for simulation, profiling, QEMU and USB |
| **Java ME** | [`apps/j2me/`](apps/j2me/DESIGN.md) | experimental runtime for a subset of CLDC 1.1 / MIDP 2.0; a system app installed from the catalog |
| **Arclet Store** | [Arclet-Store](https://github.com/ostapyrih/Arclet-Store) | the game catalogue: a separate repository that builds, signs and publishes games to GitHub Pages; consoles install them over Wi-Fi |
| **Arclet Network** | [Arclet-Network](https://github.com/ostapyrih/Arclet-Network) | the web Store and Developer Console, Arclet ID and console linking, and online services for games |
| **Arclet Docs** | [Arclet-Docs](https://github.com/ostapyrih/Arclet-Docs) | the [developer documentation site](https://ostapyrih.github.io/Arclet-Docs/): CLI, SDK, Studio Core and publishing |

```
              Arclet-SDK: engine/include/arclet/system_api.h   (the contract)
             /                                      \
   SDK: games are built against it       Engine: implements it
                                          /                \
                                   OS (console)      Studio (emulator / USB)
   Store: serves signed .arc modules built with the SDK
```

Also in the repository: [`games/`](games/) (first-party and ported games), [`apps/`](apps/) (system
apps installed from the catalog: the Store and the Java ME runtime),
[`third_party/`](third_party/) (firmware’s upstream dependencies), `hardware/` (board design work),
`keys/` (your local signing key, never committed).

## Developing a game

Follow the [quickstart](https://ostapyrih.github.io/Arclet-Docs/start/) or the [installation guide](https://ostapyrih.github.io/Arclet-Docs/cli-install/),
which also covers offline setup. With the CLI, SDK and Xtensa toolchain set up,
use any editor (including VS Code), without this repository or a GUI:

```sh
arclet new my-game "My Game"
cd my-game
arclet build                    # build/my-game.arc, SDK pinned in game.json
arclet sim . --frames 90        # optional Studio Core
```

## Maintaining Arclet OS

This checkout's `./arclet` is the OS driver, **not** the installed `arclet`.
Firmware builds, bundled packages and host tests use [pinned SDK and Studio releases](os/tools/README.md)
alongside the firmware-specific adapters. No credentials or private tools are needed;
a new checkout prepares the cache once, then builds can run offline.

```sh
./arclet bootstrap-toolchain
./arclet test
./arclet build apps/store       # build/games/store.arc
./arclet run --profiles
./arclet run build/toolchain/sdk/sdk/examples/engine-demo --profile h1
./arclet flash                  # writes the OS to the USB console
```

For game work, `./arclet dev <args>` invokes the installed CLI in the active
Python virtual environment. See the [migration guide](os/tools/README.md)
for automatic routing, signing and explicit Network sync.

You need Python 3 and a C++ compiler; the console build needs [PlatformIO](https://platformio.org/)
on Python 3.10+ (ESP-IDF 6.1 through pioarduino's platform; the first build downloads the toolchain
and ESP-IDF, about 15 minutes). The emulator needs Espressif QEMU; see [Studio setup](os/sim/README.md).

```bash
pio run -e breadboard-mono            # build the firmware
pio run -e breadboard-mono -t upload  # flash
pio device monitor                    # serial log
```

Game API and tool documentation: [English](https://ostapyrih.github.io/Arclet-Docs/) · [Українською](https://ostapyrih.github.io/Arclet-Docs/uk/).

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

Free and open source. The system (`os/`, `engine/`) is **GPL-3.0-or-later**;
the separate SDK and its API contract are **MIT**, so games can use any
licence, closed source included. Details and the game exception: [LICENSING.md](LICENSING.md).
Third-party code keeps its own licence: Arduboy2 (BSD-3-Clause), ArduBreakout (LGPL-2.1).
