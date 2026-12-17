#include "tile.h"

#include <string.h>

namespace games {
namespace {
namespace ui = arc::ui;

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

uint32_t color(const char *id) {
  static const uint8_t colors[] = {12, 8, 3, 9, 14, 2, 4, 13, 11};
  uint32_t h = 2166136261u;
  while (*id) h = (h ^ uint8_t(*id++)) * 16777619u;
  return colors[h % sizeof colors];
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

int clamp(int v, int low, int high) { return v < low ? low : v > high ? high : v; }

}  // namespace

void tile(const ArcGame &g, int x, int y, int size, bool selected) {
  const SystemApi &s = ui::system();
  const auto &look = ui::look();
  const int r = size / 6;
  const bool playable = !*g.missing;
  const int level = g.icon && look.mono ? threshold(g.icon) : 0;
  if (g.icon && level >= 0) {
    // The border clears the tile, so draw it first and keep the icon inside it.
    const int border = look.mono && !selected ? 1 : 2;
    ui::box(x, y, size, size, r, look.mono ? 7 : color(g.id));
    ui::box(x + border, y + border, size - 2 * border, size - 2 * border, r - border, 0);
    constexpr int inset = 2;
    const int inner = size - 2 * inset, round = r > inset ? r - inset : 0;
    for (int sy = 0; sy < inner; sy++) {
      for (int sx = 0; sx < inner; sx++) {
        const int dx = sx - clamp(sx, round, inner - 1 - round), dy = sy - clamp(sy, round, inner - 1 - round);
        if (dx * dx + dy * dy > round * round) continue;
        const uint8_t px = g.icon[sy * 16 / inner * 16 + sx * 16 / inner];
        s.gfx_pixel(x + inset + sx, y + inset + sy, !look.mono ? palette(px) : brightness(px) > level ? 7 : 0);
      }
    }
  } else {
    char letters[9];
    initials(g.title, letters);
    const ArcFont *font = size >= 36 ? s.font_builtin(ARC_FONT_LARGE) : look.font;
    s.text_font(font);
    const int cx = x + size / 2, ty = y + (size - font->h) / 2 + 1;
    if (look.mono) {
      if (selected) ui::box(x, y, size, size, r, 7);
      else ui::outline(x, y, size, size, r, 7, 0);
      s.text_draw(letters, cx, ty, selected ? 0 : 7, ARC_ALIGN_CENTER);
    } else {
      ui::box(x, y, size, size, r, playable ? color(g.id) : 5);
      s.gfx_fill_rect(x + r, y + 1, size - 2 * r, 1, 7);  // a lighter band on top for some depth
      s.text_draw(letters, cx + 1, ty + 1, 0, ARC_ALIGN_CENTER);
      s.text_draw(letters, cx, ty, 7, ARC_ALIGN_CENTER);
    }
    s.text_font(look.font);
  }
  if (!playable) {
    const int br = size >= 30 ? 4 : 3;
    s.gfx_fill_circle(x + size - br, y + br, br, look.mono ? 0 : 8);
    if (look.mono) s.gfx_circle(x + size - br, y + br, br, 7);
    s.gfx_fill_rect(x + size - br, y + 2, 1, br - 1, 7);
  }
}

}  // namespace games
