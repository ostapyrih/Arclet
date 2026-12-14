// Native methods of com.arclet.midp.Host and Raster: drawing into RGB332 arrays, text in
// the console's fonts, PNG images, and the console's buttons and display.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <arclet/block_codec.h>

#include "midp/midp.h"
#include "manifest.h"
#include "vm/vm.h"

namespace arclet::j2me {

void MidpHost::configureDisplay(const Program &program) {
  uint32_t size = 0;
  const uint8_t *data = program.resource("META-INF/MANIFEST.MF", &size);
  if (!data) return;
  std::string_view manifest(reinterpret_cast<const char *>(data), size);
  std::string original = manifestValue(manifest, "Nokia-MIDlet-Original-Display-Size");
  if (original.empty()) {
    data = program.resource(kScreenProfile, &size);
    if (!data) return;
    original.assign(reinterpret_cast<const char *>(data), size);
  }
  char *end;
  const long w = strtol(original.c_str(), &end, 10);
  while (*end == ' ') end++;
  if (*end == ',' || *end == 'x' || *end == 'X') {
    const long h = strtol(end + 1, &end, 10);
    if (!*end && w > 0 && h > 0 && w <= 1024 && h <= 1024) {
      width = int(w);
      height = int(h);
      return;
    }
  }
}

uint32_t rgb332ToRgb(uint8_t p) {
  return uint32_t((p >> 5) * 255 / 7) << 16 | uint32_t(((p >> 2) & 7) * 255 / 7) << 8 | uint32_t((p & 3) * 85);
}

static uint32_t rgb332Luma(uint8_t p) {
  const uint32_t c = rgb332ToRgb(p);
  return (((c >> 16) & 0xFF) * 77 + ((c >> 8) & 0xFF) * 151 + (c & 0xFF) * 28) >> 8;
}

uint8_t rgb332Level(uint8_t p) {
  return uint8_t((rgb332Luma(p) * 16 + 127) / 255);
}

void rgb332ToMono(const uint8_t *px, int w, int h, uint8_t out[1024]) {
  static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  struct MonoLevels {
    uint8_t luma[256];
    uint8_t native[256];
  };
  static const auto levels = [] {
    MonoLevels table{};
    for (int i = 0; i < 256; i++) {
      table.luma[i] = uint8_t(rgb332Luma(uint8_t(i)));
      const int level = (table.luma[i] * 16 + 127) / 255;
      table.native[i] = uint8_t(std::clamp(2 * level - 8, 0, 16));
    }
    return table;
  }();
  memset(out, 0, 1024);
  if (w <= 0 || h <= 0) return;
  if (w <= 128 && h <= 64) {
    const int left = (128 - w) / 2, top = (64 - h) / 2;
    for (int y = 0; y < h; y++) {
      uint8_t *row = out + ((top + y) >> 3) * 128 + left;
      const uint8_t bit = uint8_t(1 << ((top + y) & 7));
      for (int x = 0; x < w; x++)
        if (levels.native[*px++] > bayer[y & 3][x & 3]) row[x] |= bit;
    }
    return;
  }
  int cw = std::min(w, 128), ch = std::min(h, 64);
  if (int64_t(cw) * h > int64_t(ch) * w) cw = std::max<int64_t>(1, int64_t(ch) * w / h);
  else ch = std::max<int64_t>(1, int64_t(cw) * h / w);
  const int left = (128 - cw) / 2, top = (64 - ch) / 2;
  // Average luma before quantizing, and dither only between 102 and 162
  // (out of 255). A wider band obscures small features on the reduced frame.
  int columns[129];
  for (int x = 0; x <= cw; x++) columns[x] = int(int64_t(x) * w / cw);
  for (int y = 0; y < ch; y++) {
    const int first = int(int64_t(y) * h / ch), end = int(int64_t(y + 1) * h / ch);
    for (int x = 0; x < cw; x++) {
      uint64_t sum = 0;
      for (int sy = first; sy < end; sy++)
        for (int sx = columns[x]; sx < columns[x + 1]; sx++)
          sum += levels.luma[px[size_t(sy) * w + sx]];
      const uint64_t count = uint64_t(end - first) * (columns[x + 1] - columns[x]);
      const unsigned threshold = 102 + 4 * bayer[y & 3][x & 3];
      if (sum >= count * threshold)
        out[((top + y) >> 3) * 128 + left + x] |= uint8_t(1 << ((top + y) & 7));
    }
  }
}

namespace {

#define NATIVE(fn) void fn(Vm &vm, int32_t *a, int32_t *r)
#define UNUSED (void)vm; (void)a; (void)r

MidpHost &host(Vm &vm) { return *static_cast<MidpHost *>(vm.user); }

// A drawing target: the pixel array and the clip (x1 / y1 exclusive), from args a[0..6].
struct Target {
  uint8_t *px = nullptr;
  int w = 0, h = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  bool ok = false;
  void plot(int x, int y, uint8_t c) const {
    if (x >= x0 && x < x1 && y >= y0 && y < y1) px[y * w + x] = c;
  }
};

Target target(Vm &vm, const int32_t *a) {
  Target t;
  if (!a[0]) {
    vm.throwNew("java/lang/NullPointerException");
    return t;
  }
  t.px = vm.data(a[0]);
  t.w = a[1];
  t.h = a[2];
  if (t.w <= 0 || t.h <= 0 || int64_t(t.w) * t.h > vm.length(a[0])) {
    vm.throwNew("java/lang/IllegalArgumentException");
    return t;
  }
  t.x0 = std::max<int>(0, a[3]);
  t.y0 = std::max<int>(0, a[4]);
  t.x1 = std::min<int>(t.w, a[5]);
  t.y1 = std::min<int>(t.h, a[6]);
  t.ok = true;
  return t;
}

NATIVE(fillRect) {
  (void)r;
  const Target t = target(vm, a);
  if (!t.ok) return;
  const int x0 = std::max<int>(t.x0, a[7]), y0 = std::max<int>(t.y0, a[8]);
  const int x1 = int(std::min<int64_t>(t.x1, int64_t(a[7]) + a[9])), y1 = int(std::min<int64_t>(t.y1, int64_t(a[8]) + a[10]));
  for (int y = y0; y < y1; y++)
    if (x1 > x0) memset(t.px + y * t.w + x0, uint8_t(a[11]), size_t(x1 - x0));
}

void line(const Target &t, int x0, int y0, int x1, int y1, uint8_t c, bool dotted) {
  const int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
  int err = dx + dy, n = 0;
  for (;;) {
    if (!dotted || (n++ & 2) == 0) t.plot(x0, y0, c);
    if (x0 == x1 && y0 == y1) break;
    const int e2 = 2 * err;
    if (e2 >= dy) err += dy, x0 += sx;
    if (e2 <= dx) err += dx, y0 += sy;
  }
}

NATIVE(lineN) {
  (void)r;
  const Target t = target(vm, a);
  if (!t.ok) return;
  // keep far-off lines from looping for long
  if (abs(a[7]) > 30000 || abs(a[8]) > 30000 || abs(a[9]) > 30000 || abs(a[10]) > 30000) return;
  line(t, a[7], a[8], a[9], a[10], uint8_t(a[11]), a[12] != 0);
}

NATIVE(triangle) {
  (void)r;
  const Target t = target(vm, a);
  if (!t.ok) return;
  const int64_t X[3] = {a[7], a[9], a[11]}, Y[3] = {a[8], a[10], a[12]};
  const uint8_t c = uint8_t(a[13]);
  const int x0 = int(std::max<int64_t>(t.x0, std::min({X[0], X[1], X[2]})));
  const int x1 = int(std::min<int64_t>(t.x1 - 1, std::max({X[0], X[1], X[2]})));
  const int y0 = int(std::max<int64_t>(t.y0, std::min({Y[0], Y[1], Y[2]})));
  const int y1 = int(std::min<int64_t>(t.y1 - 1, std::max({Y[0], Y[1], Y[2]})));
  auto edge = [](int64_t ax, int64_t ay, int64_t bx, int64_t by, int64_t px, int64_t py) {
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
  };
  const int64_t area = edge(X[0], Y[0], X[1], Y[1], X[2], Y[2]);
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      int64_t e0 = edge(X[1], Y[1], X[2], Y[2], x, y), e1 = edge(X[2], Y[2], X[0], Y[0], x, y),
              e2 = edge(X[0], Y[0], X[1], Y[1], x, y);
      if (area < 0) e0 = -e0, e1 = -e1, e2 = -e2;
      if (e0 >= 0 && e1 >= 0 && e2 >= 0) t.px[y * t.w + x] = c;
    }
}

// Arcs of the ellipse in the box x, y, w, h; angles in degrees, 0 = 3 o'clock, counter-clockwise.
NATIVE(arc) {
  (void)r;
  const Target t = target(vm, a);
  if (!t.ok) return;
  const int bx = a[7], by = a[8], bw = a[9], bh = a[10];
  int start = a[11], angle = a[12];
  const uint8_t c = uint8_t(a[13]);
  const bool fill = a[14] != 0;
  if (bw < 0 || bh < 0 || bw > 4096 || bh > 4096) return;
  if (angle < 0) start += angle, angle = -angle;
  if (angle >= 360) start = 0, angle = 360;
  start = ((start % 360) + 360) % 360;
  const double cx = bx + bw / 2.0, cy = by + bh / 2.0, rx = bw / 2.0, ry = bh / 2.0;
  auto inside = [&](double px, double py) {
    if (rx <= 0 || ry <= 0) return false;
    const double dx = (px - cx) / rx, dy = (py - cy) / ry;
    return dx * dx + dy * dy <= 1.0;
  };
  auto inAngle = [&](double px, double py) {
    if (angle >= 360) return true;
    double d = atan2(-(py - cy), px - cx) * 180.0 / M_PI;
    if (d < 0) d += 360;
    double rel = d - start;
    if (rel < 0) rel += 360;
    return rel <= angle;
  };
  const int x0 = std::max<int>(t.x0, bx), x1 = std::min<int>(t.x1 - 1, bx + bw);
  const int y0 = std::max<int>(t.y0, by), y1 = std::min<int>(t.y1 - 1, by + bh);
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      const double px = x + 0.5, py = y + 0.5;
      bool on;
      if (fill) {
        on = inside(px, py);
      } else {
        // the outline: inside the w+1 x h+1 ellipse, with a neighbour outside it
        auto in2 = [&](double qx, double qy) {
          const double dx = (qx - cx) / (rx + 0.5), dy = (qy - cy) / (ry + 0.5);
          return dx * dx + dy * dy <= 1.0;
        };
        on = in2(px, py) && (!in2(px - 1, py) || !in2(px + 1, py) || !in2(px, py - 1) || !in2(px, py + 1));
      }
      if (on && inAngle(px, py)) t.px[y * t.w + x] = c;
    }
}

