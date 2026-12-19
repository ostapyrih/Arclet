// Use the demo entry point with a scripted clock; test the same pickup sweep
// used in its draw loop, not a second implementation in the test.
#include "../../build/toolchain/sdk/sdk/examples/firefly-hollow/hollow.cpp"
#include <cassert>
#include "fake_sys.h"
#include <initializer_list>

const ArcSys *arc_sys;

namespace {
unsigned index = 0, dash_ms = 0;
int score = -1;
uint16_t held = 0;
bool mono = false;

void play(bool mono_display, uint32_t tail) {
  index = 0;
  held = 0;
  score = -1;
  dash_ms = tail;
  mono = mono_display;
  static FakeSys api;
  arc_sys = &api.sys;
  api.display.info = [](ArcDisplayInfo *d) {
    *d = {};
    d->panel = mono ? ARC_PANEL_MONO : ARC_PANEL_COLOR;
    d->w = mono ? 128 : 320;
    d->h = mono ? 64 : 240;
  };
  api.display.choose = [](const ArcCanvasRequest *r, ArcCanvasMode *m) -> int32_t {
    assert(r->min_w == 128 && r->min_h == 64 && r->max_w == 160 && r->max_h == 120);
    *m = {};
    m->w = mono ? 128 : 160;
    m->h = mono ? 64 : 120;
    m->scale = mono ? 1 : 2;
    return 0;
  };
  api.display.open = [](const ArcCanvasMode *m) -> int32_t { return m->w == (mono ? 128 : 160) ? 0 : -1; };
  api.gfx.palette = [](uint32_t, uint32_t, const uint16_t *) {};
  api.gfx.mono_map = [](const uint8_t *) {};
  api.core.set_frame_rate = [](uint32_t fps) { assert(fps == 30); };
  api.gfx.width = [] { return mono ? 128 : 160; };
  api.gfx.height = [] { return mono ? 64 : 120; };
  api.core.should_exit = [] { return int(index == 13); };
  api.core.next_frame = []() -> uint32_t {
    const unsigned frame = index++;
    held = frame < 4 ? ARC_BTN_RIGHT : frame < 12 ? ARC_BTN_DOWN : ARC_BTN_DOWN | ARC_BTN_B;
    return frame < 12 ? 33 : dash_ms;
  };
  api.input.held = [] { return held; };
  api.input.pressed = []() -> uint16_t { return 0; };
  api.core.frame_count = []() -> uint32_t { return index; };
  api.gfx.camera = [](int, int) {};
  api.gfx.image = [](const ArcSprite *) -> int32_t { return 1; };
  api.gfx.tilemap = [](int32_t, const ArcTilemap *, int, int) {};
  api.gfx.draw = [](int32_t, uint32_t, int, int, uint32_t) {};
  api.gfx.fill_rect = [](int, int, int, int, uint32_t) {};
  api.text.draw = [](const char *text, int, int, uint32_t, uint32_t) { score = text[0] - '0'; return 0; };
  api.gfx.end_frame = [] {};
  assert(game_main(&api.sys) == 0);
  assert(score == 1);
}
}  // namespace

int main() {
  for (uint32_t dt : {33u, 50u, 70u}) {
    play(false, dt);
    play(true, dt);
  }
  Rect from{40, 40, 8, 8}, to = from;
  assert(arc::d2::move(world, to, 120, 0, solid) && to.x == 56);
  assert(collectsAlongPath(from, to, {49, 40, 4, 8}));
  assert(!collectsAlongPath(from, to, {64, 40, 8, 8})); // Only touching the wall edge.
  assert(!collectsAlongPath(from, to, {80, 40, 8, 8})); // A commanded but untraveled part.
  from = {32, 48, 8, 8};
  to = from;
  assert(arc::d2::move(world, to, 16, 32, solid) && to.x == 48 && to.y == 80);
  assert(collectsAlongPath(from, to, {42, 48, 4, 4})); // X leg.
  assert(collectsAlongPath(from, to, {53, 62, 4, 4})); // Y leg.
  assert(!collectsAlongPath(from, to, {32, 72, 8, 8})); // Inside the AABB, off both legs.
  assert(collectsAlongPath(to, from, {32, 72, 8, 8})); // Reversed route: Y leg uses x=32.
  assert(collectsAlongPath(from, from, from)); // A stationary overlapping pickup.
}
