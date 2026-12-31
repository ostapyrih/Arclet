# Arclet OS

The console firmware. It boots the board, owns the hardware, shows the launcher, loads and runs
games, keeps their saves and will update itself. Built with PlatformIO on ESP-IDF 6.1 (pioarduino's platform,
no Arduino core) together with [`engine/`](../engine/): see `platformio.ini` and `CMakeLists.txt` at
the repository root. All firmware sources are one ESP-IDF component
([`port/esp32/firmware`](port/esp32/firmware/CMakeLists.txt)); settings are `sdkconfig.arclet`
(all boards) plus `sdkconfig.esp32` / `sdkconfig.esp32s3`.

## Layers (spec 3.5)

```
launcher/   kernel/            portable: no FreeRTOS, no ESP-IDF, no chip headers
       \     |
        hal/                   interfaces: time, memory, tasks, buses, storage, devices
       /     |      \
drivers/   port/<chip>/   boards/
```

| Folder | What |
| --- | --- |
| `kernel/` | start-up, launcher ↔ game cycle, Input Manager (1 kHz sampling, HOME), saves, settings, capabilities, game library |
| `kernel/loader/` | `.arc` loader: picks the code segment for this chip, code to executable RAM, data to DRAM, relocations; Ed25519 signatures and publisher certificates |
| `launcher/` | the system menu: Library, Continue, Settings, About, first-run language choice. Draws through `SystemApi` like a game, so it also runs in the simulator (`./arclet sim launcher`) |
| `hal/` | what the kernel may use: `hal.h` (time, memory, tasks, sync, crash record, audio), `bus.h` (GPIO, I²C, SPI panel), `storage.h` (file systems, key-value), `devices.h` (display and input devices) |
| `drivers/` | devices on HAL buses: `oled_i2c` (SH1106/SSD1306), `mipi_dcs` (ST7789/ILI9341/ST7735), `gpio_buttons`, `pca9555` (16 buttons on I²C), `analog_sticks` (ADC, self-calibrating) |
| `port/esp32/` | HAL for ESP32 and ESP32-S3 on ESP-IDF: entry point and serial console, tasks, executable RAM, LittleFS, NVS, Wi-Fi station, HTTPS, SNTP, OTA, I²C/SPI, ADC, LEDC/DAC/I²S sound, crash record |
| `boards/` | boards as data: display, buttons, HOME combo, audio output. One file per board |
| `partitions/` | flash layout: two system slots (A/B updates), [unified Flash and SD storage](STORAGE.md) |
| `selftest/` | the tiny probe module embedded for the update self-check; never listed in the library |
| `tests/` | host tests (signature verifier against the Python signer) |
| `hwtest/` | standalone Arduino sketch to check a freshly wired board (not part of the firmware) |

A new chip family is a new `port/<chip>/` (the kernel does not change). A new board is one file
in `boards/` with its own `ARCLET_BOARD_*` define plus an `[env:...]` in `platformio.ini`.

## How a game runs

The standard firmware ships without preinstalled games. The library lists games installed on
Flash or SD and any games explicitly embedded in a custom build. Each `.arc` carries a manifest
(buttons, axes and features it requires or can use, display
types, RAM) and one code segment per CPU architecture. The launcher greys out games this device
cannot play and says what is missing. The loader checks the signature (a trusted root key, or a
publisher key vouched for by one), takes the segment for this chip, copies code into executable RAM
and data into DRAM, applies relocations and starts `game_main` in its own task on the game core.
HOME asks the game to exit; after 0.5 s the system stops it. A crash is remembered across the
reboot, so the launcher names that game and does not start it on its own.

Buttons are a gamepad's: d-pad, A, B, X, Y, L1, R1, L2, R2, START, SELECT, L3, R3 (stick
presses), two analog sticks, and HOME for the system. Arclet H1 (`boards/h1_s3_r1.cpp`) has all of
them; the smallest console has the d-pad, A and B, with HOME as the combo UP+DOWN+A+B held 1.5 s.
Games say what they need; the launcher marks those this console cannot play.

