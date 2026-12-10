# Arclet OS

The console firmware. It boots the board, owns the hardware, loads and runs games, keeps
their saves and will update itself. Built with PlatformIO (pioarduino: Arduino core 4 on ESP-IDF 6.1)
together with [`engine/`](../engine/), see `platformio.ini` at the repository root.

| Folder | What |
| --- | --- |
| `firmware/` | entry point: start-up, the placeholder launcher screen, serial developer commands |
| `launcher/` | the launcher (Phase 3) |
| `profiles/` | board profiles: one file per board build (display, buttons, audio output) |
| `partitions/` | flash layout: two system slots (A/B updates), games, save storage |
| `core/hal/` | the profile structure every driver reads its pins from |
| `core/display/` | SH1106/SSD1306 OLED (sends only changed chunks), ST7789 colour LCD (DMA bands on core 0) |
| `core/input/` | 1 kHz button sampling, HOME combo (UP+DOWN+A+B for 1.5 s) |
| `core/audio/` | sound output chosen by the profile: none, piezo, internal DAC or I²S |
| `core/storage/` | per-game saves on LittleFS, atomic writes |
| `core/loader/` | `.arc` loader (code to IRAM, data to DRAM), Ed25519 signature check, game task, crash record |
| `core/network`, `bluetooth`, `updater`, `web` | Wi-Fi, gamepads, OTA updates, web UI (Phases 4–6) |
| `tests/` | host tests (signature verifier against the Python signer) |
| `hwtest/` | standalone sketch to check a freshly wired board |

How a game runs: the loader checks the module's signature and metadata, copies its code into
IRAM and its data into DRAM, applies relocations and starts `game_main` in its own FreeRTOS task
on core 1. HOME asks the game to exit; after 0.5 s the system stops it. A crash is remembered in RTC
memory, so after the reboot that game is named and not started again on its own.

Developer serial commands (115200 baud): in the menu `0`–`9` select, `a` start, `l` list saves,
`v` verify signatures, `t` time the test melody; in a game `U D L R A B` press a button, `q` = HOME.

Adding a board: copy a file in `profiles/`, guard it with its own `ARCLET_PROFILE_*` define and add
an `[env:...]` to `platformio.ini`.
