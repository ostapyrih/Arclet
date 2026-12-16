# Your first game

## 1. Make it from the template

Follow [SDK setup](README.md) first. The simulator requires Studio Core.

```bash
arclet new games/jumper "Jumper"
arclet sim games/jumper --frames 90
```

The template already draws a sprite, reads buttons, plays a sound and music, and saves a high score. The rest of this page walks through `games/jumper/main.cpp`.

## 2. Entry point and frame loop

```cpp
#include <arclet/arclet.h>
#include "assets.h"

extern "C" int game_main(const SystemApi *sys) {
  const bool mono = sys->display_class() == ARC_DISPLAY_MONO;
  if (sys->gfx_begin(mono ? ARC_GFX_MONO : ARC_GFX_COLOR16) != 0) return -1;
  arc::frameRate(30);
  while (arc::running()) {      // false once the player pressed HOME
    arc::nextFrame();           // waits for the next frame, updates the buttons
    // ... logic ...
    arc::clear(12);
    // ... drawing ...
    arc::endFrame();            // show the frame
  }
  return 0;
}
```

- `gfx_begin` creates the canvas: `ARC_GFX_COLOR16` (160×120, 16 colours), `ARC_GFX_COLOR256` (160×120, 256 colours) or `ARC_GFX_MONO` (128×64). On a colour screen the canvas is scaled by a whole number (160×120 → 320×240). A colour game does not start on a mono screen, so check `display_class()` and pick the mode as the template does. In mono mode colours become grey levels with ordered dithering. Draw important text in colour 0 (black) or 7 (white), because mid colours dither into a mesh.
- When the player presses HOME, `arc::running()` turns false. Return from `game_main`; the system stops a game that has not returned after 0.5 s. Commit important saves as you play so that a forced exit cannot discard them.

## 3. Buttons

```cpp
if (arc::held(ARC_BTN_LEFT)) x--;          // held down
if (arc::pressed(ARC_BTN_A)) jump();       // just pressed (one frame)
if (arc::released(ARC_BTN_B)) ...;         // just released
sys->set_repeat(300, 80);                  // auto-repeat after 300 ms, then every 80 ms
if (arc::repeat(ARC_BTN_DOWN)) menu++;     // pressed or repeated
uint16_t f = sys->button_frames(ARC_BTN_A); // frames held
```

Buttons: `ARC_BTN_UP DOWN LEFT RIGHT A B`. HOME belongs to the system.

## 4. Drawing

```cpp
arc::clear(1);
arc::fillRect(0, 100, 160, 20, 3);
arc::circle(80, 60, 10, 10);
arc::sprite(hero, frame, x, y, flip ? ARC_FLIP_X : 0);
arc::camera(scroll_x, 0);           // offset for sprites and tilemaps
arc::tilemap(level1, 0, 0);
arc::camera(0, 0);                  // HUD without the offset
```

Colours are palette indexes. The default 16-colour palette: 0 black, 1 dark blue, 2 purple, 3 dark green, 4 brown, 5 dark grey, 6 light grey, 7 white, 8 red, 9 orange, 10 yellow, 11 green, 12 sky blue, 13 lavender, 14 pink, 15 peach. Set your own with `sys->gfx_palette()`. Swap a colour (an enemy flashing, say) with `sys->gfx_remap(from, to)`.

## 5. Text and translations

```cpp
arc::font(ARC_FONT_MAIN);                                    // 5×7; also SMALL and LARGE
arc::text("Score: 10", 2, 2, 7);
arc::text(arc::tr(text, TEXT_TITLE), 80, 4, 7, ARC_ALIGN_CENTER);
sys->text_box(long_text, 4, 20, 152, 7, ARC_ALIGN_LEFT);    // word wrap
```

Strings come from `strings.json` (see [Assets](assets.md)). `tr` returns the string in the system language, or English when there is no translation.

## 6. Sound

```cpp
arc::note(0, ARC_WAVE_SQUARE, 660, 10, 60);  // channel 0, square, 660 Hz, volume 10/15, 60 ms
sys->snd_sample(2, &boom, 12);               // a short sample on channel 2
arc::music(theme);                           // a tracker song from the assets
```

There are 4 channels. A console with only a piezo plays channel 0, so put the important sounds there. With no speaker at all, everything still runs, silently.

## 7. Saves

```cpp
uint32_t best = 0;
arc::saveRead("best", best);  // false if absent or unreadable
if (!arc::saveWrite("best", best)) { /* Show a save error. */ }
```

The template uses an atomic named save for its high score. In C, use
`arc_save_write` and `named_save_read` through `SystemApi`.

Named saves have no fixed per-game quota or record count. For large saves, stream chunks instead of holding the whole save in RAM. See [Saves](api.md#saves) for reading, listing, deleting and committing streamed saves.

## 8. On the console

```bash
arclet build games/jumper                                 # signed .arc + memory report
arclet run games/jumper --port /dev/ttyUSB0              # try the game on a developer board
```
