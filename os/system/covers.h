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

// The main colour of a picture, for the light around it.
inline uint32_t glowOf(const uint8_t *icon) {
  uint8_t seen[16] = {}, most = 0;
  uint32_t glow = look().accent;
  for (int i = 0; icon && i < 256; i += 3) {
    const uint8_t ink = paletteOf(icon[i]);
    if (ink < 2 || (ink >= 5 && ink <= 7)) continue;  // black, navy, greys and white glow in no colour
    if (++seen[ink] > most) most = seen[ink], glow = ink;
  }
  return glow;
}

// Lines of light across the screen, closer together lower down. Colour displays only.
inline void glowLines(int y, int h, uint32_t glow) {
  const auto &gfx = *system().gfx;
  const int w = look().w;
  gfx.fill_rect(0, y, w, h, look().panel);
  int line = y + h;
  for (int thick = 4, apart = 1; line - thick > y + 6; apart++) {
    line -= thick;
    gfx.fill_rect(0, line, w, thick, glow);
    line -= apart;
    if (thick > 1) thick--;
  }
}

// ---- the page of one game. Its cover flies in from where it was chosen; the actions are
// a row of pictures, of which the chosen one opens to show its name.
struct Spot {
  int x, y, size;
};

// A player's face in a place of this size: it grows in steps of 12 pixels.
inline void face(const char *name, int x, int y, int size) {
  const int side = size / 12 * 12, edge = (size - side) / 2;
  if (!look().mono) system().gfx->fill_rect(x, y, size, size, look().panel);
  avatar("", name, x + edge, y + edge, side);
}

// What is known about the game, or the player; a copy, as the strings of the API do not last.
struct Face {
  char id[64] = "", title[96] = "", line[3][56] = {"", "", ""};
  uint8_t tone[3] = {kPlain, kPlain, kPlain};
  uint8_t icon[256];
  bool drawn = false, playable = true, person = false;
  uint32_t glow = 12;

  void picture(const uint8_t *from) {
    drawn = from != nullptr;
    for (int i = 0; from && i < 256; i++) icon[i] = from[i];
    glow = glowOf(from);
  }
  void cover(int x, int y, int size) const {
    if (person) face(title, x, y, size);
    else tile(id, title, drawn ? icon : nullptr, playable, x, y, size);
  }
};

struct Action {
  const char *label = "";
  uint8_t icon = kNoIcon;
  bool enabled = true;
};

struct GamePage {
  static constexpr int kActions = 4, kNothing = -2, kWaiting = -1;
  Spot from{};
  float in = 0, width[kActions] = {};
  int left[kActions + 1] = {};  // where the buttons stand
  uint32_t frames = 0;

  static Spot home() {
    const Look &l = look();
    return l.compact ? Spot{3, l.bar_h, 32} : Spot{9, l.bar_h + 7, 48};
  }
  static int stage() { return look().compact ? 32 : 62; }
  static int buttonsY() { return look().bar_h + stage() + (look().compact ? 1 : 6); }
  static int buttonH() { return look().compact ? 10 : 20; }

  void begin(Spot start) {
    from = start, in = 0, frames = 0;
    for (float &w : width) w = 0;
  }

  // Moves the cursor. A tap on a button chooses it and becomes A.
  void move(uint32_t &nav, int count, int &selected) {
    if (!count) return;
    if (selected >= count) selected = count - 1;
    Touch &finger = touch();
    for (int i = 0; finger.tap && i < count; i++)
      if (finger.y >= buttonsY() - 3 && finger.x >= left[i] - 2 && finger.x < left[i + 1] - 2) selected = i, nav |= ARC_BTN_A;
    if (nav & (ARC_BTN_RIGHT | ARC_BTN_DOWN)) selected = (selected + 1) % count;
    if (nav & (ARC_BTN_LEFT | ARC_BTN_UP)) selected = (selected + count - 1) % count;
  }

  void buttons(const Action *actions, int count, int selected) {
    const Look &l = look();
    const auto &draw = *system().text;
    const int square = l.compact ? 16 : 24, gap = l.compact ? 3 : 5, h = buttonH();
    const int y = buttonsY() + (l.compact ? 0 : int((1 - in) * 30)), room = l.w - 2 * l.pad - (count - 1) * (square + gap);
    const int before = l.mono ? 4 : square - 1;  // a 1-bit button is too low for a picture next to its name
    bool tight[kActions] = {};
    float all = float((count - 1) * gap);
    for (int i = 0; i < count; i++) {
      int wide = before + draw.width(actions[i].label) + 4;
      if ((tight[i] = wide > room)) {
        draw.use(draw.font(l.small));
        wide = before + draw.width(actions[i].label) + 4;
        draw.use(draw.font(l.font));
      }
      if (wide > room) wide = room;
      const float target = float(i == selected ? wide : square);
      width[i] = width[i] < 1 ? target : approach(width[i], target, 0.3f);
      all += width[i];
    }
    float x = (float(l.w) - all) / 2;
    for (int i = 0; i < count; i++) {
      const bool on = i == selected;
      const int bx = int(x + 0.5f), bw = int(x + width[i] + 0.5f) - bx;
      const uint32_t face = l.mono ? (on ? l.fg : l.bg) : on ? (actions[i].enabled ? l.accent : 5) : l.panel;
      const uint32_t ink = on ? (l.mono ? l.bg : l.sel_fg) : actions[i].enabled ? l.fg : l.dim;
      left[i] = bx, left[i + 1] = bx + bw + gap;
      box(bx, y, bw, h, 1, face);
      if (!on || !l.mono) icon(actions[i].icon, bx + (square - kIconW) / 2, y + (h - kIconH + 1) / 2, 1, ink);
      if (on) {
        draw.use(draw.font(tight[i] ? l.small : l.font));
        system().gfx->clip(bx, y, bw - 2, h);
        draw.draw(actions[i].label, bx + before, y + (h - (tight[i] ? l.small->h : l.font->h) + 1) / 2, ink, ARC_ALIGN_LEFT);
        system().gfx->clip(0, 0, 0, 0);
        draw.use(draw.font(l.font));
      }
      x += width[i] + float(gap);
    }
  }

