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
  uint32_t palette_version = 0;  // changes with the palette (RGB565 mapping)
  uint8_t scanlines = 0, pixelate = 0;  // effects
  uint32_t tag = 0;
} g;

// Resources registered by the game: freed at game exit (gfxShutdown).
struct Image {
  const ArcSprite *src = nullptr;  // registered data, or &own for a surface
  ArcSprite own{};                 // a surface: own.data is its memory
  uint8_t format = 0;              // ARC_PIXELS_* for a surface, 0 for registered data
};
// The image table comes from the game's memory on first use (64 x 20 bytes).
Image *s_images = nullptr;
void (*s_images_release)(void *) = nullptr;
const ArcFont *s_fonts[ARC_GFX_FONTS] = {&kFontSmall, &kFontMain, &kFontLarge};
uint32_t s_display_class = ARC_DISPLAY_COLOR;  // of the canvas being drawn
void *(*s_allocate)(size_t) = nullptr;  // the game's memory for surfaces
void (*s_release)(void *) = nullptr;
// RGB565 -> palette index, rebuilt when the palette changes.
uint8_t *s_lut = nullptr;
uint32_t s_lut_version = ~0u;

// Tagged shapes of the frame being drawn and of the last one shown (gfx_pick).
// Allocated from the game's memory on the first gfx_tag, so games that never
// tag anything pay nothing.
struct Tagged {
  uint32_t tag;
  uint8_t kind;   // 0 image, 1 rectangle, 2 circle
  uint8_t image;  // image number
  uint8_t flags;
  uint8_t frame;
  int16_t x, y, w, h;  // canvas position; a circle's centre and radius in x, y, w
  int16_t cx0, cy0, cx1, cy1;
};
constexpr int kTagged = 64;
Tagged (*s_tagged)[kTagged] = nullptr;  // [2][kTagged]
int s_tagged_count[2] = {0, 0}, s_tagged_cur = 0;

