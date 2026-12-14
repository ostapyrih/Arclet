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
  // online (spec 7.4); NULL = no network on this platform
  int (*net_status)();
  uint32_t (*time_unix)();
  int32_t (*http_get)(const char *url, void *buf, uint32_t size, int32_t *status);
  int32_t (*content_save)(const char *name, const void *data, uint32_t size);
  int32_t (*content_load)(const char *name, uint32_t offset, void *buf, uint32_t size);
  int32_t (*content_size)(const char *name);
  int32_t (*content_erase)(const char *name);
  const void *(*system_app)();  // NULL = no system apps on this platform
  void (*wait_frame)();
  bool (*memory_active)();
  void *(*memory_alloc)(size_t, int);
  void *(*memory_resize)(void *, size_t, int);
  void (*memory_free)(void *);
  void (*memory_stats)(ArcMemoryStats *);
  uint32_t (*resource_size)();
  int32_t (*resource_read)(uint32_t, void *, uint32_t);
  const uint8_t *(*resource_map)();
  void (*critical_game_call)(bool entering);
  int32_t (*achievement)(const char *code, const char *title, uint32_t goal, uint32_t progress);
  int32_t (*local)(int32_t operation, uint32_t argument, ArcLocal *info);
  int32_t (*named_save_read)(const char *, uint32_t, void *, uint32_t);
  int32_t (*named_save_list)(uint32_t, ArcSaveEntry *);
  int32_t (*named_save_delete)(const char *);
  int32_t (*named_save_begin)(const char *, uint32_t);
  int32_t (*named_save_append)(const void *, uint32_t);
  int32_t (*named_save_finish)(int);
};

void bind(const Platform &p);
const SystemApi &api();

// System side of a game's life
void beginGame();       // fresh engine state before game_main
void endGame();         // free canvas, stop sound, after the game is gone
int beginUi(int panel_w, int panel_h);  // canvas for the launcher or a system app
// Keeps HOME from deleting the game task while a system call owns resources.
struct CriticalGameCall {
  CriticalGameCall();
  ~CriticalGameCall();
  CriticalGameCall(const CriticalGameCall &) = delete;
  CriticalGameCall &operator=(const CriticalGameCall &) = delete;
};
// A system screen (title + text) in place of the game's picture; the game's canvas is kept
// and comes back with its next frame. Called from the game task, e.g. while it is paused.
void showSystemScreen(const char *title, const char *text);
void requestExit();     // HOME / exit_to_launcher: should_exit() and an EXIT event
bool exitRequested();
void pushEvent(int ev); // ARC_EVENT_PAUSE / RESUME

}  // namespace arclet::engine
