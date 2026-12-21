// Software render backend: indexed canvases in RAM (PLAN 2.7), and the
// conversion of their frames for displays (declared in gfx.h).
#include <stdlib.h>
#include <string.h>
#include <algorithm>

#include "engine/gfx.h"
#include "engine/render_backend.h"

namespace arclet::engine {

struct Surface {
  int w = 0, h = 0, bpp = 8, stride = 0, buffers = 1, back = 0;
  uint8_t *buf[2] = {nullptr, nullptr};
  void (*release)(void *) = nullptr;
};

namespace {

inline uint8_t get(const uint8_t *b, int stride, int bpp, int x, int y) {
  if (bpp == 8) return b[y * stride + x];
  const uint8_t p = b[y * stride + (x >> 1)];
  return (x & 1) ? (p & 0x0F) : (p >> 4);
}

class Software final : public RenderBackend {
 public:
  Surface *createSurface(int w, int h, int bpp, int buffers, void *(*allocate)(size_t),
                         void (*release)(void *)) override {
    auto *s = static_cast<Surface *>(calloc(1, sizeof(Surface)));
    if (!s) return nullptr;
    s->w = w; s->h = h; s->bpp = bpp; s->stride = bpp == 8 ? w : (w + 1) / 2;
    s->buffers = buffers < 2 ? 1 : 2;
    s->release = release;
    const size_t bytes = size_t(s->stride) * h;
    for (int i = 0; i < s->buffers; i++) {
      s->buf[i] = static_cast<uint8_t *>(allocate ? allocate(bytes) : calloc(1, bytes));
      if (!s->buf[i]) { destroySurface(s); return nullptr; }
      if (allocate) memset(s->buf[i], 0, bytes);
    }
    return s;
  }

  void destroySurface(Surface *s) override {
    if (!s) return;
    if (s == t_) t_ = nullptr;
    for (auto *b : s->buf)
      if (b) (s->release ? s->release : free)(b);
    free(s);
  }

  void bind(Surface *s) override {
    t_ = s;
    if (s) { b_ = s->buf[s->back]; cx0_ = cy0_ = 0; cx1_ = s->w; cy1_ = s->h; }
  }
  void clip(int x0, int y0, int x1, int y1) override { cx0_ = x0; cy0_ = y0; cx1_ = x1; cy1_ = y1; }

  void clear(uint8_t v) override {
    if (!t_) return;
    memset(b_, t_->bpp == 8 ? v : uint8_t((v & 15) * 0x11), size_t(t_->stride) * t_->h);
  }
  void pixel(int x, int y, uint8_t c) override { plot(x, y, c); }

  void line(int x0, int y0, int x1, int y1, uint8_t c) override {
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

  void rect(int x, int y, int w, int h, uint8_t c) override {
    if (w <= 0 || h <= 0) return;
    hline(x, x + w - 1, y, c);
    hline(x, x + w - 1, y + h - 1, c);
    for (int i = y + 1; i < y + h - 1; i++) { plot(x, i, c); plot(x + w - 1, i, c); }
  }

  void fillRect(int x, int y, int w, int h, uint8_t c) override {
    for (int i = 0; i < h; i++) hline(x, x + w - 1, y + i, c);
  }

  void circle(int x0, int y0, int r, uint8_t c) override {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
      plot(x0 + x, y0 + y, c); plot(x0 - x, y0 + y, c); plot(x0 + x, y0 - y, c); plot(x0 - x, y0 - y, c);
      plot(x0 + y, y0 + x, c); plot(x0 - y, y0 + x, c); plot(x0 + y, y0 - x, c); plot(x0 - y, y0 - x, c);
      y++;
      if (err < 0) err += 2 * y + 1;
      else { x--; err += 2 * (y - x) + 1; }
    }
  }

  void fillCircle(int x0, int y0, int r, uint8_t c) override {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
      hline(x0 - x, x0 + x, y0 + y, c); hline(x0 - x, x0 + x, y0 - y, c);
      hline(x0 - y, x0 + y, y0 + x, c); hline(x0 - y, x0 + y, y0 - x, c);
      y++;
      if (err < 0) err += 2 * y + 1;
      else { x--; err += 2 * (y - x) + 1; }
    }
  }

