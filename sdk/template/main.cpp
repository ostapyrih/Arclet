// A new Arclet game: graphics, input, sound and saves in one small file.
// Build and run:  ./arclet run games/<id>            (emulator; add --port for USB)
//                 ./arclet build games/<id>          (.arc module for the console)
#include <arclet/arclet.h>
#include <stdio.h>

#include "assets.h"  // made from assets.json by the asset converter

extern "C" int game_main(const SystemApi *sys) {
  // Colour canvas 160x120 on colour consoles, 128x64 mono (dithered) on mono ones.
  const bool mono = sys->display_class() == ARC_DISPLAY_MONO;
  if (sys->gfx_begin(mono ? ARC_GFX_MONO : ARC_GFX_COLOR16) != 0) return -1;
  const int W = arc::width(), H = arc::height(), ground = H - 10;
  arc::frameRate(30);

  uint32_t best = 0;  // saved between runs
  arc::saveRead("best", best);

  int x = W / 2 - 6, y = ground - 12, vy = 0;
  uint32_t jumps = 0;
  while (arc::running()) {
    arc::nextFrame();
    // input
    if (arc::held(ARC_BTN_LEFT) && x > 0) x -= 2;
    if (arc::held(ARC_BTN_RIGHT) && x < W - 12) x += 2;
    if (arc::pressed(ARC_BTN_A) && y == ground - 12) {
      vy = -7;
      jumps++;
      arc::note(0, ARC_WAVE_SQUARE, 660, 10, 60);  // sound effect on channel 0
      if (jumps > best) { best = jumps; arc::saveWrite("best", best); }
    }
    if (arc::pressed(ARC_BTN_B)) arc::music(jingle);
    // physics
    y += vy;
    vy += 1;
    if (y >= ground - 12) { y = ground - 12; vy = 0; }

    // drawing
    arc::clear(mono ? 0 : 12);
    arc::fillRect(0, ground, W, H - ground, mono ? 7 : 3);
    arc::font(ARC_FONT_MAIN);
    arc::text(arc::tr(text, TEXT_TITLE), W / 2, 4, 7, ARC_ALIGN_CENTER);
    arc::font(ARC_FONT_SMALL);
    arc::text(arc::tr(text, TEXT_HINT), W / 2, 15, 7, ARC_ALIGN_CENTER);
    char line[40];
    snprintf(line, sizeof line, "%s %u", arc::tr(text, TEXT_BEST), unsigned(best));
    arc::text(line, 2, 24, 7);
    arc::sprite(hero, vy < 0 ? 1 : 0, x, y);
    arc::endFrame();
  }
  return 0;
}
