// Use the demo entry point with a scripted clock; test the same pickup sweep
// used in its draw loop, not a second implementation in the test.
#include "../examples/firefly-hollow/hollow.cpp"
#include <cassert>
#include <initializer_list>

const SystemApi *arc_sys;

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
  SystemApi api{};
  arc_sys = &api;
  api.display_class = []() -> uint32_t { return mono ? ARC_DISPLAY_MONO : ARC_DISPLAY_COLOR; };
  api.gfx_begin = [](uint32_t mode) { assert(mode == (mono ? ARC_GFX_MONO : ARC_GFX_COLOR16)); return 0; };
  api.gfx_palette = [](uint32_t, uint32_t, const uint16_t *) {};
  api.gfx_mono_map = [](const uint8_t *) {};
  api.set_frame_rate = [](uint32_t fps) { assert(fps == 30); };
  api.gfx_width = [] { return mono ? 128 : 160; };
  api.gfx_height = [] { return mono ? 64 : 120; };
  api.should_exit = [] { return int(index == 13); };
  api.next_frame = []() -> uint32_t {
    const unsigned frame = index++;
    held = frame < 4 ? ARC_BTN_RIGHT : frame < 12 ? ARC_BTN_DOWN : ARC_BTN_DOWN | ARC_BTN_B;
    return frame < 12 ? 33 : dash_ms;
  };
  api.buttons_held = [] { return held; };
  api.buttons_pressed = []() -> uint16_t { return 0; };
  api.frame_count = []() -> uint32_t { return index; };
  api.gfx_camera = [](int, int) {};
  api.gfx_image = [](const ArcSprite *) -> int32_t { return 1; };
  api.gfx_tilemap = [](int32_t, const ArcTilemap *, int, int) {};
  api.gfx_draw = [](int32_t, uint32_t, int, int, uint32_t) {};
  api.gfx_fill_rect = [](int, int, int, int, uint32_t) {};
  api.text_draw = [](const char *text, int, int, uint32_t, uint32_t) { score = text[0] - '0'; return 0; };
  api.gfx_end_frame = [] {};
  assert(game_main(&api) == 0);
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
