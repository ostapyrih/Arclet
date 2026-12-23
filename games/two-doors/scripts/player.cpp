// Runs and jumps, collects coins. See door.cpp for the way out.
#include "scene_data.h"

namespace {
using namespace arc::scene;

int fall = 0;  // vertical speed, pixels per frame

void create(World &w, Actor &a) {
  a.state = w.carry;  // coins from the previous level
  fall = 0;
  w.arrive(a);
}

void update(World &w, Actor &a) {
  const int step = int(arc::held(ARC_BTN_RIGHT)) - int(arc::held(ARC_BTN_LEFT));
  if (step) a.flip = step < 0;
  w.move(a, step * a.integer("speed"), 0);

  if (arc::pressed(ARC_BTN_A) && w.grounded(a)) {
    fall = -a.integer("jump");
    play(a.sound("jump_sound"));
  }
  if (w.move(a, 0, fall)) fall = 0;
  if (fall < 6) ++fall;
  if (a.y > w.level->height + 20) w.restart();  // fell: the level again
}

void contact(World &w, Actor &a, Actor &other) {
  if (!other.is(game_scripts::Coin)) return;
  a.state += other.integer("worth");
  w.remove(other);
}
}  // namespace

const Behaviour game_scripts::Player = {create, update, contact};