  void sprite(const ArcSprite &s, uint32_t frame, int x, int y, uint32_t flags,
              const uint8_t remap[256]) override {
    if (!t_) return;
    if (x >= cx1_ || y >= cy1_ || x + s.w <= cx0_ || y + s.h <= cy0_) return;
    const int stride = s.bpp == 8 ? s.w : (s.w + 1) / 2;
    const uint8_t *base = s.data + size_t(frame) * stride * s.h;
    const int ys = y < cy0_ ? cy0_ - y : 0, ye = y + s.h > cy1_ ? cy1_ - y : s.h;
    const int xs = x < cx0_ ? cx0_ - x : 0, xe = x + s.w > cx1_ ? cx1_ - x : s.w;
    for (int j = ys; j < ye; j++) {
      const int sy = (flags & ARC_FLIP_Y) ? s.h - 1 - j : j;
      for (int i = xs; i < xe; i++) {
        const int sx = (flags & ARC_FLIP_X) ? s.w - 1 - i : i;
        const uint8_t c = get(base, stride, s.bpp, sx, sy);
        if (c != s.transparent) put(x + i, y + j, remap[c]);
      }
    }
  }

  void rgb565(const uint16_t *px, int w, int h, int x, int y, uint32_t flags,
              const uint8_t lut[4096], bool keyed) override {
    if (!t_) return;
    if (x >= cx1_ || y >= cy1_ || x + w <= cx0_ || y + h <= cy0_) return;
    const int ys = y < cy0_ ? cy0_ - y : 0, ye = y + h > cy1_ ? cy1_ - y : h;
    const int xs = x < cx0_ ? cx0_ - x : 0, xe = x + w > cx1_ ? cx1_ - x : w;
    for (int j = ys; j < ye; j++) {
      const uint16_t *row = px + size_t((flags & ARC_FLIP_Y) ? h - 1 - j : j) * w;
      for (int i = xs; i < xe; i++) {
        const uint16_t c = row[(flags & ARC_FLIP_X) ? w - 1 - i : i];
        if (keyed && c == ARC_RGB565_KEY) continue;
        put(x + i, y + j, lut[((c >> 4) & 0xF00) | ((c >> 3) & 0xF0) | ((c >> 1) & 0xF)]);
      }
    }
  }

  void glyph(const ArcFont &f, int index, int x, int y, uint8_t c) override {
    const int rb = (f.w + 7) / 8;
    const uint8_t *bits = f.bitmaps + size_t(index) * rb * f.h;
    for (int r = 0; r < f.h; r++)
      for (int col = 0; col < f.w; col++)
        if (bits[r * rb + col / 8] & (0x80 >> (col & 7))) plot(x + col, y + r, c);
  }

  SurfacePixels finish() override {
    SurfacePixels p;
    if (!t_) return p;
    p.pixels = b_; p.w = t_->w; p.h = t_->h; p.bpp = t_->bpp;
    return p;
  }

  void flip(bool keep_image) override {
    if (!t_ || t_->buffers < 2) return;
    const uint8_t *front = b_;
    t_->back ^= 1;
    b_ = t_->buf[t_->back];
    if (keep_image) memcpy(b_, front, size_t(t_->stride) * t_->h);
  }

 private:
  Surface *t_ = nullptr;
  uint8_t *b_ = nullptr;  // back buffer of t_
  int cx0_ = 0, cy0_ = 0, cx1_ = 0, cy1_ = 0;

  inline void put(int x, int y, uint8_t c) {
    if (t_->bpp == 8) {
      b_[y * t_->stride + x] = c;
    } else {
      uint8_t &p = b_[y * t_->stride + (x >> 1)];
      p = (x & 1) ? uint8_t((p & 0xF0) | (c & 0x0F)) : uint8_t((p & 0x0F) | (c << 4));
    }
  }
  inline void plot(int x, int y, uint8_t c) {
    if (t_ && x >= cx0_ && x < cx1_ && y >= cy0_ && y < cy1_) put(x, y, c);
  }
  void hline(int x0, int x1, int y, uint8_t c) {  // inclusive
    if (!t_ || y < cy0_ || y >= cy1_) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (x0 < cx0_) x0 = cx0_;
    if (x1 >= cx1_) x1 = cx1_ - 1;
    for (int x = x0; x <= x1; x++) put(x, y, c);
  }
};

Software s_software;

}  // namespace

