#include "launcher/launcher.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <functional>
#include <vector>

#include "engine/gfx.h"
#include "game_icon.h"
#include "engine/api.h"
#include "launcher/ui_text.h"
#include "third_party/qrcodegen/qrcodegen.h"

namespace arclet::launcher {

namespace {

const SystemApi *S = nullptr;
LauncherHost *H = nullptr;

struct Look {
  int w, h, bar_h, row_h, pad;
  bool mono, compact;
  uint32_t bg, fg, bar, bar_fg, sel_bg, sel_fg, dim, warn;
  const ArcFont *font, *small, *large;
} L;

int OX = 0, OY = 0;    // drawing offset: screens slide in

int lang() { return H->setting("lang"); }
const char *T(Str s) { return tr(lang(), s); }

void setupLook() {
  L.mono = S->display_class() != ARC_DISPLAY_COLOR;
  if (L.mono) {
    S->gfx_begin(ARC_GFX_MONO);
  } else {
    const ArcCaps *caps = S->caps();
    engine::beginUi(caps->display_w ? caps->display_w : 160, caps->display_h ? caps->display_h : 120);
  }
  L.w = S->gfx_width();
  L.h = S->gfx_height();
  L.compact = L.w < 160 || L.h < 120;
  L.font = S->font_builtin(ARC_FONT_MAIN);
  L.small = S->font_builtin(ARC_FONT_SMALL);
  L.large = S->font_builtin(ARC_FONT_LARGE);
  L.pad = 3;
  if (L.mono) {
    L.bar_h = L.small->h + 3;
    L.row_h = L.font->h + 1;
    L.bg = 0, L.fg = 7, L.bar = 7, L.bar_fg = 0, L.sel_bg = 7, L.sel_fg = 0, L.dim = 7, L.warn = 7;
  } else {
    L.bar_h = L.small->h + (L.compact ? 3 : 5);
    L.row_h = L.font->h + (L.compact ? 1 : 2);
    L.bg = 0, L.fg = 7, L.bar = 0, L.bar_fg = 6, L.sel_bg = 12, L.sel_fg = 7, L.dim = 5, L.warn = 8;
  }
  S->set_frame_rate(60);
}

// Cuts text to fit max_w pixels, ending in "..".
std::string fit(const std::string &s, int max_w) {
  if (S->text_width(s.c_str()) <= max_w) return s;
  std::string t = s;
  while (!t.empty()) {
    do t.pop_back();
    while (!t.empty() && (uint8_t(t.back()) & 0xC0) == 0x80);  // whole UTF-8 characters
    if (!t.empty() && (uint8_t(t.back()) & 0xC0) == 0xC0) t.pop_back();
    if (S->text_width((t + "..").c_str()) <= max_w) return t + "..";
  }
  return "..";
}

void statusBar(const std::string &title);
void rbox(int x, int y, int w, int h, int r, uint32_t c);

struct Item {
  std::string label, value;
  bool enabled = true;
  bool adjustable = false;  // LEFT/RIGHT (or select) change the value
  bool info = false;        // a read-only line: drawn, skipped by the cursor... unless all are info
};

struct ListResult {
  int index;  // chosen item, or -1 = back
};

// A full-screen list. Rebuild live rows every frame unless they have a slower refresh interval.
int list(const std::function<std::string()> &title, const std::function<void(std::vector<Item> &)> &build,
         int &sel, const std::function<void(int, int)> &adjust = nullptr,
         const std::function<std::string()> &message = nullptr, bool back_allowed = true,
         uint32_t refresh_ms = 0, uint32_t timeout_ms = 0) {
  const uint32_t opened = S->millis();
  std::vector<Item> items;
  uint32_t refreshed = 0;
  int top = 0;
  for (;;) {
    S->next_frame();
    const uint32_t now = S->millis();
    if (timeout_ms && now - opened >= timeout_ms) return -2;
    if (items.empty() || now - refreshed >= refresh_ms) {
      items.clear();
      build(items);
      refreshed = now;
    }
    const int n = int(items.size());
    if (sel >= n) sel = n - 1;
    if (sel < 0) sel = 0;
    auto selectable = [&](int i) { return i >= 0 && i < n && !items[i].info; };
    if (n && !selectable(sel)) {
      int i = 0;
      while (i < n && !selectable(i)) i++;
      if (i < n) sel = i;
    }

    if (!H->launchRequest().empty()) return -1;  // unwinds every screen back to home()
    const uint32_t nav = H->navigation();
    auto step = [&](int dir) {
      for (int k = 1; k <= n; k++) {
        const int i = ((sel + dir * k) % n + n) % n;
        if (selectable(i)) { sel = i; return; }
      }
    };
    // A horizontal press edits the current setting; a diagonal must not
    // move to another row, even if its vertical contact arrives a frame later.
    if (!adjust || !selectable(sel) || !items[sel].adjustable ||
        !((S->buttons_held() | nav) & (ARC_BTN_LEFT | ARC_BTN_RIGHT))) {
      if (n && (nav & ARC_BTN_DOWN)) step(1);
      if (n && (nav & ARC_BTN_UP)) step(-1);
    }
    if (n && selectable(sel) && items[sel].adjustable && adjust) {
      if (nav & ARC_BTN_RIGHT) adjust(sel, 1);
      if (nav & ARC_BTN_LEFT) adjust(sel, -1);
      if (nav & ARC_BTN_A) adjust(sel, 1);
    } else if ((nav & ARC_BTN_A) && n && selectable(sel) && items[sel].enabled) {
      return sel;
    }
    if ((nav & ARC_BTN_B) && back_allowed) return -1;

    // ---- draw
    S->gfx_clear(L.bg);
    statusBar(title());
    int y = L.bar_h + 2;
    if (message) {
      const std::string m = message();
      if (!m.empty()) y += S->text_box(m.c_str(), L.pad, y, L.w - 2 * L.pad, L.fg, ARC_ALIGN_LEFT) + 3;
    }
    const int rows = (L.h - y) / L.row_h;
    if (rows > 0) {
      if (sel < top) top = sel;
      if (sel >= top + rows) top = sel - rows + 1;
      if (top > n - rows) top = n - rows > 0 ? n - rows : 0;
    }
    if (!n) S->text_draw(T(S_NO_GAMES), L.w / 2, y + 4, L.fg, ARC_ALIGN_CENTER);
    for (int r = 0; r < rows && top + r < n; r++) {
      const int i = top + r;
      const Item &it = items[i];
      const int ry = y + r * L.row_h;
      const bool on = i == sel && selectable(i);
      uint32_t c = it.enabled ? L.fg : L.dim;
      if (on) {
        rbox(1, ry - 1, L.w - 2, L.row_h, L.mono ? 2 : 4, L.sel_bg);
        c = L.sel_fg;
      }
      int vx = L.w - L.pad;
      int vw = 0;
      if (!it.value.empty()) {
        std::string v = it.value;
        if (on && it.adjustable) v = "< " + v + " >";
        // the value takes what the label leaves, but no less than half the row
        const int room = L.w - 2 * L.pad - 4 - S->text_width(it.label.c_str());
        v = fit(v, room > L.w / 2 ? room : L.w / 2);
        vw = S->text_draw(v.c_str(), vx, ry, c, ARC_ALIGN_RIGHT);
      }
      S->text_draw(fit(it.label, L.w - 2 * L.pad - vw - (vw ? 4 : 0)).c_str(), L.pad, ry, c, ARC_ALIGN_LEFT);
    }
    // scroll marks
    if (top > 0) S->gfx_fill_rect(L.w - 2, y, 2, 3, L.fg);
    if (top + rows < n) S->gfx_fill_rect(L.w - 2, L.h - 5, 2, 3, L.fg);
    S->gfx_end_frame();
  }
}

std::string versionText(uint32_t v) {
  char b[16];
  snprintf(b, sizeof b, "%u.%u.%u", unsigned(v >> 16), unsigned(v >> 8 & 0xFF), unsigned(v & 0xFF));
  return b;
}

std::string kb(uint32_t bytes) {
  char b[16];
  if (bytes >= 1024 * 1024) snprintf(b, sizeof b, "%u.%u MB", unsigned(bytes >> 20), unsigned((bytes >> 20) ? (bytes % (1 << 20)) * 10 >> 20 : 0));
  else snprintf(b, sizeof b, "%u KB", unsigned((bytes + 1023) / 1024));
  return b;
}

// "used/total KB" in one unit, short enough for a row next to its label on 128 px.
std::string kbOf(uint64_t used, uint64_t total) {
  char b[24];
  if (total >= 10 * 1024 * 1024)
    snprintf(b, sizeof b, "%u/%u MB", unsigned((used + (1 << 19)) >> 20), unsigned((total + (1 << 19)) >> 20));
  else
    snprintf(b, sizeof b, "%u/%u KB", unsigned((used + 1023) / 1024), unsigned((total + 1023) / 1024));
  return b;
}

// ---------------- drawing helpers (all take OX/OY into account)

void fill(int x, int y, int w, int h, uint32_t c) {
  if (w > 0 && h > 0) S->gfx_fill_rect(x + OX, y + OY, w, h, c);
}

// Filled rectangle with rounded corners of radius r.
void rbox(int x, int y, int w, int h, int r, uint32_t c) {
  if (r * 2 > h) r = h / 2;
  if (r * 2 > w) r = w / 2;
  if (r <= 0) return fill(x, y, w, h, c);
  fill(x + r, y, w - 2 * r, h, c);
  fill(x, y + r, w, h - 2 * r, c);
  const int x0 = x + r + OX, x1 = x + w - 1 - r + OX, y0 = y + r + OY, y1 = y + h - 1 - r + OY;
  S->gfx_fill_circle(x0, y0, r, c);
  S->gfx_fill_circle(x1, y0, r, c);
  S->gfx_fill_circle(x0, y1, r, c);
  S->gfx_fill_circle(x1, y1, r, c);
}

// Rounded outline `t` pixels thick (drawn as two boxes: needs the inside colour).
void rframe(int x, int y, int w, int h, int r, int t, uint32_t c, uint32_t inside) {
  rbox(x, y, w, h, r, c);
  rbox(x + t, y + t, w - 2 * t, h - 2 * t, r > t ? r - t : 0, inside);
}

int text(const std::string &s, int x, int y, uint32_t c, uint32_t align = ARC_ALIGN_LEFT) {
  return S->text_draw(s.c_str(), x + OX, y + OY, c, align);
}

float approach(float cur, float target, float k = 0.3f) {
  const float d = target - cur;
  return fabsf(d) < 0.02f ? target : cur + d * k;
}

// A screen slides up into place over its first frames.
struct Enter {
  float off;
  Enter() : off(L.compact ? 10.0f : 18.0f) {}
  void step() {
    OY = int(off + 0.5f);
    off = approach(off, 0, 0.26f);
  }
};

struct StatusBarState {
  int battery;
  NetInfo::State wifi;
  bool blink;
  int64_t utc_minute;
  int language;

