// While the hero stands in the door, up opens the scene of the object `to`
// and takes the coins there.
#include "scene_data.h"

namespace {
using namespace arc::scene;

void stay(World &w, Actor &a, Actor &other) {
  if (other.is(game_scripts::Player) && arc::pressed(ARC_BTN_UP)) w.go(a.spot("to"), other.state);
}
}  // namespace

const Behaviour game_scripts::Door = {nullptr, nullptr, nullptr, stay};