// Source pixel of destination (i, j) in a region of rw x rh under a Sprite transform.
inline void mapTransform(int tr, int i, int j, int rw, int rh, int &sx, int &sy) {
  switch (tr) {
    case 0: sx = i, sy = j; break;                       // NONE
    case 2: sx = rw - 1 - i, sy = j; break;              // MIRROR
    case 3: sx = rw - 1 - i, sy = rh - 1 - j; break;     // ROT180
    case 1: sx = i, sy = rh - 1 - j; break;              // MIRROR_ROT180
    case 5: sx = j, sy = rh - 1 - i; break;              // ROT90
    case 6: sx = rw - 1 - j, sy = i; break;              // ROT270
    case 7: sx = rw - 1 - j, sy = rh - 1 - i; break;     // MIRROR_ROT90
    default: sx = j, sy = i; break;                      // 4: MIRROR_ROT270
  }
}

constexpr unsigned kPlaneBlock = 128;
constexpr unsigned kPackedPixels = 1, kPackedAlpha = 2;

uint32_t readWord(const uint8_t *p) {
  uint32_t word;
  memcpy(&word, p, sizeof word);
  return word;
}

void writeWord(uint8_t *p, uint32_t word) { memcpy(p, &word, sizeof word); }

unsigned planeIndexSize(unsigned length) {
  return (2 + (length + kPlaneBlock - 1) / kPlaneBlock) * sizeof(uint32_t);
}