int16_t clamp16(int v) { return int16_t(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

Image *imageOf(int32_t h) {
  return s_images && h >= 1 && h <= ARC_GFX_IMAGES && s_images[h - 1].src ? &s_images[h - 1] : nullptr;
}
void remember(uint8_t kind, int32_t image, uint32_t frame, uint32_t flags, int x, int y, int w, int h) {
  // Frames past 255 are not tracked: pick then treats the image as opaque.
  if (!g.tag || !s_tagged || s_tagged_count[s_tagged_cur] == kTagged) return;
  s_tagged[s_tagged_cur][s_tagged_count[s_tagged_cur]++] =
      {g.tag, kind, uint8_t(image), uint8_t(flags), uint8_t(frame > 255 ? 255 : frame),
       clamp16(x), clamp16(y), clamp16(w), clamp16(h), clamp16(g.cx0), clamp16(g.cy0), clamp16(g.cx1), clamp16(g.cy1)};
}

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
  g.palette_version++;
  g.scanlines = g.pixelate = 0;
  g.tag = 0;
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
  // A new canvas keeps the game's registered images and fonts.
  if (s_system_canvas_active) {
    g = s_sys->game;
    s_system_canvas_active = false;
  }
  backend().destroySurface(g.surface);
  g.surface = nullptr;
  s_allocate = allocate;
  s_release = release;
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
  s_display_class = display_class;
  return allocateCanvas(w, h, bpp, allocate, release);
}

int gfxBeginUi(int panel_w, int panel_h, void *(*allocate)(size_t), void (*release)(void *)) {
  const int scale = panel_w > 160 || panel_h > 120 ? 2 : 1;
  s_display_class = ARC_DISPLAY_COLOR;  // system screens on a colour panel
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
  for (int i = 1; i <= ARC_GFX_IMAGES; i++) gfxRelease(i);
  if (s_images) s_images_release(s_images);
  s_images = nullptr;
  for (int i = 3; i < ARC_GFX_FONTS; i++) s_fonts[i] = nullptr;
  if (s_lut) (s_release ? s_release : free)(s_lut);
  s_lut = nullptr;
  s_lut_version = ~0u;
  if (s_tagged) (s_release ? s_release : free)(s_tagged);
  s_tagged = nullptr;
  s_tagged_count[0] = s_tagged_count[1] = 0;
  s_allocate = nullptr;
  s_release = nullptr;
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
  f.scanlines = g.scanlines; f.pixelate = g.pixelate;
  // The tagged shapes of this frame are what gfx_pick answers from now on.
  s_tagged_cur ^= 1;
  s_tagged_count[s_tagged_cur] = 0;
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
  if (!rgb565) return;
  for (uint32_t i = 0; i < count && first + i < 256; i++) g.pal[first + i] = rgb565[i];
  g.palette_version++;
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

void gfxLine(int x0, int y0, int x1, int y1, uint32_t c) { backend().line(x0, y0, x1, y1, ink(c)); }
void gfxRect(int x, int y, int w, int h, uint32_t c) { backend().rect(x, y, w, h, ink(c)); }
void gfxFillRect(int x, int y, int w, int h, uint32_t c) {
  remember(1, 0, 0, 0, x, y, w, h);
  backend().fillRect(x, y, w, h, ink(c));
}
void gfxCircle(int x, int y, int r, uint32_t c) { backend().circle(x, y, r, ink(c)); }
void gfxFillCircle(int x, int y, int r, uint32_t c) {
  remember(2, 0, 0, 0, x, y, r, 0);
  backend().fillCircle(x, y, r, ink(c));
}

void gfxSprite(const ArcSprite *s, uint32_t frame, int x, int y, uint32_t flags) {
  if (!s || !g.surface || frame >= s->frames) return;
  backend().sprite(*s, frame, x - g.cam_x, y - g.cam_y, flags, g.remap);
}

namespace {
bool validSprite(const ArcSprite *s) {
  return s && s->w && s->h && s->frames && s->data && (s->bpp == 4 || s->bpp == 8);
}
uint8_t nearest(uint16_t c) {
  const int r = (c >> 11) << 3, gg = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
  int best = 0, best_d = 1 << 30;
  const int colours = g.bpp == 8 ? 256 : 16;  // what the canvas can store
  for (int i = 0; i < colours; i++) {
    const uint16_t p = g.pal[i];
    const int dr = r - ((p >> 11) << 3), dg = gg - (((p >> 5) & 63) << 2), db = b - ((p & 31) << 3);
    const int d = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
    if (d < best_d) { best_d = d; best = i; }
  }
  return uint8_t(best);
}
const uint8_t *paletteLut() {
  if (!s_lut) {
    s_lut = static_cast<uint8_t *>(s_allocate ? s_allocate(4096) : malloc(4096));
    if (!s_lut) return nullptr;
    s_lut_version = ~0u;
  }
  if (s_lut_version != g.palette_version) {
    for (int k = 0; k < 4096; k++)  // the middle of each 4-bit cell
      s_lut[k] = nearest(uint16_t(((k >> 8) << 12 | 1 << 11) | (((k >> 4) & 15) << 7 | 1 << 6) | ((k & 15) << 1 | 1)));
    s_lut_version = g.palette_version;
  }
  return s_lut;
}
// Draw a checked image at canvas position x, y.
void drawImage(const Image &im, uint32_t frame, int x, int y, uint32_t flags) {
  if (im.format == ARC_PIXELS_RGB565) {
    // Colours, not palette indexes: gfx_remap does not apply.
    const uint8_t *lut = paletteLut();
    if (lut) backend().rgb565(reinterpret_cast<const uint16_t *>(im.own.data), im.own.w, im.own.h, x, y, flags, lut,
                              im.own.transparent != ARC_NO_COLOR);
  } else {
    backend().sprite(*im.src, frame, x, y, flags, g.remap);
  }
}
}  // namespace

static bool imageTable() {
  if (s_images) return true;
  const size_t bytes = sizeof(Image) * ARC_GFX_IMAGES;
  s_images = static_cast<Image *>(s_allocate ? s_allocate(bytes) : malloc(bytes));
  if (!s_images) return false;
  s_images_release = s_allocate ? s_release : free;
  for (int i = 0; i < ARC_GFX_IMAGES; i++) s_images[i] = Image{};
  return true;
}

int32_t gfxImage(const ArcSprite *s) {
  if (!validSprite(s)) return ARC_GFX_EINVAL;
  if (!imageTable()) return ARC_GFX_ENOMEM;
  int free_slot = -1;
  for (int i = 0; i < ARC_GFX_IMAGES; i++) {
    if (s_images[i].src == s) return i + 1;
    if (!s_images[i].src && free_slot < 0) free_slot = i;
  }
  if (free_slot < 0) return ARC_GFX_EFULL;
  s_images[free_slot] = Image{};
  s_images[free_slot].src = s;
  return free_slot + 1;
}

int32_t gfxSurface(uint32_t w, uint32_t h, uint32_t format, uint32_t transparent, uint8_t **pixels) {
  if (pixels) *pixels = nullptr;
  if (!pixels || !g.surface || !w || !h || w > 1024 || h > 1024 ||
      (format != ARC_PIXELS_INDEX4 && format != ARC_PIXELS_INDEX8 && format != ARC_PIXELS_RGB565))
    return ARC_GFX_EINVAL;
  if (!imageTable()) return ARC_GFX_ENOMEM;
  int slot = -1;
  for (int i = 0; i < ARC_GFX_IMAGES && slot < 0; i++)
    if (!s_images[i].src) slot = i;
  if (slot < 0) return ARC_GFX_EFULL;
  const size_t bytes = (size_t(w) * format + 7) / 8 * h;
  auto *memory = static_cast<uint8_t *>(s_allocate ? s_allocate(bytes) : malloc(bytes));
  if (!memory) return ARC_GFX_ENOMEM;
  memset(memory, 0, bytes);
  Image &im = s_images[slot];
  im = Image{};
  im.format = uint8_t(format);
  // RGB565: any transparent value but ARC_NO_COLOR keys out ARC_RGB565_KEY.
  im.own = {uint16_t(w), uint16_t(h), uint8_t(format == ARC_PIXELS_RGB565 ? 16 : format),
            uint8_t(format == ARC_PIXELS_RGB565 && transparent != ARC_NO_COLOR ? 0 : transparent), 1, memory};
  im.src = &im.own;
  *pixels = memory;
  return slot + 1;
}

// The software backend reads a surface when it is drawn; a GPU backend uploads it here.
void gfxTouch(int32_t) {}

void gfxRelease(int32_t h) {
  Image *im = imageOf(h);
  if (!im) return;
  if (im->format) (s_release ? s_release : free)(const_cast<uint8_t *>(im->own.data));
  *im = Image{};
}

void gfxDraw(int32_t h, uint32_t frame, int x, int y, uint32_t flags) {
  const Image *im = imageOf(h);
  if (!im || !g.surface || frame >= im->src->frames) return;
  x -= g.cam_x; y -= g.cam_y;
  remember(0, h, frame, flags, x, y, im->src->w, im->src->h);
  drawImage(*im, frame, x, y, flags);
}

int32_t gfxEffect(uint32_t effect, uint32_t strength) {
  ArcCaps c{};
  c.display_class = uint8_t(s_display_class);
  gfxRenderCaps(c);
  if (effect > 15 || !(c.effects & (1u << effect))) return ARC_GFX_EUNSUPPORTED;
  if (effect == ARC_FX_SCANLINES) g.scanlines = uint8_t(strength > 255 ? 255 : strength);
  if (effect == ARC_FX_PIXELATE) g.pixelate = uint8_t(strength < 2 ? 0 : strength > 16 ? 16 : strength);
  return 0;
}

void gfxTag(uint32_t tag) {
  g.tag = tag;
  if (tag && !s_tagged && g.surface) {
    const size_t bytes = sizeof(Tagged) * 2 * kTagged;
    s_tagged = static_cast<Tagged (*)[kTagged]>(s_allocate ? s_allocate(bytes) : malloc(bytes));
    s_tagged_count[0] = s_tagged_count[1] = 0;
  }
}

uint32_t gfxPick(int x, int y) {
  if (!s_tagged) return 0;
  const int last = s_tagged_cur ^ 1;
  for (int i = s_tagged_count[last] - 1; i >= 0; i--) {
    const Tagged &t = s_tagged[last][i];
    if (x < t.cx0 || x >= t.cx1 || y < t.cy0 || y >= t.cy1) continue;
    if (t.kind == 1) {
      if (x >= t.x && x < t.x + t.w && y >= t.y && y < t.y + t.h) return t.tag;
    } else if (t.kind == 2) {
      if ((x - t.x) * (x - t.x) + (y - t.y) * (y - t.y) <= t.w * t.w) return t.tag;
    } else if (x >= t.x && x < t.x + t.w && y >= t.y && y < t.y + t.h) {
      const Image *im = imageOf(t.image);
      if (!im) continue;
      if (im->format == ARC_PIXELS_RGB565 || t.frame == 255) return t.tag;
      const ArcSprite &s = *im->src;
      const int sx = (t.flags & ARC_FLIP_X) ? s.w - 1 - (x - t.x) : x - t.x;
      const int sy = (t.flags & ARC_FLIP_Y) ? s.h - 1 - (y - t.y) : y - t.y;
      const int stride = s.bpp == 8 ? s.w : (s.w + 1) / 2;
      const uint8_t *row = s.data + (size_t(t.frame) * s.h + sy) * stride;
      const uint8_t c = s.bpp == 8 ? row[sx] : (sx & 1) ? (row[sx >> 1] & 15) : (row[sx >> 1] >> 4);
      if (c != s.transparent) return t.tag;
    }
  }
  return 0;
}

void gfxRenderCaps(ArcCaps &c) {
  c.render = ARC_RENDER_SOFTWARE;
  c.images = ARC_GFX_IMAGES;
  c.effects = uint16_t(1u << ARC_FX_PIXELATE);
  if (c.display_class == ARC_DISPLAY_COLOR) c.effects |= uint16_t(1u << ARC_FX_SCANLINES);
}

void gfxTilemap(int32_t tiles, const ArcTilemap *m, int x, int y) {
  const Image *im = imageOf(tiles);
  if (!m || !m->map || !im || im->format == ARC_PIXELS_RGB565 || !g.surface) return;
  if (m->tile_w != im->src->w || m->tile_h != im->src->h) return;
  const int tw = m->tile_w, th = m->tile_h;
  // Only the tiles that can be visible.
  const int left = g.cam_x - x, top = g.cam_y - y;
  int c0 = left / tw, r0 = top / th;
  if (left < 0) c0 = 0;
  if (top < 0) r0 = 0;
  const int c1 = (left + g.w) / tw + 1, r1 = (top + g.h) / th + 1;
  for (int r = r0; r < r1 && r < m->rows; r++)
    for (int c = c0; c < c1 && c < m->cols; c++) {
      const uint8_t t = m->map[r * m->cols + c];
      if (t != ARC_NO_COLOR && t < im->src->frames)
        backend().sprite(*im->src, t, x + c * tw - g.cam_x, y + r * th - g.cam_y, 0, g.remap);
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
int32_t gfxFont(const ArcFont *f) {
  if (!f || !f->count || !f->codepoints || !f->bitmaps || !f->w || !f->h) return ARC_GFX_EINVAL;
  for (int i = 0; i < ARC_GFX_FONTS; i++)
    if (s_fonts[i] == f) return i + 1;
  for (int i = 3; i < ARC_GFX_FONTS; i++)
    if (!s_fonts[i]) { s_fonts[i] = f; return i + 1; }
  return ARC_GFX_EFULL;
}
const ArcFont *fontData(int32_t h) { return h >= 1 && h <= ARC_GFX_FONTS ? s_fonts[h - 1] : nullptr; }
void textFontHandle(int32_t h) {
  const ArcFont *f = fontData(h);
  g.font = f ? f : &kFontMain;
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