  bool operator==(const StatusBarState &other) const {
    return battery == other.battery && wifi == other.wifi && blink == other.blink &&
           utc_minute == other.utc_minute && language == other.language;
  }
};

StatusBarState statusBarState(uint32_t now) {
  const auto wifi = H->netState();
  const int64_t timestamp = H->unixTime();
  return {std::clamp(H->battery(), -1, 100), wifi, wifi == NetInfo::CONNECTING && (now / 500) % 2 != 0,
          timestamp > 0 ? timestamp / 60 : -1, lang()};
}

// Returns the left edge of the battery indicator.
int battery(int right, int y, int reading) {
  const bool unknown = reading < 0;
  const int bat = std::clamp(reading, 0, 100);
  const uint32_t c = L.mono ? 7 : (!unknown && bat <= 15 ? 8 : 6);
  const int w = 11, h = 5, x = right - w - 1;
  S->gfx_rect(x, y, w, h, c);
  S->gfx_fill_rect(x + w, y + 1, 1, h - 2, c);
  if (bat > 0) {
    S->gfx_fill_rect(x + 2, y + 2, (w - 4) * bat / 100 + 1, h - 4, c);
  }
  char b[8];
  if (unknown) snprintf(b, sizeof b, "--");
  else snprintf(b, sizeof b, "%d%%", bat);
  S->text_font(L.small);
  S->text_draw(b, x - 3, y, L.mono ? 7 : 6, ARC_ALIGN_RIGHT);
  return x - 3 - S->text_width(b);
}

// Wi-Fi: three rising bars while connected (one blinking while it connects), nothing when off.
int wifiIcon(int right, int y, NetInfo::State state, bool blink) {
  if (state != NetInfo::CONNECTED && state != NetInfo::CONNECTING) return right;
  const uint32_t on = L.mono ? 7 : 6, off = L.mono ? 0 : 5;
  const int x = right - 7;
  for (int i = 0; i < 3; i++) {
    const int h = 1 + i * 2;  // 1, 3, 5 px: as tall as the battery
    bool lit = state == NetInfo::CONNECTED;
    if (!lit && i == 0) lit = blink;
    if (lit) S->gfx_fill_rect(x + i * 3, y + 5 - h, 2, h, on);
    else if (!L.mono) S->gfx_fill_rect(x + i * 3, y + 5 - h, 2, h, off);
  }
  return x;
}

void statusBar(const std::string &title, const StatusBarState &state) {
  // Not offset: the bar stays put while the screen below slides in.
  if (!L.mono) S->gfx_fill_rect(0, 0, L.w, L.bar_h, 0);
  S->text_font(L.small);
  const int y = L.compact ? 1 : 3;
  const int indicators = wifiIcon(battery(L.w - L.pad, y, state.battery) - 4, y, state.wifi, state.blink);
  char clock[6] = "--:--";
  const time_t timestamp = time_t(state.utc_minute * 60);
  tm utc{};
  if (state.utc_minute >= 0 && gmtime_r(&timestamp, &utc)) {
    if (state.language == ARC_LANG_UK) {
      // Kyiv starts/ends daylight saving at 01:00 UTC on the last Sunday
      // in March/October, respectively.
      const bool afterTransition = utc.tm_mday - utc.tm_wday + 7 > 31 &&
                                   (utc.tm_wday != 0 || utc.tm_hour >= 1);
      const bool summer = (utc.tm_mon > 2 && utc.tm_mon < 9) ||
                          (utc.tm_mon == 2 && afterTransition) || (utc.tm_mon == 9 && !afterTransition);
      utc.tm_hour = (utc.tm_hour + (summer ? 3 : 2)) % 24;
    }
    strftime(clock, sizeof clock, "%H:%M", &utc);
  }
  const uint32_t ink = L.mono ? 7 : 6;
  const int clockWidth = S->text_width(clock);
  const int clockLeft = L.w / 2 - clockWidth / 2;
  int titleWidth = std::min(L.w * 2 / 3, indicators - L.pad - 2);
  if (clockLeft >= L.pad && clockLeft + clockWidth + 2 <= indicators) {
    S->text_draw(clock, L.w / 2, y, ink, ARC_ALIGN_CENTER);
    titleWidth = clockLeft - L.pad - 2;
  }
  if (titleWidth >= S->text_width("..")) {
    S->text_draw(fit(title, titleWidth).c_str(), L.pad, y, ink, ARC_ALIGN_LEFT);
  }
  if (L.mono) S->gfx_fill_rect(0, L.bar_h - 2, L.w, 1, 7);
  S->text_font(L.font);
}

void statusBar(const std::string &title) { statusBar(title, statusBarState(S->millis())); }

// ---- icons, drawn with primitives so they scale to any screen

enum Icon { I_NONE, I_PLAY, I_GAMES, I_STORE, I_NETWORK, I_SETTINGS, I_PLAYER };

void icon(int kind, int cx, int cy, int s, uint32_t c, uint32_t bg) {
  cx += OX;
  cy += OY;
  switch (kind) {
    case I_PLAY: {  // a triangle pointing right
      const int h = s * 7 / 10, w = s * 6 / 10, x0 = cx - w / 3;
      for (int y = -h / 2; y <= h / 2; y++) {
        const int len = w - w * abs(y) * 2 / (h ? h : 1);
        if (len > 0) S->gfx_fill_rect(x0, cy + y, len, 1, c);
      }
      break;
    }
    case I_GAMES: {  // a gamepad
      const int w = s, h = s * 11 / 20, r = h / 3;
      OX = OY = 0;
      rbox(cx - w / 2, cy - h / 2, w, h, r, c);
      S->gfx_fill_circle(cx - w / 2 + r + 1, cy + h / 2 - r / 2, r + 1, c);
      S->gfx_fill_circle(cx + w / 2 - r - 2, cy + h / 2 - r / 2, r + 1, c);
      const int dx = cx - w / 4, a = s / 9 + 1, t = s / 14 + 1;
      S->gfx_fill_rect(dx - a, cy - t / 2, 2 * a + 1, t, bg);
      S->gfx_fill_rect(dx - t / 2, cy - a, t, 2 * a + 1, bg);
      const int br = s / 16 + 1;
      S->gfx_fill_circle(cx + w / 4 + br + 1, cy - br, br, bg);
      S->gfx_fill_circle(cx + w / 4 - br, cy + br + 1, br, bg);
      break;
    }
    case I_STORE: {  // a shopping bag
      const int w = s * 7 / 10, h = s * 11 / 20, top = cy - h / 2 + s / 10;
      const int hr = w / 4;
      S->gfx_circle(cx, top, hr, c);
      if (s >= 20) S->gfx_circle(cx, top, hr - 1, c);
      S->gfx_fill_rect(cx - w / 2, top, w, h, c);
      S->gfx_fill_rect(cx - w / 2 + 2, top + h / 3, w - 4, s >= 24 ? 2 : 1, bg);
      break;
    }
    case I_NETWORK: {  // waves over a dot
      const int base = cy + s / 4;
      S->gfx_clip(cx - s / 2, cy - s / 2 - 2, s + 1, s * 3 / 4 - s / 8);
      for (int k = 1; k <= 3; k++) {
        const int r = s * k / 6 + 1;
        for (int t = 0; t < (s >= 24 ? 3 : 2); t++) S->gfx_circle(cx, base, r - t, c);
      }
      S->gfx_clip(0, 0, 0, 0);
      S->gfx_fill_circle(cx, base, s / 14 + 1, c);
      break;
    }
    case I_PLAYER:
      S->gfx_fill_circle(cx, cy - s / 5, s / 6, c);
      for (int y = 0; y <= s / 4; ++y) {
        const int half = s / 6 + y * 2 / 3;
        S->gfx_fill_rect(cx - half, cy + s / 20 + y, half * 2 + 1, 1, c);
      }
      break;
    case I_SETTINGS: {  // a gear
      const int ro = s * 2 / 5, tooth = s / 6 + 1;
      for (int k = 0; k < 8; k++) {
        const float a = k * 0.7853982f;
        const int tx = cx + int(cosf(a) * ro), ty = cy + int(sinf(a) * ro);
        S->gfx_fill_rect(tx - tooth / 2, ty - tooth / 2, tooth, tooth, c);
      }
      S->gfx_fill_circle(cx, cy, s * 3 / 10 + 1, c);
      S->gfx_fill_circle(cx, cy, s / 8 + 1, bg);
      break;
    }
  }
  OX = OY = 0;
}

// ---- game tiles: a coloured square with the game's initials

std::string initials(const std::string &title) {
  auto cp = [&](size_t at) {  // one UTF-8 character starting at `at`
    size_t n = 1;
    const uint8_t b = uint8_t(title[at]);
    if (b >= 0xF0) n = 4; else if (b >= 0xE0) n = 3; else if (b >= 0xC0) n = 2;
    return title.substr(at, n);
  };
  std::vector<size_t> starts;
  bool in_word = false;
  for (size_t i = 0; i < title.size(); i++) {
    const uint8_t b = uint8_t(title[i]);
    if ((b & 0xC0) == 0x80) continue;
    const bool sep = b == ' ' || b == ',' || b == '-' || b == ':' || b == '.';
    if (!sep && !in_word) starts.push_back(i);
    in_word = !sep;
  }
  if (starts.empty()) return "?";
  if (starts.size() >= 2) return cp(starts[0]) + cp(starts[1]);
  const std::string first = cp(starts[0]);
  const size_t next = starts[0] + first.size();
  return next < title.size() ? first + cp(next) : first;
}

uint32_t tileColor(const std::string &id) {
  static const uint8_t kColors[] = {12, 8, 3, 9, 14, 2, 4, 13, 11};
  uint32_t h = 2166136261u;
  for (char ch : id) h = (h ^ uint8_t(ch)) * 16777619u;
  return kColors[h % sizeof kColors];
}

// The system canvas is indexed (4 bpp), so gfx_pixel takes a palette index, not RGB.
// Map each RGB332 icon colour to the nearest of the engine's 16 base colours once.
uint8_t iconPalette(uint8_t rgb332) {
  static uint8_t table[256];
  static bool ready = false;
  if (!ready) {
    // Keep in sync with kBase16 in engine/gfx.cpp.
    static const uint8_t base[16][3] = {
        {0, 0, 0},         {29, 43, 83},     {126, 37, 83},    {0, 135, 81},
        {171, 82, 54},     {95, 87, 79},     {194, 195, 199},  {255, 241, 232},
        {255, 0, 77},      {255, 163, 0},    {255, 236, 39},   {0, 228, 54},
        {41, 173, 255},    {131, 118, 156},  {255, 119, 168},  {255, 204, 170},
    };
    for (int i = 0; i < 256; i++) {
      const int r = ((i >> 5) & 7) * 255 / 7;
      const int g = ((i >> 2) & 7) * 255 / 7;
      const int b = (i & 3) * 85;
      int best = 0, best_d = 1 << 30;
      for (int k = 0; k < 16; k++) {
        const int dr = r - base[k][0], dg = g - base[k][1], db = b - base[k][2];
        const int d = dr * dr + dg * dg + db * db;
        if (d < best_d) best_d = d, best = k;
      }
      table[i] = uint8_t(best);
    }
    ready = true;
  }
  return table[rgb332];
}

// Stretch the icon's brightness into a clean 1-bit silhouette. Do this at
// source resolution so scaling never introduces noise or repeats the conversion.
bool monoIcon(std::vector<uint8_t> &icon) {
  int low = 255, high = 0;
  for (uint8_t &px : icon) {
    const int r = ((px >> 5) & 7) * 255 / 7;
    const int g = ((px >> 2) & 7) * 255 / 7;
    const int b = (px & 3) * 85;
    px = uint8_t((77 * r + 150 * g + 29 * b) >> 8);
    low = std::min(low, int(px));
    high = std::max(high, int(px));
  }
  if (low == high) return false;  // initials are more useful than a blank tile
  const int level = low + (high - low) / 4;
  for (uint8_t &px : icon) px = px > level ? 7 : 0;
  return true;
}

// Scoped to the visible grid (+ one scrolling row), never to the entire library.
// Cache misses too: missing media must not cause a filesystem lookup every frame.
struct LibraryTile {
  std::string id;
  std::vector<uint8_t> pixels;
  const std::vector<uint8_t> &get(const GameEntry &g) {
    if (id != g.id) {
      id = g.id;
      pixels = H->gameIcon(id);
      if (pixels.empty()) pixels = game_icon::decode(g.icon_base64);
      if (pixels.size() != 256 || (L.mono && !monoIcon(pixels))) pixels.clear();
    }
    return pixels;
  }
};

void gameTile(const GameEntry &g, int x, int y, int size, bool selected, const std::vector<uint8_t> &icon) {
  const int r = size / 6;
  const std::string ini = initials(g.title);
  const ArcFont *f = size >= 36 ? L.large : L.font;
  S->text_font(f);
  const int ty = y + (size - f->h) / 2 + 1;

  const bool drawIcon = size > 4 && icon.size() == 256;

  if (L.mono && !drawIcon) {
    if (selected) {
      rbox(x, y, size, size, r, 7);
      text(ini, x + size / 2, ty, 0, ARC_ALIGN_CENTER);
    } else {
      rframe(x, y, size, size, r, 1, 7, 0);
      text(ini, x + size / 2, ty, 7, ARC_ALIGN_CENTER);
    }
  } else if (drawIcon) {
    // The border clears the tile, so draw it first and keep the icon inside it.
    rframe(x, y, size, size, r, L.mono && !selected ? 1 : 2, L.mono ? 7 : tileColor(g.id), 0);
    const uint8_t *src = icon.data();
    const int inset = 2, inner = size - 2 * inset, ir = r > inset ? r - inset : 0;
    for (int sy = 0; sy < inner; sy++) {
      const int src_y = sy * 16 / inner;
      for (int sx = 0; sx < inner; sx++) {
        const int px = x + inset + sx, py = y + inset + sy;
        // Keep the rounded corners of the frame instead of painting a square over them.
        const int cx = std::clamp(px, x + inset + ir, x + size - 1 - inset - ir);
        const int cy = std::clamp(py, y + inset + ir, y + size - 1 - inset - ir);
        const int dx = px - cx, dy = py - cy;
        if (dx * dx + dy * dy > ir * ir) continue;
        const int src_x = sx * 16 / inner;
        const uint8_t pixel = src[src_y * 16 + src_x];
        S->gfx_pixel(px + OX, py + OY, L.mono ? pixel : iconPalette(pixel));
      }
    }
  } else {
    const uint32_t c = g.missing.empty() ? tileColor(g.id) : 5;
    rbox(x, y, size, size, r, c);
    // a lighter band on top for some depth
    fill(x + r, y + 1, size - 2 * r, 1, 7);
    text(ini, x + size / 2 + 1, ty + 1, 0, ARC_ALIGN_CENTER);  // shadow
    text(ini, x + size / 2, ty, 7, ARC_ALIGN_CENTER);
  }
  if (!g.missing.empty()) {  // cannot be played here
    const int br = size >= 30 ? 4 : 3;
    S->gfx_fill_circle(x + size - br + OX, y + br + OY, br, L.mono ? 0 : 8);
    if (L.mono) S->gfx_circle(x + size - br + OX, y + br + OY, br, 7);
    fill(x + size - br, y + 2, 1, br - 1, 7);
  }
  S->text_font(L.font);
}

// ---- pills and dialogs

void pill(const std::string &label, int cx, int y, bool on, bool enabled = true) {
  const int w = S->text_width(label.c_str()) + 10, h = L.font->h + 3;
  if (L.mono) {
    if (on) rbox(cx - w / 2, y, w, h, 3, 7);
    else rframe(cx - w / 2, y, w, h, 3, 1, 7, 0);
    text(label, cx, y + 2, on ? 0 : 7, ARC_ALIGN_CENTER);
  } else {
    rbox(cx - w / 2, y, w, h, 4, on ? 12 : 5);
    text(label, cx, y + 2, enabled ? 7 : 13, ARC_ALIGN_CENTER);
  }
}

// A centred dialog with a message and 1-2 buttons. Returns the button index, -1 = back.
int dialog(const std::string &title, const std::string &message, const std::vector<std::string> &buttons,
           int sel, bool show_before_input = false) {
  Enter enter;
  const int n = int(buttons.size());
  for (bool shown = !show_before_input;; shown = true) {
    if (shown) {
      S->next_frame();
      if (!H->launchRequest().empty()) return -1;
      const uint32_t nav = H->navigation();
      if (nav & (ARC_BTN_LEFT | ARC_BTN_UP)) sel = (sel + n - 1) % n;
      if (nav & (ARC_BTN_RIGHT | ARC_BTN_DOWN)) sel = (sel + 1) % n;
      if (nav & ARC_BTN_A) return sel;
      if (nav & ARC_BTN_B) return -1;
    }

    S->gfx_clear(L.bg);
    statusBar(title);
    if (!show_before_input) enter.step();
    const int m = L.compact ? 4 : 10;
    const int bx = m, by = L.bar_h + (L.compact ? 1 : 6), bw = L.w - 2 * m, bh = L.h - by - (L.compact ? 1 : 8);
    if (L.mono) rframe(bx, by, bw, bh, 4, 1, 7, 0);
    else rbox(bx, by, bw, bh, 6, 1);
    S->text_font(L.font);
    S->text_box(message.c_str(), bx + 6 + OX, by + (L.compact ? 3 : 8) + OY, bw - 12, 7, ARC_ALIGN_CENTER);
    const int py = by + bh - L.font->h - (L.compact ? 5 : 9);
    for (int i = 0; i < n; i++) pill(buttons[i], bx + bw * (2 * i + 1) / (2 * n), py, i == sel);
    OY = 0;
    S->gfx_end_frame();
  }
}

bool confirm(const std::string &title, Str question) {
  return dialog(title, T(question), {T(S_NO), T(S_YES)}, 0) == 1;
}

void notice(const std::string &title, const std::string &text_) { dialog(title, text_, {T(S_OK)}, 0); }

// ---------------- carousel: full-screen cards, LEFT / RIGHT

struct Card {
  std::string title, sub, glyph;  // glyph: big text instead of an icon (language cards)
  int icon = I_NONE;
  uint32_t color = 12;

