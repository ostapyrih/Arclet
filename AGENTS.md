# AGENTS.md — Arclet OS

Guidance for coding agents working in this repository: Arclet OS firmware, the engine,
system apps, first-party games and board support. `CLAUDE.md` imports this file.

## This repository

| Path | What |
| --- | --- |
| `os/kernel/` | kernel: loader, runner, saves, network task, store, identity, Cloud Database |
| `os/launcher/` | home screen and crash screen (the launcher serves only these) |
| `os/system/` | System API (`system_app.h`) and `arc::ui`, built into the firmware once |
| `os/port/esp32/`, `os/drivers/`, `os/boards/` | ESP32 port, display/input/audio drivers, one file per board |
| `engine/` | the game API implementation; no ESP-IDF code here, it also builds for the simulator |
| `apps/` | system apps; `apps/j2me` is the Java ME runtime |
| `games/` | first-party and ported games |
| `os/tests/`, `os/tools/`, `os/sim/` | host tests, build and release tools, simulator entry |

## Build and test

```sh
./arclet bootstrap-toolchain        # once: pinned SDK and Studio from toolchain.lock.json
./arclet test                       # host tests, signatures, every game in the simulator
pio run -e breadboard-mono          # firmware; also kodeck-v05, heltec-v3, devkit-color, h1-s3-r1
pio run -e breadboard-mono -t upload --upload-port PORT
./arclet build apps/settings        # a signed system app package in build/games/
./arclet sim apps/settings --display mono --frames 40 --snap 39 --out DIR
```

Before pushing code: `./arclet test` and `pio run -e breadboard-mono`; build `kodeck-v05`
too when you touched shared drivers or the port. Report the firmware size from the
`Flash:` line when it changes.

## Things to know

- `./arclet` in this checkout drives the OS; game projects use the installed `arclet`
  CLI (`./arclet dev <args>` bridges to it).
- System apps link `os/system/link/ui_link.cpp`, not `arc::ui` itself; the simulator
  links `os/system/*.cpp` directly. When an app needs something new from the firmware,
  raise its `min_system` and version in `game.json`.
- Arclet-Store builds Store and Java ME from this repository's `main` on its next publish.
  A Store that needs a newer OS is shown as "needs a newer system" on older consoles.
- ABI 1.0 (`os/abi-1.0.md`): interfaces only grow at the end of their tables within
  major 1. A new interface version records its first OS in the SDK's
  `sdk/compatibility.json`; the admission rule lives in `os/kernel/loader/fit.h` and the
  SDK's `arclet_compat`, and the two must agree on the fixtures in `os/tests`.
