# Arclet SDK

Arclet games are written in C/C++ and built into an `.arc` module: code, data, a relocation table, metadata, optional read-only resources and a signature. The system loads the module and calls `game_main(const SystemApi *sys)`. Games access hardware through `SystemApi` and can check which capabilities are available on each console or in the simulator.

## Quick start

Install [Arclet CLI](https://github.com/ostapyrih/Arclet-CLI#readme) and the
pinned SDK first. For simulation, also install Studio Core and a C++ compiler.

```sh
arclet new my-game "My Game"
cd my-game
arclet build                  # build/my-game.arc
arclet sim . --frames 90
```

Native builds include a [memory report](api.md#session-memory) for each chip.
In this checkout, `./arclet dev` can prefix CLI commands. Unpinned OS fixtures
use the local builder and signing key. See the [OS migration guide](../../../os/tools/README.md).

## Documents

| Document | About |
|---|---|
| [First game](first-game.md) | step by step: template, drawing, input, sound, saves |
| [2D helpers](2d.md) | sprite animation, tile collision and camera follow |
| [API reference](api.md) | every `SystemApi` function and the `arc::` wrappers |
| [Assets](assets.md) | PNG → sprites, tilemaps, palette; fonts; music; translations |
| [Simulator](simulator.md) | window, headless mode for CI, input recording, snapshots, audio |
| [Porting from Arduboy](porting-arduboy.md) | running an Arduboy2 game unchanged or nearly so |

## A game folder

```
games/<id>/
  game.json      id, uk/en names, type (native | arduboy), version, author, display modes, licence
  *.cpp, *.c     the code
  assets.json    (optional) assets for the converter
```

`game.json`:

```json
{"id": "my-game", "sdk": "0.1.0", "name": {"en": "My Game", "uk": "Моя гра"}, "type": "native",
 "version": "1.0.0", "author": "Me", "display": ["color", "mono"], "license": "MIT", "ram": 20000,
 "requires": {"buttons": ["dpad", "a"]}, "uses": {"buttons": ["b", "x"], "features": ["audio"]}}
```

- `display`: where the game can run. A `color`-only game does not start on a mono console; the loader checks.
- `requires` / `uses`: what the game cannot be played without, and what it uses when present. Buttons: `up down left right a b x y l1 r1 l2 r2 start select l3 r3`, or the groups `dpad` and `core` (d-pad + A + B, the Arduboy set). Also `"axes": 2|4` (analog sticks) and `features`: `audio net sd rumble`. Consoles range from the six Arduboy buttons to a full gamepad: the launcher greys out a game that needs what this device lacks and says what is missing. In the game, `arc_sys->caps()` tells what is there right now (a gamepad may connect later). Default: `core` buttons.
- `ram`: minimum session heap budget in bytes at launch, including engine canvases and game allocations. `ram_wanted` is an optional target and defaults to `ram`.
- `resources`: optional path to a file inside a native game's directory. Its bytes are included in the signed `.arc`.
- `flash_xip`: defaults to `true` when `resources` is set. `true` lets the loader try executing code from flash; `false` uses RAM code and reads the resource from the package. See [package resources](assets.md#package-resources) for both paths.

## Module signatures

The following key paths apply to **OS builds**. Standalone projects use
`$ARCLET_HOME/keys/dev.key` (default `~/.arclet/keys/dev.key`), not this checkout's key.

The SDK signs `.arc` packages with Ed25519. The first build creates your developer key `keys/dev.key` (never committed). Firmware built on your machine in developer mode (`ARCLET_DEV_MODE=1`) trusts that key and also accepts unsigned modules. Release firmware verifies signatures against its trusted production keys, either directly or through a publisher certificate signed by a trusted root such as `keys/project.pub`. A damaged or modified signed module does not load.

For local testing, you can certify a publisher key with your developer key. This certificate works on developer firmware that trusts your key:

    python3 sdk/tools/arckeys.py publisher studio-x                    # keys/publishers/studio-x.key
    python3 sdk/tools/arckeys.py cert keys/dev.key keys/publishers/studio-x.pub "Studio X" studio-x.cert
    ARCLET_SIGN_KEY=keys/publishers/studio-x.key ARCLET_SIGN_CERT=studio-x.cert ./arclet build games/ardubreakout

Every `.arc` holds code for each supported chip (ESP32, ESP32-S3; RISC-V later); `./arclet build` compiles them all and the console loads its own.