  bool operator==(const Card &other) const {
    return title == other.title && sub == other.sub && glyph == other.glyph &&
           icon == other.icon && color == other.color;
  }
};

void drawCompanionDownload(const CompanionDownload &download, uint32_t now) {
  const int w = std::min(L.w - 12, 200);
  const int barHeight = L.mono ? 7 : 10;
  const int h = L.font->h + L.small->h + barHeight + 16;
  const int x = (L.w - w) / 2, y = (L.h - h) / 2;
  const int barX = x + 7, barY = y + h - barHeight - 6, barWidth = w - 14;
  rframe(x, y, w, h, 5, 1, 7, L.mono ? 0 : 5);

  S->text_font(L.font);
  std::string title = download.title;
  for (char &c : title)
    if (uint8_t(c) < 32 || c == 127) c = ' ';
  if (!title.empty()) text(fit(title, w - 12), L.w / 2, y + 5, 7, ARC_ALIGN_CENTER);

  S->text_font(L.small);
  const int labelY = barY - L.small->h - 2;
  text(T(S_DOWNLOADING), barX, labelY, 7);
  rframe(barX, barY, barWidth, barHeight, 2, 1, 7, 0);
  const int inner = barWidth - 4;
  if (download.progress >= 0) {
    const int percent = std::min(download.progress, 100);
    text(std::to_string(percent) + "%", barX + barWidth, labelY, 7, ARC_ALIGN_RIGHT);
    const int filled = inner * percent / 100;
    if (filled) fill(barX + 2, barY + 2, filled, barHeight - 4, L.mono ? 7 : 9);
  } else {
    const int span = inner / 4, travel = inner - span;
    const int tick = (now / 16) % (2 * travel);
    fill(barX + 2 + std::min(tick, 2 * travel - tick), barY + 2, span, barHeight - 4, L.mono ? 7 : 9);
  }
  S->text_font(L.font);
}

int carousel(const std::string &head, const std::function<std::vector<Card>()> &build, int &sel,
             bool back_allowed, bool check_companion = false) {
  float pos = sel - 0.7f;  // cards glide in from the right
  std::vector<Card> cards;
  uint32_t refreshed = 0;
  bool was_downloading = false;
  int last_sel = -1, last_bob = 0;
  float last_pos = pos;
  StatusBarState last_status{};
  CompanionDownload last_download{};
  for (;;) {
    S->next_frame();
    // Library and catalog metadata change independently of the animation.
    const uint32_t now = S->millis();
    const auto download = check_companion ? H->companion() : CompanionDownload{};
    bool cards_changed = false;
    if (cards.empty() || (!download.active && (was_downloading || now - refreshed >= 500))) {
      auto next = build();
      cards_changed = cards != next;
      if (cards_changed) cards = std::move(next);
      refreshed = now;
    }
    const int n = int(cards.size());
    if (sel >= n) sel = n - 1;
    if (sel < 0) sel = 0;
    if (!download.active && !H->launchRequest().empty()) return -1;
    const uint32_t input = H->navigation();
    const uint32_t nav = download.active || was_downloading ? 0 : input;
    was_downloading = download.active;
    if ((nav & ARC_BTN_LEFT) && sel > 0) sel--;
    if ((nav & ARC_BTN_RIGHT) && sel < n - 1) sel++;
    if (nav & ARC_BTN_A) return sel;
    if ((nav & ARC_BTN_B) && back_allowed) return -1;
    pos = approach(pos, float(sel), 0.18f);

    const int cw = L.compact ? 84 : 108, ch = L.compact ? 44 : 84, cy0 = L.compact ? 10 : 15;
    const int step = cw + (L.compact ? 8 : 10), isz = L.compact ? 20 : 38;
    const auto status = statusBarState(now);
    const int bob = L.mono ? 0 : int(sinf(float(now % 1750) * (6.2831853f / 1750)) * 1.6f);
    const bool download_changed = download.active != last_download.active ||
        (download.active && (download.progress < 0 || download.progress != last_download.progress ||
                             download.title != last_download.title));
    // Always poll input and advance transitions at the normal cadence. Skip drawing
    // when the pixel positions, status bar, bob and download overlay are unchanged.
    if (!cards_changed && sel == last_sel && bob == last_bob &&
        status == last_status && !download_changed) {
      bool moved = false;
      for (int i = 0; pos != last_pos && i < n; i++) {
        const float before = i - last_pos, after = i - pos;
        const int x = L.w / 2 - cw / 2 + int(before * step);
        const int x2 = L.w / 2 - cw / 2 + int(after * step);
        if ((x > L.w && x2 > L.w) || (x + cw < 0 && x2 + cw < 0)) continue;
        if (x != x2 || (fabsf(before) < 0.5f) != (fabsf(after) < 0.5f)) {
          moved = true;
          break;
        }
      }
      if (!moved) continue;
    }

    last_sel = sel;
    last_pos = pos;
    last_bob = bob;
    last_status = status;
    last_download = download;
    S->gfx_clear(L.bg);
    statusBar(head, status);
    for (int i = 0; i < n; i++) {
      const float d = i - pos;
      const int x = L.w / 2 - cw / 2 + int(d * step);
      if (x > L.w || x + cw < 0) continue;
      const Card &c = cards[i];
      const bool on = i == sel;
      const bool focus = fabsf(d) < 0.5f;
      uint32_t fg;
      if (L.mono) {
        if (focus) rbox(x, cy0, cw, ch, 5, 7);
        else rframe(x, cy0, cw, ch, 5, 1, 7, 0);
        fg = focus ? 0 : 7;
      } else {
        // the focused card is a little taller
        const int grow = focus && !L.compact ? 3 : 0, radius = L.compact ? 5 : 8;
        if (on) rbox(x - 2, cy0 - 2 - grow, cw + 4, ch + 4 + 2 * grow, radius + 1, 7);
        rbox(x, cy0 - grow, cw, ch + 2 * grow, radius, focus ? c.color : 5);
        fill(x + 8, cy0 - grow + 1, cw - 16, 1, 7);
        fg = 7;
      }
      S->text_font(L.font);
      const int label_w = cw - 8;
      std::string first, last = c.title;
      if (S->text_width(c.title.c_str()) > label_w) {
        for (size_t space = c.title.rfind(' '); space != std::string::npos && space > 0;
             space = c.title.rfind(' ', space - 1)) {
          const std::string prefix = c.title.substr(0, space);
          if (S->text_width(prefix.c_str()) <= label_w) {
            first = prefix;
            last = c.title.substr(space + 1);
            break;
          }
        }
      }
      const int icy = cy0 + (L.compact ? 16 : 32) + (on ? bob : 0) - (first.empty() ? 0 : L.font->h / 2);
      if (!c.glyph.empty()) {
        S->text_font(L.large);
        text(c.glyph, x + cw / 2, icy - L.large->h / 2, fg, ARC_ALIGN_CENTER);
      } else {
        icon(c.icon, x + cw / 2 + OX, icy, isz, fg, L.mono ? (focus ? 7 : 0) : (focus ? c.color : 5));
      }
      S->text_font(L.font);
      const int ty = cy0 + ch - (L.compact ? 12 : (c.sub.empty() ? 20 : 25));
      if (!first.empty()) text(first, x + cw / 2, ty - L.font->h - 1, fg, ARC_ALIGN_CENTER);
      text(fit(last, label_w), x + cw / 2, ty, fg, ARC_ALIGN_CENTER);
      if (!c.sub.empty() && !L.compact) {
        S->text_font(L.small);
        text(fit(c.sub, cw - 8), x + cw / 2, ty + L.font->h + 2, 6, ARC_ALIGN_CENTER);
        S->text_font(L.font);
      }
    }
    // page dots
    const int dy = L.h - (L.compact ? 4 : 9), gap = L.compact ? 5 : 8;
    for (int i = 0; i < n; i++) {
      const int dx = L.w / 2 + (2 * i - (n - 1)) * gap / 2;
      if (i == sel) S->gfx_fill_rect(dx - (L.mono ? 2 : 3), dy - 1, L.mono ? 4 : 6, 3, 7);
      else S->gfx_pixel(dx, dy, L.mono ? 7 : 5), S->gfx_pixel(dx - 1, dy, L.mono ? 0 : 5);
    }
    if (download.active) drawCompanionDownload(download, now);
    S->gfx_end_frame();
  }
}

// ---------------- screens

void firstRun() {
  int sel = 0;
  const int r = carousel("Language / Мова",
                         [] {
                           Card en, uk;
                           en.title = "English", en.glyph = "EN", en.color = 12;
                           uk.title = "Українська", uk.glyph = "УК", uk.color = 9;
                           return std::vector<Card>{en, uk};
                         },
                         sel, false);
  H->setSetting("lang", r == 1 ? ARC_LANG_UK : ARC_LANG_EN);
  H->setSetting("lang_set", 1);
}

std::string countText(int n) {
  Str s = S_GAME_MANY;
  if (lang() == ARC_LANG_UK) {
    if (n % 10 == 1 && n % 100 != 11) s = S_GAME_ONE;
    else if (n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 12 || n % 100 > 14)) s = S_GAME_FEW;
  } else if (n == 1) {
    s = S_GAME_ONE;
  }
  return std::to_string(n) + " " + T(s);
}

// A game's page: big tile, title, details, actions. Returns the id to launch or "".
std::string gameScreen(const std::string &id, LibraryTile &tile) {
  int sel = 0;
  enum { PLAY, SAVES, DELETE, BACK };
  Enter enter;
  for (;;) {
    S->next_frame();
    const uint32_t nav = H->navigation();
    if ((nav & ARC_BTN_B) || !H->launchRequest().empty()) return "";
    const GameEntry g = H->gameById(id);
    if (g.id.empty()) return "";
    constexpr Str labels[] = {S_PLAY, S_ERASE_SAVES, S_DELETE_GAME, S_BACK};
    const int actions[] = {PLAY, SAVES, DELETE, BACK};
    const int with_no_saves[] = {PLAY, DELETE, BACK};
    const int *acts = g.save_bytes ? actions : with_no_saves;
    const int n = g.save_bytes ? 4 : 3;
    if (sel >= n) sel = n - 1;

    if (nav & ARC_BTN_UP) sel = (sel + n - 1) % n;
    if (nav & ARC_BTN_DOWN) sel = (sel + 1) % n;
    if (nav & ARC_BTN_A) {
      const int a = acts[sel];
      if (a == BACK) return "";
      if (a == PLAY && g.missing.empty()) return g.id;
      if (a == SAVES && confirm(g.title, S_CONFIRM_DELETE_SAVES)) H->deleteSaves(g.id);
      if (a == DELETE && confirm(g.title, S_CONFIRM_DELETE_GAME)) {
        H->deleteGame(g.id);
        return "";
      }
      enter = Enter();
    }

    S->gfx_clear(L.bg);
    statusBar(T(S_GAMES));
    enter.step();
    const int ts = L.compact ? 30 : 52, tx = L.compact ? 2 : 8, ty = L.bar_h + (L.compact ? 1 : 6);
    gameTile(g, tx, ty, ts, !L.mono, tile.get(g));
    const int rx = tx + ts + (L.compact ? 5 : 8), rw = L.w - rx - 3;
    S->text_font(L.font);
    text(fit(g.title, rw), rx, ty, 7);
    S->text_font(L.small);
    std::string meta = g.version ? versionText(g.version) : "";
    if (!g.author.empty()) meta += (meta.empty() ? "" : " ") + std::string(T(S_BY)) + " " + g.author;
    if (!L.compact) {
      text(fit(meta, rw), rx, ty + L.font->h + 2, 6);
      text(kb(g.size) + (g.save_bytes ? std::string(", ") + T(S_SAVES) + " " + kb(g.save_bytes) : ""), rx,
           ty + L.font->h + 2 + L.small->h + 2, 6);
    }
    if (!g.missing.empty()) {
      const int my = L.compact ? ty + ts - L.small->h : ty + ts + 6;
      const int mx = L.compact ? rx : tx;
      text(fit(std::string(T(S_NEEDS)) + ": " + g.missing, L.w - mx - 3), mx, my, L.mono ? 7 : 8);
    }
    S->text_font(L.font);
    // actions
    const int ay = L.compact ? ty + 11 : ty + ts + (g.missing.empty() ? 8 : 16);
    const int ax = L.compact ? rx : tx, aw = L.compact ? rw : L.w - 2 * tx, rh = L.font->h + (L.compact ? 1 : 3);
    const int rows = (L.h - ay) / rh;
    const int top = sel >= rows ? sel - rows + 1 : 0;
    for (int i = top; i < n && i - top < rows; i++) {
      const int y = ay + (i - top) * rh;
      const bool on = i == sel;
      const bool enabled = acts[i] != PLAY || g.missing.empty();
      if (on) rbox(ax - 2, y - 1, aw + 2, rh, L.mono ? 2 : 4, L.mono ? 7 : 12);
      text(fit(T(labels[acts[i]]), aw - 4), ax + 2, y + (L.mono ? 0 : 1), on && L.mono ? 0 : (enabled ? 7 : 13));
    }
    OY = 0;
    S->gfx_end_frame();
  }
}

// The game grid. Returns the id to launch or "".
std::string library() {
  const int cols = L.compact ? 4 : 3, vis_rows = L.compact ? 1 : 2;
  std::vector<LibraryTile> tiles(cols * (vis_rows + 1));
  int sel = 0;
  float cur_x = -1, cur_y = -1, scroll = 0;
  Enter enter;
  for (;;) {
    S->next_frame();
    if (!H->launchRequest().empty()) return "";
    const int n = H->gameCount();
    const int ts = L.compact ? 26 : 40, gap = L.compact ? 5 : 8;
    const int pitch = ts + gap, x0 = (L.w - (cols * ts + (cols - 1) * gap)) / 2;
    const int y0 = L.bar_h + (L.compact ? 1 : 4);
    if (sel >= n) sel = n - 1;
    if (sel < 0) sel = 0;

    const uint32_t nav = H->navigation();
    if (n) {
      if ((nav & ARC_BTN_RIGHT) && sel < n - 1) sel++;
      if ((nav & ARC_BTN_LEFT) && sel > 0) sel--;
      if ((nav & ARC_BTN_DOWN) && sel + cols < n) sel += cols;
      else if ((nav & ARC_BTN_DOWN) && sel / cols < (n - 1) / cols) sel = n - 1;
      if ((nav & ARC_BTN_UP) && sel - cols >= 0) sel -= cols;
    }
    if (nav & ARC_BTN_B) return "";
    if ((nav & ARC_BTN_A) && n) {
      const std::string id = gameScreen(H->game(sel).id, tiles[sel % tiles.size()]);
      if (!id.empty() || !H->launchRequest().empty()) return id;
      enter = Enter();
      continue;
    }

    const int row = n ? sel / cols : 0;
    const float target_scroll = float(row >= vis_rows ? row - vis_rows + 1 : 0);
    scroll = approach(scroll, target_scroll, 0.2f);
    const float tx = float(x0 + (sel % cols) * pitch), ty = float(y0 + row * pitch) - scroll * pitch;
    if (cur_x < 0) cur_x = tx, cur_y = ty;
    cur_x = approach(cur_x, tx, 0.23f);
    cur_y = approach(cur_y, ty, 0.23f);

    S->gfx_clear(L.bg);
    statusBar(std::string(T(S_GAMES)) + (n ? "  " + std::to_string(sel + 1) + "/" + std::to_string(n) : ""));
    enter.step();
    if (!n) {
      icon(I_GAMES, L.w / 2, L.h / 2 - 6, L.compact ? 22 : 40, L.mono ? 7 : 5, L.bg);
      text(T(S_NO_GAMES), L.w / 2, L.h / 2 + (L.compact ? 10 : 20), 7, ARC_ALIGN_CENTER);
    }
    const int area_bottom = y0 + vis_rows * pitch - gap + 3;
    S->gfx_clip(0, L.bar_h, L.w, area_bottom - L.bar_h);
    // the cursor: a ring that glides from tile to tile
    if (n) {
      const int ring = L.mono ? 2 : 3;
      rbox(int(cur_x) - ring, int(cur_y) - ring + (L.mono ? 0 : -2), ts + 2 * ring, ts + 2 * ring, ts / 6 + ring,
           L.mono ? 7 : 7);
    }
    for (int i = 0; i < n; i++) {
      const int x = x0 + (i % cols) * pitch;
      const int y = y0 + (i / cols) * pitch - int(scroll * pitch + 0.5f);
      if (y + ts < L.bar_h || y > area_bottom) continue;
      const bool on = i == sel;
      if (L.mono && on) rbox(x - 1, y - 1, ts + 2, ts + 2, ts / 6, 0);  // gap inside the ring
      const auto game = H->game(i);
      gameTile(game, x, y - (on && !L.mono ? 2 : 0), ts, on, tiles[i % tiles.size()].get(game));
    }
    S->gfx_clip(0, 0, 0, 0);
    // the selected game's name
    if (n) {
      const GameEntry g = H->game(sel);
      S->text_font(L.font);
      const int ny = L.compact ? L.h - L.font->h - 1 : area_bottom + 2;
      text(fit(g.title, L.w - 8), L.w / 2, ny, 7, ARC_ALIGN_CENTER);
      if (!L.compact) {
        S->text_font(L.small);
        const std::string sub = g.missing.empty() ? g.author : std::string(T(S_NEEDS)) + ": " + g.missing;
        text(fit(sub, L.w - 8), L.w / 2, ny + L.font->h + 1, g.missing.empty() ? 6 : 8, ARC_ALIGN_CENTER);
        S->text_font(L.font);
      }
    }
    OY = 0;
    S->gfx_end_frame();
  }
}

void about();
void consoleNameScreen();

std::string fmt(Str s, const std::string &arg) {
  char b[160];
  snprintf(b, sizeof b, T(s), arg.c_str());
  return b;
}

std::string netLine(const NetInfo &n) {
  switch (n.state) {
    case NetInfo::CONNECTED: return std::string(T(S_CONNECTED_TO)) + " " + n.ssid + "\n" + n.ip;
    case NetInfo::CONNECTING: return std::string(T(S_CONNECTING)) + " " + n.ssid + "...";
    case NetInfo::FAILED: return std::string(T(S_CONNECT_FAILED)) + " " + n.ssid;
    default: return T(S_NOT_CONNECTED);
  }
}

// On-screen keyboard (gamepad: d-pad moves, A types, B deletes; B on an empty
// field cancels). Three pages: abc, ABC, symbols. Returns false if cancelled.
bool keyboard(const std::string &title, const std::string &prompt, std::string &out,
              size_t limit = 63, bool hidden = false, bool editName = false) {
  static const char *const kPages[3][4] = {
      {"1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm-_."},
      {"1234567890", "QWERTYUIOP", "ASDFGHJKL\"", "ZXCVBNM-_."},
      {"!@#$%^&*()", "-_+=[]{}\\|", ";:,.<>/?'\"", "~`        "},
  };
  enum { K_SHIFT, K_SYM, K_SPACE, K_DEL, K_OK };
  static const char *const kActions[5] = {"aA", "#+=", "___", "<x", "OK"};
  int page = 0, cx = 0, cy = 1;
  // Chat and device names have Cyrillic pages; authentication uses ASCII.
  const bool cyrillic = limit == 144 || editName;
  static const char *const uk[2][4] = {
    {"йцукенгшщз","фівапролдж","ячсмитьбює","хїґ"},
    {"ЙЦУКЕНГШЩЗ","ФІВАПРОЛДЖ","ЯЧСМИТЬБЮЄ","ХЇҐ"}
  };
  auto key = [&](int row, int col) {
    if (page < 3) return std::string(1,kPages[page][row][col]);
    if (row==3 && col>=3) return std::string(1,".,!?'_-"[col-3]);
    return std::string(uk[page-3][row]+2*col,2);
  };
  std::string text_ = editName ? out : std::string{};
  auto erase = [&] {
    if (text_.empty()) return;
    size_t i=text_.size()-1;
    while (i && (uint8_t(text_[i]) & 0xc0)==0x80) --i;
    text_.resize(i);
  };
  for (;;) {
    S->next_frame();
    if (!H->launchRequest().empty()) return false;
    const uint32_t nav = H->navigation();
    if (nav & ARC_BTN_LEFT) cx = cy == 4 ? (cx + 4) % 5 : (cx + 9) % 10;
    if (nav & ARC_BTN_RIGHT) cx = cy == 4 ? (cx + 1) % 5 : (cx + 1) % 10;
    if (nav & ARC_BTN_DOWN) {
      if (cy == 3) cx /= 2;
      if (cy == 4) cx *= 2;
      cy = (cy + 1) % 5;
    }
    if (nav & ARC_BTN_UP) {
      if (cy == 4) cx *= 2;
      if (cy == 0) cx /= 2;
      cy = (cy + 4) % 5;
    }
    if (nav & ARC_BTN_B) {
      if (text_.empty()) return false;
      erase();
    }
    if (nav & ARC_BTN_A) {
      if (cy < 4) {
        auto ch = key(cy,cx);
        if (ch != " " && text_.size()+ch.size() <= limit) text_ += ch;
      } else {
        switch (cx) {
          case K_SHIFT: page = page>=3 ? 7-page : (page == 0 ? 1 : 0); break;
          case K_SYM: page = page>=3 ? 0 : page==2 ? (cyrillic ? 3 : 0) : 2; break;
          case K_SPACE: if (text_.size() < limit) text_ += ' '; break;
          case K_DEL: if (!text_.empty()) erase(); break;
          case K_OK: out = text_; return true;
        }
      }
    }

    S->gfx_clear(L.bg);
    statusBar(title);
    const ArcFont *kf = L.font;  // the small font has no lowercase: passwords need it
    // the field: prompt, then the end of the text with a blinking cursor
    const int fy = L.bar_h + (L.compact ? -1 : 3), fh = L.font->h + (L.compact ? 0 : 5);
    if (!L.mono) rbox(2, fy, L.w - 4, fh, 4, 1);
    S->text_font(L.small);
    const int pw = S->text_width(prompt.c_str()) + 4;
    S->text_draw(prompt.c_str(), 5, fy + (fh - L.small->h) / 2 + 1, L.mono ? 7 : 6, ARC_ALIGN_LEFT);
    S->text_font(L.font);
    std::string shown = hidden ? std::string(text_.size(), '*') : text_;
    const int room = L.w - 10 - pw - 6;
    while (!shown.empty() && S->text_width(shown.c_str()) > room) {
      size_t end = 1;
      while (end < shown.size() && (uint8_t(shown[end]) & 0xc0) == 0x80) ++end;
      shown.erase(0, end);
    }
    const int tx = 5 + pw;
    const int tw = S->text_draw(shown.c_str(), tx, fy + (L.compact ? 0 : 3), 7, ARC_ALIGN_LEFT);
    if ((S->millis() / 400) % 2) S->gfx_fill_rect(tx + tw + 1, fy + (L.compact ? 1 : 3), 1, L.font->h - 1, 7);
    if (L.mono) S->gfx_fill_rect(0, fy + fh, L.w, 1, 7);
    // the keys
    S->text_font(kf);
    const int ky = fy + fh + (L.compact ? 1 : 4), kw = (L.w - 4) / 10, kh = L.compact ? 9 : 13;
    const int kx = (L.w - kw * 10) / 2;
    for (int r = 0; r < 5; r++) {
      const int n = r == 4 ? 5 : 10;
      const int w = r == 4 ? kw * 2 : kw;
      for (int i = 0; i < n; i++) {
        const int x = kx + i * w, y = ky + r * kh;
        const bool on = r == cy && i == cx;
        char label[4] = {0};
        const char *lab = label;
        if (r < 4) key(r,i).copy(label,3);
        else if (i==K_SYM && cyrillic && page>=2) lab=page==2?"УК":"abc";
        else lab = kActions[i];
        if (r < 4 && label[0] == ' ') continue;
        if (on) rbox(x, y, w - 1, kh - 1, L.mono ? 1 : 3, L.mono ? 7 : 12);
        else if (!L.mono) rbox(x, y, w - 1, kh - 1, 3, r == 4 ? 5 : 1);
        S->text_draw(lab, x + (w - 1) / 2, y + (kh - 1 - kf->h) / 2 + 1, on && L.mono ? 0 : 7,
                     ARC_ALIGN_CENTER);
      }
    }
    S->text_font(L.font);
    S->gfx_end_frame();
  }
}

// After a network was chosen: wait for the result, then say how it went.
void joinScreen(const std::string &ssid) {
  Enter enter;
  for (;;) {
    S->next_frame();
    if (!H->launchRequest().empty()) return;
    if (H->navigation() & ARC_BTN_B) return;
    const NetInfo n = H->net();
    if (n.state == NetInfo::CONNECTED && n.ssid == ssid) return notice(T(S_WIFI), netLine(n));
    if (n.state == NetInfo::FAILED)
      return notice(T(S_WIFI), std::string(T(S_CONNECT_FAILED)) + " " + ssid + ".\n" + T(S_WRONG_PASSWORD));
    S->gfx_clear(L.bg);
    statusBar(T(S_WIFI));
    enter.step();
    const int cy = L.compact ? 26 : 46;
    const int bob = L.mono ? 0 : int(sinf(float(S->millis() % 1400) * (6.2831853f / 1400)) * 2.0f);
    if (!L.mono) S->gfx_fill_circle(L.w / 2 + OX, cy + OY + bob, L.compact ? 12 : 22, 3);
    icon(I_NETWORK, L.w / 2, cy + bob, L.compact ? 18 : 28, 7, L.mono ? 0 : 3);
    S->text_font(L.font);
    S->text_box((std::string(T(S_CONNECTING)) + " " + ssid + "...").c_str(), 4 + OX, (L.compact ? 40 : 76) + OY, L.w - 8, 7,
                ARC_ALIGN_CENTER);
    OY = 0;
    S->gfx_end_frame();
  }
}

std::string bars(int rssi) {
  const int n = rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -78 ? 2 : 1;
  return std::string(size_t(n), '|') + std::string(size_t(4 - n), '.');
}

void wifiScreen() {
  int sel = 0;
  enum { SEARCH = 1000, FORGET, BACK };
  std::vector<int> tags;
  std::vector<WifiNet> nets;
  H->netScan();
  for (;;) {
    const int r = list(
        [] { return std::string(T(S_WIFI)); },
        [&](std::vector<Item> &v) {
          tags.clear();
          const NetInfo n = H->net();
          nets = n.networks;
          if (!n.scanning)
            for (size_t i = 0; i < nets.size() && i < 12; i++) {
              const bool current = n.state == NetInfo::CONNECTED && nets[i].ssid == n.ssid;
              v.push_back(Item{(current ? "> " : "") + nets[i].ssid, (nets[i].open ? "" : "* ") + bars(nets[i].rssi)});
              tags.push_back(int(i));
            }
          auto add = [&](Str label, int tag) {
            v.push_back(Item{T(label), ""});
            tags.push_back(tag);
          };
          if (!n.scanning) add(S_SEARCH_AGAIN, SEARCH);
          if (n.saved) add(S_FORGET, FORGET);
          add(S_BACK, BACK);
        },
        sel, nullptr,
        [] {
          const NetInfo n = H->net();
          std::string m = netLine(n);
          if (n.scanning) m += std::string("\n") + T(S_SEARCHING);
          else if (n.networks.empty()) m += std::string("\n") + T(S_NO_NETWORKS);
          return m;
        });
    if (r < 0 || tags[r] == BACK) return;
    if (tags[r] == SEARCH) H->netScan();
    if (tags[r] == FORGET && confirm(T(S_WIFI), S_CONFIRM_FORGET)) H->netForget();
    if (tags[r] < SEARCH && size_t(tags[r]) < nets.size()) {
      const WifiNet w = nets[size_t(tags[r])];
      std::string pass;
      if (!w.open && !keyboard(w.ssid, T(S_PASSWORD), pass)) continue;
      H->netJoin(w.ssid, pass);
      pass.assign(pass.size(), '\0');
      joinScreen(w.ssid);
      sel = 0;
    }
  }
}

// Gamepads: pair, stop looking, forget. The state line follows the radio live.
void padScreen() {
  int sel = 0;
  enum { PAIR, STOP, FORGET, BACK };
  std::vector<int> tags;
  for (;;) {
    const int r = list(
        [] { return std::string(T(S_GAMEPAD)); },
        [&](std::vector<Item> &v) {
          tags.clear();
          auto add = [&](Str label, int tag) {
            v.push_back(Item{T(label), ""});
            tags.push_back(tag);
          };
          const PadInfo p = H->pad();
          if (p.pairing) add(S_STOP_PAIRING, STOP);
          else add(S_PAIR, PAIR);
          if (p.paired) add(S_FORGET_PAD, FORGET);
          add(S_BACK, BACK);
        },
        sel, nullptr,
        [] {
          const PadInfo p = H->pad();
          if (p.connected) return fmt(S_PAD_CONNECTED, p.name.empty() ? T(S_GAMEPAD) : p.name);
          if (p.connecting) return std::string(T(S_PAD_CONNECTING));
          if (p.pairing) return std::string(T(S_PAD_SEARCHING)) + "\n" + T(S_PAD_HINT);
          return std::string(T(p.paired ? S_PAD_WAITING : S_PAD_NONE));
        });
    if (r < 0 || tags[r] == BACK) return;
    if (tags[r] == PAIR) H->padPair();
    if (tags[r] == STOP) H->padCancel();
    if (tags[r] == FORGET && confirm(T(S_GAMEPAD), S_CONFIRM_FORGET_PAD)) H->padForget();
  }
}

// Downloading: a progress bar until the console restarts (or the download fails).
void installScreen() {
  H->updateInstall();
  for (;;) {
    S->next_frame();
    H->navigation();  // keeps the dev console alive; nothing to choose here
    const UpdateInfo u = H->update();
    if (u.state == UpdateInfo::FAILED) {
      notice(T(S_UPDATE_FAILED), u.error);
      return;
    }
    S->gfx_clear(L.bg);
    statusBar(T(S_SYSTEM_UPDATE));
    S->text_font(L.font);
    const bool restarting = u.state == UpdateInfo::RESTARTING;
    const int cy = L.h / 2 - (L.mono ? 6 : 10);
    S->text_draw(restarting ? T(S_RESTARTING) : (std::string(T(S_DOWNLOADING)) + " " + u.version).c_str(), L.w / 2,
                 cy - L.font->h - 4, L.fg, ARC_ALIGN_CENTER);
    const int bw = L.w - (L.mono ? 16 : 30), bx = (L.w - bw) / 2, bh = L.mono ? 7 : 10;
    const int pct = restarting ? 100 : u.progress;
    if (L.mono) rframe(bx, cy, bw, bh, 3, 1, 7, 0);
    else rbox(bx, cy, bw, bh, 5, 5);
    if (pct > 0) rbox(bx + 2, cy + 2, (bw - 4) * pct / 100, bh - 4, L.mono ? 1 : 3, L.mono ? 7 : 11);
    char b[8];
    snprintf(b, sizeof b, "%d%%", pct);
    S->text_font(L.small);
    S->text_draw(b, L.w / 2, cy + bh + 3, L.mono ? 7 : 6, ARC_ALIGN_CENTER);
    S->text_box(T(S_DONT_POWER_OFF), 4, cy + bh + 5 + L.small->h, L.w - 8, L.mono ? 7 : 6, ARC_ALIGN_CENTER);
    S->text_font(L.font);
    S->gfx_end_frame();
  }
}

void updateScreen() {
  int sel = 0;
  enum { CHECK, INSTALL, WIFI, BACK };
  std::vector<int> tags;
  const UpdateInfo first = H->update();
  if (first.state != UpdateInfo::AVAILABLE && first.state != UpdateInfo::CHECKING && H->net().state == NetInfo::CONNECTED)
    H->updateCheck();
  for (;;) {
    const int r = list(
        [] { return std::string(T(S_SYSTEM_UPDATE)); },
        [&](std::vector<Item> &v) {
          tags.clear();
          auto add = [&](Str label, int tag) {
            v.push_back(Item{T(label), ""});
            tags.push_back(tag);
          };
          const UpdateInfo u = H->update();
          if (H->net().state != NetInfo::CONNECTED) add(S_WIFI, WIFI);
          else if (u.state == UpdateInfo::AVAILABLE) add(S_INSTALL, INSTALL);
          else if (u.state != UpdateInfo::CHECKING) add(S_CHECK_AGAIN, CHECK);
          add(S_BACK, BACK);
        },
        sel, nullptr,
        [] {
          const UpdateInfo u = H->update();
          std::string m = std::string(T(S_VERSION)) + " " + u.current + "\n";
          if (H->net().state != NetInfo::CONNECTED && u.state != UpdateInfo::AVAILABLE) return m + T(S_NEED_WIFI);
          switch (u.state) {
            case UpdateInfo::CHECKING: return m + T(S_CHECKING);
            case UpdateInfo::UP_TO_DATE: return m + T(S_UP_TO_DATE);
            case UpdateInfo::AVAILABLE:  // the mono screen has no room for the changes and the buttons
              return m + fmt(S_UPDATE_AVAILABLE, u.version) + (u.changes.empty() || L.compact ? "" : "\n" + u.changes);
            case UpdateInfo::FAILED: return m + T(S_UPDATE_FAILED) + ": " + u.error;
            default: return m;
          }
        });
    if (r < 0 || tags[r] == BACK) return;
    if (tags[r] == CHECK) H->updateCheck();
    if (tags[r] == WIFI) wifiScreen();
    if (tags[r] == INSTALL) installScreen();
  }
}

// ---- Store (spec 7.1)

// Downloading a game: a progress bar, then what happened. True if it is installed.
bool storeInstallScreen(const StoreGame &g) {
  H->storeInstall(g.id);
  for (int frames = 0;; frames++) {
    S->next_frame();
    H->navigation();
    const StoreInfo st = H->store();
    if (frames > 2 && st.job_id == g.id && st.job == StoreInfo::JOB_DONE) {
      notice(T(S_STORE), fmt(S_GAME_INSTALLED, g.title));
      return true;
    }
    if (frames > 2 && st.job_id == g.id && st.job == StoreInfo::JOB_FAILED) {
      notice(T(S_INSTALL_FAILED), st.job_error);
      return false;
    }
    S->gfx_clear(L.bg);
    statusBar(T(S_STORE));
    S->text_font(L.font);
    const int cy = L.h / 2 - (L.mono ? 4 : 8);
    S->text_draw(fit(std::string(T(S_INSTALLING)) + " " + g.title, L.w - 8).c_str(), L.w / 2, cy - L.font->h - 4,
                 L.fg, ARC_ALIGN_CENTER);
    const int bw = L.w - (L.mono ? 16 : 30), bx = (L.w - bw) / 2, bh = L.mono ? 7 : 10;
    const int pct = st.job_id == g.id ? st.progress : 0;
    if (L.mono) rframe(bx, cy, bw, bh, 3, 1, 7, 0);
    else rbox(bx, cy, bw, bh, 5, 5);
    if (pct > 0) rbox(bx + 2, cy + 2, (bw - 4) * pct / 100, bh - 4, L.mono ? 1 : 3, L.mono ? 7 : 9);
    char b[8];
    snprintf(b, sizeof b, "%d%%", pct);
    S->text_font(L.small);
    S->text_draw(b, L.w / 2, cy + bh + 3, L.mono ? 7 : 6, ARC_ALIGN_CENTER);
    S->text_font(L.font);
    S->gfx_end_frame();
  }
}

// The Store is a system app (apps/store), installed from the catalog like a game and
// updated with it. Returns the id to start ("store") or "".
std::string openSystemApp(const char *id, const char *title) {
  const bool shop = strcmp(id, "store") == 0;
  if (!shop && H->appInstalled(id)) return id;
  constexpr uint32_t kCatalogTimeoutMs = 90000;
  constexpr uint32_t kLoadingRedrawMs = 100;
  uint32_t requestedAt = 0;
  uint32_t lastDrawAt = 0;
  bool waiting = false;
  for (int frames = 0;; frames++) {
    const StoreInfo st = H->store();
    const StoreGame *app = nullptr;
    for (auto &g : st.games)
      if (g.system && g.id == id) app = &g;
    if (app && !app->missing.empty()) {
      notice(title, std::string(T(S_NEEDS)) + ": " + app->missing);
      return "";
    }
    if (H->net().state != NetInfo::CONNECTED) {
      if (dialog(title, T(S_NEED_WIFI), {T(S_WIFI), T(S_BACK)}, 0) != 0) return "";
      wifiScreen();
      if (H->net().state != NetInfo::CONNECTED) return "";
      waiting = false;
      continue;
    }
    if (app) {
      if (app->state == StoreGame::INSTALLED) return id;
      const StoreGame g = *app;
      if (g.state == StoreGame::UPDATE) {
        const bool update = dialog(title, fmt(S_GET_STORE, kb(g.size)), {T(S_UPDATE_GAME), T(S_BACK)}, 0) == 0;
        return update && storeInstallScreen(g) ? id : "";
      }
      if (dialog(title, fmt(S_GET_STORE, kb(g.size)), {T(S_INSTALL), T(S_BACK)}, 0) != 0) return "";
      return storeInstallScreen(g) ? id : "";
    }
    if (!waiting) {  // the catalog lists the Store app: fetch it
      H->storeRefresh();
      requestedAt = S->millis();
      waiting = true;
      frames = 0;
    } else if (frames > 2 && (st.state == StoreInfo::FAILED ||
                             (st.state == StoreInfo::READY && !st.error.empty()))) {
      notice(T(S_STORE_FAILED), st.error);
      return "";
    } else if (frames > 2 && st.state == StoreInfo::READY) {
      notice(title, T(S_STORE_MISSING));
      return "";
    } else if (S->millis() - requestedAt >= kCatalogTimeoutMs) {
      S->log("[store] launcher timed out waiting for the catalog\n");
      notice(T(S_STORE_FAILED), T(S_STORE_TIMEOUT));
      return "";
    }
    S->next_frame();
    if (!H->launchRequest().empty() || (H->navigation() & ARC_BTN_B)) return "";
    // Keep polling input at the UI frame rate, but leave the system core time
    // for networking instead of converting the same panel image every frame.
    const uint32_t now = S->millis();
    if (frames && now - lastDrawAt < kLoadingRedrawMs) continue;
    lastDrawAt = now;
    S->gfx_clear(L.bg);
    statusBar(T(S_STORE));
    S->text_font(L.font);
    S->text_draw(T(S_LOADING_STORE), L.w / 2, L.h / 2 - L.font->h / 2, L.fg, ARC_ALIGN_CENTER);
    S->gfx_end_frame();
  }
}

const char *medium(bool card) { return card ? "SD" : "Flash"; }

void storageFiles(volumes::Type type, const std::string &title) {
  const bool ua = lang() == ARC_LANG_UK;
  int sel = 0;
  for (;;) {
    const auto files = H->files(type);
    const int pick = list([&] { return title; }, [&](std::vector<Item> &rows) {
      if (files.empty()) rows.push_back({ua ? "Порожньо" : "Empty", "", false, false, true});
      for (const auto &file : files) rows.push_back({file.title, medium(file.card)});
      rows.push_back({T(S_BACK), ""});
    }, sel);
    if (pick < 0 || size_t(pick) >= files.size()) return;
    const auto &file = files[pick];
    int action = 0;
    const int choice = list([&] { return file.title; }, [&](std::vector<Item> &rows) {
      rows.push_back({medium(file.card), kb(file.size), false, false, true});
      rows.push_back({ua ? "Перенести" : "Move to", medium(!file.card)});
      rows.push_back({ua ? "Видалити" : "Delete", ""});
      rows.push_back({T(S_BACK), ""});
    }, action);
    if (choice != 1 && choice != 2) continue;
    if (choice == 2 && dialog(file.title, ua ? "Видалити файл?" : "Delete file?", {T(S_YES), T(S_NO)}, 1) != 0)
      continue;
    if (choice == 1) showText(S, *H, title.c_str(), ua ? "Перенесення..." : "Moving...");
    if (!H->changeFile(type, file, choice == 1))
      notice(title, ua ? "Перевір SD, місце та збіги файлів." : "Check SD, free space and duplicate files.");
  }
}

void formatCard(bool atBoot) {
  const bool ua = lang() == ARC_LANG_UK;
  const std::string title = ua ? "Форматувати SD" : "Format SD";
  const char *question = atBoot
      ? (ua ? "FAT не читається.\nСтерти всі файли SD?"
            : "No readable FAT.\nErase all SD files?")
      : (ua ? "Стерти всі файли на SD?" : "Erase all SD files?");
  if (dialog(title, question, {T(S_NO), T(S_YES)}, 0) != 1) return;
  showText(S, *H, title.c_str(), ua ? "Форматуємо..." : "Formatting...");
  if (H->formatCard())
    notice(title, ua ? "SD готова до роботи." : "SD card is ready.");
  else
    notice(title, ua ? "Перевір SD і повтори спробу." : "Check the SD card and try again.");
}

void storageScreen() {
  const bool ua = lang() == ARC_LANG_UK;
  const std::string title = ua ? "Сховище" : "Storage";
  const char *names[] = {T(S_GAMES), ua ? "Застосунки" : "Apps", T(S_SAVES)};
  int sel = 2;
  for (;;) {
    H->refreshStorageInfo();
    const bool canFormat = H->canFormatCard();
    constexpr int defaultsRow = 5, formatRow = 6;
    const int backRow = canFormat ? formatRow + 1 : formatRow;
    const int pick = list([&] { return title; }, [&](std::vector<Item> &rows) {
      const auto info = H->info();
      const char *unknown = info.storage_pending ? "..." : "-";
      rows.push_back({"Flash", info.storage_total ? kbOf(info.storage_used, info.storage_total) : unknown,
                      false, false, true});
      rows.push_back({"SD", info.card_total ? kbOf(info.card_used, info.card_total) : unknown, false, false, true});
      for (const char *name : names) rows.push_back({name, ">"});
      rows.push_back({ua ? "Куди зберігати" : "Defaults", ">"});
      if (canFormat) rows.push_back({ua ? "Форматувати SD" : "Format SD", ""});
      rows.push_back({T(S_BACK), ""});
    }, sel, nullptr, nullptr, true, 250);
    if (pick < 0 || pick == backRow) return;
    if (pick == formatRow) {
      formatCard(false);
      continue;
    }
    if (pick != defaultsRow) {
      storageFiles(volumes::Type(pick - 2), names[pick - 2]);
      continue;
    }
    int row = 0;
    for (;;) {
      const bool defaults[] = {H->defaultCard(volumes::Games), H->defaultCard(volumes::Apps),
                               H->defaultCard(volumes::Saves)};
      const int i = list([&] { return std::string(ua ? "Куди зберігати" : "Defaults"); },
          [&](std::vector<Item> &rows) {
            for (int j = 0; j < 3; ++j) rows.push_back({names[j], medium(defaults[j])});
            rows.push_back({T(S_BACK), ""});
          }, row);
      if (i < 0 || i == 3) break;
      const auto type = volumes::Type(i);
      if (!H->setDefaultCard(type, !defaults[i]))
        notice(title, ua ? "SD недоступна" : "SD unavailable");
    }
  }
}

void settings() {
  int sel = 0;
  enum { LANG, VOL, BRIGHT, THEME, WIFI, PAD, UPDATE, STORAGE, ABOUT, RESET, BACK };
  std::vector<int> tags;
  NetInfo net;
  PadInfo pad;
  bool updateAvailable = false, sampled = false;
  uint32_t lastSample = 0;
  for (;;) {
    const int r = list(
        [] { return std::string(T(S_SETTINGS)); },
        [&](std::vector<Item> &v) {
          tags.clear();
          auto add = [&](Str label, const std::string &value, int tag, bool adj) {
            Item it{T(label), value};
            it.adjustable = adj;
            v.push_back(it);
            tags.push_back(tag);
          };
          add(S_LANGUAGE, lang() == ARC_LANG_UK ? "Українська" : "English", LANG, true);
          add(S_VOLUME, std::to_string(H->setting("volume")), VOL, true);
          add(S_BRIGHTNESS, std::to_string(H->setting("bright")), BRIGHT, true);
          if (!L.mono && H->themeCount() > 1) add(S_THEME, H->themeName(H->setting("theme")), THEME, true);
          const uint32_t now = S->millis();
          if (!sampled || now - lastSample >= 500) {
            net = H->net();
            pad = H->pad();
            updateAvailable = H->update().state == UpdateInfo::AVAILABLE;
            sampled = true;
            lastSample = now;
          }
          add(S_WIFI, net.state == NetInfo::CONNECTED ? net.ssid : net.state == NetInfo::CONNECTING ? "..." : "-", WIFI, false);
          if (pad.supported)
            add(S_GAMEPAD, pad.connected ? (pad.name.empty() ? "+" : pad.name) : pad.pairing || pad.connecting ? "..." : "-", PAD, false);
          add(S_SYSTEM_UPDATE, updateAvailable ? "!" : "", UPDATE, false);
          v.push_back({lang() == ARC_LANG_UK ? "Сховище" : "Storage", ">"});
          tags.push_back(STORAGE);
          add(S_ABOUT, "", ABOUT, false);
          add(S_RESET, "", RESET, false);
          add(S_BACK, "", BACK, false);
        },
        sel,
        [&](int i, int dir) {
          auto cycle = [&](const char *key, int lo, int hi) {
            int x = H->setting(key) + dir;
            if (x > hi) x = lo;
            if (x < lo) x = hi;
            H->setSetting(key, x);
          };
          switch (tags[i]) {
            case LANG: cycle("lang", 0, ARC_LANG_COUNT - 1); break;
            case VOL: cycle("volume", 0, 10); break;
            case BRIGHT: cycle("bright", 1, 4); break;
            case THEME: cycle("theme", 0, H->themeCount() - 1); break;
          }
        });
    if (r < 0 || tags[r] == BACK) return;
    if (tags[r] == STORAGE) storageScreen();
    if (tags[r] == ABOUT) about();
    if (tags[r] == WIFI) wifiScreen();
    if (tags[r] == PAD) padScreen();
    if (tags[r] == UPDATE) updateScreen();
    if (tags[r] == RESET && confirm(T(S_SETTINGS), S_CONFIRM_RESET)) {
      H->factoryReset();
      firstRun();
      return;  // a fresh start: back to the home screen
    }
  }
}

// Keep the system details scrollable on the 128x64 display.
void about() {
  H->refreshStorageInfo();
  int sel = 0;
  for (;;) {
    const auto name = H->consoleName();
    int back = -1;
    const int r = list([] { return std::string(T(S_ABOUT)); },
                       [&](std::vector<Item> &v) {
                         const SystemInfo s = H->info();
                         auto line = [&](Str label, const std::string &value) { v.push_back({T(label), value}); };
                         line(S_NAME, name);
                         line(S_VERSION, s.version);
                         line(S_BOARD, s.board);
                         line(S_CHIP, s.chip);
                         line(S_STORAGE, s.storage_total ? kbOf(s.storage_used, s.storage_total) :
                                             s.storage_pending ? "..." : "-");
                         if (s.card_total) line(S_GAMES_SPACE, kbOf(s.card_used, s.card_total));
                         line(S_MEMORY, kb(s.ram_free));
                         if (s.psram_total) line(S_PSRAM, kb(s.psram_free));
                         v.push_back({T(S_LICENSE)});
                         back = int(v.size());
                         v.push_back({T(S_BACK)});
                       },
                       sel, nullptr, nullptr, true, 250);
    if (r < 0 || r == back) return;
    if (r == 0) consoleNameScreen();
  }
}

void drawQrModules(const uint8_t *qr, int x, int y, int scale) {
  const int modules = qrcodegen_getSize(qr);
  for (int row = 0; row < modules; row++)
    for (int col = 0; col < modules; col++)
      if (qrcodegen_getModule(qr, col, row))
        S->gfx_fill_rect(x + col * scale, y + row * scale, scale, scale, 0);
}

bool idCall(const identity::Request &q, identity::Reply &reply, bool background = false) {
  const bool ua = lang() == ARC_LANG_UK;
  reply = {};
  if (H->idSubmit(q)) {
    while (!H->idTake(reply)) {
      S->next_frame();
      showText(S, *H, "Arclet ID", ua ? "Зачекай..." : "Connecting...");
    }
  }
  if (reply.recovery.size() == 32) {
    // Eight characters per line even on the 128x64 display.
    for (size_t i = 0; i < 32; i += 16) {
      auto code = reply.recovery.substr(i, 8) + "\n" + reply.recovery.substr(i + 8, 8);
      notice(std::string(ua ? "Запиши код " : "Save code ") + (i ? "2/2" : "1/2"), code);
    }
  }
  if (reply.status == 200) return true;
  if (background && (!reply.status || reply.status >= 500)) return false;
  if (q.op == identity::Op::Lobby && reply.status == 409) {
    notice("Arclet ID", ua ? "Перевір код, місце й версію гри" : "Check code, seats and version");
    return false;
  }
  if (q.op == identity::Op::Social && (reply.status == 401 || reply.status == 409)) {
    notice("Arclet ID", ua ? "Дія недоступна" : "Action unavailable");
    return false;
  }
  if (q.op == identity::Op::ConsoleName && (reply.status == 401 || reply.status == 409)) {
    notice("Arclet ID", reply.status == 401 ? (ua ? "Лише власник" : "Owner only")
                                            : (ua ? "Неприпустима назва" : "Invalid name"));
    return false;
  }
  const char *error = ua ? "Немає зв'язку" : "Service offline";
  switch (reply.status) {
    case 401: error = ua ? "Перевір дані або код" : "Check login or code"; break;
    case 409: error = ua ? "Нік чи профіль зайнято" : "Nick or profile taken"; break;
    case 429: error = ua ? "Спробуй за хвилину" : "Try in one minute"; break;
    case 507: error = ua ? "Помилка запису" : "Session write failed"; break;
  }
  notice("Arclet ID", error);
  return false;
}

void consoleNameScreen() {
  const bool ua = lang() == ARC_LANG_UK;
  const char *title = T(S_NAME);
  if (!H->idLinked()) {
    notice(title, ua ? "Увійди як власник в Arclet ID" : "Sign in as the owner with Arclet ID");
    return;
  }
  identity::Request q(identity::Op::ConsoleName);
  identity::Reply reply;
  q.action = "get";
  if (!idCall(q, reply)) return;
  if (!reply.owner) {
    notice(title, ua ? "Назву змінює власник" : "Only the owner can rename");
    return;
  }
  q.text = reply.value;
  if (!keyboard(title, title, q.text, 48, false, true) || q.text == reply.value) return;
  q.action = "rename";
  if (idCall(q, reply)) notice(title, reply.value);
}

bool browserPairingScreen(const std::string &code, bool ua) {
  constexpr char url[] = "https://arclet.ostapyrih.com/id/";
  uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(2)], work[sizeof qr];
  if (!qrcodegen_encodeText(url, work, qr, qrcodegen_Ecc_LOW, 1, 2, qrcodegen_Mask_AUTO, false)) {
    notice("Arclet ID", url + strlen("https://"));
    return dialog("Arclet ID", code, {ua ? "Перевірити" : "Check", T(S_BACK)}, 0) == 0;
  }