// Count first, then emit into the exact final byte array. Incompressible
// blocks are stored verbatim; a plane must save at least one heap cell.
unsigned packPlane(const uint8_t *src, unsigned length, uint8_t *dst) {
  uint8_t encoded[kPlaneBlock];
  unsigned used = planeIndexSize(length);
  if (dst) {
    writeWord(dst, length);
    writeWord(dst + 4, used);
  }
  for (unsigned offset = 0, block = 0; offset < length; offset += kPlaneBlock, ++block) {
    const unsigned raw = std::min(kPlaneBlock, length - offset);
    const unsigned stored = block_codec::encode(src + offset, raw, encoded);
    if (dst) {
      memcpy(dst + used, stored < raw ? encoded : src + offset, stored);
      writeWord(dst + (block + 2) * 4, used + stored);
    }
    used += stored;
  }
  return used;
}

NATIVE(packPlaneN) {
  r[0] = 0;
  if (!a[0] || vm.length(a[0]) < 20) return;
  const unsigned length = vm.length(a[0]);
  const uint8_t *src = vm.data(a[0]);
  const unsigned size = packPlane(src, length, nullptr);
  if ((size + 7) / 8 >= (length + 7) / 8) return;
  const Ref packed = vm.tryNewByteArray(size);
  if (!packed) return;
  packPlane(src, length, vm.data(packed));
  r[0] = packed;
}

