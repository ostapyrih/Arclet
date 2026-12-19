# Tiny Dungeon (Arclet port)

An unofficial Arclet port of [TinyDungeon](https://github.com/Lorandil/TinyDungeon)
by Sven B (Lorandil): a first-person dungeon crawler written for the ATtiny85
and the Arduboy. Explore a 16×16 dungeon, fight rats, skeletons and a beholder,
open chests, use switches, teleporters and spinners, and find the Fountain of
Life.

The game is built through the Arclet SDK's Arduboy compatibility layer
(`"type": "arduboy"` in `game.json`), so it runs as a 128×64 mono game on every
Arclet board and in the simulator.

## Controls

| Arclet | Arduboy | Action |
| --- | --- | --- |
| D-pad left / right | LEFT / RIGHT | turn |
| D-pad up / down | UP / DOWN | walk forward / backward |
| A | A | attack, open, use, restart |
| HOME | — | leave the game |

## Building and running

```bash
./arclet sim games/tinydungeon --display mono --window
./arclet sim games/tinydungeon --display mono --frames 300
./arclet build games/tinydungeon
```

## What the port changed

The port keeps the original game and adapts startup, input waits and debug output:

- `TinyJoypadUtils.cpp` uses Arclet's boot instead of Arduboy's hardware recovery
  and logo. The launch-button release wait still presents frames and respects HOME.
- `game.json` describes the module for the SDK and Store.
- `arclet_serial.h` / `arclet_serial.cpp` provide the Arduino `Serial` object
  the sketch prints its debug output to. Arclet modules log through
  `SystemApi::log()` instead; by default the shim discards the output (the game
  prints the whole dungeon state every frame), set `ARCLET_SERIAL_LOG` to `1`
  to forward complete lines to the serial console. The same header keeps `A1`/`A3`
  aliases as a fallback for SDKs that predate them in the Arduino subset.
- `dungeon.cpp` keeps presenting frames while it waits for input and returns
  when the system asks the game to exit. The original code blocks in a tight
  loop, which is fine on an SSD1306 (the last frame stays on screen) but would
  stall the Arclet frame loop and ignore HOME.

`FastTinyDriver.cpp/.h` (the ATtiny85 I²C driver, GPL-3.0) is not vendored: this
port uses Arduboy2, and the Arclet firmware has no AVR. `SerialHexTools` is kept
because the sketch's debug helpers reference it.

## Licence

TinyDungeon is MIT licensed; see `LICENSE`. The port keeps the upstream
licence. Upstream: <https://github.com/Lorandil/TinyDungeon>.
