# Simulator

The game is built for your computer (macOS / Linux) and runs on the same engine as the console (`engine/`): the same graphics, text, mixer and saves.

```bash
./arclet sim games/my-game --window                 # window, keyboard, sound (needs SDL2)
./arclet sim games/my-game --display mono --window  # a 128×64 mono console
```

Keys: arrows or WASD, A = Z or J, B = X or K, X = C or U, Y = V or I, L1 = Q, R1 = E, L2 = 1, R2 = 3, START = Enter, SELECT = Backspace or Tab, L3 = F, R3 = G, HOME = Esc. With `--buttons core` only the six buttons of the smallest console work, and `caps()` says so: use it to check that a game still plays there.

## Headless (CI)

This is the default when there is no `--window` or no SDL2. Time is virtual, so a run is deterministic: the same input gives the same frames.

```bash
build/sim/my-game --frames 300 --input run.txt --snap 60,300 --out shots --wav run.wav
```

| Option | Description |
|---|---|
| `--display mono\|color` | console type (default color, 320×240) |
| `--frames N` | after N presented frames, ask the game to exit (like HOME); if it ignores that for 60 frames, the "system" stops it |
| `--input FILE` | button script: lines `<frame> <buttons>`, e.g. `30 A+RIGHT`, `45 -` |
| `--record FILE` | record what you press in the window into the same format |
| `--snap 1,60,120` | save these frames as PNG and print their hash |
| `--out DIR` | where the PNGs go |
| `--wav FILE` | record the sound |
| `--saves DIR` | where the game's saves live (default `sim_saves`) |
| `--lang en\|uk` | system language (default en, like the console) |
| `--buttons full\|core` | all 16 buttons (default) or only d-pad + A + B, the smallest console |
| `--heap-kib N` | simulated internal game heap in KiB (default 160) |
| `--psram-kib N` | simulated external game heap in KiB (default 0, no PSRAM) |
| `--hang-timeout SECONDS` | headless: stop the game if it presents no frame for this long (default 10; `0` disables). Window runs default to off |

A headless run advances only when the game presents frames: `--frames`, input scripts and snapshots
are tied to presented frames. A game that blocks waiting for input without drawing (an Arduboy
sketch that leaves the last frame on the OLED, for example) would never reach `--frames`, so the
watchdog stops it after the hang timeout with exit code 1. Have such games call `display()` while
waiting and return from `loop()` when `should_exit()` is set.

Compare frame hashes with known-good ones in CI. `./arclet test` runs every game in `games/` on both display types.

## Testing memory and package resources

```bash
./arclet sim games/my-game --display mono --heap-kib 96 --psram-kib 0 --frames 120
./arclet run --profiles
./arclet run games/my-game --profile breadboard-mono
./arclet run games/my-game --profile kodeck-v05
```

The desktop simulator checks the declared `ram` minimum against the simulated
heap budgets. It reads the `resources` file through `resource_read()`;
`resource_map()` is unavailable there. Use `./arclet run` to test the actual
firmware loader in Studio's QEMU emulator. Test both `flash_xip: true` and
`flash_xip: false` to check flash mapping and the RAM/block-read path.

`kodeck-v05` provides a 320×240 display, 8 MiB PSRAM, stick controls and SDL2
audio. Use `--sd-card IMAGE` for a writable FAT image and `--battery 25` to
test a lower charge. Arclet asks before formatting a blank image. See
[Studio](../../../studio/README.md#arclet-studio) for the key mapping and
hardware limitations.

## SDL2

The window needs SDL2 (`sdl2-config` on PATH): on macOS `brew install sdl2`, on Debian/Ubuntu `sudo apt install libsdl2-dev`. Without it the simulator builds headless only.
