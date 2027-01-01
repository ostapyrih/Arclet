#include "system/ui.h"

#include <stdio.h>
#include <string.h>

#include "hal/features.h"
#include "system/ui_kernel.h"

namespace arc::ui {

namespace {
const ArcSys *S;
const ArcSystemApi *A;
const Kernel *K;  // the launcher's; nullptr = a system app is on the screen
Look L;
uint8_t language = ARC_LANG_EN;
Touch T;
constexpr bool kTouch = ARCLET_TOUCH;  // false: the compiler drops what depends on it

bool continuation(char c) { return (uint8_t(c) & 0xC0) == 0x80; }
int clamp(int v, int low, int high) { return v < low ? low : v > high ? high : v; }

void fill(int x, int y, int w, int h, uint32_t c) {
  if (w > 0 && h > 0) S->gfx->fill_rect(x, y, w, h, c);
}
void text(const char *s, int x, int y, uint32_t c, uint32_t align = ARC_ALIGN_LEFT) { S->text->draw(s, x, y, c, align); }
void use(const ArcFont *font) { S->text->use(S->text->font(font)); }

// ">", 2 * n + 1 pixels tall.
void chevron(int x, int cy, int n, uint32_t c) {
  for (int i = -n; i <= n; i++) fill(x + n - (i < 0 ? -i : i), cy + i, n > 2 ? 2 : 1, 1, c);
}

uint32_t toned(uint8_t tone, uint32_t plain) {
  return tone == kGood ? L.good : tone == kAccent ? L.accent : tone == kWarn ? L.warn : plain;
}

// Left of `right`: each mark returns its own left edge.
int batteryMark(int right, int y, const ArcSystemState &st) {
  const uint32_t ink = st.battery >= 0 && st.battery <= 15 ? L.warn : L.fg;
  int x = right - 13;
  S->gfx->rect(x, y, 12, 6, ink);
  fill(x + 12, y + 2, 1, 2, ink);
  if (st.battery > 0) fill(x + 2, y + 2, 1 + 7 * st.battery / 100, 2, ink);
  if (st.battery < 0) {
    fill(x + 5, y + 2, 2, 2, L.dim);
  } else {
    char percent[8];
    snprintf(percent, sizeof percent, "%d%%", int(st.battery));
    x -= 3;
    x -= small(percent, x, y + !L.compact, ink, ARC_ALIGN_RIGHT);
  }
  if (st.power == ARC_POWER_FULL) {  // a check mark
    for (int i = 0; i < 5; i++) fill(x - 7 + i, y + (i < 2 ? 2 + i : 4 - (i - 2)) , 1, 2, L.good);
    return x - 7;
  }
  if (st.power == ARC_POWER_CONNECTED) {  // a lightning bolt
    static const uint8_t bolt[] = {1, 2, 7, 2, 4};
    for (int row = 0; row < 5; row++)
      for (int col = 0; col < 3; col++)
        if (bolt[row] >> (2 - col) & 1) fill(x - 5 + col, y + row, 1, 1, L.fg);
    return x - 5;
  }
  return x;
}

int wifiMark(int right, int y, const ArcSystemState &st) {
  const bool connecting = st.wifi == ARC_WIFI_CONNECTING;
  if (!connecting && st.wifi != ARC_WIFI_CONNECTED) return right;
  const int x = right - 7;
  const bool lit = !connecting || (S->core->millis() / 500) % 2;  // the dot stays while it connects
  if (lit) fill(x, y, 7, 1, L.fg), fill(x + 2, y + 2, 3, 1, L.fg);
  fill(x + 3, y + 4, 1, 1, L.fg);
  return x;
}

void topBar(const char *title, bool clock) {
  const ArcSystemState st = state();
  language = st.language;
  if (!L.mono) fill(0, 0, L.w, L.bar_h - (L.compact ? 1 : 0), L.panel);
  else fill(0, L.bar_h - 2, L.w, 1, L.fg);
  const int y = L.compact ? 2 : 4;
  int right = wifiMark(batteryMark(L.w - L.pad, y, st) - 4, y, st) - 4;
  if (st.developer) right -= small("DEV", right, y, L.warn, ARC_ALIGN_RIGHT) + 4;  // never on unnoticed
  if (clock && st.clock >= 0) {
    char now[6] = "00:00";
    const int h = st.clock / 60 % 24, m = st.clock % 60;
    now[0] = char('0' + h / 10), now[1] = char('0' + h % 10);
    now[3] = char('0' + m / 10), now[4] = char('0' + m % 10);
    right -= small(now, right - 2, y + (L.compact ? 0 : 1), L.dim, ARC_ALIGN_RIGHT) + 6;
  }
  use(L.compact ? L.small : L.font);
  int x = L.pad;
  if (kTouch && T.present && !clock) {  // tap here to go back
    chevron(x, y + 2, 2, L.accent);
    fill(x, y + 2, 5, 1, 0);
    x += 6;
  }
  char name[96];
  if (right - x > S->text->width("..")) text(fit(title, right - x, name, sizeof name), x, L.compact ? 2 : 3, L.fg);
  use(L.font);
}

// A frame with a part of it filled.
void gauge(int x, int y, int w, int h, int percent, uint32_t frame_color) {
  S->gfx->rect(x, y, w, h, frame_color);
  fill(x + 2, y + 2, (w - 4) * clamp(percent, 0, 100) / 100, h - 4, L.accent);
}
int gaugeHeight() { return L.compact ? 7 : 9; }

bool setUp(const ArcSys *sys, const ArcSystemApi *api, const Kernel *kernel) {
  S = sys, A = api, K = kernel;
  A->canvas();
  L.w = S->gfx->width();
  L.h = S->gfx->height();
  ArcDisplayInfo panel{};
  S->display->info(&panel);
  L.mono = panel.panel == ARC_PANEL_MONO;
  L.compact = L.w < 160 || L.h < 120;
  L.font = S->text->font_data(ARC_FONT_MAIN);
  L.small = S->text->font_data(ARC_FONT_SMALL);
  L.large = S->text->font_data(ARC_FONT_LARGE);
  L.pad = L.compact ? 3 : 5;
  L.bar_h = L.compact ? 12 : 14, L.foot_h = L.compact ? 8 : 13, L.row_h = L.compact ? 11 : 17;
  L.bg = 0, L.fg = 7;
  if (L.mono) L.dim = L.line = L.accent = L.good = L.warn = 7, L.panel = L.sel_fg = 0;
  else L.dim = 6, L.line = L.panel = 1, L.accent = 12, L.good = 11, L.warn = 8, L.sel_fg = 0;
  T.present = false;
  if (kTouch) {
    ArcInputInfo input{};
    S->input->info(&input);
    T.present = input.pointer != 0;
    if (T.present && L.compact) L.row_h += 3;  // room for a finger
  }
  S->core->set_frame_rate(60);
  language = state().language;
  return true;
}
}  // namespace

bool begin(const ArcSys *sys) {
  const ArcSystemApi *api = arc_system_api(sys);
  return api && setUp(sys, api, nullptr);
}
bool begin(const ArcSys *sys, const ArcSystemApi *api, const Kernel *kernel) { return setUp(sys, api, kernel); }

const ArcSys &system() { return *S; }
const ArcSystemApi &api() { return *A; }
const Look &look() { return L; }
bool closing() { return K ? K->closing() : S->core->should_exit() != 0; }
ArcSystemState state() {
  ArcSystemState st{};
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
  const uint32_t pressed = K ? K->navigation() : A->taps() | (S->input->repeat() & kDirections);
  return pressed | (kTouch && touch().tapped(0, 0, L.w / 2, L.bar_h + 2) ? ARC_BTN_B : 0);
}

void frame(const char *title, bool clock) {
  S->gfx->clear(L.bg);
  topBar(title, clock);
}

int bottom() { return L.h - L.foot_h; }

void footer(const char *what) {
  const int y = bottom();
  if (L.mono) fill(0, y, L.w, 1, L.fg);
  else fill(0, y, L.w, L.foot_h, L.panel);
  char fitted[96];
  use(L.small);
  text(fit(what, L.w - 2 * L.pad, fitted, sizeof fitted), L.w / 2, y + (L.compact ? 2 : 4), L.dim, ARC_ALIGN_CENTER);
  use(L.font);
}

const char *hints(const char *verb) {
  static char line[64];
  const char *back = tr("B BACK", "B НАЗАД");
  if (!verb) return back;
  snprintf(line, sizeof line, "A %s   %s", verb, back);
  return line;
}

int small(const char *s, int x, int y, uint32_t color, uint32_t align) {
  use(L.small);
  const int width = S->text->draw(s, x, y, color, align);
  use(L.font);
  return width;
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

void selection(int x, int y, int w, int h) {
  if (L.mono) return fill(x, y, w, h, L.fg);
  fill(x, y, w, h, L.accent);
  fill(x + 2, y + 1, w - 3, h - 2, L.panel);
  fill(x + 1, y + 1, 1, 1, L.panel);
  fill(x + 1, y + h - 2, 1, 1, L.panel);
}

int buttonHeight() { return L.compact ? 11 : 18; }

void button(const char *label, int x, int y, int w, bool on) {
  const int h = buttonHeight();
  if (on) selection(x, y, w, h);
  else if (L.mono) S->gfx->rect(x, y, w, h, L.fg);
  else box(x, y, w, h, 1, L.panel);
  char fitted[64];
  const bool tight = (L.compact && w < 48) || S->text->width(label) > w - 4;  // short ones in a row look alike
  if (tight) use(L.small);
  text(fit(label, w - 4, fitted, sizeof fitted), x + w / 2, y + (h - (tight ? L.small->h : L.font->h) + 1) / 2,
       on && L.mono ? 0 : L.fg, ARC_ALIGN_CENTER);
  use(L.font);
}

void progress(int x, int y, int w, int percent) {
  percent = clamp(percent, 0, 100);
  gauge(x, y, w, gaugeHeight(), percent, L.dim);
  char b[8];
  snprintf(b, sizeof b, "%d%%", percent);
  small(b, x + w / 2, y + gaugeHeight() + 4, L.dim, ARC_ALIGN_CENTER);
}

// ---------------- whole screens
namespace {

// Draws the card and returns the height it took.
int drawCard(const List &v, const Card &c, int y) {
  const int x = L.pad, w = L.w - 2 * L.pad;
  const bool gauged = c.level >= 0;
  char fitted[96];
  if (L.compact) {
    int tx = x;
    if (c.art && v.art && c.line1) v.art(v.ctx, -1, x + 2, y + 3, 12), tx += 19;
    const int vw = c.value ? small(c.value, x + w, y + 2, L.fg, ARC_ALIGN_RIGHT) + 4 : 0;
    text(fit(c.title, x + w - tx - vw, fitted, sizeof fitted), tx, y + 1, L.fg);
    if (gauged) gauge(x, y + 10, w, 7, c.level, L.fg);
    else if (c.line1) use(L.small), text(fit(c.line1, x + w - tx, fitted, sizeof fitted), tx, y + 11, L.fg), use(L.font);
    return gauged || c.line1 ? 19 : 11;
  }
  const int picture = c.art && v.art ? c.art : c.icon ? 2 * kIconW : 0;
  const int lines = 20 + (c.line1 ? 9 : 0) + (c.line2 ? 9 : 0);
  const int h = gauged ? 41 : picture + 10 > lines ? picture + 10 : lines;
  const int tx = x + 5 + (picture ? picture + 8 : 0), right = x + w - 5;
  box(x, y, w, h, 1, L.panel);
  if (c.art && v.art) v.art(v.ctx, -1, x + 5, y + (h - picture) / 2, picture);
  else if (c.icon) icon(c.icon, x + 5, y + (h - 2 * kIconH) / 2, 2, L.accent);
  const int vw = c.value ? small(c.value, right, y + 8, L.dim, ARC_ALIGN_RIGHT) + 4 : 0;
  text(fit(c.title, right - tx - vw, fitted, sizeof fitted), tx, y + 6, L.fg);
  use(L.small);
  if (gauged) {
    gauge(tx, y + 18, right - tx, 9, c.level, L.dim);
    if (c.line1) text(c.line1, tx, y + 31, toned(c.tone1, L.dim));
    if (c.line2) text(c.line2, right, y + 31, toned(c.tone2, L.dim), ARC_ALIGN_RIGHT);
  } else {
    if (c.line1) text(fit(c.line1, right - tx, fitted, sizeof fitted), tx, y + 18, toned(c.tone1, L.dim));
    if (c.line2) text(fit(c.line2, right - tx, fitted, sizeof fitted), tx, y + 27, toned(c.tone2, L.dim));
  }
  use(L.font);
  return h + 4;
}

// Returns where its value starts, for a finger.
int drawRow(const List &v, const Row &r, int i, bool on, int x, int y, int h) {
  const int w = L.w - L.pad - x;
  if (on) selection(x - !L.mono, y, w + 2 * !L.mono, h);
  else if (!L.mono) fill(x, y + h - 1, w, 1, L.line);
  const uint32_t ink = !r.enabled ? (L.mono ? L.fg : 13) : on && L.mono ? 0 : on && v.left ? L.accent : L.fg;
  const uint32_t quiet = on ? (L.mono ? 0 : L.accent) : L.dim;
  const uint32_t value_ink = on && L.mono ? 0 : toned(r.tone, quiet);
  const bool tall = v.tall && !L.compact, sub = tall && r.sub && *r.sub;
  const int cy = y + (h - 1) / 2, ty = sub ? y + (h - 17) / 2 : y + (h - L.font->h) / 2;

  int left = x + 4, right = L.w - L.pad - 3;
  if (L.mono) {
    if (on) chevron(x + 2, cy, 3, 0);
    left = x + 11;
  } else if (!L.compact && v.art && v.art_size) {
    v.art(v.ctx, i, left, y + (h - v.art_size) / 2, v.art_size);
    left += v.art_size + 5;
  } else if (!L.compact && r.icon) {
    icon(r.icon, left, y + (h - kIconH) / 2, 1, quiet);
    left += kIconW + 4;
  }

  if (r.more) right -= 4, chevron(right + (L.mono ? 0 : 1), cy, L.mono ? 3 : 2, quiet), right -= 4;
  if (r.dot && !L.compact) right -= 4, fill(right, cy - 2, 4, 4, r.dot), right -= 4;
  int value_x = L.w;
  char fitted[160];
  if (r.value && *r.value) {
    use(L.small);
    char shown[96];
    snprintf(shown, sizeof shown, on && r.adjustable && r.level < 0 ? "< %s >" : "%s", r.value);
    // the value takes what the label leaves, but no less than half the row
    use(L.font);
    const int room = right - left - 6 - (sub ? 0 : S->text->width(r.label)), half = (right - left) / 2;
    use(L.small);
    fit(shown, room > half ? room : half, fitted, sizeof fitted);
    const int width = S->text->width(fitted);
    if (r.badge && !L.compact) {
      const int bw = width + 8 > 42 ? width + 8 : 42, by = y + h - 13;
      const bool good = r.tone == kGood;
      box(right - bw + 1, by, bw, 10, 1, good ? 3 : on ? L.accent : L.panel);
      text(fitted, right - bw / 2 + 1, by + 3, good || !on ? L.fg : 0, ARC_ALIGN_CENTER);
      value_x = right - bw;
    } else {
      text(fitted, right, y + (h - 5) / 2, value_ink, ARC_ALIGN_RIGHT);
      value_x = right - width;
      if (r.level >= 0 && !L.compact) {  // the sliders stand one under another
        const int bar = right - 23 - 24;
        gauge(bar, cy - 3, 23, 7, r.level, 13);
        value_x = bar;
      }
    }
    use(L.font);
  }
  const int end = value_x < L.w && !(sub && r.badge) ? value_x - 4 : right;
  text(fit(r.label, end - left, fitted, sizeof fitted), left, ty, ink);
  if (sub) {
    use(L.small);
    text(fit(r.sub, (value_x < L.w ? value_x - 4 : right) - left, fitted, sizeof fitted), left, ty + 11, L.dim);
    use(L.font);
  }
  return value_x;
}

int ask(const char *title, const char *message, const char *const *buttons, int n, int sel, bool shown) {
  int buttons_y = L.h, scroll = 0, hidden = 0;
  const int line = L.font->h + L.font->line_gap, gap = 4;
  const int width = (L.w - 2 * L.pad - gap * (n - 1)) / n;
  for (; !closing(); shown = true) {
    if (shown) {
      S->core->next_frame();
      if (closing()) break;
      uint32_t nav = navigation();
      if (kTouch) {
        scroll += T.rows(line) * line;
        if (T.on(0, buttons_y, L.w, L.h)) {
          sel = clamp((T.x - L.pad) / (width + gap), 0, n - 1);
          if (T.tap) nav |= ARC_BTN_A;
        }
      }
      // A message longer than the screen scrolls.
      if (hidden && (nav & ARC_BTN_DOWN)) scroll += line;
      else if (hidden && (nav & ARC_BTN_UP)) scroll -= line;
      else if (nav & (ARC_BTN_LEFT | ARC_BTN_UP)) sel = (sel + n - 1) % n;
      else if (nav & (ARC_BTN_RIGHT | ARC_BTN_DOWN)) sel = (sel + 1) % n;
      if (nav & ARC_BTN_A) return sel;
      if (nav & ARC_BTN_B) return kBack;
    }

    frame(title);
    // The buttons speak for themselves: a small screen gives the footer's place to the text.
    const int end = L.compact ? L.h : bottom() - 4, by = end - buttonHeight();
    const int x = L.pad, w = L.w - 2 * L.pad, y = L.bar_h + (L.compact ? 0 : 4), h = by - y - (L.compact ? 1 : 4);
    if (!L.mono) box(x, y, w, h, 1, L.panel);
    const int edge = L.compact ? 0 : 5, room = h - 2 * edge;
    const int tall = S->text->box(message, x + edge, -4096, w - 2 * edge, L.fg, ARC_ALIGN_CENTER);
    hidden = tall > room ? tall - room : 0;
    scroll = clamp(scroll, 0, hidden);
    S->gfx->clip(x, y + edge, w, room);
    S->text->box(message, x + edge, y + edge + (hidden ? -scroll : (room - tall) / 2), w - 2 * edge, L.fg, ARC_ALIGN_CENTER);
    S->gfx->clip(0, 0, 0, 0);
    if (scroll < hidden) fill(L.w - L.pad - 3, y + h - 4, 2, 3, L.accent);
    if (scroll) fill(L.w - L.pad - 3, y + 1, 2, 3, L.accent);
    buttons_y = n > 1 ? by - 4 : L.bar_h + 2;  // a single button: anywhere
    for (int i = 0; i < n; i++) button(buttons[i], x + i * (width + gap), by, width, i == sel);
    if (!L.compact) footer(hints(tr("select", "вибрати")));
    S->gfx->end_frame();
  }
  return kBack;
}

}  // namespace

int list(const List &v, int &sel) {
  int top = 0, rows = 0, rows_y = 0, pitch = L.row_h, value_x = L.w;
  const bool tall = v.tall && !L.compact;
  const int left = v.left ? v.left : L.pad;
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
      if (T.scroll(pitch, rows, n, top, sel)) {
        for (int k = 0; k < rows; k++) {  // the nearest row in sight that takes the cursor
          const int low = sel - k, high = sel + k;
          if (low >= top && selectable(low)) { sel = low; break; }
          if (high < top + rows && selectable(high)) { sel = high; break; }
        }
      }
      const int i = T.row(rows_y, pitch, rows, top, n);
      if (selectable(i)) {
        sel = i;
        if (T.tap)  // the left half of an adjustable value turns it down
          nav |= get(i).adjustable && T.x >= value_x - 4 && T.x < (value_x + L.w) / 2 ? ARC_BTN_LEFT : ARC_BTN_A;
      }
    }
    const bool active = selectable(sel);
    bool adjusts = active && v.adjust && get(sel).adjustable;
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
    } else if (v.turn) {
      const int swipe = kTouch ? T.columns(L.w / 3) : 0;
      if (swipe || (nav & (ARC_BTN_LEFT | ARC_BTN_RIGHT))) v.turn(v.ctx, swipe ? swipe : nav & ARC_BTN_RIGHT ? 1 : -1);
    }
    if ((nav & ARC_BTN_B) && v.back) return kBack;

