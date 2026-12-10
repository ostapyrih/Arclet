# Arclet

**Small hardware. Endless worlds.**

Arclet is an open handheld game console on ESP32. Games are loadable modules
(`.arc`) that run on top of the system, not separate firmwares. The engine is
colour-first; Arduboy games are recompiled from source through a compatibility layer.

Українською: [docs/README.uk.md](docs/README.uk.md).

| Part | What |
| --- | --- |
| Arclet OS | firmware: launcher, runtime, drivers, updates |
| Arclet Engine | game engine (Engine API) |
| Arclet SDK | game development kit |
| Arclet Store | game catalog |
| Arclet Studio | simulator and dev tools |

## Build

Needs [PlatformIO](https://platformio.org/) running on Python 3.10+ (the pioarduino platform
requires it). The first build downloads ESP-IDF and the toolchain and takes ~15 minutes.

```bash
pio run -e breadboard-mono            # build
pio run -e breadboard-mono -t upload  # flash
pio device monitor                    # serial log
```

## Layout

| Path | Contents |
| --- | --- |
| `firmware/system/` | Arclet OS entry point |
| `core/` | drivers and services: display, input, loader, storage, network… |
| `hardware/profiles/` | board pinouts; drivers never hardcode pins |
| `core/engine/` | Engine API (graphics, text, sound mixer, input), shared with the simulator |
| `sdk/` | headers, linker script and tools for games |
| `simulator/` | desktop simulator (headless for CI, SDL2 window) |
| `docs/sdk/` | SDK documentation (English, Ukrainian) |
| `launcher/`, `games/`, `catalog/` | as named |
| `tests/hwtest/` | standalone hardware test sketch |

## Hardware: breadboard prototype

ESP32-WROOM DevKit, 1.3" SH1106 OLED, 6 buttons (to GND, internal pull-ups).

| Signal | GPIO |
| --- | --- |
| OLED SDA / SCL | 21 / 22 (3V3 power) |
| LEFT / UP / DOWN / RIGHT | 4 / 16 / 17 / 18 |
| B / A | 19 / 23 |
| HOME | hold UP+DOWN+A+B for 1.5 s |

The spec and progress checklist live in the project's technical specification.

## SDK

SDK documentation: [English](docs/sdk/en/README.md) (also in [Ukrainian](docs/sdk/uk/README.md)).
One command for everything: `./arclet new | sim | build | flash | test`.
