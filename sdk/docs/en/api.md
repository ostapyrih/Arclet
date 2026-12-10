# API reference

Headers: `<arclet/system_api.h>` (the `SystemApi` function table, C) and `<arclet/arclet.h>` (the same plus short `arc::` C++ wrappers and the global `arc_sys`). Pre-release: the ABI is not frozen. Until Arclet 1.0 the table may change in any way, games are rebuilt together with the system, and the loader accepts only modules built against exactly its ABI. Compatibility rules start with 1.0. What the device can do (buttons, axes, display, sound, memory) is in `caps()`.

## System

| Function | Description |
|---|---|
| `system_version()` | OS version string |
| `display_class()` | `ARC_DISPLAY_MONO` or `ARC_DISPLAY_COLOR` |
| `language()` | `ARC_LANG_EN` / `ARC_LANG_UK` from the settings |
| `battery_percent()` | 0..100, −1 when unknown |
| `should_exit()` | non-zero after HOME: save and return from `game_main` |
| `exit_to_launcher()` | the game asks to leave |
| `poll_event()` | `ARC_EVENT_PAUSE / RESUME / EXIT / NONE` |
| `rumble(ms)` | gamepad vibration, if there is one |
| `log(msg)` | a line to the serial console / simulator stdout |

## Time and frames

| Function | Description |
|---|---|
| `set_frame_rate(fps)` | frame rate, default 30 |
| `next_frame()` | waits for the next frame, updates input; returns ms since the previous one |
| `frame_count()` | frame number |
| `millis()`, `micros()`, `delay_ms(ms)` | time |
| `random32()` | hardware random numbers (deterministic in the simulator) |

## Input

The snapshot is updated by `next_frame()` or `input_update()`.

| Function | Description |
|---|---|
| `buttons_held()` | buttons held (`ARC_BTN_*`) |
| `buttons_pressed()` / `buttons_released()` | changed this frame |
| `button_frames(btn)` | frames held, 0 = up |
| `set_repeat(delay_ms, rate_ms)` / `buttons_repeat()` | auto-repeat for menus |
| `input_sources()` | `ARC_INPUT_BUTTONS`, `ARC_INPUT_GAMEPAD` |
| `stick(axis)` | 0 lx, 1 ly, 2 rx, 3 ry: −32767..32767 (0 without a stick) |

## Graphics

One canvas of indexed colours. `gfx_begin(mode)`: `ARC_GFX_COLOR16` / `ARC_GFX_COLOR256` (160×120), `ARC_GFX_MONO` (128×64). Returns <0 when the mode is unsupported (colour on a mono console) or memory is short.

| Function | Description |
|---|---|
| `gfx_width()`, `gfx_height()` | canvas size |
| `gfx_palette(first, n, rgb565)` | set palette colours |
| `gfx_mono_map(levels)` | brightness 0..16 per colour in mono; NULL = by luminance |
| `gfx_remap(from, to)` | draw `from` as `to` (from==to resets) |
| `gfx_camera(x, y)` | offset for sprites and tilemaps |
| `gfx_clip(x, y, w, h)` | clipping; w ≤ 0 = whole canvas |
| `gfx_clear`, `gfx_pixel`, `gfx_get_pixel`, `gfx_line`, `gfx_rect`, `gfx_fill_rect`, `gfx_circle`, `gfx_fill_circle` | primitives |
| `gfx_sprite(s, frame, x, y, flags)` | 4/8 bpp sprite, transparent colour, `ARC_FLIP_X/Y` |
| `gfx_tilemap(m, x, y)` | tilemap; only visible tiles are drawn |
| `gfx_end_frame()` | show the frame (double buffered: start the next one right away) |

The older path for Arduboy-style games: `present_mono(frame)` with a 1024-byte buffer. On a colour screen the system shows it in a two-colour theme, scaled by a whole number (2× on 320×240).

## Text

| Function | Description |
|---|---|
| `font_builtin(id)` | `ARC_FONT_SMALL` (capitals, proportional), `ARC_FONT_MAIN` (5×7), `ARC_FONT_LARGE` (10×16) |
| `text_font(f)` | pick a font (built-in or your own from the converter) |
| `text_draw(s, x, y, c, align)` | UTF-8, `\n`, `ARC_ALIGN_LEFT/CENTER/RIGHT` relative to x; returns the width |
| `text_width(s)` | width in pixels |
| `text_box(s, x, y, w, c, align)` | word wrap within w; returns the height |
| `tr(table, id)` | string in the system language, English if there is no translation |

Every font has Latin, Ukrainian and Russian Cyrillic (including ґ, є, і, ї) and ’ « » – — … ° №. An unknown character is drawn as `?`.

## Sound

4 channels at 22,050 Hz. Waves: `ARC_WAVE_SQUARE`, `TRIANGLE`, `NOISE`, `SAMPLE`.

| Function | Description |
|---|---|
| `snd_note(ch, wave, hz, vol, ms)` | a note; vol 0..15; ms 0 = until `snd_stop` |
| `snd_sample(ch, s, vol)` | an int8 sample |
| `snd_stop(ch)` | silence a channel |
| `music_play(song)`, `music_stop()`, `music_playing()` | tracker music; effects win over music on their channel |
| `tone`, `tone_sequence`, `tone_stop`, `tone_playing` | simple one-voice sound (ArduboyTones format), channel 0 |

A piezo plays channel 0 only. The output (none / piezo / DAC / I²S) comes from the hardware profile; the game never sees it.

## Saves

Each game has up to 4 KB: 4 slots plus key-value entries.

| Function | Description |
|---|---|
| `save_load(slot, buf, n)` / `save_store` / `save_erase` | slots 0..3 |
| `kv_get(key, buf, n)` / `kv_set` | key of 1..32 characters, not starting with `#` |

Result: bytes, 0 = no such entry, <0 = error (`ARC_SAVE_EQUOTA` etc.).

## `arc::` wrappers (C++)

`frameRate, nextFrame, running, held, pressed, released, repeat, width, height, clear, pixel, line, rect, fillRect, circle, fillCircle, sprite, tilemap, camera, endFrame, font, text, tr, note, music, load/store<T>, kvGet/kvSet<T>`. They only shorten `arc_sys->...` calls and add no code.

## Module limits

- No C/C++ standard library from the system. `sdk/runtime` provides `memcpy/memset/strlen/...` and `snprintf` (no `%f`). There is no heap (`malloc/new`): use static arrays.
- Code lives in IRAM (about 190 KB in total), data in DRAM.
- System calls only through `SystemApi`. The packer refuses a module that refers to addresses outside itself.
