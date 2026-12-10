// Builds the SystemApi table from the portable engine plus a few platform hooks.
// The firmware (os/kernel/runner.cpp) and the simulator (studio/simulator) each provide a Platform.
#pragma once
#include <arclet/system_api.h>

#include "engine/gfx.h"

namespace arclet::engine {

struct Platform {
  const char *version;
  uint32_t display_class;  // ARC_DISPLAY_*
  uint32_t (*millis)();
  uint32_t (*micros)();
  void (*delay_ms)(uint32_t ms);
  uint32_t (*random32)();
  void (*log)(const char *msg);
  uint16_t (*buttons)();          // held game buttons (ARC_BTN_*), debounced; HOME is the system's
  uint32_t (*input_sources)();
  int16_t (*stick)(uint32_t axis);
  void (*present_mono)(const uint8_t *frame);  // 1 KB Arduboy layout; copies or holds until next call
  void (*present_frame)(const FrameRef &f);    // canvas frame; may hold f until the next call
  int32_t (*save_get)(const char *name, void *buf, uint32_t size);
  int32_t (*save_set)(const char *name, const void *buf, uint32_t size);
  int32_t (*save_erase)(const char *name);
  int (*language)();
  int (*battery)();
  void (*rumble)(uint32_t ms);
  const ArcCaps *(*caps)();
};

void bind(const Platform &p);
const SystemApi &api();

// System side of a game's life
void beginGame();       // fresh engine state before game_main
void endGame();         // free canvas, stop sound, after the game is gone
void requestExit();     // HOME / exit_to_launcher: should_exit() and an EXIT event
bool exitRequested();
void pushEvent(int ev); // ARC_EVENT_PAUSE / RESUME

}  // namespace arclet::engine
