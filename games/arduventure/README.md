# Arduventure for Arclet

An unofficial native port of **Arduventure 1.0.1** (Arduboy, 2017–2018) by
**TEAM a.r.g.** to the [Arclet](https://github.com/ostapyrih/Arclet) console.

This is the complete game, not the 2016 demo: all maps, story, characters, NPCs, items,
enemies, bosses, music and sound effects from the Arduboy v1.0.1 release are included.

Read [`NOTICE.md`](NOTICE.md) before redistributing anything from this directory. The code
is MIT; the story, characters, sprites, tiles, art and music are copyrighted by TEAM a.r.g.
and are **not** MIT.

## Controls

| Arclet | Arduboy | Action |
| --- | --- | --- |
| D-pad | D-pad | walk, move the cursor |
| A | A | inventory / confirm / close text |
| B | B | investigate, talk, confirm |
| HOME | — | leave the game (system) |

The in-game menu also has **SOUND**, **CREDITS** and **UPLOAD**. Choosing **UPLOAD** and
then holding **DOWN** exits to the Arclet launcher (the upstream sketch jumps to the
Arduboy bootloader; on Arclet that is the equivalent clean exit).

## Build and run

From the repository root:

```bash
./arclet sim games/arduventure --display mono --window   # desktop simulator
./arclet build games/arduventure                         # build/games/arduventure.arc
./arclet flash                                           # firmware with embedded games
```

The game is a mono 128×64 Arduboy-class module. It uses only the six Arduboy buttons,
needs no network or filesystem access, and requests no special features.

## What changed in the port

The game sources are upstream v1.0.1 with the minimum needed to run on Arclet:

- `ARDU_AB.ino` became `Arduventure.ino`; upstream's `int main()` / `arduboy.mainNoUSB()`
  was removed because the Arclet runtime owns the entry point and the game loop.
- `loop()` calls `ATM.update()` every iteration so the music player is driven by the game
  loop instead of an AVR timer interrupt.
- `ATMlib.h` / `ATMlib.cpp` are a portable ATMlib player. The song format, parser, tempo,
  volume/frequency slides, arpeggio, note cut, retrigger, transpose, tremolo/vibrato,
  glissando, cue and repeat logic are kept. Each ATM channel is mapped to an Arclet mixer
  voice: pulse/square → square, saw → triangle, noise → noise. ATM volume 0–63 maps to the
  mixer's 0–15 range, with the original half-volume noise balance.
- A few C++ fixes for the ESP32 toolchain: brace initialisers for `Point`/`Rect`, no
  `itoa`, no undefined `++` on the same variable in one expression, bounds guards in the
  fog-of-war map lookup, and direct indexing of the `mainGameLoop` table.
- The shared Arduboy2 compatibility overlay maps `exitToBootloader()` to Arclet's
  `exit_to_launcher()`, so the game's **UPLOAD** menu and other Arduboy games leave
  cleanly.
- EEPROM goes through Arclet's `sdk/arduino/EEPROM.h` shim: the game's 1 KB save slot
  lives in the game's Arclet storage and survives restarts. The sound on/off flag is at
  EEPROM byte 2; the game save starts at byte 16.

No story, map, sprite, tile, character, item, enemy or song data was rewritten.

## Files

| File | Origin |
| --- | --- |
| `Arduventure.ino`, `*.h` | upstream v1.0.1 (`ARDU_AB/`), with the port fixes above |
| `songs.h`, `bitmaps.h` | upstream v1.0.1 game data |
| `ATMlib.h`, `ATMlib.cpp` | Arclet port of ATMlib (BSD-3-Clause) |
| `LICENSE` | upstream MIT licence, plus the upstream asset exclusion |
| `NOTICE.md` | attribution, asset rights and redistribution status |
| `game.json` | Arclet module and Store metadata |

## Status and limitations

- Renders at the original 128×64 resolution; on a colour Arclet board it uses the mono
  compatibility mode.
- No Arduboy FX chip is used or emulated; this game does not need one.
- The breadboard-mono prototype has a piezo on the board's audio path, but that build has
  no amplifier; the port's audio is verified in the simulator and on boards with audio.
- The port is **not** published in the public Arclet Store: permission to redistribute the
  copyrighted assets has not been confirmed. See [`NOTICE.md`](NOTICE.md).

## Credits

Original game: TEAM a.r.g. — JO3RI Gantois, Gavin Atkin, Olivier Huard, Siegfried Croes,
with additional level design by Jace Atkin. Music player: ATMlib by TEAM a.r.g. and Davey
Taylor. Arclet port, Arduboy compatibility layer, mixer, EEPROM shim and tools: the Arclet
project.
