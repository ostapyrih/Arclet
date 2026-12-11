// A small PNG reader for MIDP images: every colour type and bit depth, no interlacing.
#include <string.h>

#include <vector>

#include "midp/midp.h"
#include "vm/inflate.h"

namespace arclet::j2me {

namespace {
uint32_t be32(const uint8_t *p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

struct Png {
  int w = 0, h = 0, depth = 0, type = 0, interlace = 0;
  std::vector<uint8_t> idat;
  uint8_t pal[256][4] = {};
  int pal_n = 0;
  bool trns = false;
  uint16_t key[3] = {};  // grey / RGB transparent colour
};

bool parse(const uint8_t *d, uint32_t len, Png &p, bool want_data) {
  static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
  if (len < 8 + 25 || memcmp(d, sig, 8) != 0) return false;
  uint32_t pos = 8;
  bool header = false;
  while (pos + 12 <= len) {
    const uint32_t n = be32(d + pos);
    const uint8_t *type = d + pos + 4, *c = d + pos + 8;
    if (n > len - pos - 12) return false;
    if (!memcmp(type, "IHDR", 4) && n >= 13) {
      p.w = int(be32(c));
      p.h = int(be32(c + 4));
      p.depth = c[8];
      p.type = c[9];
      p.interlace = c[12];
      header = true;
    } else if (!memcmp(type, "PLTE", 4)) {
      p.pal_n = int(n / 3 > 256 ? 256 : n / 3);
      for (int i = 0; i < p.pal_n; i++) {
        p.pal[i][0] = c[i * 3];
        p.pal[i][1] = c[i * 3 + 1];
        p.pal[i][2] = c[i * 3 + 2];
        p.pal[i][3] = 255;
      }
    } else if (!memcmp(type, "tRNS", 4)) {
      p.trns = true;
      if (p.type == 3) {
        for (uint32_t i = 0; i < n && i < 256; i++) p.pal[i][3] = c[i];
      } else if (p.type == 0 && n >= 2) {
        p.key[0] = uint16_t(c[0] << 8 | c[1]);
      } else if (p.type == 2 && n >= 6) {
        for (int i = 0; i < 3; i++) p.key[i] = uint16_t(c[i * 2] << 8 | c[i * 2 + 1]);
      }
    } else if (!memcmp(type, "IDAT", 4)) {
      if (want_data) p.idat.insert(p.idat.end(), c, c + n);
    } else if (!memcmp(type, "IEND", 4)) {
      break;
    }
    pos += n + 12;
  }
  if (!header || p.w <= 0 || p.h <= 0 || p.w > 4096 || p.h > 4096 || p.interlace) return false;
  const int t = p.type, dp = p.depth;
  const bool ok = (t == 0 && (dp == 1 || dp == 2 || dp == 4 || dp == 8 || dp == 16)) ||
                  (t == 3 && (dp == 1 || dp == 2 || dp == 4 || dp == 8)) ||
                  ((t == 2 || t == 4 || t == 6) && (dp == 8 || dp == 16));
  return ok;
}

int channels(int type) { return type == 2 ? 3 : type == 4 ? 2 : type == 6 ? 4 : 1; }

uint8_t paeth(int a, int b, int c) {
  const int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
  return uint8_t(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}
}  // namespace

bool pngInfo(const uint8_t *data, uint32_t len, int *w, int *h, bool *transparent) {
  Png p;
  if (!parse(data, len, p, false)) return false;
  *w = p.w;
  *h = p.h;
  *transparent = p.type == 4 || p.type == 6 || p.trns;
  return true;
}

bool pngDecode(const uint8_t *data, uint32_t len, uint8_t *px, uint8_t *alpha) {
  Png p;
  if (!parse(data, len, p, true) || p.idat.size() < 6) return false;
  const int bits = channels(p.type) * p.depth;
  const size_t row = (size_t(p.w) * bits + 7) / 8;
  const int bpp = bits < 8 ? 1 : bits / 8;
  std::vector<uint8_t> raw((row + 1) * p.h);
  // zlib: 2 header bytes, raw deflate, 4 bytes of Adler-32
  if (!inflate(p.idat.data() + 2, p.idat.size() - 2, raw.data(), raw.size())) return false;
  std::vector<uint8_t>().swap(p.idat);
  std::vector<uint8_t> prev(row, 0);
  const int maxv = (1 << p.depth) - 1;
  for (int y = 0; y < p.h; y++) {
    uint8_t *r = raw.data() + y * (row + 1);
    const uint8_t f = r[0];
    uint8_t *cur = r + 1;
    for (size_t i = 0; i < row; i++) {
      const int a = i >= size_t(bpp) ? cur[i - bpp] : 0, b = prev[i], c = i >= size_t(bpp) ? prev[i - bpp] : 0;
      switch (f) {
        case 0: break;
        case 1: cur[i] = uint8_t(cur[i] + a); break;
        case 2: cur[i] = uint8_t(cur[i] + b); break;
        case 3: cur[i] = uint8_t(cur[i] + ((a + b) >> 1)); break;
        case 4: cur[i] = uint8_t(cur[i] + paeth(a, b, c)); break;
        default: return false;
      }
    }
    memcpy(prev.data(), cur, row);
    for (int x = 0; x < p.w; x++) {
      int R, G, B, A = 255;
      auto sample = [&](int ch) -> int {  // channel ch of pixel x, as 0..maxv
        if (p.depth == 16) return cur[(x * channels(p.type) + ch) * 2] << 8 | cur[(x * channels(p.type) + ch) * 2 + 1];
        if (p.depth == 8) return cur[x * channels(p.type) + ch];
        const int per = 8 / p.depth, byte = cur[x / per], shift = 8 - p.depth * (x % per + 1);
        return (byte >> shift) & maxv;
      };
      auto to8 = [&](int v) { return p.depth == 16 ? v >> 8 : v * 255 / maxv; };
      switch (p.type) {
        case 0: {
          const int v = sample(0);
          R = G = B = to8(v);
          if (p.trns && v == p.key[0]) A = 0;
          break;
        }
        case 2: {
          const int r = sample(0), g = sample(1), b = sample(2);
          R = to8(r), G = to8(g), B = to8(b);
          if (p.trns && r == p.key[0] && g == p.key[1] && b == p.key[2]) A = 0;
          break;
        }
        case 3: {
          const int i = sample(0);
          R = p.pal[i][0], G = p.pal[i][1], B = p.pal[i][2], A = p.pal[i][3];
          break;
        }
        case 4: R = G = B = to8(sample(0)), A = to8(sample(1)); break;
        default: R = to8(sample(0)), G = to8(sample(1)), B = to8(sample(2)), A = to8(sample(3)); break;
      }
      const size_t o = size_t(y) * p.w + x;
      px[o] = uint8_t((R & 0xE0) | ((G >> 3) & 0x1C) | (B >> 6));
      if (alpha) alpha[o] = A >= 128;
    }
  }
  return true;
}

}  // namespace arclet::j2me