struct PlaneReader {
  PlaneReader(const uint8_t *data, unsigned size, unsigned rawLength, bool compressed)
      : bytes(data), stored(size), length(rawLength), packed(compressed) {}

  const uint8_t *bytes;
  unsigned stored, length;
  bool packed;
  unsigned cached = UINT32_MAX;
  const uint8_t *view = nullptr;
  uint8_t buffer[kPlaneBlock];

  const uint8_t *block(unsigned id) {
    if (id == cached) return view;
    cached = id;
    const unsigned start = readWord(bytes + (id + 1) * 4);
    const unsigned end = readWord(bytes + (id + 2) * 4);
    const unsigned raw = std::min(kPlaneBlock, length - id * kPlaneBlock);
    if (start <= end && end <= stored) {
      if (end - start == raw) return view = bytes + start;
      if (block_codec::decode(bytes + start, end - start, buffer, raw)) return view = buffer;
    }
    memset(buffer, 0, raw);
    return view = buffer;
  }

  uint8_t at(unsigned offset) {
    if (!packed) return bytes[offset];
    return block(offset / kPlaneBlock)[offset % kPlaneBlock];
  }

  void copy(uint8_t *dst, unsigned offset, unsigned count) {
    if (!packed) {
      memmove(dst, bytes + offset, count);
      return;
    }
    while (count) {
      const unsigned inBlock = offset % kPlaneBlock;
      const unsigned n = std::min(count, kPlaneBlock - inBlock);
      memcpy(dst, block(offset / kPlaneBlock) + inBlock, n);
      dst += n;
      offset += n;
      count -= n;
    }
  }
};

struct ImageSource {
  const uint8_t *pixels = nullptr;
  const uint8_t *alpha = nullptr;
  int width = 0, height = 0, length = 0;
  unsigned pixelBytes = 0, alphaBytes = 0, packed = 0;
};

ImageSource pngResource(const uint8_t *data, uint32_t size) {
  if (!data || size < kPngResourceHeader || data[4] > 1) return {};
  const int w = data[0] | data[1] << 8, h = data[2] | data[3] << 8;
  const int64_t len = int64_t(w) * h;
  if (!w || !h || len * (1 + data[4]) != size - kPngResourceHeader) return {};
  const uint8_t *px = data + kPngResourceHeader;
  return {px, data[4] ? px + len : nullptr, w, h, int(len)};
}

NATIVE(pngResourceInfo) {
  r[0] = 0;
  if (!a[0] || !a[1] || vm.length(a[1]) < 3) return;
  const std::string name = vm.stringUtf8(a[0]);
  const size_t start = name.find_first_not_of('/');
  if (start == std::string::npos) return;
  const std::string path = kPngResourcePrefix + name.substr(start);
  uint32_t len = 0, id = 0;
  const uint8_t *bytes = vm.program().resource(path.c_str(), &len, &id);
  const ImageSource src = pngResource(bytes, len);
  if (!src.pixels) return;
  auto *info = reinterpret_cast<int32_t *>(vm.data(a[1]));
  info[0] = src.width;
  info[1] = src.height;
  info[2] = src.alpha != nullptr;
  r[0] = int32_t(id);
}

