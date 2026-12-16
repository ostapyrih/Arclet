// Optional, allocation-free C++ helpers for the existing Arclet canvas.
#ifndef ARCLET_ARCLET_2D_H
#define ARCLET_ARCLET_2D_H
#include <arclet/arclet.h>

namespace arc::d2 {

// Loop through [0, frames). Pause by not advancing, reset to return to idle.
struct Animation {
  uint16_t frames = 0, frame_ms = 0;
  uint16_t frame = 0, remainder = 0;

  void reset() { frame = remainder = 0; }
  void advance(uint32_t dt_ms) {
    if (!frames || !frame_ms) { reset(); return; }
    // Split before adding so even UINT32_MAX elapsed time cannot overflow.
    const uint32_t tail = dt_ms % frame_ms + remainder;
    frame = (frame + (dt_ms / frame_ms) % frames + tail / frame_ms) % frames;
    remainder = tail % frame_ms;
  }
};

// World pixels, right/bottom edges excluded. Map origin is (0, 0).
struct Rect {
  int x, y, w, h;
};

enum Contact : uint8_t {
  ContactLeft = 1 << 0, ContactRight = 1 << 1,
  ContactCeiling = 1 << 2, ContactFloor = 1 << 3,
};

struct MoveResult {
  int dx, dy;        // actual world-pixel displacement
  uint8_t hit;       // requested sides reached along the X-then-Y sweep
  uint8_t touching;  // adjacent sides at the final position, even without input
  bool moved() const { return dx || dy; }
  bool grounded() const { return touching & ContactFloor; }
};

struct ActorSprite {
  const ArcSprite *sprite;
  uint32_t frame;
  int x, y, depth;  // world draw origin and independent sort key (usually foot Y)
  uint32_t flags = 0;
};

// Draw a small caller-owned batch from back to front. Rebuild the draw list
// in the desired tie order each frame; insertion sort is stable and in place.
inline void drawActors(ActorSprite *items, size_t count) {
  for (size_t i = 1; i < count; ++i) {
    const ActorSprite item = items[i];
    size_t j = i;
    for (; j > 0 && items[j - 1].depth > item.depth; --j) items[j] = items[j - 1];
    items[j] = item;
  }
  for (size_t i = 0; i < count; ++i) {
    const ActorSprite &item = items[i];
    if (item.sprite) arc::sprite(*item.sprite, item.frame, item.x, item.y, item.flags);
  }
}

namespace detail {
inline int extent(int count, int size) {
  return size > 0 && count <= INT32_MAX / size ? count * size : 0;
}

inline bool fits(const ArcTilemap &map, Rect body, int &max_x, int &max_y) {
  if (!map.tiles || !map.map || body.w <= 0 || body.h <= 0) return false;
  max_x = extent(map.cols, map.tiles->w) - body.w;
  max_y = extent(map.rows, map.tiles->h) - body.h;
  return body.x >= 0 && body.y >= 0 && body.x <= max_x && body.y <= max_y;
}

template <typename Solid>
inline bool solidSpan(const ArcTilemap &map, int tile, int first, int last,
                      int step, int cross_step, Solid &solid) {
  for (int cross = first; cross <= last; ++cross) {
    const uint8_t id = map.map[size_t(tile) * step + size_t(cross) * cross_step];
    if (id != ARC_NO_COLOR && solid(id)) return true;
  }
  return false;
}

// Probe the neighboring pixel strip, excluding corner-only contact. The
// caller has already checked bounds and starts from a valid, clear body.
template <typename Solid>
inline bool touches(const ArcTilemap &map, Rect body, Contact side,
                    int max_x, int max_y, Solid &solid) {
  const bool horizontal = side == ContactLeft || side == ContactRight;
  const bool positive = side == ContactRight || side == ContactFloor;
  const int span = horizontal ? map.tiles->w : map.tiles->h;
  const int cross_span = horizontal ? map.tiles->h : map.tiles->w;
  const int p = horizontal ? body.x : body.y;
  if (positive ? p == (horizontal ? max_x : max_y) : p == 0) return true;
  const int edge = positive ? p + (horizontal ? body.w : body.h) - 1 : p;
  const int tile = (edge + (positive ? 1 : -1)) / span;
  if (tile == edge / span) return false;
  const int cross = horizontal ? body.y : body.x;
  const int size = horizontal ? body.h : body.w;
  return solidSpan(map, tile, cross / cross_span, (cross + size - 1) / cross_span,
                   horizontal ? 1 : map.cols, horizontal ? map.cols : 1, solid);
}

template <typename Solid>
inline uint8_t touchingMask(const ArcTilemap &map, Rect body, int max_x, int max_y, Solid &solid) {
  uint8_t mask = 0;
  if (touches(map, body, ContactLeft, max_x, max_y, solid)) mask |= ContactLeft;
  if (touches(map, body, ContactRight, max_x, max_y, solid)) mask |= ContactRight;
  if (touches(map, body, ContactCeiling, max_x, max_y, solid)) mask |= ContactCeiling;
  if (touches(map, body, ContactFloor, max_x, max_y, solid)) mask |= ContactFloor;
  return mask;
}

template <typename Solid>
inline MoveResult result(const ArcTilemap &map, Rect from, Rect to,
                         int x_intent, int y_intent, Solid &solid) {
  int max_x, max_y;
  if (!fits(map, to, max_x, max_y)) return {};
  const uint8_t touching = touchingMask(map, to, max_x, max_y, solid);
  uint8_t hit = 0;
  if (x_intent) {
    const Contact side = x_intent < 0 ? ContactLeft : ContactRight;
    const Rect end_of_x{to.x, from.y, to.w, to.h};
    if (from.y == to.y ? (touching & side) != 0 : touches(map, end_of_x, side, max_x, max_y, solid))
      hit |= side;
  }
  if (y_intent) hit |= touching & (y_intent < 0 ? ContactCeiling : ContactFloor);
  return {to.x - from.x, to.y - from.y, hit, touching};
}

inline int followAxis(int pos, int size, int view, int world) {
  if (view <= 0 || world <= view) return 0;
  const int64_t desired = int64_t(pos) + size / 2 - view / 2;
  return desired < 0 ? 0 : desired > world - view ? world - view : int(desired);
}
}  // namespace detail

// Test current contact without moving. A world edge is solid just like a
// tile, but a diagonal point shared with a tile is not support.
template <typename Solid>
inline uint8_t contacts(const ArcTilemap &map, Rect body, Solid solid) {
  int max_x, max_y;
  return detail::fits(map, body, max_x, max_y) ? detail::touchingMask(map, body, max_x, max_y, solid) : 0;
}

template <typename Solid>
inline bool grounded(const ArcTilemap &map, Rect body, Solid solid) {
  int max_x, max_y;
  return detail::fits(map, body, max_x, max_y) &&
         detail::touches(map, body, ContactFloor, max_x, max_y, solid);
}

struct Camera {
  int x, y;
  void apply() const { arc::camera(x, y); }
};

inline Camera follow(const ArcTilemap &map, Rect target, int view_w, int view_h) {
  if (!map.tiles) return {0, 0};
  return {detail::followAxis(target.x, target.w, view_w, detail::extent(map.cols, map.tiles->w)),
          detail::followAxis(target.y, target.h, view_h, detail::extent(map.rows, map.tiles->h))};
}

// Move a body that starts in free space. Sweep every crossed tile edge, X
// then Y, so large steps can't skip walls and a blocked axis can still slide.
// The outside is solid. Empty cells never call solid(tile_id).
template <typename Solid>
inline bool move(const ArcTilemap &map, Rect &body, int dx, int dy, Solid solid) {
  int max_x, max_y;
  if (!detail::fits(map, body, max_x, max_y)) return false;
  const int tw = map.tiles->w, th = map.tiles->h;

  auto sweep = [&](int pos, int size, int delta, int limit, int span,
                   int first, int last, int step, int cross_step) {
    const int end = delta > limit - pos ? limit : delta < -pos ? 0 : pos + delta;
    if (end == pos) return pos;
    const int dir = end > pos ? 1 : -1;
    const int edge = dir > 0 ? size - 1 : 0;
    const int stop = (end + edge) / span;
    for (int tile = (pos + edge) / span; tile != stop;) {
      tile += dir;
      if (detail::solidSpan(map, tile, first, last, step, cross_step, solid))
        return dir > 0 ? tile * span - size : (tile + 1) * span;
    }
    return end;
  };
  const int x = body.x, y = body.y;
  body.x = sweep(x, body.w, dx, max_x, tw, y / th, (y + body.h - 1) / th, 1, map.cols);
  body.y = sweep(y, body.h, dy, max_y, th, body.x / tw, (body.x + body.w - 1) / tw, map.cols, 1);
  return x != body.x || y != body.y;
}

template <typename Solid>
inline MoveResult moveContacts(const ArcTilemap &map, Rect &body, int dx, int dy, Solid solid) {
  const Rect from = body;
  move(map, body, dx, dy, solid);
  return detail::result(map, from, body, dx, dy, solid);
}

// Velocity in world pixels/second with subpixel carry per axis. The caller
// picks how much dt to catch up after a long pause. A blocked axis discards
// its carry so pushing a wall doesn't accumulate a step for later.
class Motion {
 public:
  void reset() { carry_x_ = carry_y_ = 0; active_ = false; }

