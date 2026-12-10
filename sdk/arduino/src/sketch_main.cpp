// game_main for Arduino-style sketches: setup() once, loop() until HOME.
// Sketches that block inside loop() (title screens waiting for a button) never get
// back here; the system stops those after a grace period (os/core/loader/game_runner.cpp).
#include <Arduino.h>

extern "C" int game_main(const SystemApi *sys) {
  setup();
  while (!sys->should_exit()) loop();
  return 0;
}