unsigned planeLength(const uint8_t *data, unsigned stored, bool packed) {
  if (!packed) return stored;
  if (stored < 12) return 0;
  const unsigned length = readWord(data);
  return length <= INT32_MAX && planeIndexSize(length) <= stored ? length : 0;
}

ImageSource imageSource(Vm &vm, Ref pixels, Ref alpha, int width, int32_t asset) {
  if (asset > 0) {
    uint32_t len = 0;
    const uint8_t *bytes = vm.program().resource(asset, &len);
    const ImageSource src = pngResource(bytes, len);
    return src.width == width ? src : ImageSource{};
  }
  if (!pixels || width <= 0) return {};
  if (asset < -3) return {};
  const unsigned flags = -asset;
  const unsigned pixelBytes = vm.length(pixels), alphaBytes = alpha ? vm.length(alpha) : 0;
  const uint8_t *px = vm.data(pixels), *mask = alpha ? vm.data(alpha) : nullptr;
  const int len = planeLength(px, pixelBytes, flags & kPackedPixels);
  if (!len || (alpha && planeLength(mask, alphaBytes, flags & kPackedAlpha) < unsigned(len))) return {};
  return {px, mask, width, len / width, len, pixelBytes, alphaBytes, flags};
}

void blitSource(Vm &vm, const int32_t *a, int32_t asset, int mode) {
  const Target t = target(vm, a);
  if (!t.ok) return;
  if (!a[7] && !asset) {
    vm.throwNew("java/lang/NullPointerException");
    return;
  }
  const int sw = a[9], sx0 = a[10], sy0 = a[11], rw = a[12], rh = a[13], tr = a[14] & 7, dx = a[15], dy = a[16];
  const ImageSource image = imageSource(vm, a[7], a[8], sw, asset);
  const uint8_t *src = mode == 2 ? image.alpha : image.pixels;
  const uint8_t *alpha = (mode == 0 || mode == 3) ? image.alpha : nullptr;
  if (!src || rw <= 0 || rh <= 0 || sx0 < 0 || sy0 < 0 || rw > sw - sx0 || rh > image.height - sy0) return;
  PlaneReader source{src, mode == 2 ? image.alphaBytes : image.pixelBytes, unsigned(image.length),
                     bool(image.packed & (mode == 2 ? kPackedAlpha : kPackedPixels))};
  PlaneReader mask{alpha, image.alphaBytes, unsigned(image.length), bool(image.packed & kPackedAlpha)};
  const bool turn = tr == 4 || tr == 5 || tr == 6 || tr == 7;
  const int dw = turn ? rh : rw, dh = turn ? rw : rh;
  const int x0 = std::max<int>(t.x0, dx), x1 = std::min<int>(t.x1, dx + dw);
  const int y0 = std::max<int>(t.y0, dy), y1 = std::min<int>(t.y1, dy + dh);
  for (int y = y0; y < y1; y++) {
    uint8_t *out = t.px + y * t.w;
    if (tr == 0 && !alpha && mode != 3) {
      if (x1 > x0) source.copy(out + x0, (sy0 + y - dy) * sw + sx0 + (x0 - dx), x1 - x0);
      continue;
    }
    for (int x = x0; x < x1; x++) {
      int sx, sy;
      mapTransform(tr, x - dx, y - dy, rw, rh, sx, sy);
      const int o = (sy0 + sy) * sw + sx0 + sx;
      if (!alpha || mask.at(o)) out[x] = mode == 3 ? 1 : source.at(o);
    }
  }
}

NATIVE(blit) { (void)r; blitSource(vm, a, 0, 0); }
NATIVE(blitImage) { (void)r; blitSource(vm, a, a[17], a[18]); }

// ---- text

const ArcFont *fontOf(Vm &vm, int id) {
  const ArcFont *f = host(vm).font ? host(vm).font(id & 3) : nullptr;
  return f;
}
int glyph(const ArcFont *f, uint32_t cp) {
  int lo = 0, hi = int(f->count) - 1;
  while (lo <= hi) {
    const int m = (lo + hi) / 2;
    if (f->codepoints[m] == cp) return m;
    if (f->codepoints[m] < cp) lo = m + 1;
    else hi = m - 1;
  }
  return cp == '?' ? -1 : glyph(f, '?');
}
int advance(const ArcFont *f, int g, int id) {
  return (g < 0 ? f->w : f->advance ? f->advance[g] : f->w) + f->spacing + ((id & 4) ? 1 : 0);
}

