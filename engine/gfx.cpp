#include "engine/gfx.h"

#include <stdlib.h>
#include <string.h>
#include <algorithm>

#include "engine/fonts.h"

namespace arclet::engine {

namespace {
struct Canvas {
  int w = 0, h = 0, bpp = 8, stride = 0;
  uint8_t *buf[2] = {nullptr, nullptr};
  void (*release)(void *) = nullptr;
  int back = 0;
  uint16_t pal[256];
  uint16_t pal_frame[2][256];  // palette as it was when each buffer was finished
  uint8_t mono[256];
  uint8_t mono_frame[2][256];
  bool custom_mono = false;
  uint8_t remap[256];
  int cam_x = 0, cam_y = 0;
  int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;  // clip, x1/y1 exclusive
  const ArcFont *font = &kFontMain;
} g;

// Default palette: 16 general-purpose colours; in 256 mode followed by a
// 6x6x6 colour cube and a grey ramp.
constexpr uint16_t rgb(int r, int g_, int b) { return uint16_t(((r >> 3) << 11) | ((g_ >> 2) << 5) | (b >> 3)); }
const uint16_t kBase16[16] = {
    rgb(0, 0, 0),       rgb(29, 43, 83),    rgb(126, 37, 83),   rgb(0, 135, 81),
    rgb(171, 82, 54),   rgb(95, 87, 79),    rgb(194, 195, 199), rgb(255, 241, 232),
    rgb(255, 0, 77),    rgb(255, 163, 0),   rgb(255, 236, 39),  rgb(0, 228, 54),
    rgb(41, 173, 255),  rgb(131, 118, 156), rgb(255, 119, 168), rgb(255, 204, 170)};

uint8_t lumaLevel(uint16_t c) {
  const int r = (c >> 11) << 3, gg = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
  const int y = (77 * r + 150 * gg + 29 * b) >> 8;  // 0..255
  // Five clean steps (black, 25%, 50%, 75%, white) instead of 17: near-white
  // colours stay solid (text keeps every pixel) and greys become regular
  // patterns rather than noisy ones on a 1-bit screen.
  return uint8_t((y * 4 + 127) / 255 * 4);
}

void refreshMono() {
  if (g.custom_mono) return;
  for (int i = 0; i < 256; i++) g.mono[i] = lumaLevel(g.pal[i]);
}

inline void put(int x, int y, uint8_t c) {
  uint8_t *b = g.buf[g.back];
  if (g.bpp == 8) {
    b[y * g.stride + x] = c;
  } else {
    uint8_t &p = b[y * g.stride + (x >> 1)];
    p = (x & 1) ? uint8_t((p & 0xF0) | (c & 0x0F)) : uint8_t((p & 0x0F) | (c << 4));
  }
}
inline uint8_t get(const uint8_t *b, int stride, int bpp, int x, int y) {
  if (bpp == 8) return b[y * stride + x];
  const uint8_t p = b[y * stride + (x >> 1)];
  return (x & 1) ? (p & 0x0F) : (p >> 4);
}
inline bool inClip(int x, int y) { return x >= g.cx0 && x < g.cx1 && y >= g.cy0 && y < g.cy1; }
inline void plot(int x, int y, uint32_t c) {
  if (g.buf[0] && inClip(x, y)) put(x, y, g.remap[c & 0xFF]);
}
void hline(int x0, int x1, int y, uint32_t c) {  // inclusive
  if (!g.buf[0] || y < g.cy0 || y >= g.cy1) return;
  if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
  if (x0 < g.cx0) x0 = g.cx0;
  if (x1 >= g.cx1) x1 = g.cx1 - 1;
  const uint8_t v = g.remap[c & 0xFF];
  for (int x = x0; x <= x1; x++) put(x, y, v);
}
}  // namespace

namespace {
void setup(int w, int h, int bpp, int stride) {
  g.w = w; g.h = h; g.bpp = bpp; g.stride = stride; g.back = 0;
  for (int i = 0; i < 256; i++) {
    if (i < 16) g.pal[i] = kBase16[i];
    else if (i < 232) { const int n = i - 16; g.pal[i] = rgb(n / 36 * 51, n / 6 % 6 * 51, n % 6 * 51); }
    else { const int v = (i - 232) * 255 / 23; g.pal[i] = rgb(v, v, v); }
    g.remap[i] = uint8_t(i);
  }
  g.custom_mono = false;
  refreshMono();
  g.cam_x = g.cam_y = 0;
  gfxClip(0, 0, 0, 0);
  g.font = &kFontMain;
}

struct SystemCanvas {
  Canvas game;  // the game's canvas while the system draws
  uint16_t pal[256];
  uint8_t mono[256];
  uint8_t buf[2][64 * 64];  // 128x64, 4 bpp
  int next = 0;
};
SystemCanvas *s_sys = nullptr;
bool s_system_canvas_active = false;
}  // namespace

bool gfxSystemBegin() {
  if (!s_sys) s_sys = static_cast<SystemCanvas *>(calloc(1, sizeof(SystemCanvas)));
  if (!s_sys) return false;
  s_sys->game = g;
  s_system_canvas_active = true;
  g.buf[0] = s_sys->buf[s_sys->next];
  g.buf[1] = nullptr;
  setup(128, 64, 4, 64);
  return true;
}

FrameRef gfxSystemEnd() {
  FrameRef f;
  if (!s_system_canvas_active) return f;
  memcpy(s_sys->pal, g.pal, sizeof g.pal);
  memcpy(s_sys->mono, g.mono, sizeof g.mono);
  f.pixels = g.buf[0]; f.w = g.w; f.h = g.h; f.bpp = g.bpp;
  f.palette = s_sys->pal; f.mono_levels = s_sys->mono;
  s_sys->next ^= 1;  // the display may still read this one while the next is drawn
  g = s_sys->game;
  s_system_canvas_active = false;
  return f;
}

namespace {
int allocateCanvas(int w, int h, int bpp, void *(*allocate)(size_t) = nullptr, void (*release)(void *) = nullptr) {
  gfxShutdown();
  g.release = release;
  const int stride = bpp == 8 ? w : (w + 1) / 2;
  const size_t bytes = size_t(stride) * h;
  for (auto &buffer : g.buf) {
    buffer = static_cast<uint8_t *>(allocate ? allocate(bytes) : calloc(1, bytes));
    if (!buffer) { gfxShutdown(); return -1; }
    if (allocate) memset(buffer, 0, bytes);
  }
  setup(w, h, bpp, stride);
  return 0;
}
}  // namespace

int gfxBegin(uint32_t mode, uint32_t display_class, void *(*allocate)(size_t), void (*release)(void *)) {
  int w, h, bpp;
  switch (mode) {
    case ARC_GFX_COLOR16: w = 160; h = 120; bpp = 4; break;
    case ARC_GFX_COLOR256: w = 160; h = 120; bpp = 8; break;
    case ARC_GFX_MONO: w = 128; h = 64; bpp = 4; break;
    default: gfxShutdown(); return -2;
  }
  // Colour games run on a mono display only if they declare the mono mode (spec 2.5).
  if (display_class == ARC_DISPLAY_MONO && mode != ARC_GFX_MONO) {
    gfxShutdown();
    return -2;
  }
  return allocateCanvas(w, h, bpp, allocate, release);
}

int gfxBeginUi(int panel_w, int panel_h, void *(*allocate)(size_t), void (*release)(void *)) {
  const int scale = panel_w > 160 || panel_h > 120 ? 2 : 1;
  return allocateCanvas(std::max(1, panel_w / scale), std::max(1, panel_h / scale), 4, allocate, release);
}

void gfxShutdown() {
  if (s_system_canvas_active) {
    g = s_sys->game;
    s_system_canvas_active = false;
  }
  for (auto &b : g.buf) {
    if (b) (g.release ? g.release : free)(b);
    b = nullptr;
  }
  g.release = nullptr;
  g.w = g.h = 0;
}

bool gfxActive() { return g.buf[0] != nullptr; }

FrameRef gfxSwap() {
  FrameRef f;
  if (!g.buf[0]) return f;
  const int front = g.back;
  memcpy(g.pal_frame[front], g.pal, sizeof g.pal);
  memcpy(g.mono_frame[front], g.mono, sizeof g.mono);
  f.pixels = g.buf[front]; f.w = g.w; f.h = g.h; f.bpp = g.bpp;
  f.palette = g.pal_frame[front]; f.mono_levels = g.mono_frame[front];
  return f;
}

void gfxFlip() {
  if (!g.buf[0]) return;
  const int front = g.back;
  g.back ^= 1;
  // Keep the previous image in the new back buffer, so partial redraws work too.
  memcpy(g.buf[g.back], g.buf[front], size_t(g.stride) * g.h);
}

int gfxWidth() { return g.w; }
int gfxHeight() { return g.h; }

void gfxPalette(uint32_t first, uint32_t count, const uint16_t *rgb565) {
  for (uint32_t i = 0; i < count && first + i < 256; i++) g.pal[first + i] = rgb565[i];
  refreshMono();
}

void gfxMonoMap(const uint8_t *levels) {
  g.custom_mono = levels != nullptr;
  if (levels) for (int i = 0; i < 256; i++) g.mono[i] = levels[i] > 16 ? 16 : levels[i];
  else refreshMono();
}

void gfxRemap(uint32_t from, uint32_t to) { g.remap[from & 0xFF] = uint8_t(to); }
void gfxCamera(int x, int y) { g.cam_x = x; g.cam_y = y; }

void gfxClip(int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) { g.cx0 = g.cy0 = 0; g.cx1 = g.w; g.cy1 = g.h; return; }
  g.cx0 = x < 0 ? 0 : x; g.cy0 = y < 0 ? 0 : y;
  g.cx1 = x + w > g.w ? g.w : x + w; g.cy1 = y + h > g.h ? g.h : y + h;
}

