// A finger on the touch panel, as the system's screens see it: taps and drags, once per
// frame. The launcher and arc::ui each keep one; system apps get arc::ui's (ui::touch()).
// Part of the ABI between the firmware and system apps (ui_api.h): only append.
#pragma once
#include <stdint.h>

#include <arclet/system_api.h>

namespace arc::ui {

struct Touch {
  bool present = false;     // this console has a touch panel
  bool down = false;
  bool moved = false;       // this touch became a drag: it is no tap any more
  bool tap = false;         // lifted in this frame without having moved
  int16_t x = 0, y = 0;     // canvas coordinates; after a tap, where it was
  int16_t dx = 0, dy = 0;   // dragged so far, less what rows() and columns() took
  // update()'s own
  int16_t from_x = 0, from_y = 0;
  bool active = false, across = false;
  uint32_t frame = 0;

  // The finger is on this rectangle and may still be a tap: highlight what is there.
  bool on(int left, int top, int w, int h) const {
    return (tap || (down && !moved)) && x >= left && x < left + w && y >= top && y < top + h;
  }
  bool tapped(int left, int top, int w, int h) const { return tap && on(left, top, w, h); }

  // Whole steps dragged since the last call. The picture follows the finger: up and to the
  // left lead on (positive).
  int rows(int pitch) { return take(dy, pitch); }
  int columns(int pitch) { return take(dx, pitch); }

  // A list with `shown` rows of `pitch` pixels from top_y on; `first` is the uppermost.
  // The row under the finger, or -1.
  int row(int top_y, int pitch, int shown, int first, int count) const {
    if (pitch <= 0 || !on(0, top_y, INT16_MAX, shown * pitch)) return -1;
    const int i = first + (y - top_y) / pitch;
    return i < count ? i : -1;
  }
  // Drags the list, and the cursor along so that it stays in sight. True = it moved.
  bool scroll(int pitch, int shown, int count, int &first, int &selected) {
    const int last = count > shown ? count - shown : 0, was = first;
    if (pitch <= 0 || shown <= 0) return false;
    first += rows(pitch);
    first = first < 0 ? 0 : first > last ? last : first;
    if (first == was) return false;
    if (selected < first) selected = first;
    if (selected >= first + shown) selected = first + shown - 1;
    return true;
  }

  void update(const ArcSys &s) {
    const uint32_t now = s.core->frame_count();
    if (now == frame) return;
    frame = now;
    ArcPointer p{};
    s.input->pointer(&p);
    tap = false;
    if (p.pressed) {
      x = from_x = p.x, y = from_y = p.y;
      dx = dy = 0;
      moved = false, active = true;
    }
    if (p.down && active) {
      constexpr int kSlop = 6;  // a finger never rests quite still
      x = p.x, y = p.y;
      const int mx = x - from_x, my = y - from_y, ax = mx < 0 ? -mx : mx, ay = my < 0 ? -my : my;
      if (!moved && (ax > kSlop || ay > kSlop)) moved = true, across = ax > ay;
      if (moved) {
        if (across) dx = int16_t(dx + mx);
        else dy = int16_t(dy + my);
        from_x = x, from_y = y;
      }
    }
    if (p.released) tap = active && !moved, active = false;
    down = active && p.down;
  }

 private:
  static int take(int16_t &dragged, int pitch) {
    const int n = pitch > 0 ? dragged / pitch : 0;
    dragged = int16_t(dragged - n * pitch);
    return -n;
  }
};

}  // namespace arc::ui
