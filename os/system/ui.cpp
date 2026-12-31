#include "system/ui.h"

#include <stdio.h>
#include <string.h>

#include "hal/features.h"

namespace arc::ui {

namespace {
const ArcSys *S;
const ArcSystemApi *A;
Look L;
int OY = 0;  // a dialog slides in over its first frames
uint8_t language = ARC_LANG_EN;
Touch T;
constexpr bool kTouch = ARCLET_TOUCH;  // false: the compiler drops what depends on it

bool continuation(char c) { return (uint8_t(c) & 0xC0) == 0x80; }

void fill(int x, int y, int w, int h, uint32_t c) {
  if (w > 0 && h > 0) S->gfx->fill_rect(x, y, w, h, c);
}

void text(const char *s, int x, int y, uint32_t c, uint32_t align = ARC_ALIGN_LEFT) { S->text->draw(s, x, y, c, align); }

// Slides a screen into place.
struct Enter {
  float off = L.compact ? 10.0f : 18.0f;
  void step() {
    OY = int(off + 0.5f);
    off = off < 0.02f ? 0 : off - off * 0.26f;
  }
};

void statusBar(const char *title) {
  const ArcSystemState st = state();
  language = st.language;
  const uint32_t ink = L.mono ? 7 : 6;
  const int y = L.compact ? 1 : 3;
  if (!L.mono) fill(0, 0, L.w, L.bar_h, 0);
  S->text->use(S->text->font(L.small));

  // battery
  char b[16];
  int x = L.w - L.pad - 12;
  const uint32_t charge = L.mono ? 7 : (st.battery >= 0 && st.battery <= 15 ? 8 : 6);
  S->gfx->rect(x, y, 11, 5, charge);
  fill(x + 11, y + 1, 1, 3, charge);
  if (st.battery > 0) fill(x + 2, y + 2, 7 * st.battery / 100 + 1, 1, charge);
  if (st.battery < 0) snprintf(b, sizeof b, "--");
  else snprintf(b, sizeof b, "%d%%", int(st.battery));
  text(b, x - 3, y, ink, ARC_ALIGN_RIGHT);
  int right = x - 3 - S->text->width(b) - 4;
  if (st.power == ARC_POWER_FULL) {
    const int lx = right - 5;
    fill(lx, y + 2, 1, 1, ink);
    fill(lx + 1, y + 3, 1, 1, ink);
    fill(lx + 2, y + 2, 1, 1, ink);
    fill(lx + 3, y + 1, 1, 1, ink);
    fill(lx + 4, y, 1, 1, ink);
    right -= 6;
  } else if (st.power == ARC_POWER_CONNECTED) {  // USB power: a 3x5 lightning bolt
    right -= 1;
    fill(right + 2, y, 1, 1, ink);
    fill(right + 1, y + 1, 1, 1, ink);
    fill(right, y + 2, 3, 1, ink);
    fill(right + 1, y + 3, 1, 1, ink);
    fill(right, y + 4, 1, 1, ink);
    right -= 4;
  }

  // Wi-Fi: three bars; the first blinks while it connects
  if (st.wifi == ARC_WIFI_CONNECTED || st.wifi == ARC_WIFI_CONNECTING) {
    right -= 7;
    for (int i = 0; i < 3; i++) {
      const int h = 1 + i * 2;
      const bool lit = st.wifi == ARC_WIFI_CONNECTED || (i == 0 && (S->core->millis() / 500) % 2);
      if (lit) fill(right + i * 3, y + 5 - h, 2, h, ink);
      else if (!L.mono) fill(right + i * 3, y + 5 - h, 2, h, 5);
    }
  }

  char clock[6] = "--:--";
  if (st.clock >= 0) {
    const int h = st.clock / 60 % 24, m = st.clock % 60;
    clock[0] = char('0' + h / 10), clock[1] = char('0' + h % 10);
    clock[3] = char('0' + m / 10), clock[4] = char('0' + m % 10);
  }
  const int cw = S->text->width(clock), left = L.w / 2 - cw / 2;
  int room = right - L.pad - 2 < L.w * 2 / 3 ? right - L.pad - 2 : L.w * 2 / 3;
  if (left >= L.pad && left + cw + 2 <= right) {
    text(clock, L.w / 2, y, ink, ARC_ALIGN_CENTER);
    room = left - L.pad - 2;
  }
  char name[96];
  int tx = L.pad;
  if (kTouch && T.present) {  // tap here to go back
    text("<", tx, y, ink);
    tx += S->text->width("< "), room -= tx - L.pad;
  }
  if (room >= S->text->width("..")) text(fit(title, room, name, sizeof name), tx, y, ink);
  if (L.mono) fill(0, L.bar_h - 2, L.w, 1, 7);
  S->text->use(S->text->font(L.font));
}

void pill(const char *label, int cx, int y, bool on) {
  const int w = S->text->width(label) + 10, h = L.font->h + 3;
  if (L.mono && !on) outline(cx - w / 2, y, w, h, 3, 7, 0);
  else box(cx - w / 2, y, w, h, L.mono ? 3 : 4, on ? L.sel_bg : 5);
  text(label, cx, y + 2, on ? L.sel_fg : 7, ARC_ALIGN_CENTER);
}
}  // namespace

bool begin(const ArcSys *sys) {
  S = sys;
  A = arc_system_api(sys);
  if (!A || A->hdr.size < offsetof(ArcSystemApi, canvas) + sizeof(A->canvas)) return false;
  A->canvas();
  L.w = S->gfx->width();
  L.h = S->gfx->height();
  ArcDisplayInfo panel{};
  S->display->info(&panel);
  L.mono = panel.panel == ARC_PANEL_MONO;
  L.compact = L.w < 160 || L.h < 120;
  L.font = S->text->font_data(ARC_FONT_MAIN);
  L.small = S->text->font_data(ARC_FONT_SMALL);
  L.pad = 3;
  L.bg = 0, L.fg = 7;
  if (L.mono) {
    L.bar_h = L.small->h + 3, L.row_h = L.font->h + 1;
    L.dim = 7, L.sel_bg = 7, L.sel_fg = 0, L.warn = 7, L.panel = 0, L.accent = 7;
  } else {
    L.bar_h = L.small->h + (L.compact ? 3 : 5), L.row_h = L.font->h + (L.compact ? 1 : 2);
    L.dim = 5, L.sel_bg = 12, L.sel_fg = 7, L.warn = 8, L.panel = 1, L.accent = 9;
  }
  if (kTouch) {
    ArcInputInfo input{};
    S->input->info(&input);
    T.present = input.pointer != 0;
    if (T.present) L.row_h += L.compact ? 2 : 4;  // room for a finger
  }
  S->core->set_frame_rate(60);
  language = state().language;
  return true;
}

const ArcSys &system() { return *S; }
const ArcSystemApi &api() { return *A; }
const Look &look() { return L; }
bool closing() { return S->core->should_exit() != 0; }
ArcSystemState state() {
  ArcSystemState st;
  A->state(&st);
  return st;
}
const char *tr(const char *en, const char *uk) { return language == ARC_LANG_UK ? uk : en; }
void wipe(void *secret, size_t size) {
  for (volatile char *p = static_cast<char *>(secret); size--; ++p) *p = 0;
}

Touch &touch() {
  if (kTouch) T.update(*S);
  return T;
}

uint32_t navigation() {
  constexpr uint32_t kDirections = ARC_BTN_UP | ARC_BTN_DOWN | ARC_BTN_LEFT | ARC_BTN_RIGHT;
  const bool latched = A->hdr.size >= offsetof(ArcSystemApi, taps) + sizeof(A->taps);
  const uint32_t back = kTouch && touch().tapped(0, 0, L.w / 2, L.bar_h + 2) ? ARC_BTN_B : 0;
  return (latched ? A->taps() : S->input->pressed() & ARC_BTN_CORE) | (S->input->repeat() & kDirections) | back;
}

void frame(const char *title) {
  S->gfx->clear(L.bg);
  statusBar(title);
}

void box(int x, int y, int w, int h, int r, uint32_t c) {
  if (r * 2 > h) r = h / 2;
  if (r * 2 > w) r = w / 2;
  if (r <= 0) return fill(x, y, w, h, c);
  fill(x + r, y, w - 2 * r, h, c);
  fill(x, y + r, w, h - 2 * r, c);
  const int x1 = x + w - 1 - r, y1 = y + h - 1 - r;
  S->gfx->fill_circle(x + r, y + r, r, c);
  S->gfx->fill_circle(x1, y + r, r, c);
  S->gfx->fill_circle(x + r, y1, r, c);
  S->gfx->fill_circle(x1, y1, r, c);
}

void outline(int x, int y, int w, int h, int r, uint32_t c, uint32_t inside) {
  box(x, y, w, h, r, c);
  box(x + 1, y + 1, w - 2, h - 2, r > 1 ? r - 1 : 0, inside);
}

const char *fit(const char *s, int max_w, char *out, size_t size) {
  if (size < 3) return "";
  size_t n = strlen(s);
  const bool cut = n >= size;
  if (cut) {
    n = size - 1;
    while (n && continuation(s[n])) --n;
  }
  memcpy(out, s, n);
  out[n] = 0;
  if (!cut && S->text->width(out) <= max_w) return out;
  do {  // drop whole characters until the rest and ".." fit
    while (n && continuation(out[--n])) {}
    if (n + 3 > size) continue;
    strcpy(out + n, "..");
    if (S->text->width(out) <= max_w) break;
  } while (n);
  return out;
}

const char *sizeText(uint32_t bytes, char *out, size_t n) {
  if (bytes >= 1 << 20) snprintf(out, n, "%u.%u MB", unsigned(bytes >> 20), unsigned((bytes & 0xFFFFF) * 10 >> 20));
  else snprintf(out, n, "%u KB", unsigned((bytes + 1023) / 1024));
  return out;
}

void progress(int x, int y, int w, int percent) {
  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;
  const int h = L.mono ? 7 : 10;
  if (L.mono) outline(x, y, w, h, 3, 7, 0);
  else box(x, y, w, h, 5, 5);
  if (percent) box(x + 2, y + 2, (w - 4) * percent / 100, h - 4, L.mono ? 1 : 3, L.accent);
  char b[8];
  snprintf(b, sizeof b, "%d%%", percent);
  S->text->use(S->text->font(L.small));
  text(b, x + w / 2, y + h + 3, L.mono ? 7 : 6, ARC_ALIGN_CENTER);
  S->text->use(S->text->font(L.font));
}

// ---------------- whole screens

int list(const List &v, int &sel) {
  int top = 0, rows = 0, rows_y = 0, value_w = 0;
  while (!closing()) {
    S->core->next_frame();
    if (closing()) break;
    int n = v.count(v.ctx);
    Row r;  // value may point at text: never copy a row
    const auto get = [&](int i) -> const Row & {
      r = Row{};
      v.row(v.ctx, i, r);
      return r;
    };
    const auto selectable = [&](int i) { return i >= 0 && i < n && !get(i).info; };
    const auto settle = [&] {
      if (sel >= n) sel = n - 1;
      if (sel < 0) sel = 0;
      if (!n || selectable(sel)) return;
      for (int i = 0; i < n; i++)
        if (selectable(i)) { sel = i; return; }
    };
    settle();

    uint32_t nav = navigation();
    if (kTouch) {
      if (T.scroll(L.row_h, rows, n, top, sel)) {
        for (int k = 0; k < rows; k++) {  // the nearest row in sight that takes the cursor
          const int low = sel - k, high = sel + k;
          if (low >= top && selectable(low)) { sel = low; break; }
          if (high < top + rows && selectable(high)) { sel = high; break; }
        }
      }
      const int i = T.row(rows_y, L.row_h, rows, top, n);
      if (selectable(i)) {
        sel = i;
        const int left = L.w - L.pad - value_w;  // "< value >"
        if (T.tap) nav |= value_w && T.x >= left - 4 && T.x < left + value_w / 2 ? ARC_BTN_LEFT : ARC_BTN_A;
      }
    }
    const bool active = selectable(sel);
    const bool adjusts = active && v.adjust && get(sel).adjustable;
    // LEFT/RIGHT edit the value; a diagonal must not move to another row as well.
    if (!adjusts || !((S->input->held() | nav) & (ARC_BTN_LEFT | ARC_BTN_RIGHT))) {
      const int dir = nav & ARC_BTN_DOWN ? 1 : nav & ARC_BTN_UP ? -1 : 0;
      for (int k = 1; dir && k <= n; k++) {
        const int i = ((sel + dir * k) % n + n) % n;
        if (selectable(i)) { sel = i; break; }
      }
    }
    if (adjusts) {
      if (nav & (ARC_BTN_RIGHT | ARC_BTN_A)) v.adjust(v.ctx, sel, 1);
      else if (nav & ARC_BTN_LEFT) v.adjust(v.ctx, sel, -1);
      n = v.count(v.ctx);  // the change may add or remove rows
      settle();
    } else if ((nav & ARC_BTN_A) && active && get(sel).enabled) {
      return sel;
    }
    if (nav & ARC_BTN_B) return kBack;

    frame(v.title);
    int y = L.bar_h + 2;
    const char *message = v.message ? v.message(v.ctx) : nullptr;
    if (message && *message) y += S->text->box(message, L.pad, y, L.w - 2 * L.pad, L.fg, ARC_ALIGN_LEFT) + 3;
    rows = (L.h - y) / L.row_h, rows_y = y, value_w = 0;
    if (rows > 0) {
      if (sel < top) top = sel;
      if (sel >= top + rows) top = sel - rows + 1;
      if (top > n - rows) top = n - rows > 0 ? n - rows : 0;
    }
    if (!n) text(v.empty, L.w / 2, y + 4, L.fg, ARC_ALIGN_CENTER);
    for (int k = 0; k < rows && top + k < n; k++) {
      get(top + k);
      const int ry = y + k * L.row_h, ty = ry + (L.row_h - L.font->h - 2) / 2;
      const bool on = top + k == sel && !r.info;
      const uint32_t c = on ? L.sel_fg : r.enabled ? L.fg : L.dim;
      if (on) box(1, ry - 1, L.w - 2, L.row_h, L.mono ? 2 : 4, L.sel_bg);
      char fitted[160];
      int vw = 0;
      if (r.value && *r.value) {
        char shown[96];
        snprintf(shown, sizeof shown, on && r.adjustable ? "< %s >" : "%s", r.value);
        // the value takes what the label leaves, but no less than half the row
        const int room = L.w - 2 * L.pad - 4 - S->text->width(r.label);
        vw = S->text->draw(fit(shown, room > L.w / 2 ? room : L.w / 2, fitted, sizeof fitted), L.w - L.pad, ty, c,
                          ARC_ALIGN_RIGHT);
        if (on && r.adjustable) value_w = vw;
      }
      text(fit(r.label, L.w - 2 * L.pad - vw - (vw ? 4 : 0), fitted, sizeof fitted), L.pad, ty, c);
    }
    if (top > 0) fill(L.w - 2, y, 2, 3, L.fg);
    if (top + rows < n) fill(L.w - 2, L.h - 5, 2, 3, L.fg);
    S->gfx->end_frame();
  }
  return kBack;
}

int dialog(const char *title, const char *message, const char *const *buttons, int n, int sel) {
  Enter enter;
  int buttons_y = L.h;
  while (!closing()) {
    S->core->next_frame();
    if (closing()) break;
    uint32_t nav = navigation();
    if (kTouch && T.on(0, buttons_y, L.w, L.h)) {
      sel = T.x * n / L.w;
      if (T.tap) nav |= ARC_BTN_A;
    }
    if (nav & (ARC_BTN_LEFT | ARC_BTN_UP)) sel = (sel + n - 1) % n;
    if (nav & (ARC_BTN_RIGHT | ARC_BTN_DOWN)) sel = (sel + 1) % n;
    if (nav & ARC_BTN_A) return sel;
    if (nav & ARC_BTN_B) return kBack;

    frame(title);
    enter.step();
    const int m = L.compact ? 4 : 10;
    const int x = m, y = L.bar_h + (L.compact ? 1 : 6) + OY, w = L.w - 2 * m;
    const int h = L.h - (y - OY) - (L.compact ? 1 : 8);
    if (L.mono) outline(x, y, w, h, 4, 7, 0);
    else box(x, y, w, h, 6, L.panel);
    S->text->box(message, x + 6, y + (L.compact ? 3 : 8), w - 12, 7, ARC_ALIGN_CENTER);
    const int py = y + h - L.font->h - (L.compact ? 5 : 9);
    buttons_y = n > 1 ? py - 6 : L.bar_h + 2;  // a single button: anywhere
    for (int i = 0; i < n; i++) pill(buttons[i], x + w * (2 * i + 1) / (2 * n), py, i == sel);
    S->gfx->end_frame();
  }
  return kBack;
}

void notice(const char *title, const char *message) {
  const char *ok = "OK";
  dialog(title, message, &ok, 1);
}

int choose(const char *title, const char *const *choices, int count, int sel) {
  struct Choices {
    const char *const *text;
    int count;
  } c{choices, count};
  const int i = list({title, &c, [](void *p) { return static_cast<Choices *>(p)->count + 1; },
                      [](void *p, int row, Row &out) {
                        const auto &all = *static_cast<Choices *>(p);
                        out.label = row < all.count ? all.text[row] : tr("Back", "Назад");
                      }}, sel);
  return i == count ? kBack : i;
}

bool confirm(const char *title, const char *question) {
  const char *answers[] = {tr("No", "Ні"), tr("Yes", "Так")};
  return dialog(title, question, answers, 2) == 1;
}

bool keyboard(const char *title, const char *prompt, char *out, size_t size, uint32_t flags) {
  static const char *const kPages[3][4] = {
      {"1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm-_."},
      {"1234567890", "QWERTYUIOP", "ASDFGHJKL\"", "ZXCVBNM-_."},
      {"!@#$%^&*()", "-_+=[]{}\\|", ";:,.<>/?'\"", "~`        "},
  };
  static const char *const kUk[2][4] = {
      {"йцукенгшщз", "фівапролдж", "ячсмитьбює", "хїґ"},
      {"ЙЦУКЕНГШЩЗ", "ФІВАПРОЛДЖ", "ЯЧСМИТЬБЮЄ", "ХЇҐ"},
  };
  static const char *const kActions[5] = {"aA", "#+=", "___", "<x", "OK"};
  enum { K_SHIFT, K_SYM, K_SPACE, K_DEL, K_OK };
  constexpr size_t kMax = 160;
  char typed[kMax];
  const size_t limit = (size < kMax ? size : kMax) - 1;
  size_t length = 0;
  if (flags & kKeep) {
    length = strlen(out);
    if (length > limit) {
      length = limit;
      while (length && continuation(out[length])) --length;
    }
    memcpy(typed, out, length);
  }
  typed[length] = 0;
  const bool hidden = flags & kHidden, cyrillic = (flags & kCyrillic) && !hidden;
  int page = 0, cx = 0, cy = 1;

  const auto key = [&](int row, int col, char label[3]) {
    label[1] = label[2] = 0;
    if (page < 3) label[0] = kPages[page][row][col];
    else if (row == 3 && col >= 3) label[0] = ".,!?'_-"[col - 3];
    else memcpy(label, kUk[page - 3][row] + 2 * col, 2);
  };
  const auto add = [&](const char *s) {
    const size_t n = strlen(s);
    if (length + n > limit) return;
    memcpy(typed + length, s, n + 1);
    length += n;
  };
  const auto erase = [&] {
    if (!length) return;
    do --length;
    while (length && continuation(typed[length]));
    typed[length] = 0;
  };
  const auto finish = [&](bool accepted) {
    if (accepted) memcpy(out, typed, length + 1);
    wipe(typed, sizeof typed);
    return accepted;
  };

  // the field and the keys
  const int fy = L.bar_h + (L.compact ? -1 : 3), fh = L.font->h + (L.compact ? 0 : 5);
  const int ky = fy + fh + (L.compact ? 1 : 4), kw = (L.w - 4) / 10, kx = (L.w - kw * 10) / 2;
  const int kh = kTouch && T.present ? (L.h - ky) / 5 : L.compact ? 9 : 13;

  while (!closing()) {
    S->core->next_frame();
    if (closing()) break;
    uint32_t nav = navigation();
    if (kTouch && T.on(kx, ky, kw * 10, kh * 5)) {
      cy = (T.y - ky) / kh;
      cx = (T.x - kx) / (cy == 4 ? kw * 2 : kw);
      if (T.tap) nav |= ARC_BTN_A;
    }
    const int columns = cy == 4 ? 5 : 10;
    if (nav & ARC_BTN_LEFT) cx = (cx + columns - 1) % columns;
    if (nav & ARC_BTN_RIGHT) cx = (cx + 1) % columns;
    const int dy = nav & ARC_BTN_DOWN ? 1 : nav & ARC_BTN_UP ? 4 : 0;
    if (dy) {
      const int next = (cy + dy) % 5;
      if (next == 4) cx /= 2;  // the wide keys below
      if (cy == 4) cx *= 2;
      cy = next;
    }
    if (nav & ARC_BTN_B) {
      if (!length) return finish(false);
      erase();
    }
    if (nav & ARC_BTN_A) {
      char label[3];
      if (cy < 4) {
        key(cy, cx, label);
        if (label[0] != ' ') add(label);
      } else {
        switch (cx) {
          case K_SHIFT: page = page >= 3 ? 7 - page : page == 0 ? 1 : 0; break;
          case K_SYM: page = page >= 3 ? 0 : page == 2 ? (cyrillic ? 3 : 0) : 2; break;
          case K_SPACE: add(" "); break;
          case K_DEL: erase(); break;
          case K_OK: return finish(true);
        }
      }
    }

    frame(title);
    // the field: prompt, then the end of the text with a blinking cursor
    if (!L.mono) box(2, fy, L.w - 4, fh, 4, 1);
    S->text->use(S->text->font(L.small));
    const int pw = S->text->width(prompt) + 4;
    text(prompt, 5, fy + (fh - L.small->h) / 2 + 1, L.mono ? 7 : 6);
    S->text->use(S->text->font(L.font));
    char stars[kMax];
    const char *shown = typed;
    if (hidden) {
      memset(stars, '*', length);
      stars[length] = 0;
      shown = stars;
    }
    const int room = L.w - 10 - pw - 6;
    while (*shown && S->text->width(shown) > room) {
      do ++shown;
      while (continuation(*shown));
    }
    const int tw = S->text->draw(shown, 5 + pw, fy + (L.compact ? 0 : 3), 7, ARC_ALIGN_LEFT);
    if ((S->core->millis() / 400) % 2) fill(5 + pw + tw + 1, fy + (L.compact ? 1 : 3), 1, L.font->h - 1, 7);
    if (L.mono) fill(0, fy + fh, L.w, 1, 7);
    // the keys
    for (int r = 0; r < 5; r++) {
      const int w = r == 4 ? kw * 2 : kw;
      for (int i = 0; i < (r == 4 ? 5 : 10); i++) {
        const int x = kx + i * w, y = ky + r * kh;
        const bool on = r == cy && i == cx;
        char one[3];
        const char *label = one;
        if (r < 4) key(r, i, one);
        else label = i == K_SYM && cyrillic && page >= 2 ? (page == 2 ? "УК" : "abc") : kActions[i];
        if (r < 4 && one[0] == ' ') continue;
        if (on) box(x, y, w - 1, kh - 1, L.mono ? 1 : 3, L.sel_bg);
        else if (!L.mono) box(x, y, w - 1, kh - 1, 3, r == 4 ? 5 : 1);
        text(label, x + (w - 1) / 2, y + (kh - 1 - L.font->h) / 2 + 1, on ? L.sel_fg : 7, ARC_ALIGN_CENTER);
      }
    }
    S->gfx->end_frame();
  }
  return finish(false);
}

void working(const char *title, const char *message, int percent, const char *hint) {
  frame(title);
  const int cy = L.h / 2 - (L.compact ? 4 : 8), w = L.w - (L.compact ? 16 : 30);
  if (percent < 0) {
    S->text->box(message, 4, cy - L.font->h / 2, L.w - 8, L.fg, ARC_ALIGN_CENTER);
  } else {
    char fitted[160];
    text(fit(message, L.w - 8, fitted, sizeof fitted), L.w / 2, cy - L.font->h - 4, L.fg, ARC_ALIGN_CENTER);
    progress((L.w - w) / 2, cy, w, percent);
    if (hint) {
      S->text->use(S->text->font(L.small));
      S->text->box(hint, 4, cy + (L.mono ? 7 : 10) + 5 + L.small->h, L.w - 8, L.mono ? 7 : 6, ARC_ALIGN_CENTER);
      S->text->use(S->text->font(L.font));
    }
  }
  S->gfx->end_frame();
}

}  // namespace arc::ui
