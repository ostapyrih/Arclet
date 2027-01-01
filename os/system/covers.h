// Games as pictures: what Games and the Store share. The chosen cover grows out of its
// place. Compiled into the app that includes it, so it asks nothing new of the firmware.
// Icons are 16x16: covers at rest are 16, 32 or 48 pixels, never in between.
#pragma once
#include "system/ui.h"

namespace arc::ui {

inline float approach(float now, float target, float k) {
  const float next = now + (target - now) * k;
  return next - target < 0.02f && target - next < 0.02f ? target : next;
}

// The system canvas' colour (0..15) nearest to an RGB332 one.
inline uint8_t paletteOf(uint8_t rgb332) {
  static const uint8_t base[16][3] = {  // as in system/tile.cpp
      {0, 0, 0},      {29, 43, 83},   {126, 37, 83},  {0, 135, 81},  {171, 82, 54}, {95, 87, 79},    {194, 195, 199}, {255, 241, 232},
      {255, 0, 77},   {255, 163, 0},  {255, 236, 39}, {0, 228, 54},  {41, 173, 255}, {131, 118, 156}, {255, 119, 168}, {255, 204, 170}};
  const int red = (rgb332 >> 5) * 255 / 7, green = (rgb332 >> 2 & 7) * 255 / 7, blue = (rgb332 & 3) * 255 / 3;
  int best = 0, nearest = 1 << 30;
  for (int k = 0; k < 16; k++) {
    const int r = red - base[k][0], g = green - base[k][1], b = blue - base[k][2], d = r * r + g * g + b * b;
    if (d < nearest) nearest = d, best = k;
  }
  return uint8_t(best);
}

// A frame around the chosen cover, apart from it by a dark line.
inline void coverRing(int x, int y, int size) {
  const Look &l = look();
  outline(x - 2, y - 2, size + 4, size + 4, 1, l.mono ? l.fg : l.accent, l.bg);
}

// A line of text; one that does not fit runs to its end and back.
inline void runningText(const char *text, int x, int y, int w, uint32_t color, uint32_t frame) {
  const ArcSys &s = system();
  const int over = s.text->width(text) - w;
  if (over <= 0) {
    s.text->draw(text, x + w / 2, y, color, ARC_ALIGN_CENTER);
    return;
  }
  constexpr uint32_t kRest = 50;  // frames at either end, then a pixel every third
  const uint32_t way = uint32_t(over) * 3, at = frame % (2 * (kRest + way));
  const uint32_t moved = at < kRest ? 0 : at < kRest + way ? at - kRest : at < 2 * kRest + way ? way : 2 * (kRest + way) - at;
  s.gfx->clip(x, y, w, look().font->h + 2);
  s.text->draw(text, x - int(moved / 3), y, color, ARC_ALIGN_LEFT);
  s.gfx->clip(0, 0, 0, 0);
}

// Covers in a row, the chosen one large in the middle. LEFT/RIGHT, UP/DOWN and a finger move.
struct Shelf {
  float at = 0;  // what is in the middle now, on its way to the chosen one
  uint32_t still = 0;  // frames since the choice changed

  static int big() { return look().compact ? 32 : 48; }
  static int little() { return look().compact ? 16 : 32; }
  static int gap() { return look().compact ? 6 : 9; }

  void jump(int selected) { at = float(selected), still = 0; }

  // The middle of a cover `d` places from the middle of the screen.
  static int offset(float d) {
    const float way = d < 0 ? -d : d, first = float((big() + little()) / 2 + gap()), next = float(little() + gap());
    const float x = way < 1 ? way * first : first + (way - 1) * next;
    return int(d < 0 ? -x - 0.5f : x + 0.5f);
  }
  static int size(float d) {
    const float way = d < 0 ? -d : d;
    return way >= 1 ? little() : big() - int(way * float(big() - little()) + 0.5f);
  }

  // Where this frame's buttons and finger lead: -1, 0 or 1 places (a tap may lead further).
  // A tap on the cover in the middle becomes A.
  int move(uint32_t &nav, int middle_y) {
    Touch &finger = touch();
    const int step = finger.columns(little() + gap());
    if (step) return step;
    if (finger.tap && finger.y >= middle_y - big() / 2 && finger.y < middle_y + big() / 2) {
      const int dx = finger.x - look().w / 2, way = (dx < 0 ? -dx : dx) - big() / 2 - gap() / 2;
      if (way < 0) nav |= ARC_BTN_A;
      else return (way / (little() + gap()) + 1) * (dx < 0 ? -1 : 1);
    }
    return nav & (ARC_BTN_RIGHT | ARC_BTN_DOWN) ? 1 : nav & (ARC_BTN_LEFT | ARC_BTN_UP) ? -1 : 0;
  }

  // cover(ctx, i, x, y, size) draws one. The chosen one is drawn last, in its ring.
  void draw(int selected, int count, int middle_y, void *ctx, void (*cover)(void *, int, int, int, int)) {
    const float before = at;
    at = approach(at, float(selected), 0.22f);
    still = before == at ? still + 1 : 0;
    const int reach = look().w / 2 / (little() + gap()) + 2, from = int(at) - reach;
    for (int pass = 0; pass < 2; pass++) {
      for (int i = from < 0 ? 0 : from; i < count && i <= from + 2 * reach + 1; i++) {
        if ((i == selected) != (pass == 1)) continue;
        const float d = float(i) - at;
        const int side = size(d), x = look().w / 2 + offset(d) - side / 2, y = middle_y - side / 2;
        if (x + side <= 0 || x >= look().w) continue;
        if (i == selected && !look().compact) coverRing(x, y, side);
        cover(ctx, i, x, y, side);
      }
    }
  }
};

}  // namespace arc::ui