bool textArgs(Vm &vm, Ref s, int off, int len, std::u16string &out) {
  if (!s) {
    vm.throwNew("java/lang/NullPointerException");
    return false;
  }
  out = vm.string(s);
  if (off < 0 || len < 0 || size_t(off) + size_t(len) > out.size()) {
    vm.throwNew("java/lang/StringIndexOutOfBoundsException");
    return false;
  }
  out = out.substr(size_t(off), size_t(len));
  return true;
}

int width(const ArcFont *f, const std::u16string &s, int id) {
  int w = 0;
  for (char16_t ch : s) w += advance(f, glyph(f, ch), id);
  return w > 0 ? w - f->spacing : 0;
}

NATIVE(text) {
  const Target t = target(vm, a);
  if (!t.ok) return;
  std::u16string s;
  if (!textArgs(vm, a[7], a[8], a[9], s)) return;
  const int id = a[12];
  const ArcFont *f = fontOf(vm, id);
  if (!f) return;
  const uint8_t c = uint8_t(a[13]);
  int x = a[10];
  const int y = a[11];
  const int w = width(f, s, id);
  const int rb = (f->w + 7) / 8;
  const bool bold = id & 4;
  for (char16_t ch : s) {
    const int g = glyph(f, ch);
    if (g >= 0) {
      const uint8_t *bits = f->bitmaps + size_t(g) * rb * f->h;
      for (int row = 0; row < f->h; row++)
        for (int col = 0; col < f->w; col++)
          if (bits[row * rb + col / 8] & (0x80 >> (col & 7))) {
            t.plot(x + col, y + row, c);
            if (bold) t.plot(x + col + 1, y + row, c);
          }
    }
    x += advance(f, g, id);
  }
  if (id & 8) line(t, a[10], y + f->h, a[10] + w - 1, y + f->h, c, false);
  r[0] = w;
}

NATIVE(textWidth) {
  std::u16string s;
  if (!textArgs(vm, a[0], a[1], a[2], s)) return;
  const ArcFont *f = fontOf(vm, a[3]);
  r[0] = f ? width(f, s, a[3]) : 0;
}
NATIVE(fontHeight) {
  const ArcFont *f = fontOf(vm, a[0]);
  r[0] = f ? f->h + std::max<int>(1, f->line_gap) + ((a[0] & 8) ? 1 : 0) : 8;
}
NATIVE(fontBaseline) {
  const ArcFont *f = fontOf(vm, a[0]);
  r[0] = f ? f->h - f->h / 6 : 7;
}

// ---- RGB arrays

uint8_t pack(uint32_t argb) { return uint8_t(((argb >> 16) & 0xE0) | ((argb >> 11) & 0x1C) | ((argb >> 6) & 0x03)); }

NATIVE(drawRGB) {
  (void)r;
  const Target t = target(vm, a);
  if (!t.ok) return;
  if (!a[7]) {
    vm.throwNew("java/lang/NullPointerException");
    return;
  }
  const int32_t *rgb = reinterpret_cast<const int32_t *>(vm.data(a[7]));
  const int64_t n = vm.length(a[7]);
  const int off = a[8], scan = a[9], dx = a[10], dy = a[11], rw = a[12], rh = a[13];
  const bool alpha = a[14] != 0;
  for (int j = 0; j < rh; j++) {
    const int y = dy + j;
    if (y < t.y0 || y >= t.y1) continue;
    for (int i = 0; i < rw; i++) {
      const int x = dx + i;
      if (x < t.x0 || x >= t.x1) continue;
      const int64_t k = int64_t(off) + int64_t(j) * scan + i;
      if (k < 0 || k >= n) {
        vm.throwNew("java/lang/ArrayIndexOutOfBoundsException");
        return;
      }
      const uint32_t v = uint32_t(rgb[k]);
      if (!alpha || (v >> 24) >= 128) t.px[y * t.w + x] = pack(v);
    }
  }
}

