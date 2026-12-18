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
| `gfx.h`, `gfx.cpp` | the engine half of 2D: canvas 160×120 (4/8 bpp) or 128×64 mono, palette, colour remap, camera, clip, text layout, and the frame API resources: image and font numbers, game surfaces, effects and `gfx_pick`; checks every call and hands the drawing to the backend |
| `native_abi_layout.h` | slot indexes, signatures and payload sizes of the current native ABI, checked at compile time (`os/tools/abi_layout.py`) |
| `render_backend.h` | the render backend interface (PLAN §2.7): surfaces, primitives, sprites, RGB565 images, glyphs, end of frame |
| `render_software.cpp` | the software backend (indexed canvases in RAM) and the conversion of its frames for displays (scaling, mono dithering, the scanline and pixelate effects) |
| `mixer.h`, `mixer.cpp` | 4-channel mixer (square, triangle, noise, samples) and tracker music, 22,050 Hz |
| `fonts/` | the system fonts as editable glyph art (Latin + Cyrillic) |
| `font_data.cpp` | generated from `fonts/` by the pinned SDK's `arcfont.py` on every build; do not edit |

Until 1.0 the ABI changes freely: games are rebuilt, old builds are not kept working.