    frame(v.title);
    int y = L.bar_h + (L.compact ? 0 : 4);
    if (v.card) {
      Card card;
      v.card(v.ctx, card);
      y += drawCard(v, card, y);
    }
    const char *message = v.message ? v.message(v.ctx) : nullptr;
    if (message && *message) {  // one row at least stays in sight
      const int room = bottom() - (n ? L.row_h : 0) - y;
      S->gfx->clip(0, y, L.w, room);
      const int h = S->text->box(message, L.pad + !L.compact * 4, y, L.w - 2 * (L.pad + !L.compact * 4), L.fg, ARC_ALIGN_LEFT) + 3;
      S->gfx->clip(0, 0, 0, 0);
      y += h < room ? h : room;
    }
    // Rows move a little closer together when that shows all of them.
    const int room = bottom() - y, close = T.present || (v.art && v.art_size) ? 15 : 13;
    pitch = tall ? 28 : L.row_h;
    if (!L.compact && !tall && n && n * pitch > room && room / n >= close) pitch = room / n;
    rows = room / pitch, rows_y = y;
    if (rows < 1) rows = 1;
    if (sel < top) top = sel;
    if (sel >= top + rows) top = sel - rows + 1;
    top = clamp(top, 0, n > rows ? n - rows : 0);
    if (!n) S->text->box(v.empty, L.pad, y + 6, L.w - 2 * L.pad, L.dim, ARC_ALIGN_CENTER);
    if (v.side) v.side(v.ctx, sel);
    value_x = L.w;
    adjusts = false;
    bool usable = false;
    for (int k = 0; k < rows && top + k < n; k++) {
      get(top + k);
      const bool on = top + k == sel && !r.info;
      const int value = drawRow(v, r, top + k, on, left, y + k * pitch, pitch - 1);
      if (on) value_x = value, adjusts = r.adjustable && v.adjust, usable = r.enabled;
    }
    if (rows < n) {
      const int track = rows * pitch - 2, thumb = track * rows / n > 4 ? track * rows / n : 4;
      fill(L.w - 2, y + top * (track - thumb) / (n - rows), 2, thumb, L.accent);
    }
    if (adjusts) footer(tr("L/R CHANGE   B BACK", "L/R ЗМІНИТИ   B НАЗАД"));
    else if (usable && !v.back) footer(tr("A SELECT", "A ВИБРАТИ"));
    else footer(hints(usable ? (v.verb ? v.verb : tr("select", "вибрати")) : nullptr));
    S->gfx->end_frame();
  }
  return kBack;
}