void readRGB(Vm &vm, const int32_t *a, int32_t asset) {
  if ((!a[0] && !asset) || !a[3]) {
    vm.throwNew("java/lang/NullPointerException");
    return;
  }
  const int w = a[2];
  const ImageSource image = imageSource(vm, a[0], a[1], w, asset);
  if (!image.pixels) return;
  PlaneReader pixels{image.pixels, image.pixelBytes, unsigned(image.length), bool(image.packed & kPackedPixels)};
  PlaneReader mask{image.alpha, image.alphaBytes, unsigned(image.length), bool(image.packed & kPackedAlpha)};
  int32_t *out = reinterpret_cast<int32_t *>(vm.data(a[3]));
  const int64_t n = vm.length(a[3]);
  const int off = a[4], scan = a[5], x0 = a[6], y0 = a[7], rw = a[8], rh = a[9];
  if (x0 < 0 || y0 < 0 || rw < 0 || rh < 0 || rw > w - x0 || rh > image.height - y0) return;
  for (int j = 0; j < rh; j++)
    for (int i = 0; i < rw; i++) {
      const int64_t k = int64_t(off) + int64_t(j) * scan + i;
      if (k < 0 || k >= n) {
        vm.throwNew("java/lang/ArrayIndexOutOfBoundsException");
        return;
      }
      const int o = (y0 + j) * w + x0 + i;
      out[k] = int32_t(((image.alpha && !mask.at(o)) ? 0u : 0xFF000000u) | rgb332ToRgb(pixels.at(o)));
    }
}

NATIVE(getRGB) { (void)r; readRGB(vm, a, 0); }
NATIVE(getImageRGB) { (void)r; readRGB(vm, a, a[10]); }

NATIVE(fromRGB) {
  (void)r;
  if (!a[0] || !a[3]) {
    vm.throwNew("java/lang/NullPointerException");
    return;
  }
  const uint32_t *rgb = reinterpret_cast<const uint32_t *>(vm.data(a[0]));
  const int n = a[1] * a[2];
  uint8_t *px = vm.data(a[3]);
  uint8_t *alpha = a[4] ? vm.data(a[4]) : nullptr;
  if (n > vm.length(a[0]) || n > vm.length(a[3])) return;
  for (int i = 0; i < n; i++) {
    px[i] = pack(rgb[i]);
    if (alpha) alpha[i] = (rgb[i] >> 24) >= 128;
  }
}

// ---- PNG

bool bytesArg(Vm &vm, const int32_t *a, const uint8_t *&p, uint32_t &len) {
  if (!a[0]) {
    vm.throwNew("java/lang/NullPointerException");
    return false;
  }
  if (a[1] < 0 || a[2] < 0 || int64_t(a[1]) + a[2] > vm.length(a[0])) {
    vm.throwNew("java/lang/ArrayIndexOutOfBoundsException");
    return false;
  }
  p = vm.data(a[0]) + a[1];
  len = uint32_t(a[2]);
  return true;
}

NATIVE(pngInfoN) {
  const uint8_t *p;
  uint32_t len;
  if (!bytesArg(vm, a, p, len)) return;
  int w, h;
  bool tr;
  r[0] = 0;
  if (!a[3] || vm.length(a[3]) < 3 || !pngInfo(p, len, &w, &h, &tr)) return;
  int32_t *info = reinterpret_cast<int32_t *>(vm.data(a[3]));
  info[0] = w;
  info[1] = h;
  info[2] = tr;
  r[0] = 1;
}

NATIVE(pngDecodeN) {
  const uint8_t *p;
  uint32_t len;
  if (!bytesArg(vm, a, p, len)) return;
  int w, h;
  bool tr;
  r[0] = 0;
  if (!a[3] || !pngInfo(p, len, &w, &h, &tr) || vm.length(a[3]) < w * h || (a[4] && vm.length(a[4]) < w * h)) return;
  // The decoder allocates outside the Java heap, so the arrays stay where they are.
  const auto scratch = host(vm).png_scratch;
  if (scratch) scratch(true);
  r[0] = pngDecode(p, len, vm.data(a[3]), a[4] ? vm.data(a[4]) : nullptr);
  if (scratch) scratch(false);
}

// ---- Host

