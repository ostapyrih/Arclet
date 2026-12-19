// Host-only tests: use a stub ArcSys to observe drawing calls.
#include <arclet/arclet_2d.h>
#include <cassert>
#include "fake_sys.h"

using namespace arc::d2;

namespace {
ActorSprite calls[4];
size_t calls_count = 0;
Camera camera_call{};
}

const ArcSys *arc_sys;

int main() {
  static FakeSys api;
  arc_sys = &api.sys;
  api.gfx.draw = [](int32_t image, uint32_t frame, int x, int y, uint32_t flags) {
    assert(calls_count < 4);
    calls[calls_count++] = {image, frame, x, y, 0, flags};
  };
  api.gfx.camera = [](int x, int y) { camera_call = {x, y}; };
  Animation a{3, 100};
  a.advance(99);
  assert(a.frame == 0);
  a.advance(201);
  assert(a.frame == 0 && a.remainder == 0);
  a.advance(460);
  assert(a.frame == 1 && a.remainder == 60);
  a.advance(UINT32_MAX);
  assert(a.frame == ((460ULL + UINT32_MAX) / 100) % 3);
  assert(a.remainder == (460ULL + UINT32_MAX) % 100);
  a.reset();
  assert(!a.frame && !a.remainder);
  Animation stopped{2, 0};
  stopped.advance(10);
  assert(!stopped.frame);

  // A non-square tile ensures the two axes aren't accidentally interchanged.
  constexpr uint8_t cells[] = {0, 0, 1, 0, 0,
                               0, 0, 1, 0, 0,
                               0, 0, ARC_NO_COLOR, 0, 0,
                               0, 0, 0, 0, 0};
  constexpr ArcSprite tile{8, 6, 4, ARC_NO_COLOR, 2, nullptr};
  const ArcTilemap map{5, 4, tile.w, tile.h, cells};
  auto wall = [](uint8_t id) { assert(id != ARC_NO_COLOR); return id == 1; };
  Rect body{0, 0, 5, 8};
  assert(move(map, body, 33, 6, wall) && body.x == 11 && body.y == 6);
  assert(!move(map, body, 1, 0, wall));  // overlaps wall only on the upper edge
  assert(move(map, body, 1, 6, wall) && body.x == 11 && body.y == 12);
  assert(move(map, body, 10, 0, wall) && body.x == 21);
  assert(!move(map, body, 0, -12, wall));
  assert(move(map, body, INT32_MAX, INT32_MIN, wall) && body.x == 35 && body.y == 0);
  assert(move(map, body, INT32_MIN, 0, wall) && body.x == 24);
  body = {16, 12, 8, 6};
  assert(move(map, body, 0, 20, wall) && body.y == 18);
  assert(move(map, body, 0, -18, wall) && body.y == 12);
  body = {0, 12, 40, 6};
  assert(!move(map, body, 0, -1, wall));  // wall inside, not at either corner
  assert(!move(ArcTilemap{}, body, 1, 0, wall));
  body = {-1, 0, 4, 4};
  assert(!move(map, body, 1, 0, wall));

  Camera camera = follow(map, {0, 0, 8, 6}, 20, 10);
  assert(camera.x == 0 && camera.y == 0);
  camera = follow(map, {16, 12, 8, 6}, 20, 10);
  assert(camera.x == 10 && camera.y == 10);
  camera = follow(map, {32, 18, 8, 6}, 20, 10);
  assert(camera.x == 20 && camera.y == 14);
  camera = follow(map, {32, 18, 8, 6}, 128, 64);
  assert(camera.x == 0 && camera.y == 0);

  const ArcTilemap outdoors{32, 32, tile.w, tile.h, nullptr};
  follow(outdoors, {120, 80, 8, 8}, 128, 64).apply();
  assert(camera_call.x == 60 && camera_call.y == 52);
  follow(outdoors, {120, 80, 8, 8}, 160, 120).apply();
  assert(camera_call.x == 44 && camera_call.y == 24);
  follow(outdoors, {248, 186, 8, 6}, 128, 64).apply();
  assert(camera_call.x == 128 && camera_call.y == 128);
  follow(outdoors, {248, 186, 8, 6}, 160, 120).apply();
  assert(camera_call.x == 96 && camera_call.y == 72);

  ActorSprite batch[] = {
      {5, 1, 21, 4, 17, ARC_FLIP_X}, {5, 0, 9, 7, 9},
      {5, 0, 15, 2, 17}, {0, 0, 99, 99, 0},
  };
  drawActors(nullptr, 0);
  drawActors(batch, 4);
  assert(calls_count == 3 && calls[0].x == 9 && calls[1].x == 21 && calls[2].x == 15);
  assert(calls[1].image == 5 && calls[1].frame == 1 && calls[1].y == 4 && calls[1].flags == ARC_FLIP_X);

  // Subpixel movement agrees when a frame is split, including signed deltas.
  constexpr uint8_t open_cells[20] = {};
  const ArcTilemap open{5, 4, tile.w, tile.h, open_cells};
  Rect fast{10, 10, 4, 4}, split = fast;
  Motion one_step, many_steps;
  assert(one_step.step(open, fast, 60, -35, 100, wall));
  for (int i = 0; i < 10; ++i) many_steps.step(open, split, 60, -35, 10, wall);
  assert(fast.x == 16 && fast.y == 7 && split.x == fast.x && split.y == fast.y);
  assert(one_step.step(open, fast, 0, -35, 20, wall) && fast.y == 6);
  assert(many_steps.step(open, split, 0, -35, 20, wall) && split.y == fast.y);
  assert(one_step.step(open, fast, 0, 35, 35, wall) && fast.y == 7);
  one_step.reset();
  assert(!one_step.step(open, fast, 0, 35, 25, wall));

  body = {1, 1, 5, 4};
  Motion dash;
  assert(dash.step(map, body, 900, 101, 55, wall) && body.x == 11 && body.y == 6);
  // The blocked X axis lost its carry; the unblocked Y axis retained its own.
  assert(dash.step(map, body, -500, 101, 2, wall) && body.x == 10 && body.y == 6);
  assert(dash.step(map, body, 0, 101, 3, wall) && body.x == 10 && body.y == 7);
  assert(dash.step(open, body, INT32_MAX, INT32_MIN, UINT32_MAX, wall) && body.x == 35 && body.y == 0);

  // Contact on a fractional-only step, at the world edge and at a tile.
  body = {0, 0, 5, 4};
  dash.reset();
  assert(!dash.step(map, body, -10, 0, 90, wall) && !dash.active());
  assert(dash.step(map, body, 10, 0, 100, wall) && body.x == 1 && dash.active());
  body = {11, 0, 5, 4};
  dash.reset();
  assert(!dash.step(map, body, 10, 0, 90, wall) && !dash.active());
  assert(dash.step(map, body, -10, 0, 100, wall) && body.x == 10);
  // A full step exactly reaches the obstacle; its fractional tail must stop.
  assert(dash.step(map, body, 10, 0, 190, wall) && body.x == 11);
  assert(dash.step(map, body, -10, 0, 100, wall) && body.x == 10);
  // Slide Y out of the solid row, retaining Y's fraction but not X's tail.
  body = {11, 8, 5, 4};
  dash.reset();
  assert(dash.step(map, body, 9, 45, 99, wall) && body.x == 11 && body.y == 12);
  assert(dash.step(map, body, -10, 45, 13, wall) && body.y == 13);
  assert(dash.step(map, body, -10, 0, 87, wall) && body.x == 10);

  // 10 px/s needs several frames per pixel, but the sprite still advances
  // on the intended 110 ms cadence and resets when input stops.
  body = {1, 0, 4, 4};
  dash.reset();
  Animation walk{2, 110};
  int rollup = 0, empty_steps = 0, nonidle_frames = 0;
  for (int i = 0; i < 30; ++i) {
    const uint32_t dt = i % 3 == 1 ? 34 : 33;
    rollup += dt;
    if (!dash.step(open, body, 10, 0, dt, wall)) ++empty_steps;
    assert(dash.active());
    walk.advance(dt);
    assert(walk.frame == (rollup / 110) % 2);
    if (walk.frame) ++nonidle_frames;
  }
  assert(body.x == 11 && rollup == 1000 && empty_steps == 20 && nonidle_frames > 0);
  assert(!dash.step(open, body, 0, 0, 33, wall) && !dash.active());

  // X hits the wall before Y slides away; the final pose is no longer touching it.
  body = {0, 7, 5, 4};
  MoveResult slide = moveContacts(map, body, 100, 8, wall);
  assert(slide.dx == 11 && slide.dy == 8 && slide.hit == ContactRight && !slide.touching);
  body = {18, 19, 4, 4};
  MoveResult ceiling = moveContacts(map, body, 0, -20, wall);
  assert(ceiling.dx == 0 && ceiling.dy == -7 && ceiling.hit == ContactCeiling &&
         ceiling.touching == ContactCeiling && !ceiling.grounded());

  constexpr uint8_t platform_cells[25] = {0, 0, 0, 0, 0,
                                          0, 0, 0, 0, 0,
                                          0, 0, 1, 0, 0,
                                          0, 0, 0, 0, 0,
                                          0, 0, 0, 0, 0};
  const ArcSprite square{8, 8, 4, ARC_NO_COLOR, 2, nullptr};
  const ArcTilemap platform{5, 5, square.w, square.h, platform_cells};
  body = {12, 12, 4, 4};
  assert(!grounded(platform, body, wall));  // Only right/bottom corner touches.
  ++body.x;
  assert(grounded(platform, body, wall));  // One pixel of overlap is enough.
  MoveResult idle = moveContacts(platform, body, 0, 0, wall);
  assert(!idle.moved() && !idle.hit && idle.grounded());
  MoveResult ledge = moveContacts(platform, body, -1, 0, wall);
  assert(ledge.dx == -1 && ledge.dy == 0 && !ledge.hit && !ledge.grounded());
  body = {16, 0, 4, 4};
  MoveResult landing = moveContacts(platform, body, 0, 12, wall);
  assert(landing.dy == 12 && landing.hit == ContactFloor && landing.grounded());
  body.y = 0;
  landing = moveContacts(platform, body, 0, INT32_MAX, wall);
  assert(landing.dy == 12 && landing.touching == ContactFloor);

  Motion resolve;
  MoveResult tiny = resolve.stepContacts(platform, body, 0, 8, 31, wall);
  assert(!tiny.moved() && tiny.hit == ContactFloor && tiny.grounded());
  tiny = resolve.stepContacts(platform, body, 0, 8, 0, wall);
  assert(!tiny.hit && tiny.grounded());
  MoveResult jump = resolve.stepContacts(platform, body, 0, -10, 100, wall);
  assert(jump.dy == -1 && !jump.hit && !jump.grounded());

  body = {0, 36, 4, 4};
  assert(contacts(platform, body, wall) == (ContactLeft | ContactFloor));
  assert(grounded(platform, body, wall));
  assert(!contacts(platform, Rect{0, 0, 0, 1}, wall));
  assert(!grounded(ArcTilemap{}, body, wall));
  MoveResult border = moveContacts(platform, body, INT32_MIN, 500, wall);
  assert(!border.moved() && border.hit == (ContactLeft | ContactFloor));
}