  // One frame. percent: of an install, kWaiting for it, or kNothing to show the actions.
  // badge(ctx, spot) may add to the cover.
  void draw(const char *bar, const Face &face, const Action *actions, int count, int selected, int percent = kNothing,
            void *ctx = nullptr, void (*badge)(void *, const Spot &) = nullptr) {
    const Look &l = look();
    const auto &gfx = *system().gfx;
    const auto &text = *system().text;
    in = approach(in, 1, 0.2f), frames++;
    frame(bar);
    if (!l.mono) glowLines(l.bar_h, stage(), face.glow);

    // the label, sliding in from the right
    const Spot to = home();
    const int lx = to.x + to.size + (l.compact ? 4 : 7) + int((1 - in) * float(l.w / 2)), lw = l.w - lx;
    const int tx = lx + (l.compact ? 0 : 5), tw = lw - (l.compact ? 2 : 9), ty = l.bar_h + (l.compact ? 1 : 12);
    if (!l.compact) gfx.fill_rect(lx, to.y, lw, to.size, l.bg), gfx.fill_rect(lx, to.y, 2, to.size, face.glow);
    if (in > 0.9f && text.width(face.title) > tw) runningText(face.title, tx, ty, tw, l.fg, frames);
    else text.draw(face.title, tx, ty, l.fg, ARC_ALIGN_LEFT);
    char fitted[56];
    for (int i = 0, y = ty + l.font->h + (l.compact ? 3 : 4); i < (l.compact ? 2 : 3); i++, y += l.compact ? 8 : 9) {
      const uint32_t inks[] = {l.dim, l.good, l.accent, l.warn};
      text.use(text.font(l.small));
      fit(face.line[i], tw > 12 ? tw : 12, fitted, sizeof fitted);
      text.use(text.font(l.font));
      small(fitted, tx, y, inks[face.tone[i]]);
    }

    if (percent == kNothing) {
      if (count) buttons(actions, count, selected);
      footer(hints(count ? tr("select", "вибрати") : nullptr));
    } else {
      const int x = l.pad + 2, w = l.w - 2 * x, h = l.compact ? 7 : 10, y = buttonsY() + (l.compact ? 3 : 5);
      outline(x, y, w, h, 0, l.dim, l.bg);
      if (percent > 0) gfx.fill_rect(x + 2, y + 2, (w - 4) * percent / 100, h - 4, l.accent);
      else gfx.fill_rect(x + 2 + int(frames / 2) % (w - 12), y + 2, 8, h - 4, l.accent);  // on its way
      footer(hints(nullptr));
    }

    // the cover, on top of everything while it flies
    const auto between = [&](int a, int b) { return a + int(float(b - a) * in + (b > a ? 0.5f : -0.5f)); };
    const Spot now{between(from.x, to.x), between(from.y, to.y), between(from.size, to.size)};
    if (!l.compact) coverRing(now.x, now.y, now.size);
    face.cover(now.x, now.y, now.size);
    if (badge) badge(ctx, now);
    if (percent != kNothing) {  // what is still to come is half there
      const int line = now.y + now.size - now.size * (percent < 0 ? 0 : percent) / 100;
      for (int row = now.y; row < line; row++) {
        if (!l.mono && (row & 1)) gfx.fill_rect(now.x, row, now.size, 1, l.bg);
        else for (int col = now.x + (row & 1); col < now.x + now.size; col += 2) gfx.pixel(col, row, l.bg);
      }
      if (percent > 0 && percent < 100) gfx.fill_rect(now.x, line, now.size, 1, l.mono ? l.fg : l.accent);
    }
    gfx.end_frame();
  }

  // The game starts: its cover comes closer until it is all there is.
  static void leave(const Face &face) {
    const Look &l = look();
    const auto &gfx = *system().gfx;
    const Spot at = home();
    for (int step = 1; step <= 12 && !closing(); step++) {
      system().core->next_frame();
      const int size = at.size + (l.w + 16 - at.size) * step * step / 144;
      const int x = at.x + (l.w / 2 - size / 2 - at.x) * step / 12, y = at.y + (l.h / 2 - size / 2 - at.y) * step / 12;
      if (face.drawn) {
        const int cell = size / 16 + 1;
        for (int i = 0; i < 256; i++) {
          const uint8_t ink = paletteOf(face.icon[i]);
          gfx.fill_rect(x + i % 16 * size / 16, y + i / 16 * size / 16, cell, cell, !l.mono ? ink : ink >= 6 ? l.fg : l.bg);
        }
      } else {
        outline(x, y, size, size, 1, l.mono ? l.fg : face.glow, l.mono ? l.bg : face.glow);
      }
      gfx.end_frame();
    }
  }
};

}  // namespace arc::ui