RenderBackend &softwareBackend() { return s_software; }

// ---------------- conversions for displays ----------------
namespace {
const uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
}

// ARC_FX_PIXELATE: every pixel of a block shows the block's top-left one.
inline int block(int v, int n) { return n > 1 ? v - v % n : v; }

void frameToMono(const FrameRef &f, uint8_t out[1024]) {
  memset(out, 0, 1024);
  const int stride = f.bpp == 8 ? f.w : (f.w + 1) / 2;
  const int w = f.w < 128 ? f.w : 128, h = f.h < 64 ? f.h : 64;
  const int ox = (128 - w) / 2, oy = (64 - h) / 2;  // a smaller canvas sits in the middle
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const uint8_t level =
          f.mono_levels[get(f.pixels, stride, f.bpp, block(x, f.pixelate), block(y, f.pixelate))];
      const int px = x + ox, py = y + oy;
      if (level > kBayer[py & 3][px & 3]) out[(py >> 3) * 128 + px] |= uint8_t(1 << (py & 7));
    }
}

int fitScale(int src_w, int src_h, int out_w, int out_h) {
  int s = 1;
  while (src_w * (s + 1) <= out_w && src_h * (s + 1) <= out_h) s++;
  return s;
}

namespace {
// ARC_FX_SCANLINES: darken a panel row by strength/256.
void darken(uint16_t *row, int n, int strength) {
  const int keep = 256 - strength;
  for (int i = 0; i < n; i++) {
    const uint16_t c = row[i];
    row[i] = uint16_t(((((c >> 11) * keep) >> 8) << 11) | (((((c >> 5) & 63) * keep) >> 8) << 5) |
                      (((c & 31) * keep) >> 8));
  }
}
void rowWithoutEffects(const FrameRef &f, int out_y, int out_w, int out_h, int scale, uint16_t border,
                       uint16_t *row);
}  // namespace

void frameRowRgb565(const FrameRef &f, int out_y, int out_w, int out_h, int scale, uint16_t border,
                    uint16_t *row) {
  rowWithoutEffects(f, out_y, out_w, out_h, scale, border, row);
  // Darken the last panel row of each canvas row, or every other row when not scaled.
  if (f.scanlines && (scale > 1 ? out_y % scale == scale - 1 : out_y & 1)) darken(row, out_w, f.scanlines);
}

namespace {
void rowWithoutEffects(const FrameRef &f, int out_y, int out_w, int out_h, int scale, uint16_t border,
                       uint16_t *row) {
  const int n = f.pixelate;
  if (f.fit_to_panel || f.w > out_w || f.h > out_h) {
    const int w = std::max(1, std::min(out_w, f.w * out_h / f.h));
    const int h = std::max(1, std::min(out_h, f.h * out_w / f.w));
    const int left = (out_w - w) / 2, y = out_y - (out_h - h) / 2;
    std::fill_n(row, out_w, border);
    if (y >= 0 && y < h) {
      const int sy = y * f.h / h, stride = f.bpp == 8 ? f.w : (f.w + 1) / 2;
      const uint8_t *src = f.pixels + block(sy, n) * stride;
      // sx = x * f.w / w, stepped without a division per pixel.
      const int whole = f.w / w, part = f.w % w;
      for (int x = 0, sx = 0, rest = 0; x < w; x++) {
        const int px = block(sx, n);
        row[left + x] = f.palette[f.bpp == 8 ? src[px] : (px & 1) ? src[px >> 1] & 15 : src[px >> 1] >> 4];
        sx += whole;
        if ((rest += part) >= w) { rest -= w; sx++; }
      }
    }
    return;
  }
  const int ox = (out_w - f.w * scale) / 2, oy = (out_h - f.h * scale) / 2;
  const int sy = (out_y - oy);
  if (sy < 0 || sy >= f.h * scale) { for (int x = 0; x < out_w; x++) row[x] = border; return; }
  const int y = sy / scale, stride = f.bpp == 8 ? f.w : (f.w + 1) / 2;
  int x = 0;
  for (; x < ox; x++) row[x] = border;
  // Runs for every panel pixel of every frame on the core shared with the radio: no calls
  // or divisions here (the size-optimised build does not inline get()).
  const uint8_t *src = f.pixels + block(y, n) * stride;
  uint16_t *out = row + x;
  if (n <= 1 && f.bpp == 8 && scale == 1) {
    for (int i = 0; i < f.w; i++) *out++ = f.palette[src[i]];
  } else {
    for (int i = 0; i < f.w; i++) {
      const int px = block(i, n);
      const uint16_t c = f.palette[f.bpp == 8 ? src[px] : (px & 1) ? src[px >> 1] & 15 : src[px >> 1] >> 4];
      for (int k = 0; k < scale; k++) *out++ = c;
    }
  }
  x += f.w * scale;
  for (; x < out_w; x++) row[x] = border;
}
}  // namespace

