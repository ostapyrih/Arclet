# Arduventure

A top-down action RPG for the Arduboy: explore the world, talk to people, open
chests, buy and sell items, fight monsters and level up. Saves live in EEPROM.

- Original game: [TEAM a.r.g. — Arduventure](http://www.team-arg.org/ardu-manual.html)
- Source: [krperry/ID-46-Arduventure](https://github.com/krperry/ID-46-Arduventure)
- Licence: MIT (see [`LICENSE`](LICENSE))

## The port

The sketch is built unchanged against Arclet's Arduboy compatibility layer. The
original hardware layer (`Arglib.cpp`, a fork of the old Arduboy library that
drives AVR registers and raw SPI) is not used; [`Arglib.h`](Arglib.h) is a small
shim that points the sketch at Arduboy2 instead. Only these changes were needed:

- `Arglib.h` → Arduboy2 shim (`Arduboy` is `Arduboy2`).
- `arduboy.clearDisplay()` → `arduboy.clear()`.
- `arduboy.lastFrameStart` → `millis()` for the random seed (Arduboy2 has no
  `lastFrameStart`).
- `playerMovement` is `int` instead of `char`: button masks do not fit in `char`.
- Fixed `playerFrame = ++playerFrame % 4` (undefined behaviour) and an
  out-of-bounds `memcpy` of `wordWeaponArmor1`.

The drawing, input, timing and EEPROM calls are the same ones the game already
used, so the gameplay code is otherwise untouched.

## Build and run

```bash
./arclet sim games/arduventure --display mono --window
./arclet build games/arduventure
```

The `art/` and `assets/` folders of the upstream repository are the source
images used to generate the bitmaps; the generated data is already in the
headers here, so they are not needed to build the game.
