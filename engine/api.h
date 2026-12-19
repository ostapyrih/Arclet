// The ABI 1.0 host a module starts with (abi.h): the interface tables, built from the
// portable engine plus a few platform hooks. The firmware (os/kernel/runner.cpp) and the
// simulator (os/sim) each provide a Platform.
#pragma once
#include <arclet/system_api.h>

#include "engine/gfx.h"
#include "engine/service_ops.h"

#ifndef ARC_BTN_CORE
#define ARC_BTN_CORE (ARC_BTN_DPAD | ARC_BTN_A | ARC_BTN_B) /* the six buttons every board has */
#endif

namespace arclet::engine {

struct Platform {
  const char *version;
  uint8_t panel = ARC_PANEL_COLOR;   // ARC_PANEL_*
  uint16_t panel_w = 0, panel_h = 0; // panel pixels
  uint32_t (*millis)();
  uint32_t (*micros)();
  void (*delay_ms)(uint32_t ms);
  uint32_t (*random32)();
  void (*log)(const char *msg);
  uint16_t (*buttons)();          // held game buttons (ARC_BTN_*), debounced; HOME is the system's
  void (*input_info)(ArcInputInfo *out);  // what can be pressed now; NULL = every button, no axes
  int16_t (*stick)(uint32_t axis);
  bool (*pointer)(int16_t *x, int16_t *y);  // panel coordinates while touched; NULL = no pointer
  void (*present_mono)(const uint8_t *frame);  // 1 KB Arduboy layout; copies or holds until next call
  void (*present_frame)(const FrameRef &f);    // canvas frame; may hold f until the next call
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
  const ArcInterface *(*system_app)();  // the system interface for a system app; NULL otherwise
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
  // The kernel's service calls (service_ops.h); NULL = none on this platform.
  int32_t (*service)(int32_t operation, uint32_t argument, ArcLocal *info);
  int32_t (*named_save_read)(const char *, uint32_t, void *, uint32_t);
  int32_t (*named_save_list)(uint32_t, ArcSaveEntry *);
  int32_t (*named_save_delete)(const char *);
  int32_t (*named_save_begin)(const char *, uint32_t);
  int32_t (*named_save_append)(const void *, uint32_t);
  int32_t (*named_save_finish)(int);
};

void bind(const Platform &p);
// What a module's __arc_entry gets.
const ArcHost &host();
// The same interfaces bound for the firmware's own code (the launcher, system screens);
// the 3D interface is missing here, it belongs to the game that has a driver.
const ArcSys &sys();
// The version query() answers for `id` now, 0 = none: the admission rule's view (fit.h).
uint16_t interfaceVersion(uint16_t id);
// The interfaces this engine has, whatever the running module (for the Store's profile).
uint16_t interfaceVersionOffered(uint16_t id);

// System side of a game's life
void beginGame();       // fresh engine state before the module starts
void endGame();         // free canvas, stop sound, after the game is gone
void waitFrame();       // the display has finished reading the presented canvas
int beginUi(int panel_w, int panel_h);  // canvas for the launcher or a system app
int beginUi();
void presentMono(const uint8_t *page);  // a 128x64 page-layout bitmap, straight to a mono panel                         // the same for this panel (128x64 on a mono one)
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

// The canvas mode display->choose() gives for a request on a panel (exposed for tests).
int32_t chooseCanvas(const ArcCanvasRequest &request, uint8_t panel, int panel_w, int panel_h, size_t memory,
                     ArcCanvasMode &out);

}  // namespace arclet::engine
