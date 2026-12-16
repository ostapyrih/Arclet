# Arclet Engine

The game engine: the implementation of the contract games are written against. It has no ESP-IDF code: the same
sources run inside [Arclet OS](../os/) on the console and inside the [simulator](../os/sim/)
on a computer. The platform supplies a small set of hooks (`Platform` in `api.h`: time, buttons,
present a frame, saves), and `engine::bind()` turns them into the `SystemApi` table games call.

| File | What |
| --- | --- |
| [`system_api.h`](https://github.com/ostapyrih/Arclet-SDK/blob/main/engine/include/arclet/system_api.h) (in Arclet-SDK) | **the contract**: the `SystemApi` function table, data types, capabilities (`caps()`) |
| [`arc_format.h`](https://github.com/ostapyrih/Arclet-SDK/blob/main/engine/include/arclet/arc_format.h) (in Arclet-SDK) | the `.arc` module format (header, metadata, signature) |
| `api.h`, `api.cpp` | builds `SystemApi` from the engine and the platform hooks; frame loop, input state, saves |
| `gfx.h`, `gfx.cpp` | canvas 160×120 (4/8 bpp) or 128×64 mono, palette, sprites, tilemaps, camera, clip, text, conversion to the screen (scaling, mono dithering) |
| `mixer.h`, `mixer.cpp` | 4-channel mixer (square, triangle, noise, samples) and tracker music, 22,050 Hz |
| `fonts/` | the system fonts as editable glyph art (Latin + Cyrillic) |
| `font_data.cpp` | generated from `fonts/` by the pinned SDK's `arcfont.py` on every build; do not edit |

ABI rules: functions are only appended to `SystemApi`. A game built for an older MINOR runs on a
newer system; MAJOR changes only when old games can no longer run.