The system is controlled like a gamepad: d-pad, A, B and HOME. A board without navigation buttons
asks for a Bluetooth gamepad unless the developer console is active.

### Private test builds

Private native tests require a linked owner, a fresh online Home sync and confirmation
on the device. They run once from temporary storage, never from the installed library.
The separate test permit is valid for **at most 28 days from upload**, not from the
invitation, download or first launch. Reusing an invitation or sending a build to
another group does not renew the signature.

Network returns `command.testPermit` and `command.serverTime` (UTC Unix seconds) over
authenticated HTTPS when the console advertises `tests=1&testlease=1`. The test package
request also advertises `testlease=1`. The permit is 180 bytes encoded as lowercase hex:
`AT28`, issued and exclusive expiry (two little-endian uint64 Unix timestamps),
SHA-512 of the complete package, zero-padded 32-byte project ID, then an Ed25519
signature over the first 116 bytes. The loader also checks the actual manifest ID.

A missing or invalid permit, unsynchronized clock or stale command prevents launch.
A monotonic timer anchored **before** the sync request bounds the session even if
the clock rolls back or Wi-Fi is off. The runner requests HOME slightly early to
allow normal teardown before expiry. This is not a hardware sandbox: it does not
restrict developer-mode sideloads, custom firmware or unrelated public Store games.

For rollout, provision a dedicated Network signer and pin only its 64 lowercase hex
public key in `os/test-signing.pub` before building firmware. **Never** add it to
`keys/*.pub` (global trust), or put a private seed on the device. Coordinate the
Network and firmware releases: old clients must not receive private claims or
downloads; unconfigured firmware skips test claims. Ordinary installs still work.
Run `python3 os/tests/run_loader.py` and `python3 os/tests/run_network.py` for the
signed boundary, package binding, disabled-key and protocol regression tests.

## Wi-Fi and system updates (spec 7.3, 8.1)

Settings → Wi-Fi searches for networks; the player picks one and types the password on the
on-screen keyboard (d-pad moves, A types, B deletes). The console remembers it and connects on its
own. A network service task on the system core keeps Wi-Fi, SNTP time and update checks going, and
turns the radio off while a game runs.

System updates come from GitHub Releases: `firmware.json` (version, changelog in EN/UK, one image
per board with size, SHA-512 and partition layout) plus `firmware.json.sig`, signed with the
project root key or with the CI's own "system" key, which the root vouched for
(`keys/publishers/system.cert` in front of the signature), so the root key stays offline. The console accepts only a newer version, for its own board and partition
layout, signed by a trusted key. The image is streamed into the other system slot and checked
against the hash. After the reboot the new system checks itself (display driver, storage, and an
embedded signed module from [`selftest/`](selftest/) that it loads and runs like a game) and confirms the slot; if it fails or crashes, the bootloader goes back to the old
one and the launcher says so.

A release: raise `os/version.txt`, push, then Actions → Release → Run workflow with the changes
in English and Ukrainian. It builds every board with `ARCLET_RELEASE=1` (no dev key; built-in
games and the self-test module signed with the store key), signs `firmware.json` and publishes `v<version>`. Secrets:
`ARCLET_SYSTEM_KEY`/`ARCLET_SYSTEM_CERT` and `ARCLET_STORE_KEY`/`ARCLET_STORE_CERT` (key file text,
certificate in base64). `./arclet release` does the same on your computer with `keys/project.key`.
In the serial console `?` checks for an update and `!` installs it. Dev builds also accept the dev
key; to test an update from your computer:

```
python3 os/tools/arcrelease.py --out dist --key keys/dev.key breadboard-mono
cd dist && python3 -m http.server 8000      # then on the console's serial: @http://<ip>:8000/firmware.json
```

## Store and the online API (spec 7.1, 7.4)

