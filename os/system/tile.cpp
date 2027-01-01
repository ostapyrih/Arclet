#include "system/ui.h"

#include <string.h>

namespace arc::ui {
namespace {

int channel(int value, int levels) { return value * 255 / levels; }

// The system canvas takes palette indexes: the nearest base colour for each RGB332 one.
uint8_t palette(uint8_t rgb332) {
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
      int nearest = 1 << 30;
      for (int k = 0; k < 16; k++) {
        const int r = channel(i >> 5, 7) - base[k][0], g = channel(i >> 2 & 7, 7) - base[k][1];
        const int b = channel(i & 3, 3) - base[k][2], d = r * r + g * g + b * b;
        if (d < nearest) nearest = d, table[i] = uint8_t(k);
      }
    }
    ready = true;
  }
  return table[rgb332];
}

int brightness(uint8_t px) {
  return (77 * channel(px >> 5, 7) + 150 * channel(px >> 2 & 7, 7) + 29 * channel(px & 3, 3)) >> 8;
}

// Where a mono icon turns white; -1 = one flat colour, the initials say more.
int threshold(const uint8_t *icon) {
  int low = 255, high = 0;
  for (int i = 0; i < 256; i++) {
    const int v = brightness(icon[i]);
    if (v < low) low = v;
    if (v > high) high = v;
  }
  return low == high ? -1 : low + (high - low) / 4;
}

uint32_t hash(const char *text) {
  uint32_t h = 2166136261u;
  while (*text) h = (h ^ uint8_t(*text++)) * 16777619u;
  return h;
}

uint32_t color(const char *id) {
  static const uint8_t colors[] = {12, 8, 3, 9, 14, 2, 4, 13, 11};
  return colors[hash(id) % sizeof colors];
}

// The first letters of two words, or the first two letters.
void initials(const char *title, char out[9]) {
  size_t n = 0;
  const auto take = [&](const char *p) {
    do out[n++] = *p++;
    while ((*p & 0xC0) == 0x80 && n < 8);
    return p;
  };
  const char *second = nullptr, *next = nullptr;
  bool word = false;
  for (const char *p = title; *p; ++p) {
    if ((*p & 0xC0) == 0x80) continue;
    const bool separator = *p == ' ' || *p == ',' || *p == '-' || *p == ':' || *p == '.';
    if (!separator && !word) {
      if (next) { second = p; break; }
      next = take(p);
    }
    word = !separator;
  }
  if (!next) out[n++] = '?';
  else if (second) take(second);
  else if (*next) take(next);
  out[n] = 0;
}

}  // namespace

void tile(const char *id, const char *title, const uint8_t *icon, bool playable, int x, int y, int size) {
  const ArcSys &s = system();
  const Look &look = ui::look();
  const int level = icon && look.mono ? threshold(icon) : 0;
  if (icon && level >= 0) {
    for (int sy = 0; sy < size; sy++) {
      for (int sx = 0; sx < size; sx++) {
        if ((sx == 0 || sx == size - 1) && (sy == 0 || sy == size - 1)) continue;  // soft corners
        const uint8_t px = icon[sy * 16 / size * 16 + sx * 16 / size];
        s.gfx->pixel(x + sx, y + sy, !look.mono ? palette(px) : brightness(px) > level ? 7 : 0);
      }
    }
  } else {
    char letters[9];
    initials(title, letters);
    const ArcFont *font = size >= 24 ? look.large : look.font;
    if (look.mono) s.gfx->rect(x, y, size, size, 7);
    else box(x, y, size, size, 1, playable ? color(id) : 5);
    s.text->use(s.text->font(font));
    s.text->draw(letters, x + size / 2, y + (size - font->h + 1) / 2, 7, ARC_ALIGN_CENTER);
    s.text->use(s.text->font(look.font));
  }
  if (!playable) s.gfx->fill_rect(x + size - 5, y + 1, 4, 4, look.mono ? 7 : 8);
}

void avatar(const char *art, const char *name, int x, int y, int size) {
  // ground and ink
  static const uint8_t pairs[][2] = {{2, 15}, {1, 12}, {3, 10}, {4, 9}, {5, 14}};
  static const uint16_t face[12] = {
      0b000000000000, 0b000011110000, 0b000111111000, 0b001111111100, 0b001101101100, 0b001111111100,
      0b001111111100, 0b001111111100, 0b000111111000, 0b000000000000, 0b001110011100, 0b000000000000,
  };
  const ArcSys &s = system();
  const bool mono = ui::look().mono;
  const size_t length = art ? strlen(art) : 0;
  const int scale = size / 12, seed = length == 1 ? art[0] - '0' : 0;
  const uint8_t *pair = pairs[hash(name) % (sizeof pairs / sizeof *pairs)];
  for (int row = 0; row < 12; row++) {
    for (int col = 0; col < 12; col++) {
      int c = pair[face[row] >> (11 - col) & 1];
      if (length == 144) {
        const char digit = art[row * 12 + col];
        c = digit <= '9' ? digit - '0' : digit - 'a' + 10;
      } else if (length) {  // the pattern the site draws for this number
        const int half = (col < 6 ? col : 11 - col) + 1;
        const bool inside = col && col < 11 && row && row < 11;
        c = inside && (half * 13 + (row + 1) * 7 + seed * 3) % 11 < 6 ? 8 + seed : 1;
      }
      if (mono) c = c >= 6 ? 7 : 0;
      s.gfx->fill_rect(x + col * scale, y + row * scale, scale, scale, uint32_t(c));
    }
  }
}

}  // namespace arc::ui