  // Keep four white modules on all sides, even on a 64-pixel-tall panel.
  constexpr int quiet = 4, text_w = 60;
  const int qr_area_w = L.w - text_w;
  const int cells = qrcodegen_getSize(qr) + 2 * quiet;
  const int scale = std::min(qr_area_w, L.h) / cells;
  const int size = cells * scale;
  const int x = (qr_area_w - size) / 2, y = (L.h - size) / 2;
  const int tx = qr_area_w + text_w / 2, cy = L.h / 2;
  for (;;) {
    S->next_frame();
    const uint32_t nav = H->navigation();
    if (!H->launchRequest().empty() || (nav & ARC_BTN_B)) return false;
    if (nav & ARC_BTN_A) return true;
    S->gfx_clear(L.bg);
    S->gfx_fill_rect(x, y, size, size, 7);
    drawQrModules(qr, x + quiet * scale, y + quiet * scale, scale);
    S->text_font(L.font);
    S->text_draw("Arclet ID", tx, cy - 18, L.fg, ARC_ALIGN_CENTER);
    S->text_draw(code.c_str(), tx, cy - 5, L.fg, ARC_ALIGN_CENTER);
    S->text_font(L.small);
    S->text_draw(ua ? "A: Перевір" : "A: Check", tx, cy + 8, L.fg, ARC_ALIGN_CENTER);
    S->text_draw(ua ? "B: Назад" : "B: Back", tx, cy + 17, L.fg, ARC_ALIGN_CENTER);
    S->gfx_end_frame();
  }
}