int dialog(const char *title, const char *message, const char *const *buttons, int n, int sel) {
  return ask(title, message, buttons, n, sel, true);
}
int ask(const char *title, const char *message, const char *const *buttons, int n) {
  return ask(title, message, buttons, n, 0, false);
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
  return list({title, &c, [](void *p) { return static_cast<Choices *>(p)->count; },
               [](void *p, int row, Row &out) { out.label = static_cast<Choices *>(p)->text[row]; }}, sel);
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
  const bool bare = L.compact;  // a small screen has no room for the top bar
  const int fy = bare ? 0 : L.bar_h + 3, fh = L.font->h + (bare ? 1 : 5);
  const int ky = fy + fh + (bare ? 2 : 3), kw = (L.w - 4) / 10, kx = (L.w - kw * 10) / 2;
  const int kh = (L.h - ky) / 5;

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

    if (bare) S->gfx->clear(L.bg);
    else frame(title);
    // the field: prompt, then the end of the text with a blinking cursor
    if (!L.mono) box(2, fy, L.w - 4, fh, 1, L.panel);
    use(L.small);
    const int pw = S->text->width(prompt) + 4;
    text(prompt, 5, fy + (fh - L.small->h) / 2 + 1, L.dim);
    use(L.font);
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
    const int tw = S->text->draw(shown, 5 + pw, fy + (bare ? 0 : 3), 7, ARC_ALIGN_LEFT);
    if ((S->core->millis() / 400) % 2) fill(5 + pw + tw + 1, fy + (bare ? 0 : 3), 1, L.font->h - 1, 7);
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
        if (on) box(x, y, w - 1, kh - 1, 1, L.accent);
        else if (!L.mono) box(x, y, w - 1, kh - 1, 1, L.panel);
        text(label, x + (w - 1) / 2, y + (kh - 1 - L.font->h) / 2 + 1, on ? L.sel_fg : 7, ARC_ALIGN_CENTER);
      }
    }
    S->gfx->end_frame();
  }
  return finish(false);
}

void working(const char *title, const char *message, int percent, const char *hint) {
  frame(title);
  const int edge = L.compact ? 0 : 5, x = L.pad + edge, w = L.w - 2 * x;
  const int y = L.bar_h + edge, h = bottom() - edge - y;
  if (!L.mono) box(L.pad, y, L.w - 2 * L.pad, h, 1, L.panel);
  const int below = percent < 0 ? 0 : gaugeHeight() + L.small->h + 10;  // the bar and its number
  const int tall = S->text->box(message, x, -4096, w, L.fg, ARC_ALIGN_CENTER);
  int ty = y + (h - tall - below) / 2;
  if (ty < y) ty = y;
  S->text->box(message, x, ty, w, L.fg, ARC_ALIGN_CENTER);
  if (percent >= 0) progress(x, ty + tall + 5, w, percent);
  if (hint) footer(hint);
  S->gfx->end_frame();
}

}  // namespace arc::ui
