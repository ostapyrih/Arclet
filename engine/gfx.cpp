#include "engine/gfx.h"

#include <stdlib.h>
#include <string.h>
#include <algorithm>

#include "engine/fonts.h"
#include "engine/render_backend.h"

// The engine half of 2D rendering (PLAN 2.7): game-visible state and checks.
// Pixels are drawn by the render backend (render_backend.h).
namespace arclet::engine {

namespace {
RenderBackend &backend() { return softwareBackend(); }

struct Canvas {
  Surface *surface = nullptr;  // null while no game or UI canvas is open
  int w = 0, h = 0, bpp = 8;
  int back = 0;  // which of the two buffers is drawn into (palette snapshots)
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

// Make the backend draw where g says, with g's clip.
void target() {
  backend().bind(g.surface);
  if (g.surface) backend().clip(g.cx0, g.cy0, g.cx1, g.cy1);
}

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

inline uint8_t ink(uint32_t c) { return g.remap[c & 0xFF]; }
}  // namespace

namespace {
void setup(int w, int h, int bpp) {
  g.w = w; g.h = h; g.bpp = bpp; g.back = 0;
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
  Surface *surface;  // 128x64, 4 bpp, two buffers drawn in turn
  uint16_t pal[256];
  uint8_t mono[256];
};
SystemCanvas *s_sys = nullptr;
bool s_system_canvas_active = false;
}  // namespace

bool gfxSystemBegin() {
  if (!s_sys) {
    s_sys = static_cast<SystemCanvas *>(calloc(1, sizeof(SystemCanvas)));
    if (!s_sys) return false;
    s_sys->surface = backend().createSurface(128, 64, 4, 2, nullptr, nullptr);
    if (!s_sys->surface) { free(s_sys); s_sys = nullptr; return false; }
  }
  s_sys->game = g;
  s_system_canvas_active = true;
  g.surface = s_sys->surface;
  setup(128, 64, 4);
  target();
  return true;
}

FrameRef gfxSystemEnd() {
  FrameRef f;
  if (!s_system_canvas_active) return f;
  memcpy(s_sys->pal, g.pal, sizeof g.pal);
  memcpy(s_sys->mono, g.mono, sizeof g.mono);
  const SurfacePixels p = backend().finish();
  f.pixels = p.pixels; f.w = p.w; f.h = p.h; f.bpp = p.bpp;
  f.palette = s_sys->pal; f.mono_levels = s_sys->mono;
  backend().flip(false);  // the display may still read this one while the next is drawn
  g = s_sys->game;
  s_system_canvas_active = false;
  target();
  return f;
}

namespace {
int allocateCanvas(int w, int h, int bpp, void *(*allocate)(size_t) = nullptr, void (*release)(void *) = nullptr) {
  gfxShutdown();
  g.surface = backend().createSurface(w, h, bpp, 2, allocate, release);
  if (!g.surface) return -1;
  setup(w, h, bpp);
  target();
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
  backend().destroySurface(g.surface);
  g.surface = nullptr;
  g.w = g.h = 0;
  target();
}

bool gfxActive() { return g.surface != nullptr; }

FrameRef gfxSwap() {
  FrameRef f;
  if (!g.surface) return f;
  const int front = g.back;
  memcpy(g.pal_frame[front], g.pal, sizeof g.pal);
  memcpy(g.mono_frame[front], g.mono, sizeof g.mono);
  const SurfacePixels p = backend().finish();
  f.pixels = p.pixels; f.w = p.w; f.h = p.h; f.bpp = p.bpp;
  f.palette = g.pal_frame[front]; f.mono_levels = g.mono_frame[front];
  return f;
}

void gfxFlip() {
  if (!g.surface) return;
  g.back ^= 1;
  // Keep the previous image in the new back buffer, so partial redraws work too.
  backend().flip(true);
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
  if (w <= 0 || h <= 0) { g.cx0 = g.cy0 = 0; g.cx1 = g.w; g.cy1 = g.h; }
  else {
    g.cx0 = x < 0 ? 0 : x; g.cy0 = y < 0 ? 0 : y;
    g.cx1 = x + w > g.w ? g.w : x + w; g.cy1 = y + h > g.h ? g.h : y + h;
  }
  if (g.surface) backend().clip(g.cx0, g.cy0, g.cx1, g.cy1);
}

void gfxClear(uint32_t c) { backend().clear(ink(c)); }

void gfxPixel(int x, int y, uint32_t c) { backend().pixel(x, y, ink(c)); }
uint32_t gfxGetPixel(int x, int y) {
  if (!g.surface || x < 0 || y < 0 || x >= g.w || y >= g.h) return 0;
  return backend().readPixel(x, y);
}

void gfxLine(int x0, int y0, int x1, int y1, uint32_t c) { backend().line(x0, y0, x1, y1, ink(c)); }
void gfxRect(int x, int y, int w, int h, uint32_t c) { backend().rect(x, y, w, h, ink(c)); }
void gfxFillRect(int x, int y, int w, int h, uint32_t c) { backend().fillRect(x, y, w, h, ink(c)); }
void gfxCircle(int x, int y, int r, uint32_t c) { backend().circle(x, y, r, ink(c)); }
void gfxFillCircle(int x, int y, int r, uint32_t c) { backend().fillCircle(x, y, r, ink(c)); }

void gfxSprite(const ArcSprite *s, uint32_t frame, int x, int y, uint32_t flags) {
  if (!s || !g.surface || frame >= s->frames) return;
  backend().sprite(*s, frame, x - g.cam_x, y - g.cam_y, flags, g.remap);
}

void gfxTilemap(const ArcTilemap *m, int x, int y) {
  if (!m || !m->tiles || !g.surface) return;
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

void drawGlyph(const ArcFont *f, int gi, int x, int y, uint32_t c) { backend().glyph(*f, gi, x, y, ink(c)); }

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

}  // namespace arclet::engine