#include "social.inc"

void accountMenu() {
  using identity::Op;
  const bool ua = lang() == ARC_LANG_UK;
  const auto *players = H->profiles();
  if (!players) return;
  const auto title = "ID - " + players->names[players->active];
  identity::Reply reply;
  int sel = 0;
  if (H->idLinked()) {
    if (!idCall(identity::Request(Op::Me), reply)) return;
    int action = 1;
    int pick = list([&] { return title; }, [&](std::vector<Item> &rows) {
      rows.push_back({reply.nick, reply.owner ? (ua ? "Власник" : "Owner") : "", false, false, true});
      rows.push_back({ua ? "Друзі та чат" : "Friends and chat", ">"});
      if (reply.owner) rows.push_back({ua ? "Запити Store" : "Store requests", ">"});
      rows.push_back({ua ? "Вийти з ID" : "Sign out", ""});
      rows.push_back({T(S_BACK), ""});
    }, action);
    if (pick == 1) return social::menu();
    if (reply.owner && pick == 2) {
      if (!idCall(identity::Request(Op::Pending), reply)) return;
      if (!reply.job) return notice(title, ua ? "Немає запитів" : "No requests");
      const auto label = reply.operation == "import" ? "Java ME" : reply.operation == "remove" ? (ua ? "Видалити" : "Remove") :
                         reply.operation == "update" ? (ua ? "Оновити" : "Update") : (ua ? "Встановити" : "Install");
      int choice = dialog(reply.requester, std::string(label) + "\n" + reply.game + "?",
                          {ua ? "Схвалити" : "Accept", ua ? "Відхилити" : "Reject", T(S_BACK)}, 2);
      if (choice == 0 || choice == 1) {
        identity::Request q(choice ? Op::Reject : Op::Accept);
        q.job = reply.job;
        if (idCall(q, reply)) notice(title, ua ? "Готово" : "Done");
      }
      return;
    }
    if (pick == (reply.owner ? 3 : 2) && dialog(title, ua ? "Вийти з ID?" : "Sign out?", {T(S_YES), T(S_NO)}, 1) == 0)
      idCall(identity::Request(Op::Logout), reply);
    return;
  }
  int choice = list([&] { return title; }, [&](std::vector<Item> &rows) {
    rows.push_back({ua ? "Через браузер" : "Use browser", ">"});
    rows.push_back({ua ? "Увійти" : "Sign in", ">"});
    rows.push_back({ua ? "Реєстрація" : "Register", ">"});
    rows.push_back({ua ? "Відновлення" : "Recover", ">"});
    rows.push_back({T(S_BACK), ""});
  }, sel);
  if (choice < 0 || choice >= 4) return;
  if (choice == 0) {
    if (!idCall(identity::Request(Op::Start), reply)) return;
    identity::Request poll(Op::Poll);
    poll.ticket = reply.ticket;
    const auto code = reply.code;
    do {
      if (!browserPairingScreen(code, ua)) return;
      if (!idCall(poll, reply)) return;
      if (reply.nick.empty()) notice("Arclet ID", ua ? "Введи код на сайті" : "Enter code on site");
    } while (reply.nick.empty());
    if (dialog(title, reply.nick + "?", {T(S_YES), T(S_NO)}, 1) != 0) return;
    poll.nick = reply.nick;
    poll.op = Op::Finish;
    if (!idCall(poll, reply)) return;
  } else {
    identity::Request q(choice == 1 ? Op::Login : choice == 2 ? Op::Register : Op::Recover);
    if (!keyboard(title, ua ? "Нік" : "Nick", q.nick, 20)) return;
    if (q.nick.size() < 3 || q.nick.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != std::string::npos) {
      notice(title, "3-20: A-Z a-z 0-9 _");
      return;
    }
    if (choice == 3 && !keyboard(title, ua ? "Код" : "Code", q.recovery, 32, true)) return;
    if (!keyboard(title, choice == 3 ? (ua ? "Новий" : "New") : T(S_PASSWORD), q.password, 63, true)) return;
    if (q.password.size() < 10) {
      notice(title, ua ? "Пароль: 10+ знаків" : "Password: 10+ chars");
      return;
    }
    if (choice != 1) {
      std::string confirm;
      if (!keyboard(title, ua ? "Повтори" : "Repeat", confirm, 63, true)) return;
      if (confirm != q.password) {
        notice(title, ua ? "Паролі різні" : "Passwords differ");
        return;
      }
    }
    if (choice == 2 && dialog(title, ua ? "Додати пошту?" : "Add email?", {T(S_YES), T(S_NO)}, 1) == 0 &&
        !keyboard(title, "Email", q.email, 96)) return;
    if (dialog(title, q.nick + "?", {T(S_YES), T(S_NO)}, 1) != 0) return;
    if (!idCall(q, reply)) return;
  }
  notice(reply.owner ? (ua ? "Власник" : "Owner") : "Arclet ID", reply.nick);
}

