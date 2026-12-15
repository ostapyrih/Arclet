# Porting an Arduboy game

Arclet has a compatibility layer for the Arduboy2 library (plus ArduboyTones, EEPROM and `Arduino.h`). Most games build with no code changes.

## Steps

1. Put the sketch (`*.ino`, `*.h`, `*.cpp`) in `games/<id>/`, or keep it in a third-party folder and point to it.
2. Add `game.json`:

```json
{"id": "my-port", "name": {"en": "My Port", "uk": "Мій порт"}, "type": "arduboy",
 "source": {"vendored": "third_party/my-game"}, "license": "MIT"}
```

`source.vendored` is only needed when the code is not in the game folder. Respect the original licence.

3. Build and check:

```bash
./arclet sim games/my-port --display mono --window
./arclet build games/my-port
```

## What happens

- `setup()` runs once, then `loop()` until HOME. Sketches that spin in their own loop (a "press a button" screen) are stopped by the system 0.5 s after HOME. Whatever is in EEPROM is kept.
- The frame is 128×64 in Arduboy layout. A mono console shows it as is; a colour one shows it in a two-colour theme at 2×.
- EEPROM (1 KB) lives in the game's storage and survives restarts. `EEPROM.put/get/update` work as on the Arduboy.
- `arduboy.audio`, `BeepPin1/2` and ArduboyTones sound go to mixer channel 0.
- The AVR assembly in the library is replaced with C (patch in `sdk/arduboy2/patches`).

## Common problems

- **Direct AVR register access** (`PORTB`, `TCCR`, `ADC`…): that hardware does not exist. Replace it with Arduboy2 calls or remove it.
- **`PROGMEM` and `pgm_read_*`** work (the data simply sits in memory).
- **`min`/`max`** return values, as in Arduino, so do not take references to the result.
- **`malloc`/`new`** are not available: use static arrays.
- **`sprintf`** is there (without `%f`).
- **`Serial`** is not provided: the Arduino subset has no serial port. Remove debug prints or add a small no-op shim that forwards complete lines to `SystemApi::log()`.
- **Waiting for input**: a headless run advances only when the sketch presents frames. Sketches that spin waiting (the OLED keeps the last frame) should call `display()` while waiting and return from `loop()` when `should_exit()` is set; otherwise the simulator watchdog stops them after 10 seconds.
- Games for the Arduboy `FX` chip (external flash) are not supported yet.
