// arc::ui: the screens of Arclet's own apps (spec 6.5), drawn over the System API with the
// system's look on colour and mono displays. One copy lives in the firmware; apps call it
// through system/ui_api.h (os/system/link/ui_link.cpp). No heap, no std::string. Games use
// arc::game_ui from the public SDK instead.
//
// A whole screen (list, dialog, keyboard) runs its own frame loop and returns. HOME ends
// any screen as "back", and closing() is true from then on: return from game_main.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <arclet/system_api.h>

#include "system/system_app.h"
#include "system/touch.h"

namespace arc::ui {

// Call once, first. False = not running as a system app, or on an OS without this API.
bool begin(const ArcSys *sys);
const ArcSys &system();   // the same API games draw with
const ArcSystemApi &api();
ArcSystemState state();
bool closing();
const char *tr(const char *en, const char *uk);  // by the system language, as of the last frame
void wipe(void *secret, size_t size);            // not optimized away

struct Look {
  int w, h, bar_h, row_h, pad;
  bool mono, compact;
  // palette indexes
  uint32_t bg, fg, dim, sel_bg, sel_fg, warn, panel, accent;
  const ArcFont *font, *small;
};
const Look &look();

// ---- one frame: frame(title) ... draw ... S.gfx_end_frame()
uint32_t navigation();          // this frame's UP/DOWN/LEFT/RIGHT/A/B; directions repeat.
                                // A tap on the title is B.
Touch &touch();                 // this frame's finger; the whole screens below handle theirs
void frame(const char *title);  // clears the canvas and draws the status bar
void box(int x, int y, int w, int h, int radius, uint32_t color);
void outline(int x, int y, int w, int h, int radius, uint32_t color, uint32_t inside);
// Cuts UTF-8 text to max_w pixels of the current font, ending in "..". Returns out.
const char *fit(const char *text, int max_w, char *out, size_t size);
void progress(int x, int y, int w, int percent);
const char *sizeText(uint32_t bytes, char *out, size_t size);  // "12 KB", "1.5 MB"

// A game's tile: its 16x16 RGB332 icon, or a coloured square with its initials. A game
// that cannot be played here gets a red dot.
void tile(const char *id, const char *title, const uint8_t *icon, bool playable, int x, int y, int size,
          bool selected);

// ---- whole screens
struct Row {
  const char *label = "";
  const char *value = nullptr;  // right-aligned
  bool enabled = true;          // false: dimmed, A does nothing
  bool info = false;            // a line to read: the cursor skips it
  bool adjustable = false;      // LEFT/RIGHT (and A) change the value
  char text[48] = "";           // room for a formatted value or label
};
// Rows are asked for by number while the list draws, so their count has no limit.
struct List {
  const char *title;
  void *ctx;
  int (*count)(void *ctx);
  void (*row)(void *ctx, int i, Row &out);
  void (*adjust)(void *ctx, int i, int direction) = nullptr;
  const char *(*message)(void *ctx) = nullptr;  // above the rows
  const char *empty = "";
};
constexpr int kBack = -1;
int list(const List &list, int &selected);  // the chosen row, or kBack

int dialog(const char *title, const char *message, const char *const *buttons, int count, int selected = 0);
void notice(const char *title, const char *message);
// Choices and "Back". The choice, or kBack.
int choose(const char *title, const char *const *choices, int count, int selected = 0);
bool confirm(const char *title, const char *question);  // starts on "No"

enum KeyboardFlags : uint32_t {
  kHidden = 1,    // a password: stars, and never Cyrillic
  kCyrillic = 2,  // two more pages
  kKeep = 4,      // start from what is in text
};
// Types into text (size bytes with the final 0). False = cancelled, text is unchanged.
bool keyboard(const char *title, const char *prompt, char *text, size_t size, uint32_t flags = 0);

// The system's Wi-Fi screen: networks nearby, a password, joining, forgetting. Needs the
// wifi permission.
void wifi();

// One frame of a job: a title, what is being done and 0..100 with a hint below. Below 0 =
// no bar; the message may then take several lines.
void working(const char *title, const char *message, int percent, const char *hint = nullptr);

}  // namespace arc::ui