void playerMenu(Profiles &players, bool boot) {
  const bool ua = lang() == ARC_LANG_UK;
  const char *awards = ua ? "Досягнення" : "Achievements";
  const char *erase = ua ? "Видалити профіль" : "Delete profile";
  int sel = 0;
  while (sel < players.count && players.slotAt(sel) != players.active) ++sel;
  for (;;) {
    const int r = list(
        [] { return std::string(T(S_PLAYERS)); },
        [&](std::vector<Item> &items) {
          for (int i = 0; i < Profiles::limit; ++i) if (!players.names[i].empty())
            items.push_back({players.names[i], !boot && i == players.active ? "*" : ""});
          if (players.count < Profiles::limit) items.push_back({T(S_ADD_PLAYER), ""});
          if (!boot) items.push_back({"Arclet ID", ">"});
          if (!boot) {
            items.push_back({T(S_RENAME_PLAYER), ""});
            items.push_back({awards, ">"});
            items.push_back({erase, players.names[players.active]});
          }
        }, sel, nullptr, nullptr, !boot);
    if (r < 0) return;
    if (!boot && r == players.count + int(players.count < Profiles::limit)) {
      accountMenu();
      continue;
    }
    const int account = players.count + int(players.count < Profiles::limit);
    if (!boot && r == account + 2) {
      auto rows = H->achievements();
      std::vector<std::string> labels;
      for (auto &a : rows)
        labels.push_back(std::to_string(a.progress) + "/" + std::to_string(a.goal) + " " + a.title);
      if (rows.empty()) notice(awards, ua ? "Поки порожньо" : "No achievements yet");
      while (!rows.empty()) {
        int i = social::choose(awards, labels);
        if (i < 0 || i >= int(rows.size())) break;
        notice(rows[i].game, labels[i]);
      }
      continue;
    }
    if (!boot && r == account + 3) {
      using identity::Op;
      const auto name = players.names[players.active];
      if (!H->canErasePlayer()) {
        notice(erase, ua ? "Встав SD із сейвами" : "Insert save SD card");
        continue;
      }
      identity::Reply links;
      identity::Request detach(Op::Detach);
      if (H->checkLink()) {
        if (!idCall(identity::Request(Op::Links), links)) {
          if (links.status == 401) notice(erase, ua ? "Увійди в Arclet ID" : "Sign in to Arclet ID");
          continue;
        }
        if (links.owner && !links.items.empty()) {
          std::vector<std::string> names;
          for (auto &item : links.items) names.push_back(item.nick);
          int i = social::choose(ua ? "Новий власник" : "New owner", names);
          if (i < 0 || i >= int(names.size())) continue;
          detach.nick = names[i];
        }
      }
      if (!detach.nick.empty() && dialog(detach.nick, ua ? "Передати консоль?" : "Transfer ownership?",
                                         {T(S_NO), T(S_YES)}, 0) != 1) continue;
      if (dialog(name, ua ? "Стерти профіль і всі локальні дані?" : "Erase profile and all local data?",
                 {T(S_NO), T(S_YES)}, 0) != 1) continue;
      if (!links.nick.empty() && !idCall(detach, links)) continue;
      if (H->erasePlayer()) return;
      notice(erase, T(S_PLAYER_FAILED));
      continue;
    }
    int slot = players.slotAt(r);
    if (r >= players.count) {
      const bool add = r == players.count && r < Profiles::limit;
      slot = add ? players.vacant() : players.active;
      std::string name;
      if (!keyboard(add ? T(S_ADD_PLAYER) : players.names[slot], T(S_NAME), name,
                    Profiles::nameLimit)) continue;
      if (!players.available(slot, name)) {
        notice(T(S_PLAYERS), T(S_INVALID_PLAYER));
        continue;
      }
      if (!H->saveName(slot, name)) {
        notice(T(S_PLAYERS), T(S_PLAYER_FAILED));
        continue;
      }
      players.names[slot] = name;
      if (add) ++players.count;
    }
    H->selectPlayer(slot);
    return;
  }
}

