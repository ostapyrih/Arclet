#include "launcher/launcher.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <functional>
#include <vector>

#include "launcher/ui_text.h"

namespace arclet::launcher {

namespace {

const SystemApi *S = nullptr;
LauncherHost *H = nullptr;

struct Look {
  int w, h, bar_h, row_h, pad;
  bool mono;
  uint32_t bg, fg, bar, bar_fg, sel_bg, sel_fg, dim, warn;
  const ArcFont *font, *small, *large;
} L;

uint32_t g_frame = 0;  // for idle animations
int OX = 0, OY = 0;    // drawing offset: screens slide in

int lang() { return H->setting("lang"); }
const char *T(Str s) { return tr(lang(), s); }

void setupLook() {
  L.mono = S->display_class() != ARC_DISPLAY_COLOR;
  S->gfx_begin(L.mono ? ARC_GFX_MONO : ARC_GFX_COLOR16);
  L.w = S->gfx_width();
  L.h = S->gfx_height();
  L.font = S->font_builtin(ARC_FONT_MAIN);
  L.small = S->font_builtin(ARC_FONT_SMALL);
  L.large = S->font_builtin(ARC_FONT_LARGE);
  L.pad = 3;
  if (L.mono) {
    L.bar_h = L.small->h + 3;
    L.row_h = L.font->h + 1;
    L.bg = 0, L.fg = 7, L.bar = 7, L.bar_fg = 0, L.sel_bg = 7, L.sel_fg = 0, L.dim = 7, L.warn = 7;
  } else {
    L.bar_h = L.small->h + 5;
    L.row_h = L.font->h + 2;
    L.bg = 0, L.fg = 7, L.bar = 0, L.bar_fg = 6, L.sel_bg = 12, L.sel_fg = 7, L.dim = 5, L.warn = 8;
  }
  S->set_frame_rate(30);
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

// A full-screen list. `build` refills the items every frame (labels follow the
// language). `adjust(i, dir)` changes an adjustable item. `message` is drawn above.
int list(const std::function<std::string()> &title, const std::function<void(std::vector<Item> &)> &build,
         int &sel, const std::function<void(int, int)> &adjust = nullptr,
         const std::function<std::string()> &message = nullptr, bool back_allowed = true) {
  std::vector<Item> items;
  int top = 0;
  for (;;) {
    S->next_frame();
    items.clear();
    build(items);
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
    if (n && (nav & ARC_BTN_DOWN)) step(1);
    if (n && (nav & ARC_BTN_UP)) step(-1);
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
        v = fit(v, L.w / 2);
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
  Enter() : off(L.mono ? 10.0f : 18.0f) {}
  void step() {
    OY = int(off + 0.5f);
    off = approach(off, 0, 0.45f);
  }
};

void battery(int right, int y) {
  const int bat = H->battery();
  if (bat < 0) return;
  const uint32_t c = L.mono ? 7 : (bat <= 15 ? 8 : 6);
  const int w = 11, h = 5, x = right - w - 1;
  S->gfx_rect(x, y, w, h, c);
  S->gfx_fill_rect(x + w, y + 1, 1, h - 2, c);
  S->gfx_fill_rect(x + 2, y + 2, (w - 4) * bat / 100 + (bat > 0), h - 4, c);
  if (!L.mono) {
    char b[8];
    snprintf(b, sizeof b, "%d%%", bat);
    S->text_font(L.small);
    S->text_draw(b, x - 3, y, 6, ARC_ALIGN_RIGHT);
  }
}

void statusBar(const std::string &title) {
  // Not offset: the bar stays put while the screen below slides in.
  if (!L.mono) S->gfx_fill_rect(0, 0, L.w, L.bar_h, 0);
  S->text_font(L.small);
  const int y = L.mono ? 1 : 3;
  S->text_draw(fit(title, L.w * 2 / 3).c_str(), L.pad, y, L.mono ? 7 : 6, ARC_ALIGN_LEFT);
  battery(L.w - L.pad, y);
  if (L.mono) S->gfx_fill_rect(0, L.bar_h - 2, L.w, 1, 7);
  S->text_font(L.font);
}

// ---- icons, drawn with primitives so they scale to any screen

enum Icon { I_NONE, I_PLAY, I_GAMES, I_STORE, I_NETWORK, I_SETTINGS };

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

void gameTile(const GameEntry &g, int x, int y, int size, bool selected) {
  const int r = size / 6;
  const std::string ini = initials(g.title);
  const ArcFont *f = size >= 36 ? L.large : L.font;
  S->text_font(f);
  const int ty = y + (size - f->h) / 2 + 1;
  if (L.mono) {
    if (selected) {
      rbox(x, y, size, size, r, 7);
      text(ini, x + size / 2, ty, 0, ARC_ALIGN_CENTER);
    } else {
      rframe(x, y, size, size, r, 1, 7, 0);
      text(ini, x + size / 2, ty, 7, ARC_ALIGN_CENTER);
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
int dialog(const std::string &title, const std::string &message, const std::vector<std::string> &buttons, int sel) {
  Enter enter;
  for (;;) {
    S->next_frame();
    g_frame++;
    if (!H->launchRequest().empty()) return -1;
    const uint32_t nav = H->navigation();
    const int n = int(buttons.size());
    if (nav & (ARC_BTN_LEFT | ARC_BTN_UP)) sel = (sel + n - 1) % n;
    if (nav & (ARC_BTN_RIGHT | ARC_BTN_DOWN)) sel = (sel + 1) % n;
    if (nav & ARC_BTN_A) return sel;
    if (nav & ARC_BTN_B) return -1;

    S->gfx_clear(L.bg);
    statusBar(title);
    enter.step();
    const int m = L.mono ? 4 : 10;
    const int bx = m, by = L.bar_h + (L.mono ? 1 : 6), bw = L.w - 2 * m, bh = L.h - by - (L.mono ? 1 : 8);
    if (L.mono) rframe(bx, by, bw, bh, 4, 1, 7, 0);
    else rbox(bx, by, bw, bh, 6, 1);
    S->text_font(L.font);
    S->text_box(message.c_str(), bx + 6 + OX, by + (L.mono ? 3 : 8) + OY, bw - 12, 7, ARC_ALIGN_CENTER);
    const int py = by + bh - L.font->h - (L.mono ? 5 : 9);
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
};

int carousel(const std::string &head, const std::function<std::vector<Card>()> &build, int &sel,
             bool back_allowed) {
  float pos = sel - 0.7f;  // cards glide in from the right
  for (;;) {
    S->next_frame();
    g_frame++;
    const std::vector<Card> cards = build();
    const int n = int(cards.size());
    if (sel >= n) sel = n - 1;
    if (sel < 0) sel = 0;
    if (!H->launchRequest().empty()) return -1;
    const uint32_t nav = H->navigation();
    if ((nav & ARC_BTN_LEFT) && sel > 0) sel--;
    if ((nav & ARC_BTN_RIGHT) && sel < n - 1) sel++;
    if (nav & ARC_BTN_A) return sel;
    if ((nav & ARC_BTN_B) && back_allowed) return -1;
    pos = approach(pos, float(sel), 0.32f);

    S->gfx_clear(L.bg);
    statusBar(head);
    const int cw = L.mono ? 84 : 108, ch = L.mono ? 44 : 84, cy0 = L.mono ? 10 : 15;
    const int step = cw + (L.mono ? 8 : 10), isz = L.mono ? 20 : 38;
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
        const int grow = focus ? 3 : 0;
        if (on) rbox(x - 2, cy0 - 2 - grow, cw + 4, ch + 4 + 2 * grow, 9, 7);
        rbox(x, cy0 - grow, cw, ch + 2 * grow, 8, focus ? c.color : 5);
        fill(x + 8, cy0 - grow + 1, cw - 16, 1, 7);
        fg = 7;
      }
      const int bob = (!L.mono && on) ? int(sinf(g_frame * 0.12f) * 1.6f) : 0;
      const int icy = cy0 + (L.mono ? 16 : 32) + bob;
      if (!c.glyph.empty()) {
        S->text_font(L.large);
        text(c.glyph, x + cw / 2, icy - L.large->h / 2, fg, ARC_ALIGN_CENTER);
      } else {
        icon(c.icon, x + cw / 2 + OX, icy, isz, fg, L.mono ? (focus ? 7 : 0) : (focus ? c.color : 5));
      }
      S->text_font(L.font);
      const int ty = cy0 + ch - (L.mono ? 12 : (c.sub.empty() ? 20 : 25));
      text(fit(c.title, cw - 8), x + cw / 2, ty, fg, ARC_ALIGN_CENTER);
      if (!c.sub.empty() && !L.mono) {
        S->text_font(L.small);
        text(fit(c.sub, cw - 8), x + cw / 2, ty + L.font->h + 2, 6, ARC_ALIGN_CENTER);
        S->text_font(L.font);
      }
    }
    // page dots
    const int dy = L.mono ? L.h - 4 : L.h - 9, gap = L.mono ? 5 : 8;
    for (int i = 0; i < n; i++) {
      const int dx = L.w / 2 + (2 * i - (n - 1)) * gap / 2;
      if (i == sel) S->gfx_fill_rect(dx - (L.mono ? 2 : 3), dy - 1, L.mono ? 4 : 6, 3, 7);
      else S->gfx_pixel(dx, dy, L.mono ? 7 : 5), S->gfx_pixel(dx - 1, dy, L.mono ? 0 : 5);
    }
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
std::string gameScreen(const std::string &id) {
  int sel = 0;
  enum { PLAY, SAVES, DELETE, BACK };
  Enter enter;
  for (;;) {
    S->next_frame();
    g_frame++;
    GameEntry g;
    bool found = false;
    for (int i = 0; i < H->gameCount() && !found; i++)
      if (H->game(i).id == id) g = H->game(i), found = true;
    if (!found || !H->launchRequest().empty()) return "";
    std::vector<std::pair<int, std::string>> acts;
    acts.push_back({PLAY, T(S_PLAY)});
    if (g.save_bytes) acts.push_back({SAVES, T(S_ERASE_SAVES)});
    acts.push_back({DELETE, T(S_DELETE_GAME)});
    acts.push_back({BACK, T(S_BACK)});
    const int n = int(acts.size());
    if (sel >= n) sel = n - 1;

    const uint32_t nav = H->navigation();
    if (nav & ARC_BTN_UP) sel = (sel + n - 1) % n;
    if (nav & ARC_BTN_DOWN) sel = (sel + 1) % n;
    if (nav & ARC_BTN_B) return "";
    if (nav & ARC_BTN_A) {
      const int a = acts[size_t(sel)].first;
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
    const int ts = L.mono ? 30 : 52, tx = L.mono ? 2 : 8, ty = L.bar_h + (L.mono ? 1 : 6);
    gameTile(g, tx, ty, ts, !L.mono);
    const int rx = tx + ts + (L.mono ? 5 : 8), rw = L.w - rx - 3;
    S->text_font(L.font);
    text(fit(g.title, rw), rx, ty, 7);
    S->text_font(L.small);
    std::string meta = g.version ? versionText(g.version) : "";
    if (!g.author.empty()) meta += (meta.empty() ? "" : " ") + std::string(T(S_BY)) + " " + g.author;
    if (!L.mono) {
      text(fit(meta, rw), rx, ty + L.font->h + 2, 6);
      text(kb(g.size) + (g.save_bytes ? std::string(" · ") + T(S_SAVES) + " " + kb(g.save_bytes) : ""), rx,
           ty + L.font->h + 2 + L.small->h + 2, 6);
    }
    if (!g.missing.empty()) {
      const int my = L.mono ? ty + ts - L.small->h : ty + ts + 6;
      const int mx = L.mono ? rx : tx;
      text(fit(std::string(T(S_NEEDS)) + ": " + g.missing, L.w - mx - 3), mx, my, L.mono ? 7 : 8);
    }
    S->text_font(L.font);
    // actions
    const int ay = L.mono ? ty + 11 : ty + ts + (g.missing.empty() ? 8 : 16);
    const int ax = L.mono ? rx : tx, aw = L.mono ? rw : L.w - 2 * tx, rh = L.font->h + (L.mono ? 1 : 3);
    const int rows = (L.h - ay) / rh;
    const int top = sel >= rows ? sel - rows + 1 : 0;
    for (int i = top; i < n && i - top < rows; i++) {
      const int y = ay + (i - top) * rh;
      const bool on = i == sel;
      const bool enabled = !(acts[size_t(i)].first == PLAY && !g.missing.empty());
      if (on) rbox(ax - 2, y - 1, aw + 2, rh, L.mono ? 2 : 4, L.mono ? 7 : 12);
      text(fit(acts[size_t(i)].second, aw - 4), ax + 2, y + (L.mono ? 0 : 1), on && L.mono ? 0 : (enabled ? 7 : 13));
    }
    OY = 0;
    S->gfx_end_frame();
  }
}

// The game grid. Returns the id to launch or "".
std::string library() {
  int sel = 0;
  float cur_x = -1, cur_y = -1, scroll = 0;
  Enter enter;
  for (;;) {
    S->next_frame();
    g_frame++;
    if (!H->launchRequest().empty()) return "";
    const int n = H->gameCount();
    const int cols = L.mono ? 4 : 3, ts = L.mono ? 26 : 40, gap = L.mono ? 5 : 8;
    const int pitch = ts + gap, x0 = (L.w - (cols * ts + (cols - 1) * gap)) / 2;
    const int y0 = L.bar_h + (L.mono ? 1 : 4), vis_rows = L.mono ? 1 : 2;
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
      const std::string id = gameScreen(H->game(sel).id);
      if (!id.empty() || !H->launchRequest().empty()) return id;
      enter = Enter();
      continue;
    }

    const int row = n ? sel / cols : 0;
    const float target_scroll = float(row >= vis_rows ? row - vis_rows + 1 : 0);
    scroll = approach(scroll, target_scroll, 0.35f);
    const float tx = float(x0 + (sel % cols) * pitch), ty = float(y0 + row * pitch) - scroll * pitch;
    if (cur_x < 0) cur_x = tx, cur_y = ty;
    cur_x = approach(cur_x, tx, 0.4f);
    cur_y = approach(cur_y, ty, 0.4f);

    S->gfx_clear(L.bg);
    statusBar(std::string(T(S_GAMES)) + (n ? "  " + std::to_string(sel + 1) + "/" + std::to_string(n) : ""));
    enter.step();
    if (!n) {
      icon(I_GAMES, L.w / 2, L.h / 2 - 6, L.mono ? 22 : 40, L.mono ? 7 : 5, L.bg);
      text(T(S_NO_GAMES), L.w / 2, L.h / 2 + (L.mono ? 10 : 20), 7, ARC_ALIGN_CENTER);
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
      gameTile(H->game(i), x, y - (on && !L.mono ? 2 : 0), ts, on);
    }
    S->gfx_clip(0, 0, 0, 0);
    // the selected game's name
    if (n) {
      const GameEntry g = H->game(sel);
      S->text_font(L.font);
      const int ny = L.mono ? L.h - L.font->h - 1 : area_bottom + 2;
      text(fit(g.title, L.w - 8), L.w / 2, ny, 7, ARC_ALIGN_CENTER);
      if (!L.mono) {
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

void comingSoon(const Card &c, const char *what) {
  Enter enter;
  for (;;) {
    S->next_frame();
    g_frame++;
    if (!H->launchRequest().empty()) return;
    if (H->navigation() & (ARC_BTN_A | ARC_BTN_B)) return;
    S->gfx_clear(L.bg);
    statusBar(c.title);
    enter.step();
    const int bob = L.mono ? 0 : int(sinf(g_frame * 0.1f) * 2.0f);
    const int cy = L.mono ? 24 : 44;
    if (!L.mono) S->gfx_fill_circle(L.w / 2 + OX, cy + OY + bob, 28, c.color);
    icon(c.icon, L.w / 2, cy + bob, L.mono ? 22 : 34, 7, L.mono ? 0 : c.color);
    S->text_font(L.font);
    text(T(S_SOON), L.w / 2, L.mono ? 38 : 80, 7, ARC_ALIGN_CENTER);
    S->text_font(L.small);
    S->text_box(what, 4 + OX, (L.mono ? 49 : 93) + OY, L.w - 8, L.mono ? 7 : 6, ARC_ALIGN_CENTER);
    S->text_font(L.font);
    OY = 0;
    S->gfx_end_frame();
  }
}

void about();

void settings() {
  int sel = 0;
  enum { LANG, VOL, BRIGHT, THEME, ABOUT, RESET, BACK };
  std::vector<int> tags;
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
          if (H->info().color && H->themeCount() > 1) add(S_THEME, H->themeName(H->setting("theme")), THEME, true);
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
    if (tags[r] == ABOUT) about();
    if (tags[r] == RESET && confirm(T(S_SETTINGS), S_CONFIRM_RESET)) {
      H->factoryReset();
      firstRun();
      return;  // a fresh start: back to the home screen
    }
  }
}

void about() {
  int sel = 0;
  list([] { return std::string(T(S_ABOUT)); },
       [](std::vector<Item> &v) {
         const SystemInfo s = H->info();
         auto line = [&](Str label, const std::string &value) {
           Item it{T(label), value};
           it.info = true;
           v.push_back(it);
         };
         line(S_VERSION, s.version);
         line(S_BOARD, s.board);
         line(S_CHIP, s.chip);
         line(S_STORAGE, kb(s.storage_used) + "/" + kb(s.storage_total));
         line(S_GAMES_SPACE, kb(s.games_used) + "/" + kb(s.games_total));
         line(S_MEMORY, kb(s.ram_free));
         Item lic{T(S_LICENSE)};
         lic.info = true;
         v.push_back(lic);
         v.push_back({T(S_BACK)});
       },
       sel);
}

std::string home() {
  int sel = 0, want = -1;  // want: keep the cursor on this card when the set changes
  enum { CONTINUE, GAMES, STORE, NETWORK, SETTINGS };
  for (;;) {
    std::vector<int> tags;
    GameEntry last;
    const int r = carousel(
        "Arclet",
        [&] {
          std::vector<Card> v;
          tags.clear();
          const std::string id = H->lastGame();
          last = GameEntry{};
          for (int i = 0; !id.empty() && i < H->gameCount(); i++)
            if (H->game(i).id == id) last = H->game(i);
          auto add = [&](int tag, Str title, int ic, uint32_t color, const std::string &sub) {
            Card c;
            c.title = T(title), c.icon = ic, c.color = color, c.sub = sub;
            v.push_back(c);
            tags.push_back(tag);
          };
          if (!last.id.empty() && last.missing.empty()) {
            add(CONTINUE, S_CONTINUE, I_PLAY, 8, last.title);
            if (L.mono) v.back().title = last.title;  // no room for a second line
          }
          add(GAMES, S_GAMES, I_GAMES, 12, countText(H->gameCount()));
          add(STORE, S_STORE, I_STORE, 9, T(S_SOON));
          add(NETWORK, S_NETWORK, I_NETWORK, 3, T(S_SOON));
          add(SETTINGS, S_SETTINGS, I_SETTINGS, 13, "");
          for (size_t i = 0; want >= 0 && i < tags.size(); i++)
            if (tags[i] == want) sel = int(i);
          want = -1;
          return v;
        },
        sel, false);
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
        Card c;
        c.title = T(S_STORE), c.icon = I_STORE, c.color = 9;
        comingSoon(c, T(S_STORE_TEXT));
        break;
      }
      case NETWORK: {
        Card c;
        c.title = T(S_NETWORK), c.icon = I_NETWORK, c.color = 3;
        comingSoon(c, T(S_NETWORK_TEXT));
        break;
      }
      case SETTINGS: settings(); break;
    }
  }
}

}  // namespace

std::string run(const SystemApi *sys, LauncherHost &host) {
  L.font = nullptr;
  S = sys;
  H = &host;
  setupLook();
  if (!H->setting("lang_set")) firstRun();
  const std::string msg = H->message();
  if (!msg.empty()) {
    notice("Arclet", msg);
    H->clearMessage();
  }
  return home();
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

const char *uiText(int lang, int id) { return tr(lang, Str(id)); }

}  // namespace arclet::launcher