  // True if the last step moved or attempted movement in free space below one
  // whole pixel. Use for walk animation; step() still reports displacement.
  bool active() const { return active_; }

  template <typename Solid>
  bool step(const ArcTilemap &map, Rect &body, int vx, int vy, uint32_t dt_ms, Solid solid) {
    return stepImpl<false>(map, body, vx, vy, dt_ms, solid);
  }

  // Like step(), also reports contact. Pushing into a wall with a fractional
  // request still reports a hit even if no whole pixel was requested.
  template <typename Solid>
  MoveResult stepContacts(const ArcTilemap &map, Rect &body, int vx, int vy, uint32_t dt_ms, Solid solid) {
    return stepImpl<true>(map, body, vx, vy, dt_ms, solid);
  }

 private:
  template <bool report, typename Solid>
  auto stepImpl(const ArcTilemap &map, Rect &body, int vx, int vy, uint32_t dt_ms, Solid solid) {
    const int dx = pixels(vx, dt_ms, carry_x_), dy = pixels(vy, dt_ms, carry_y_);
    const Rect from = body;
    const int x = from.x, y = from.y;
    const bool moved = move(map, body, dx, dy, solid);
    active_ = moved;

    // Probe the next pixel only when a fractional step still needs checking.
    // On X use the actual end of the X leg (before Y slides around a corner).
    // Also check the final pose if Y slid into a row with a new obstacle.
    auto settle = [&](Rect end, bool horizontal, int actual, int whole, int velocity, int &carry) {
      if (actual != whole) { carry = 0; return; }
      auto canAdvance = [&](Rect at, int direction) {
        return horizontal ? move(map, at, direction, 0, solid) : move(map, at, 0, direction, solid);
      };
      if (carry) {
        const int direction = carry > 0 ? 1 : -1;
        if (!canAdvance(end, direction) ||
            (horizontal && body.y != end.y && !canAdvance(body, direction))) carry = 0;
      }
      if (!active_ && dt_ms && velocity)
        active_ = canAdvance(end, velocity > 0 ? 1 : -1);
    };
    settle({body.x, y, body.w, body.h}, true, body.x - x, dx, vx, carry_x_);
    settle(body, false, body.y - y, dy, vy, carry_y_);
    if constexpr (report)
      return detail::result(map, from, body, dx ? dx : (dt_ms ? vx : 0), dy ? dy : (dt_ms ? vy : 0), solid);
    else
      return moved;
  }

  int carry_x_ = 0, carry_y_ = 0;  // signed thousandths of a pixel
  bool active_ = false;

  static int pixels(int speed, uint32_t dt, int &carry) {
    if (!speed) return 0;
    const int64_t total = int64_t(speed) * dt + carry;
    // Keep the normal per-frame divide native on 32-bit console CPUs.
    if (total >= INT32_MIN && total <= INT32_MAX) {
      const int whole = int(total);
      carry = whole % 1000;
      return whole / 1000;
    }
    const int64_t step = total / 1000;
    carry = int(total - step * 1000);
    return step > INT32_MAX ? INT32_MAX : step < INT32_MIN ? INT32_MIN : int(step);
  }
};

}  // namespace arc::d2
#endif  // ARCLET_ARCLET_2D_H