std::string home() {
  int sel = 0, want = -1;  // want: keep the cursor on this card when the set changes
  enum { CONTINUE, GAMES, STORE, NETWORK, SETTINGS, PLAYERS };
  for (;;) {
    std::vector<int> tags;
    GameEntry last;
    const int r = carousel(
        H->profiles() ? H->profiles()->names[H->profiles()->active] : "Arclet",
        [&] {
          std::vector<Card> v;
          tags.clear();
          const std::string id = H->lastGame();
          last = id.empty() ? GameEntry{} : H->gameById(id);
          auto add = [&](int tag, Str title, int ic, uint32_t color, const std::string &sub) {
            Card c;
            c.title = T(title), c.icon = ic, c.color = color, c.sub = sub;
            v.push_back(c);
            tags.push_back(tag);
          };
          if (!last.id.empty() && last.missing.empty()) {
            add(CONTINUE, S_CONTINUE, I_PLAY, 8, last.title);
            if (L.compact) v.back().title = last.title;  // no room for a second line
          }
          add(GAMES, S_GAMES, I_GAMES, 12, countText(H->gameCount()));
          {
            const StoreInfo st = H->store();
            int updates = 0;
            int games = 0;
            for (auto &g : st.games) {
              if (g.system) continue;
              games++;
              updates += g.state == StoreGame::UPDATE && g.missing.empty();
            }
            add(STORE, S_STORE, I_STORE, 9,
                updates ? std::to_string(updates) + " " + T(S_UPDATE_GAME) : countText(games));
            if (!games) v.back().sub = T(S_STORE_TEXT);
          }
          const int unread = H->unread();
          add(NETWORK, S_NETWORK, I_NETWORK, 3, unread ? "Chat: " + std::to_string(unread) : "Arclet ID");
          if (L.compact && unread) v.back().title += " (" + std::to_string(unread) + ")";
          add(SETTINGS, S_SETTINGS, I_SETTINGS, 13,
              H->update().state == UpdateInfo::AVAILABLE ? std::string(T(S_UPDATE_BADGE)) : std::string());
          if (auto *p = H->profiles()) add(PLAYERS, S_PLAYERS, I_PLAYER, 11, p->names[p->active]);
          for (size_t i = 0; want >= 0 && i < tags.size(); i++)
            if (tags[i] == want) sel = int(i);
          want = -1;
          return v;
        },
        sel, false, true);
    if (!H->launchRequest().empty()) return H->launchRequest();
    if (r < 0) continue;
    want = tags[r];
    switch (tags[r]) {
      case CONTINUE: return last.id;
      case GAMES: {
        const std::string id = library();
        if (!id.empty()) return id;
        break;
      }
      case STORE: {
        const std::string id = openSystemApp("store", T(S_STORE));
        if (!id.empty()) return id;
        break;
      }
      case NETWORK: {
        accountMenu();
        break;
      }
      case PLAYERS:
        playerMenu(*H->profiles(), false);
        sel = 0;
        want = -1;
        break;
      case SETTINGS: settings(); break;
    }
  }
}


