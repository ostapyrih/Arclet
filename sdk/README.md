# Arclet OS: bundled SDK snapshot

This tree supports the OS build, compiler/API contract tests and bundled
packages. For a standalone game, use [Arclet-SDK](https://github.com/ostapyrih/Arclet-SDK)
and [Arclet-CLI](https://github.com/ostapyrih/Arclet-CLI). See the
[migration guide](../os/tools/README.md) for what stays local.
**[documentation in English](docs/en/README.md)** · [документація українською](docs/uk/README.md).

| Folder | What |
| --- | --- |
| `docs/` | first game, API reference, assets, simulator, porting from Arduboy (en, uk) |
| `include/arclet/arclet.h` | the header a game includes: `SystemApi` plus short `arc::` C++ helpers |
| [`include/arclet/arclet_2d.h`](docs/en/2d.md) | optional 2D movement, contact, animation, camera and drawing with Firefly Hollow and Beacon Step |
| `template/` | reference template; the CLI uses the installed SDK |
| `examples/` | Engine Demo (graphics and sound) and Online Clock (network API) |
| `tools/` | `arclet.py` (compatibility bridge), `build_game.py`, `arcpack.py` (pack and sign), `arcasset.py` (PNG, fonts, sound, translations), `arcfont.py`, `arckeys.py`, `ed25519.py` |
| `runtime/` | start-up code and a minimal C library linked into every module |
| `ld/` | the module linker script |
| `arduino/`, `arduboy2/`, `arduboytones/` | the Arduboy compatibility layer (Arduino subset, patch and overlay for Arduboy2, ArduboyTones) |

The API contract itself lives in [`engine/include/arclet/`](../engine/include/arclet/): the SDK
builds games against it, the engine implements it.

From the repository root, run `./arclet sim sdk/examples/engine-demo --window` to try
Engine Demo, or `./arclet build sdk/examples/online-clock` to build Online Clock as an `.arc`.

For optional 160×120 color 3D with indexed meshes and textures, see [Jet and the Sunset Circuit demo](jet/README.md).