The store is the [Arclet-Store](https://github.com/ostapyrih/Arclet-Store) repository.
Its CI signs the packages and publishes the version 1 catalog to GitHub Pages:
`v1/index.json` (signed `schema: "arclet-store-v1"`) pins a revision, under which `pages/<number>.json` contains up to eight
listing summaries, `games/<id>.json` contains one full game record, and `system.json`
contains just system apps. Each document has a matching detached `.sig` from the
project key or its certified Store publisher. The firmware limits the index to 1 KiB,
pages to 8 KiB, and individual game/system files to 16 KiB before parsing.

Store needs Wi-Fi. Browsing holds only the current page and loads game details on demand;
closing Store or dropping Wi-Fi releases the page. No catalog data is saved to flash.
Installed games and saves still work offline. Installations, including those queued
from the web, resolve a current signed record by game ID; package bytes are streamed to a
temporary file, checked against size and SHA-512, then verified with the package
signature before moving to games/ or apps/. Store chooses the publication limit; firmware
enforces the target's seekable file range and available space, including staging overhead.
Native games above 15,999,999 bytes require SD; system/driver packages keep their
15,999,999-byte limit. Updates keep the existing location and saves.

Games that list `net` in `game.json` (requires or uses) and the hosts they talk to
(`"net": {"hosts": [...]}`) get the online API: network state, time, HTTPS GET to those hosts
only, and up to 256 KB of downloaded content of their own. The first start asks the player;
without a yes the game sees `ARC_NET_DENIED`. Such a game keeps the radio while it runs.

## System apps

The Store app is not in the firmware: it is a module in [`apps/store`](../apps/store) with
`"kind": "system"` in `game.json`, published in the catalog like a game. The launcher's Store
card offers to install it when missing or update it from signed system metadata when obsolete.
Store does not appear in the games list. Store 0.2 draws with `arc::ui` and needs OS 0.1.43:
the launcher's own widgets for apps (`ArcUi`) are gone, and its slot in `ArcSystemApi` is
always NULL, so Store 0.1.x stops at once on a newer OS and the Store card offers the update.

A system app gets `system_app()`: the System API ([`os/system/system_app.h`](system/system_app.h)),
a contract inside this repository that the public SDK does not contain. The kernel starts a
module as a system app only if it is signed by a root key itself, or by a key a root vouched
for under the name "system" or "store" (`loader::systemTrusted`); the catalog lists only the
ids in Arclet-Store's `system_apps`.

`game.json` of a system app names its `"permissions"` (`store`, `launch`, `wifi`, `java`,
`settings`, `gamepad`, `update`, `storage`, `reset`, `games`, `players`, `account`, `social`) and
the oldest OS it runs on (`"min_system"`). Both are packed behind `ArcManifest`, so the
signature covers them, and are checked at installation and at every start
(`loader::checkSystem`). An app that needs a newer OS, or a permission this OS does not know,
is refused; a request without its permission does nothing.

The app runs in its own task and never calls the kernel directly. `os/kernel/app_bridge.h`
queues its requests for the main task and gives it snapshots of the state; a read after a
request already shows the result of that request.

`arc::ui` ([`os/system/ui.h`](system/ui.h)) is the library such an app draws with: status bar,
list, dialog, on-screen keyboard, progress, a game's tile and the Wi-Fi screen, on colour and
mono displays, without a heap.
`os/tests/ui-app` shows every screen; `python3 os/tests/run_system_ui.py` runs it in the
simulator. On a console with a touch panel every screen also works by finger
(`python3 os/tests/run_touch.py`; `--touch` in the simulator): `arc::ui` handles its own screens, and an
app asks `ui::touch()` about what it draws itself. Games have their own kit, `arc::game_ui`, in the SDK.

`"embedded": true` builds an app from `apps/` into the firmware image (this chip's code only).
A newer compatible version from the catalog replaces the built-in one.

Settings ([`apps/settings`](../apps/settings)) are such a built-in app: language, sound, display,
Wi-Fi, gamepad, system update, storage, About and the factory reset.
`python3 os/tests/run_settings.py` goes through its screens in the simulator. If it is missing
or failed, the Settings card opens the firmware's recovery screen instead: Wi-Fi, the system
update and another try.

The other built-in apps:

| App | Permissions | What it does |
| --- | --- | --- |
| [`games`](../apps/games) | games, launch | The library: a grid of tiles, a game's page, deleting a game or its saves, Play. |
| [`players`](../apps/players) | players, launch | Profiles, achievements, deleting a profile (detached from Arclet ID first). A profile signed in to Arclet ID carries the account's nick as its name and cannot be renamed until it signs out. |
| [`arclet-id`](../apps/arclet-id) | account, players | Signing in through the browser (QR code) or the keyboard, registering, recovering, the owner's Store requests, signing out. |
| [`friends`](../apps/friends) | social, launch | Own profile and status, finding a nick, requests, blocking, reports, recent games. |
| [`chat`](../apps/chat) | social, launch | Conversations with friends. Friends opens it on one friend with `launch_with("chat", nick)`. |

Questions to Arclet Network go through the kernel one at a time. The app never sees the
session token or the browser sign-in ticket, the kernel refuses social actions it does not
list (an app cannot report play time), and passwords are wiped once sent. `os/system/ask.h`
shows the waiting screen and the errors. `python3 os/tests/run_apps.py` goes through these apps
in the simulator over a made-up library and network.

Firmware keeps what the console needs offline: loader, drivers, saves, the home screen, the
first run and that recovery screen.

## Bluetooth gamepads (spec 6.3)

Bluetooth LE gamepads, on NimBLE from ESP-IDF (no Bluepad32, no classic Bluetooth): the
port (`os/port/esp32/bt.cpp`, `os/hal/bt.h`) is a HID-over-GATT host. It scans, connects,
pairs with Just Works and keeps the bond in NVS, reads the HID report map and the vendor and
product ids from Device Information, and subscribes to the input reports. The kernel
(`os/kernel/hid.cpp`) parses the report map and maps the reports to Arclet buttons and sticks:
the Xbox Wireless Controller (firmware 5 and later) has its own button map, other pads get the
common "button 1, 2, ..." order. The hat and the left stick both steer the d-pad, so Arduboy
games and the menus work with either; triggers past a quarter press are L2 and R2; the Xbox
button is HOME. Host test: `os/tests/run_hid.py`.

The radio is on only when it is needed: a board with buttons turns it on after a gamepad was
paired (Settings -> Gamepad), and then reconnects that gamepad whenever it is switched on; a
board without buttons looks for a gamepad in pairing mode from boot. Pairing looks for a
minute. Factory reset forgets the gamepads.

When the gamepad drops during a game, the game task is held in its next input read
(os/kernel/runner.cpp): the screen says the game is paused, sound stops, and the game's clock
(`millis`, `micros`) does not move, so the game goes on from the same moment. It resumes when the
gamepad is back, when a board button is pressed and released (a board with buttons), or exits
on HOME. The pause screen is drawn on its own 128x64 canvas (engine `showSystemScreen`, about
10 KB taken once), so the game's picture and canvas are kept. With Bluetooth the 4 MB boards' system image is
about 1.25 MB of the 1.5 MB slot.

## Developer serial commands (115200 baud)

Arclet's UART commands and logs are off by default. On physical hardware, send
`--arclet-dev` followed by a newline in the first 700 ms of application startup
to enable them for this boot only. ROM/bootloader output is separate. Official
firmware can run a local game received over this session once, without installing
it over a Store game. The USB runner can send the game's local public signing
key for that run; the key is not stored or trusted for anything else. The
session does not allow unsigned system apps or change
Store, Testers or firmware-update signature checks.
An enabled developer console supplies the d-pad, A and B, so a board without
buttons can enter the launcher and run games that use those controls without a gamepad.
Use `os/tools/devconsole.py` with Python and pyserial. For example:

```sh
python3 os/tools/devconsole.py --port /dev/ttyUSB0 --env heltec-v3 --boot
python3 os/tools/devconsole.py --port /dev/ttyUSB0 --env heltec-v3 --profile on
python3 os/tools/devconsole.py --port /dev/ttyUSB0 --env heltec-v3 --profile live  # stream until Ctrl-C
python3 os/tools/devconsole.py --port /dev/ttyUSB0 --env heltec-v3 --profile off
python3 os/tools/devconsole.py --port /dev/ttyUSB0 --env heltec-v3 --screenshot screen.png
```

`--boot` resets via RTS; it can be combined with either action. The USB J2ME
installer also needs an enabled session. In a serial terminal `P` enables live
profiling and `O` disables it (`arc:P` / `arc:O` on Heltec). While enabled, the
console prints a sample each second: elapsed time, frames, FPS ×100, mean
frame interval, last display time and current free/largest RAM block. Profiling
continues across games until stopped or reset. `S` independently captures the next frame at panel
resolution. A colour capture can briefly stall rendering during serial transfer;
take screenshots outside an FPS measurement.

Developer firmware also reports FreeRTOS tasks. `cpu` is the change in scheduled
time divided by elapsed time across all cores (one fully occupied core on a
dual-core chip is 50%). `new` means no previous counter. `heap` and `peak` are
native heap bytes attributed to the allocating task; `heap_share` is its share of
the tracked heap. `stack_min_free` is the task's lifetime stack low-water mark in
bytes. Native allocation samples show size, whether freed in the trace window,
and four caller PCs. Add `--elf .pio/build/<board>/firmware.elf` to `--profile live`
to display function names and source lines from the matching firmware ELF. At most 16
records are retained per interval (`overflow` signals incomplete call-site data).

`core=0 busy=…` and `core=1 busy=…` use each core's own idle-task counter:
100% means that particular core was fully busy. The first sample also replays
`loop_stage` checkpoints from startup and the latest launch. `delta_bytes` is
the change in outstanding allocations attributed to `loop` between checkpoints,
including frees; `loop_heap_at_stage` is the measured total. These are historical
net changes, not lifetime ownership labels. Each sample shows `loop_since_last_stage`
so the checkpoint totals plus this remainder reconcile to the current `loop` heap.
The task snapshot buffer is reserved in developer firmware (3,864 bytes on
Heltec V3) so turning profiling on during a game does not require a large
contiguous allocation. It is static RAM, not part of the `loop` heap.

In J2ME, `vm_time` is a method's share of timed interpreter execution (wall
time, including preemption and native calls attributed to their MIDP entry;
excluding VM scheduler idle). Rows show successful allocation counts and aligned
bytes allocated during the interval, **not** bytes still retained. Up to four
time leaders and four additional allocation leaders are printed; methods beyond
the 64 tracked in an interval share an overflow bucket. Java memory is inside
the game task's native allocations; don't add those numbers together.
`java_type` breaks down occupied bytes, block counts and newly allocated bytes
by object/array kind. Occupied blocks include garbage until it is collected.
`gc`, `gc_us` and `reclaimed` count collections, their duration and reclaimed bytes.
An OOM record identifies the method, type, request size, free space and largest
contiguous block at failure. These measurements and UART output themselves
consume RAM and time.

On `heltec-v3`, prefix each command with `arc:` (e.g. `arc:p`, `arc:0`, `arc:q`).
Unframed serial input is ignored during navigation and gameplay.

In the launcher: `U D L R A B` press a button;
`0`–`9` start a game by its library position; `v` verify signatures and run the self-test module; `l` list saves; `m` memory;
`c` capabilities; `w` network, update and store status; `s` scan for Wi-Fi networks; `g` pair a gamepad, `G` forget gamepads, `p` gamepad status; `@<url>` set the update manifest URL
(`@` alone resets it); `#<url>` set the store catalog URL (`#` alone resets it); `?` check for a system update, `!` install it, `$<id>` install a game from the store. In a game: `U D L R A B` press a button, `q` = HOME.