// ---------------- widgets for system apps (arclet/system_app.h)

// While an app runs, menus read the app's own input and HOME ends them.
class AppHost : public LauncherHost {
 public:
  LauncherHost *h = nullptr;
  uint32_t navigation() override { return S->buttons_pressed() & ARC_BTN_CORE; }
  std::string launchRequest() override { return S->should_exit() ? "exit" : ""; }
  int gameCount() override { return h->gameCount(); }
  GameEntry game(int i) override { return h->game(i); }
  bool deleteGame(const std::string &id) override { return h->deleteGame(id); }
  bool deleteSaves(const std::string &id) override { return h->deleteSaves(id); }
  std::string message() override { return ""; }
  void clearMessage() override {}
  int setting(const char *key) override { return h->setting(key); }
  void setSetting(const char *key, int value) override { h->setSetting(key, value); }
  int themeCount() override { return h->themeCount(); }
  const char *themeName(int i) override { return h->themeName(i); }
  std::string lastGame() override { return h->lastGame(); }
  void factoryReset() override {}
  NetInfo net() override { return h->net(); }
  NetInfo::State netState() override { return h->netState(); }
  void netScan() override { h->netScan(); }
  void netJoin(const std::string &ssid, const std::string &pass) override { h->netJoin(ssid, pass); }
  void netForget() override { h->netForget(); }
  UpdateInfo update() override { return h->update(); }
  StoreInfo store() override { return h->store(); }
  void storeRefresh() override { h->storeRefresh(); }
  void storeInstall(const std::string &id) override { h->storeInstall(id); }
  bool appInstalled(const std::string &id) override { return h->appInstalled(id); }
  SystemInfo info() override { return h->info(); }
  int battery() override { return h->battery(); }
  int64_t unixTime() override { return h->unixTime(); }
} g_app_host;

namespace kit {
void begin() {
  engine::CriticalGameCall guard;
  H = &g_app_host;
  OX = OY = 0;
  setupLook();
}
int mono() { return L.mono; }
uint32_t color(uint32_t role) {
  switch (role) {
    case ARC_UI_BG: return L.bg;
    case ARC_UI_FG: return L.fg;
    case ARC_UI_DIM: return L.mono ? 7 : 6;
    case ARC_UI_SEL_BG: return L.sel_bg;
    case ARC_UI_SEL_FG: return L.sel_fg;
    case ARC_UI_WARN: return L.warn;
    case ARC_UI_PANEL: return L.mono ? 0 : 1;
    case ARC_UI_ACCENT: return L.mono ? 7 : 9;
  }
  return L.fg;
}
int metric(uint32_t which) { return which == ARC_UI_BAR_H ? L.bar_h : which == ARC_UI_ROW_H ? L.row_h : L.pad; }
uint32_t navigation() {
  engine::CriticalGameCall guard;
  return H->navigation();
}
void status(const char *title) {
  engine::CriticalGameCall guard;
  statusBar(title ? title : "");
}
void box(int x, int y, int w, int h, int r, uint32_t c) { rbox(x, y, w, h, r, c); }
void frame(int x, int y, int w, int h, int r, int t, uint32_t c, uint32_t inside) { rframe(x, y, w, h, r, t, c, inside); }
const char *fitText(const char *utf8, int max_w, char *out, uint32_t n) {
  engine::CriticalGameCall guard;
  if (!out || !n) return "";
  snprintf(out, n, "%s", fit(utf8 ? utf8 : "", max_w).c_str());
  return out;
}
void tile(const char *id, const char *title, const char *icon_base64, int x, int y, int size, int selected, int unavailable) {
  engine::CriticalGameCall guard;
  GameEntry e;
  e.id = id ? id : "";
  e.title = title ? title : "";
  e.icon_base64 = icon_base64 ? icon_base64 : "";
  if (unavailable) e.missing = "-";
  auto icon = game_icon::decode(e.icon_base64);
  if (L.mono && !icon.empty() && !monoIcon(icon)) icon.clear();
  gameTile(e, x, y, size, selected != 0, icon);
}

void progress(int x, int y, int w, int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  const int bh = L.mono ? 7 : 10;
  if (L.mono) rframe(x, y, w, bh, 3, 1, 7, 0);
  else rbox(x, y, w, bh, 5, 5);
  if (pct > 0) rbox(x + 2, y + 2, (w - 4) * pct / 100, bh - 4, L.mono ? 1 : 3, L.mono ? 7 : 9);
  char b[8];
  snprintf(b, sizeof b, "%d%%", pct);
  S->text_font(L.small);
  S->text_draw(b, x + w / 2, y + bh + 3, L.mono ? 7 : 6, ARC_ALIGN_CENTER);
  S->text_font(L.font);
}
int appList(const char *title, ArcUiListFill fill, void *ctx, int *selected) {
  engine::CriticalGameCall guard;
  constexpr uint32_t kMax = 64;
  static ArcUiItem buf[kMax];
  std::string msg;
  int sel = selected ? *selected : 0;
  const int r = list(
      [&] { return std::string(title ? title : ""); },
      [&](std::vector<Item> &v) {
        const char *m = nullptr;
        uint32_t n = fill ? fill(ctx, buf, kMax, &m) : 0;
        if (n > kMax) n = kMax;
        msg = m ? m : "";
        for (uint32_t i = 0; i < n; i++) {
          Item it{buf[i].label ? buf[i].label : "", buf[i].value ? buf[i].value : ""};
          it.enabled = buf[i].enabled != 0;
          it.info = buf[i].info != 0;
          v.push_back(it);
        }
      },
      sel, nullptr, [&] { return msg; });
  if (selected) *selected = sel;
  return r;
}
int appDialog(const char *title, const char *message, const char *const *buttons, uint32_t count, int selected) {
  engine::CriticalGameCall guard;
  std::vector<std::string> b;
  for (uint32_t i = 0; i < count && i < 3; i++) b.push_back(buttons[i] ? buttons[i] : "");
  if (b.empty()) b.push_back(T(S_OK));
  return dialog(title ? title : "", message ? message : "", b, selected);
}
void wifi() {
  engine::CriticalGameCall guard;
  wifiScreen();
}

const ArcUi kUi = {
    sizeof(ArcUi), 0, begin, mono, color, metric, navigation, status, box, frame, fitText, tile, progress,
    appList, appDialog, wifi,
};
}  // namespace kit
}  // namespace

std::string run(const SystemApi *sys, LauncherHost &host) {
  L.font = nullptr;
  S = sys;
  H = &host;
  setupLook();
  if (!H->setting("lang_set")) firstRun();
  if (auto *p = H->profiles(); p && p->chooseAtBoot) {
    p->chooseAtBoot = false;
    if (p->count > 1) playerMenu(*p, true);
  }
  const std::string msg = H->message();
  if (!msg.empty()) {
    notice("Arclet", msg);
    H->clearMessage();
  }
  if (H->offerCardFormat()) formatCard(true);
  return home();
}

void showBoot(const SystemApi *sys) {
  if (sys->gfx_begin(ARC_GFX_MONO) != 0) return;
  sys->gfx_clear(0);
  // The same pixel A as the Arclet web wordmark.
  constexpr const char *mark[] = {
      "...####...", "..######..", "..######..", ".###..###.",
      ".###..###.", "##########", "###....###", "###....###",
  };
  constexpr int scale = 3;
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 10; ++x)
      if (mark[y][x] == '#') sys->gfx_fill_rect(49 + x * scale, 11 + y * scale, scale, scale, 7);
  sys->text_font(sys->font_builtin(ARC_FONT_LARGE));
  sys->text_draw("Arclet", 64, 41, 7, ARC_ALIGN_CENTER);
  uint8_t mono[128 * 64 / 8];
  engine::frameToMono(engine::gfxSwap(), mono);
  sys->present_mono(mono);
  engine::gfxShutdown();
}

void beginText(const SystemApi *sys, LauncherHost &host) {
  S = sys;
  H = &host;
  OX = OY = 0;
  setupLook();
}

void showText(const SystemApi *sys, LauncherHost &host, const char *title, const char *text) {
  S = sys;
  H = &host;
  if (!L.font) setupLook();
  S->gfx_clear(L.bg);
  statusBar(title);
  S->text_box(text, L.pad, L.bar_h + 4, L.w - 2 * L.pad, L.fg, ARC_ALIGN_CENTER);
  S->gfx_end_frame();
}

bool confirmTest(const std::string &game,const std::string &pin) {
  const bool ua=lang()==ARC_LANG_UK;
  if (dialog(game,(ua?"Доступ до пам’яті!":"Can read memory!") + ("\n"+pin.substr(0,12)),
             {T(S_BACK),ua?"Тест":"Test"},0)!=1) return false;
  return dialog(game,ua?"Довіряєте коду?":"Trust this code?",{T(S_NO),T(S_YES)},0)==1;
}

void testDownloadFailed(const std::string &game, int status) {
  const bool ua = lang() == ARC_LANG_UK;
  std::string message = ua ? "Збій завантаження тесту" : "Test download failed";
  switch (status) {
    case 0:
      message += ua ? "\nПередачу перервано" : "\nTransfer interrupted";
      break;
    case 403:
      message = ua ? "Тест недоступний" : "Test not authorized";
      break;
    case 410:
      message = ua ? "Строк тесту минув" : "Test expired";
      break;
    case 507:
      message += ua ? "\nПеревір пам’ять Flash" : "\nCheck Flash storage";
      break;
    default:
      message += "\n" + std::to_string(status);
      break;
  }
  notice(game, message);
}

int chooseCloud(const SystemApi *sys, LauncherHost &host, const std::string &id, const std::string &remote) {
  S=sys;
  H=&host;
  setupLook();
  bool ua=lang()==ARC_LANG_UK;
  return dialog(id,(ua?"Дві версії. Хмара\n":"Two saves. Cloud\n")+remote+" UTC",
                {T(S_BACK),ua?"Локальна":"Local",ua?"Хмара":"Cloud"},0);
}

bool askOnline(const SystemApi *sys, LauncherHost &host, const std::string &title, const std::string &hosts) {
  // HOME has already released its canvas; the permission prompt owns a fresh
  // temporary UI session and gives the memory back before the game is loaded.
  engine::beginGame();
  S = sys;
  H = &host;
  OX = OY = 0;
  setupLook();
  std::string h = hosts;
  for (auto &c : h)
    if (c == ',') c = '\n';
  char b[200];
  snprintf(b, sizeof b, T(S_NET_ASK), title.c_str());
  const bool allowed = engine::gfxActive() &&
      dialog(title, std::string(b) + "\n" + h, {T(S_ALLOW), T(S_NOT_NOW)}, 0, true) == 0;
  engine::endGame();
  return allowed;
}

const char *uiText(int lang, int id) { return tr(lang, Str(id)); }

bool prepareJavaRuntime(const SystemApi *sys, LauncherHost &host) {
  S = sys;
  H = &host;
  setupLook();
  if (!H->appInstalled("j2me")) return !openSystemApp("j2me", "Java ME").empty();

  // An installed runtime is usable offline. Give Wi-Fi a chance to reconnect
  // after the previous game and never offer a version from a stale catalog.
  const uint32_t start = S->millis();
  bool refreshing = false;
  StoreGame update;
  for (;;) {
    const auto net = H->net();
    const uint32_t elapsed = S->millis() - start;
    if (net.state == NetInfo::CONNECTED) {
      const auto st = H->store();
      if (!refreshing) {
        if (st.state != StoreInfo::LOADING) H->storeRefresh();
        refreshing = true;
      } else if (st.state != StoreInfo::LOADING && st.job != StoreInfo::JOB_DOWNLOADING) {
        if (st.state != StoreInfo::READY || st.cached || !st.error.empty()) return true;
        for (const auto &g : st.games)
          if (g.system && g.id == "j2me" && g.state == StoreGame::UPDATE && g.missing.empty())
            update = g;
        break;
      }
    } else if (refreshing || net.state == NetInfo::FAILED || !net.saved || elapsed >= 3000) {
      return true;
    }
    if (elapsed >= 10000) return true;
    S->next_frame();
    if (!H->launchRequest().empty()) return false;
    if (H->navigation() & ARC_BTN_B) return true;
    S->gfx_clear(L.bg);
    statusBar("Java ME");
    S->text_font(L.font);
    S->text_box(T(S_CHECKING), L.pad, L.h / 2, L.w - 2 * L.pad, L.fg, ARC_ALIGN_CENTER);
    S->gfx_end_frame();
  }
  if (!update.id.empty() &&
      dialog("Java ME", fmt(S_UPDATE_AVAILABLE, update.version), {T(S_UPDATE_GAME), T(S_PLAY)}, 0) == 0) {
    // The verified download replaces the old runtime atomically. On failure
    // the installation screen reports the error and the old copy still works.
    storeInstallScreen(update);
  }
  return H->appInstalled("j2me");
}

const ArcUi *appUi(const SystemApi *sys, LauncherHost &host) {
  S = sys;
  g_app_host.h = &host;
  H = &g_app_host;
  return &kit::kUi;
}

}  // namespace arclet::launcher
