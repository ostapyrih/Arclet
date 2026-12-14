# Assets

Put an `assets.json` in the game folder. On every build (`./arclet build`, `./arclet sim`) the converter `sdk/tools/arcasset.py` turns the files into a C header, `assets.h`, which the game includes with `#include "assets.h"`. Nothing extra to install: PNGs are read by our own code.

```json
[
  {"type": "palette", "name": "pal",    "file": "pal.png"},
  {"type": "sprite",  "name": "hero",   "file": "hero.png", "frame": [16, 16], "bpp": 4},
  {"type": "sprite",  "name": "tiles",  "file": "tiles.png", "frame": [8, 8], "bpp": 4, "transparent": 255},
  {"type": "tilemap", "name": "level1", "tiles": "tiles", "file": "level1.csv"},
  {"type": "font",    "name": "pixel",  "file": "pixel.bdf"},
  {"type": "sample",  "name": "boom",   "file": "boom.wav"},
  {"type": "song",    "name": "theme",  "file": "theme.song"},
  {"type": "strings", "name": "text",   "file": "strings.json"}
]
```

## Package resources

For large maps or other data best read in chunks, put a binary file inside
the native game's folder. Add these fields to its `game.json`:

```json
{
  "resources": "maps.bin",
  "flash_xip": false
}
```

The SDK puts one read-only byte range in the signed `.arc`. Your game defines
its format, including any index, block size or compression. The `assets.json`
converter still generates `assets.h` for assets the game uses directly.

- With `flash_xip: false`, the loader runs the code from RAM and reads the
  resource from the package as requested.
- With `flash_xip: true` (the default when `resources` is set), the loader
  tries to run the code and map read-only data from flash. If mapping is
  unavailable, it can fall back to RAM code and block reads. `true` also
  allows XIP without a resource file.

Use [`resource_size`, `resource_read` and `resource_map`](api.md#package-resources)
to consume the bytes. The [simulator guide](simulator.md#testing-memory-and-package-resources)
explains how to test both paths.

## Palette and sprites

- `palette`: the image's colours in reading order become the palette `pal[]` (RGB565). In the game: `sys->gfx_palette(0, pal_count, pal)`. Without one, the default palette is used.
- `sprite`: a sheet of `frame: [w, h]` frames (left to right, then row by row). Pixels with alpha < 128 become the transparent index (`transparent`, default 0; 255 = none). A colour missing from the palette (for 4 bpp, from its first 16 colours) is a warning and is replaced by the nearest one. You also get a warning when a visible colour lands on the transparent index.
- `tilemap`: a CSV of tile numbers, −1 = empty. The tile sprite must come earlier in the list.

## Fonts

`.txt` in the system font format (see `engine/fonts/main_5x7.txt`: a header `font <name> <w> <h> spacing=1 line_gap=1 [proportional]`, then `glyph U+0410 А` and rows of `#`/`.`), or `.bdf` from any pixel-font editor. In the game: `arc::font(pixel)`.

## Sound

- `sample`: 8- or 16-bit PCM WAV; the first channel is used and the rate is lowered to 11,025 Hz (`"max_rate"` changes the limit).
- `song`: a text tracker format.

```
tempo 110            # ms per row
channels 2
loop 0               # row to loop from (leave out to play once)
sample 1 boom        # channel 1 may play sample "boom" (wave S)
C-5 A Q | C-3 C T    # note, volume 0-F, wave: Q square, T triangle, N noise, S sample
... | ...            # ... keep the note
=== 0 Q | === 0 T    # === release
```

## Translations

`strings.json`:

```json
{"en": {"start": "Start", "score": "Score"},
 "uk": {"start": "Почати", "score": "Рахунок"}}
```

This gives `text` and the constants `TEXT_START`, `TEXT_SCORE`. `arc::tr(text, TEXT_START)` returns the string in the system language. English is required: it is the fallback for missing translations, and the converter warns about each one.
