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

// The look: "Night Dock" on colour displays, "Mono Dock" on 1-bit ones. A navy bar with the
// title and the indicators, the body, and a footer that says what the buttons do.
struct Look {
  int w, h, bar_h, foot_h, row_h, pad;
  bool mono, compact;
  // palette indexes
  uint32_t bg, fg, dim, line, panel, accent, good, warn, sel_fg;  // sel_fg: on a filled accent
  const ArcFont *font, *small, *large;  // small has capitals only
};
const Look &look();

// 12x10 pictures, see icons.cpp.
enum Icon : uint8_t {
  kNoIcon, kPlay, kGames, kStore, kId, kFriends, kChat, kSettings, kPlayer, kWifi, kVolume, kSun, kTheme, kLanguage,
  kClock, kUpdate, kStorage, kCard, kInfo, kReset, kAward, kPen, kIcons
};
constexpr int kIconW = 12, kIconH = 10;
enum Tone : uint8_t { kPlain, kGood, kAccent, kWarn };

// ---- one frame: frame(title) ... draw ... footer() ... S.gfx_end_frame()
uint32_t navigation();          // this frame's UP/DOWN/LEFT/RIGHT/A/B; directions repeat.
                                // A tap on the title is B.
Touch &touch();                 // this frame's finger; the whole screens below handle theirs
void frame(const char *title, bool clock = false);  // clears the canvas and draws the top bar
void footer(const char *hints);                     // "A OPEN   B BACK"
const char *hints(const char *verb);                // that text for an A that does `verb`; nullptr = B only
int bottom();                                       // where the footer starts
void box(int x, int y, int w, int h, int radius, uint32_t color);
void outline(int x, int y, int w, int h, int radius, uint32_t color, uint32_t inside);
void selection(int x, int y, int w, int h);  // behind the chosen row, card or button
void icon(int icon, int x, int y, int scale, uint32_t color);
void button(const char *label, int x, int y, int w, bool on);  // buttonHeight() tall
int buttonHeight();
// Text in the small font. Returns its width.
int small(const char *text, int x, int y, uint32_t color, uint32_t align = ARC_ALIGN_LEFT);
// Cuts UTF-8 text to max_w pixels of the current font, ending in "..". Returns out.
const char *fit(const char *text, int max_w, char *out, size_t size);
void progress(int x, int y, int w, int percent);
const char *sizeText(uint32_t bytes, char *out, size_t size);  // "12 KB", "1.5 MB"

// A game's tile: its 16x16 RGB332 icon, or a coloured square with its initials. A game
// that cannot be played here gets a red dot.
void tile(const char *id, const char *title, const uint8_t *icon, bool playable, int x, int y, int size);
// A player: the 12x12 picture of an Arclet ID (144 palette digits, or one digit for a drawn
// pattern), or a face that follows the name. size: a multiple of 12.
void avatar(const char *art, const char *name, int x, int y, int size);

// ---- whole screens
struct Row {
  const char *label = "";
  const char *value = nullptr;  // right-aligned, in the small font
  const char *sub = nullptr;    // a second line; only in a tall list on a display with room
  uint8_t icon = kNoIcon;
  uint8_t tone = kPlain;        // of the value
  int8_t level = -1;            // 0..100: a slider before the value
  uint8_t dot = 0;              // a square of this palette colour at the right edge
  bool enabled = true;          // false: dimmed, A does nothing
  bool info = false;            // a line to read: the cursor skips it
  bool adjustable = false;      // LEFT/RIGHT (and A) change the value
  bool more = false;            // leads to another screen: a chevron, also when not chosen
  bool badge = false;           // the value in a filled box
  char text[48] = "";           // room for a formatted value or label
};
// What a screen is about, in a panel above its rows.
struct Card {
  const char *title = "";
  const char *value = nullptr;  // at the right of the title
  const char *line1 = nullptr, *line2 = nullptr;
  uint8_t tone1 = kPlain, tone2 = kPlain;
  uint8_t icon = kNoIcon;
  int8_t level = -1;            // 0..100: a bar under the title
  uint8_t art = 0;              // the side of a picture that List::art draws, as row -1
  char text[2][64] = {"", ""};  // room for formatted lines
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
  const char *verb = nullptr;                   // what A does; nullptr = "select"
  void (*card)(void *ctx, Card &out) = nullptr;
  void (*art)(void *ctx, int i, int x, int y, int size) = nullptr;  // a picture instead of the icon; not on compact displays
  int art_size = 16;                            // in the rows; 0 = only in the card
  bool tall = false;                            // rows with a second line
  int left = 0;                                 // the rows start here; side() draws before it
  void (*side)(void *ctx, int selected) = nullptr;
  bool back = true;                             // B leaves
  void (*turn)(void *ctx, int direction) = nullptr;  // LEFT/RIGHT on a row that is not adjustable
};
constexpr int kBack = -1;
int list(const List &list, int &selected);  // the chosen row, or kBack

int dialog(const char *title, const char *message, const char *const *buttons, int count, int selected = 0);
void notice(const char *title, const char *message);
// The choice, or kBack.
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
// The time zones, and the screen that chooses one. Needs the settings permission.
const char *zoneName(int zone);
bool timeZone();  // false = left with B

// One frame of a job: a title, what is being done and 0..100 with a hint below. Below 0 =
// no bar; the message may then take several lines.
void working(const char *title, const char *message, int percent, const char *hint = nullptr);

}  // namespace arc::ui