NATIVE(hostWidth) { UNUSED; r[0] = host(vm).width; }
NATIVE(hostHeight) { UNUSED; r[0] = host(vm).height; }
NATIVE(hostIsColor) { UNUSED; r[0] = host(vm).color; }
NATIVE(hostNextEvent) { UNUSED; r[0] = host(vm).next_event ? host(vm).next_event() : 0; }
NATIVE(hostButtons) { UNUSED; r[0] = host(vm).buttons ? int32_t(host(vm).buttons()) : 0; }
NATIVE(hostShouldExit) { UNUSED; r[0] = host(vm).should_exit ? host(vm).should_exit() : 0; }
NATIVE(hostPresent) {
  (void)r;
  if (!a[0]) {
    vm.throwNew("java/lang/NullPointerException");
    return;
  }
  if (a[1] <= 0 || a[2] <= 0 || int64_t(a[1]) * a[2] > vm.length(a[0])) return;
  MidpHost &display = host(vm);
  if (display.present) display.present(vm.data(a[0]), a[1], a[2]);
}
NATIVE(hostVibrate) {
  UNUSED;
  if (host(vm).vibrate) host(vm).vibrate(a[0]);
}

NATIVE(rmsCapacity) { UNUSED; r[0] = host(vm).rms_capacity; }
NATIVE(rmsLoad) {
  r[0] = -1;
  if (a[0] && host(vm).rms_load)
    r[0] = host(vm).rms_load(vm.data(a[0]), vm.length(a[0]));
}
NATIVE(rmsStore) {
  r[0] = -1;
  if (a[0] && host(vm).rms_store && uint32_t(vm.length(a[0])) <= host(vm).rms_capacity)
    r[0] = host(vm).rms_store(vm.data(a[0]), uint32_t(vm.length(a[0])));
}

}  // namespace

const std::vector<NativeEntry> &midpNatives() {
#define E(name, fn) {name, reinterpret_cast<void *>(static_cast<NativeFn>(fn))}
#define R "com/arclet/midp/Raster."
  static const std::vector<NativeEntry> t = {
      E(R "fillRect([BIIIIIIIIIII)V", fillRect),
      E(R "line([BIIIIIIIIIIIZ)V", lineN),
      E(R "triangle([BIIIIIIIIIIIII)V", triangle),
      E(R "arc([BIIIIIIIIIIIIIZ)V", arc),
      E(R "blit([BIIIIII[B[BIIIIIIII)V", blit),
      E(R "blitImage([BIIIIII[B[BIIIIIIIIII)V", blitImage),
      E(R "text([BIIIIIILjava/lang/String;IIIIII)I", text),
      E(R "textWidth(Ljava/lang/String;III)I", textWidth),
      E(R "fontHeight(I)I", fontHeight),
      E(R "fontBaseline(I)I", fontBaseline),
      E(R "drawRGB([BIIIIII[IIIIIIIZ)V", drawRGB),
      E(R "getRGB([B[BI[IIIIIII)V", getRGB),
      E(R "getImageRGB([B[BI[IIIIIIII)V", getImageRGB),
      E(R "fromRGB([III[B[B)V", fromRGB),
      E(R "packPlane([B)[B", packPlaneN),
      E(R "pngInfo([BII[I)Z", pngInfoN),
      E(R "pngResourceInfo(Ljava/lang/String;[I)I", pngResourceInfo),
      E(R "pngDecode([BII[B[B)Z", pngDecodeN),
      E("com/arclet/midp/Host.width()I", hostWidth),
      E("com/arclet/midp/Host.height()I", hostHeight),
      E("com/arclet/midp/Host.isColor()Z", hostIsColor),
      E("com/arclet/midp/Host.nextEvent()I", hostNextEvent),
      E("com/arclet/midp/Host.buttons()I", hostButtons),
      E("com/arclet/midp/Host.shouldExit()Z", hostShouldExit),
      E("com/arclet/midp/Host.present([BII)V", hostPresent),
      E("com/arclet/midp/Host.vibrate(I)V", hostVibrate),
      E("com/arclet/midp/Host.rmsCapacity()I", rmsCapacity),
      E("com/arclet/midp/Host.rmsLoad([B)I", rmsLoad),
      E("com/arclet/midp/Host.rmsStore([B)I", rmsStore),
  };
#undef R
  return t;
}

}  // namespace arclet::j2me