void frameColumnsRgb565(const FrameRef &f, int out_x, int cols, int out_w, int out_h, int scale, uint16_t border,
                        uint16_t *out) {
  constexpr int kMaxColumns = 16;
  const int n = f.pixelate, stride = f.bpp == 8 ? f.w : (f.w + 1) / 2;
  const bool fit = f.fit_to_panel || f.w > out_w || f.h > out_h;
  const int w = fit ? std::max(1, std::min(out_w, f.w * out_h / f.h)) : f.w * scale;
  const int h = fit ? std::max(1, std::min(out_h, f.h * out_w / f.w)) : f.h * scale;
  const int left = (out_w - w) / 2, top = (out_h - h) / 2;
  int source[kMaxColumns];  // canvas column of each output column, -1 = border
  for (int c = 0; c < cols; c++) {
    const int x = out_x + c - left;
    source[c] = x < 0 || x >= w ? -1 : block(fit ? x * f.w / w : x / scale, n);
  }
  int drawn = -1;  // the canvas row the previous output row came from
  for (int y = 0; y < out_h; y++) {
    uint16_t *px = out + y;
    const int in = y - top;
    if (in < 0 || in >= h) {
      for (int c = 0; c < cols; c++, px += out_h) *px = border;
      drawn = -1;
    } else {
      const int row = fit ? in * f.h / h : in / scale;
      if (row == drawn && !f.scanlines) {
        for (int c = 0; c < cols; c++, px += out_h) *px = px[-1];
      } else {
        const uint8_t *src = f.pixels + block(row, n) * stride;
        for (int c = 0; c < cols; c++, px += out_h) {
          const int i = source[c];
          *px = i < 0 ? border : f.palette[f.bpp == 8 ? src[i] : (i & 1) ? src[i >> 1] & 15 : src[i >> 1] >> 4];
        }
        drawn = row;
      }
    }
    if (f.scanlines && (scale > 1 ? y % scale == scale - 1 : y & 1))
      for (int c = 0; c < cols; c++) darken(out + c * out_h + y, 1, f.scanlines);
  }
}

void monoColumnsRgb565(const uint8_t *frame, int out_x, int cols, int out_w, int out_h, int scale, uint16_t fg,
                       uint16_t bg, uint16_t border, uint16_t *out) {
  const int ox = (out_w - 128 * scale) / 2, oy = (out_h - 64 * scale) / 2;
  for (int c = 0; c < cols; c++) {
    const int sx = out_x + c - ox;
    const bool inside = sx >= 0 && sx < 128 * scale;
    int y = 0;
    for (; y < oy; y++) *out++ = border;
    for (int i = 0; i < 64; i++) {
      const uint16_t color = !inside ? border : (frame[(i >> 3) * 128 + sx / scale] >> (i & 7)) & 1 ? fg : bg;
      for (int k = 0; k < scale; k++, y++) *out++ = color;
    }
    for (; y < out_h; y++) *out++ = border;
  }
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
