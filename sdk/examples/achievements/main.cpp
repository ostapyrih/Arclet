#include "achievements.h"
#include <stdio.h>

extern "C" int game_main(const SystemApi *sys) {
  const bool mono = sys->display_class() == ARC_DISPLAY_MONO;
  if (sys->gfx_begin(mono ? ARC_GFX_MONO : ARC_GFX_COLOR16)) return -1;
  arc::frameRate(30);
  int taps = 0;
  arc::saveRead("taps", taps);
  achievements::a_start.unlock();
  achievements::a_five.progress(taps);
  while (arc::running()) {
    arc::nextFrame();
    if (arc::pressed(ARC_BTN_A) && taps < 5) {
      arc::saveWrite("taps", ++taps);
      achievements::a_five.progress(taps);
    }
    char line[24];
    snprintf(line, sizeof line, "A   %d / 5", taps);
    arc::clear(0);
    arc::text(line, arc::width()/2, 24, mono ? 1 : 7, ARC_ALIGN_CENTER);
    arc::endFrame();
  }
  return 0;
}