void gfxClear(uint32_t c) {
  if (!g.buf[0]) return;
  const uint8_t v = g.remap[c & 0xFF];
  memset(g.buf[g.back], g.bpp == 8 ? v : uint8_t((v & 15) * 0x11), size_t(g.stride) * g.h);
}

void gfxPixel(int x, int y, uint32_t c) { plot(x, y, c); }
uint32_t gfxGetPixel(int x, int y) {
  if (!g.buf[0] || x < 0 || y < 0 || x >= g.w || y >= g.h) return 0;
  return get(g.buf[g.back], g.stride, g.bpp, x, y);
}

void gfxLine(int x0, int y0, int x1, int y1, uint32_t c) {
  if (y0 == y1) return hline(x0, x1, y0, c);
  int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, err = dx + dy;
  for (;;) {
    plot(x0, y0, c);
    if (x0 == x1 && y0 == y1) break;
    const int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

void gfxRect(int x, int y, int w, int h, uint32_t c) {
  if (w <= 0 || h <= 0) return;
  hline(x, x + w - 1, y, c);
  hline(x, x + w - 1, y + h - 1, c);
  for (int i = y + 1; i < y + h - 1; i++) { plot(x, i, c); plot(x + w - 1, i, c); }
}

void gfxFillRect(int x, int y, int w, int h, uint32_t c) {
  for (int i = 0; i < h; i++) hline(x, x + w - 1, y + i, c);
}

void gfxCircle(int x0, int y0, int r, uint32_t c) {
  int x = r, y = 0, err = 1 - r;
  while (x >= y) {
    plot(x0 + x, y0 + y, c); plot(x0 - x, y0 + y, c); plot(x0 + x, y0 - y, c); plot(x0 - x, y0 - y, c);
    plot(x0 + y, y0 + x, c); plot(x0 - y, y0 + x, c); plot(x0 + y, y0 - x, c); plot(x0 - y, y0 - x, c);
    y++;
    if (err < 0) err += 2 * y + 1;
    else { x--; err += 2 * (y - x) + 1; }
  }
}

void gfxFillCircle(int x0, int y0, int r, uint32_t c) {
  int x = r, y = 0, err = 1 - r;
  while (x >= y) {
    hline(x0 - x, x0 + x, y0 + y, c); hline(x0 - x, x0 + x, y0 - y, c);
    hline(x0 - y, x0 + y, y0 + x, c); hline(x0 - y, x0 + y, y0 - x, c);
    y++;
    if (err < 0) err += 2 * y + 1;
    else { x--; err += 2 * (y - x) + 1; }
  }
}

void gfxSprite(const ArcSprite *s, uint32_t frame, int x, int y, uint32_t flags) {
  if (!s || !g.buf[0] || frame >= s->frames) return;
  x -= g.cam_x; y -= g.cam_y;
  if (x >= g.cx1 || y >= g.cy1 || x + s->w <= g.cx0 || y + s->h <= g.cy0) return;
  const int stride = s->bpp == 8 ? s->w : (s->w + 1) / 2;
  const uint8_t *base = s->data + size_t(frame) * stride * s->h;
  const int ys = y < g.cy0 ? g.cy0 - y : 0, ye = y + s->h > g.cy1 ? g.cy1 - y : s->h;
  const int xs = x < g.cx0 ? g.cx0 - x : 0, xe = x + s->w > g.cx1 ? g.cx1 - x : s->w;
  for (int j = ys; j < ye; j++) {
    const int sy = (flags & ARC_FLIP_Y) ? s->h - 1 - j : j;
    for (int i = xs; i < xe; i++) {
      const int sx = (flags & ARC_FLIP_X) ? s->w - 1 - i : i;
      const uint8_t c = get(base, stride, s->bpp, sx, sy);
      if (c != s->transparent) put(x + i, y + j, g.remap[c]);
    }
  }
}

void gfxTilemap(const ArcTilemap *m, int x, int y) {
  if (!m || !m->tiles || !g.buf[0]) return;
  const int tw = m->tiles->w, th = m->tiles->h;
  // Only the tiles that can be visible.
  const int left = g.cam_x - x, top = g.cam_y - y;
  int c0 = left / tw, r0 = top / th;
  if (left < 0) c0 = 0;
  if (top < 0) r0 = 0;
  const int c1 = (left + g.w) / tw + 1, r1 = (top + g.h) / th + 1;
  for (int r = r0; r < r1 && r < m->rows; r++)
    for (int c = c0; c < c1 && c < m->cols; c++) {
      const uint8_t t = m->map[r * m->cols + c];
      if (t != ARC_NO_COLOR) gfxSprite(m->tiles, t, x + c * tw, y + r * th, 0);
    }
}

// ---------------- text ----------------
uint32_t utf8Next(const char *&p) {
  const uint8_t c = uint8_t(*p);
  if (!c) return 0;
  int n = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
  uint32_t cp = n == 0 ? c : n == 1 ? (c & 0x1F) : n == 2 ? (c & 0x0F) : (c & 0x07);
  p++;
  while (n-- > 0) {
    if ((uint8_t(*p) & 0xC0) != 0x80) return 0xFFFD;  // broken sequence
    cp = (cp << 6) | (uint8_t(*p++) & 0x3F);
  }
  return cp;
}

namespace {
int glyphIndex(const ArcFont *f, uint32_t cp) {
  int lo = 0, hi = f->count - 1;
  while (lo <= hi) {
    const int mid = (lo + hi) / 2;
    if (f->codepoints[mid] == cp) return mid;
    if (f->codepoints[mid] < cp) lo = mid + 1; else hi = mid - 1;
  }
  return -1;
}
int glyphFor(const ArcFont *f, uint32_t cp) {
  int i = glyphIndex(f, cp);
  if (i < 0) i = glyphIndex(f, '?');
  return i;
}
int advanceOf(const ArcFont *f, int gi) { return (f->advance ? f->advance[gi] : f->w) + f->spacing; }

void drawGlyph(const ArcFont *f, int gi, int x, int y, uint32_t c) {
  const int rb = (f->w + 7) / 8;
  const uint8_t *bits = f->bitmaps + size_t(gi) * rb * f->h;
  for (int r = 0; r < f->h; r++)
    for (int col = 0; col < f->w; col++)
      if (bits[r * rb + col / 8] & (0x80 >> (col & 7))) plot(x + col, y + r, c);
}

// Width of the text up to `end` (or the end of the line).
int runWidth(const char *p, const char *end) {
  int w = 0;
  while (*p && p != end && *p != '\n') {
    const int gi = glyphFor(g.font, utf8Next(p));
    if (gi >= 0) w += advanceOf(g.font, gi);
  }
  return w > 0 ? w - g.font->spacing : 0;
}

int drawRun(const char *p, const char *end, int x, int y, uint32_t c, uint32_t align, int box_w) {
  const int w = runWidth(p, end);
  // In a box, x is its left edge; without one, x is the anchor (centre or right end).
  if (align == ARC_ALIGN_CENTER) x += box_w ? (box_w - w) / 2 : -(w / 2);
  else if (align == ARC_ALIGN_RIGHT) x += box_w ? box_w - w : -w;
  while (*p && p != end && *p != '\n') {
    const int gi = glyphFor(g.font, utf8Next(p));
    if (gi < 0) continue;
    drawGlyph(g.font, gi, x, y, c);
    x += advanceOf(g.font, gi);
  }
  return w;
}
}  // namespace

const ArcFont *fontBuiltin(uint32_t id) {
  return id == ARC_FONT_SMALL ? &kFontSmall : id == ARC_FONT_LARGE ? &kFontLarge : &kFontMain;
}
void textFont(const ArcFont *f) { g.font = f ? f : &kFontMain; }

int textDraw(const char *s, int x, int y, uint32_t c, uint32_t align) {
  int widest = 0;
  for (const char *line = s;;) {
    const int w = drawRun(line, nullptr, x, y, c, align, 0);
    if (w > widest) widest = w;
    const char *nl = strchr(line, '\n');
    if (!nl) break;
    line = nl + 1;
    y += g.font->h + g.font->line_gap;
  }
  return widest;
}

int textWidth(const char *s) {
  int widest = 0;
  for (const char *line = s;;) {
    const int w = runWidth(line, nullptr);
    if (w > widest) widest = w;
    const char *nl = strchr(line, '\n');
    if (!nl) break;
    line = nl + 1;
  }
  return widest;
}

int textBox(const char *s, int x, int y, int w, uint32_t c, uint32_t align) {
  const int line_h = g.font->h + g.font->line_gap;
  int lines = 0;
  const char *p = s;
  while (*p) {
    // Take words while they fit; a word longer than the box is cut by characters.
    const char *end = p, *last_space = nullptr;
    while (*end && *end != '\n') {
      const char *next = end;
      utf8Next(next);
      if (runWidth(p, next) > w) break;
      if (*end == ' ') last_space = end;
      end = next;
    }
    if (*end && *end != '\n' && last_space) end = last_space;
    if (end == p) utf8Next(end);  // at least one character per line
    drawRun(p, end, x, y + lines * line_h, c, align, w);
    lines++;
    p = end;
    if (*p == ' ' || *p == '\n') p++;
  }
  return lines * line_h - (lines ? g.font->line_gap : 0);
}

// ---------------- conversions ----------------
namespace {
const uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
}

void frameToMono(const FrameRef &f, uint8_t out[1024]) {
  memset(out, 0, 1024);
  const int stride = f.bpp == 8 ? f.w : (f.w + 1) / 2;
  const int w = f.w < 128 ? f.w : 128, h = f.h < 64 ? f.h : 64;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const uint8_t level = f.mono_levels[get(f.pixels, stride, f.bpp, x, y)];
      if (level > kBayer[y & 3][x & 3]) out[(y >> 3) * 128 + x] |= uint8_t(1 << (y & 7));
    }
}

int fitScale(int src_w, int src_h, int out_w, int out_h) {
  int s = 1;
  while (src_w * (s + 1) <= out_w && src_h * (s + 1) <= out_h) s++;
  return s;
}

void frameRowRgb565(const FrameRef &f, int out_y, int out_w, int out_h, int scale, uint16_t border,
                    uint16_t *row) {
  if (f.fit_to_panel || f.w > out_w || f.h > out_h) {
    const int w = std::max(1, std::min(out_w, f.w * out_h / f.h));
    const int h = std::max(1, std::min(out_h, f.h * out_w / f.w));
    const int left = (out_w - w) / 2, y = out_y - (out_h - h) / 2;
    std::fill_n(row, out_w, border);
    if (y >= 0 && y < h) {
      const int sy = y * f.h / h, stride = f.bpp == 8 ? f.w : (f.w + 1) / 2;
      for (int x = 0; x < w; x++)
        row[left + x] = f.palette[get(f.pixels, stride, f.bpp, x * f.w / w, sy)];
    }
    return;
  }
  const int ox = (out_w - f.w * scale) / 2, oy = (out_h - f.h * scale) / 2;
  const int sy = (out_y - oy);
  if (sy < 0 || sy >= f.h * scale) { for (int x = 0; x < out_w; x++) row[x] = border; return; }
  const int y = sy / scale, stride = f.bpp == 8 ? f.w : (f.w + 1) / 2;
  int x = 0;
  for (; x < ox; x++) row[x] = border;
  for (int i = 0; i < f.w; i++) {
    const uint16_t c = f.palette[get(f.pixels, stride, f.bpp, i, y)];
    for (int k = 0; k < scale; k++) row[x++] = c;
  }
  for (; x < out_w; x++) row[x] = border;
}

void monoRowRgb565(const uint8_t *frame, int out_y, int out_w, int out_h, int scale, uint16_t fg,
                   uint16_t bg, uint16_t border, uint16_t *row) {
  const int ox = (out_w - 128 * scale) / 2, oy = (out_h - 64 * scale) / 2;
  const int sy = out_y - oy;
  if (sy < 0 || sy >= 64 * scale) { for (int x = 0; x < out_w; x++) row[x] = border; return; }
  const int y = sy / scale;
  int x = 0;
  for (; x < ox; x++) row[x] = border;
  for (int i = 0; i < 128; i++) {
    const uint16_t c = (frame[(y >> 3) * 128 + i] >> (y & 7)) & 1 ? fg : bg;
    for (int k = 0; k < scale; k++) row[x++] = c;
  }
  for (; x < out_w; x++) row[x] = border;
}

}  // namespace arclet::engine