- Release: raise `os/version.txt`, push, wait for CI, then run Actions → Release with
  English and Ukrainian notes (only on the owner's word). The same versioned release
  owns the physical-board assets and the Studio S3 emulator package.
- Device logs: `pio device monitor` shows nothing until the developer console is enabled
  (`os/tools/devconsole.py --boot`).

## Arclet at a glance

Arclet is an open handheld game console on the ESP32. Games are small signed modules
(`.arc`) that the OS loads without reflashing. The project is split over several
repositories under `ostapyrih`:

| Repository | What it is |
| --- | --- |
| [Arclet](https://github.com/ostapyrih/Arclet) | Arclet OS firmware, engine, system apps, first-party games, board support, `PLAN.md` |
| [Arclet-SDK](https://github.com/ostapyrih/Arclet-SDK) | public game ABI headers, runtime, asset tools, compiler driver, packager, Jet |
| [Arclet-CLI](https://github.com/ostapyrih/Arclet-CLI) | `arclet`: new, build, sim, upload, services; uses the SDK pinned by each game |
| [Arclet-Studio](https://github.com/ostapyrih/Arclet-Studio) | Studio Core: host simulator, QEMU, USB, profiling |
| [Arclet-Network](https://github.com/ostapyrih/Arclet-Network) | Go API and React web: Arclet ID, Store web, Developer Console, social, Cloud Data, matches |
| [Arclet-Store](https://github.com/ostapyrih/Arclet-Store) | signs and publishes the static catalog; builds Store and Java ME from Arclet `main` |
| [Arclet-Docs](https://github.com/ostapyrih/Arclet-Docs) | developer documentation site, English and Ukrainian |

The plan, the decisions and the checklist live in Arclet's
[`PLAN.md`](https://github.com/ostapyrih/Arclet/blob/main/PLAN.md) (Ukrainian).
It holds open tasks and rules only: when an item is done, remove it, and say in the commit
message what was verified, where and on which version. Keep a decision that stays in force.

## Decisions to keep

- **Build, do not preserve.** Arclet is in development. Until 1.0 the game ABI
  (`SystemApi`, `ArcSystemApi`, the `.arc` format), the SDK and the tools change freely:
  rebuild games and apps instead of adding compatibility shims for old builds.
- **Publication is `.arcb` only (PLAN Phase 13).** Authors submit one source package; servers
  build each target. `.arc` is an output and a local build, never a publishing input. When a
  format, schema or command changes, delete the old one in the same change: no pilot flags,
  parallel paths, fallbacks or support for old versions.
- **System apps are apps.** Settings, Games, Players, Arclet ID, Friends, Chat, Store and
  Java ME are `.arc` modules on the internal System API (`os/system/system_app.h` in
  Arclet). It is not part of the public SDK. The kernel performs system operations; an app
  only shows screens, asks the kernel and shows the result. Each app has permissions and a
  minimum OS in its signed manifest.
- **Studio is usable by agents (PLAN 11.2.2).** Core has a built-in MCP server over the same
  methods as the Desktop. A Studio feature is done only when its MCP tools are.
- **`arc::ui` is not `arc::game_ui`.** `arc::ui` draws the system screens; one copy lives
  in the firmware and apps call it through `ArcSystemApi::ui` (`os/system/ui_api.h`).
  Games use `arc::game_ui` from the SDK.
- **A profile named by Arclet ID cannot be renamed** in Players.
- **Rendering (PLAN §2.7).** A game describes what to draw; the firmware engine checks it
  and builds the frame's command list; a backend draws it: software on ESP32 and
  ESP32-S3, a GPU backend on boards that have one, a host backend in the simulator.
  A new board or architecture gets a backend in its drivers and games stay the same.
  Resources are registered once and used by handle. Boards report render capabilities.
  Games never read the finished frame: per-pixel work uses the game's own surface,
  effects are requested by name, and the engine answers "what is under this point"
  instead of exposing depth.
- **Flash is the scarce resource.** On 4 MB ESP32 boards the 1.5 MB system slot is about
  94% full. Report the firmware size change of anything that adds code. Prefer modules
  loaded from the catalog for large optional features.
- **One connection to Arclet Network.** The firmware keeps one persistent HTTPS client
  with TLS session resumption (`os/port/esp32/net.cpp`, `api_client.h`). New HTTP code in
  the OS goes through it, and a reply that is not kept is read away before the next request.
- **Languages.** English is the default, Ukrainian the second language. Code, comments,
  commit messages and English docs come first. Ukrainian UI text addresses the player
  informally ("ти").
- **Licences.** The OS, engine, Network and Studio are GPL-3.0-or-later; the SDK and its
  ABI contract are MIT so games can use any licence. The Java ME runtime is our own code:
  do not copy from other JVM implementations.

## Working rules

- **Another agent may be working at the same time.** Run `git fetch` and rebase before
  every push. Never force-push `main`.
- **Pushing to `main` is fine for requested work, but know what it starts:** Arclet-Network
  deploys to production; Arclet-Store republishes the catalog (add `[skip ci]` to
  docs-only commits there); Arclet-Docs deploys the site; Arclet, SDK, CLI and Studio run CI.
- **Releases only on the owner's word**: firmware, SDK, CLI and Studio. Write the release
  notes from what actually changed since the previous release.
- **Secrets.** Never commit or print private keys (`keys/**/*.key`), `.env` files or
  tokens. Never type account passwords into production services; use the browser-code
  sign-in and let the owner approve it.
- **Hardware.** Never erase flash or NVS and never factory-reset the owner's boards:
  `pio run -t upload` is fine, it leaves NVS and the game storage alone. Developer console
  over USB: send `--arclet-dev` and a newline within 700 ms of reset, then single
  characters: `U D L R A B` press a button, `q` is HOME in a game or app, `0`-`9` start a
  library game, `m` memory, `S` screenshot, `v` verify signatures.
- **Ask before** downloading or installing new tools, and before anything that sends
  messages or changes accounts on the owner's behalf.
- **Stop only processes you started.** Work in your own clone, not in the owner's checkout.
- **Report faithfully.** Say what was verified, where (simulator, QEMU, which board) and
  on which version, and what was not.
