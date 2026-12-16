#include <arclet/jet.h>

namespace arc::jet {
namespace {
int mix(int a, int b, uint32_t t, uint32_t duration) {
  return a + int((int64_t(b-a)*t) / duration);
}

int16_t angle(int a, int b, uint32_t t, uint32_t duration) {
  const int delta = (((b-a) % 360 + 540) % 360) - 180;
  return int16_t(mix(a % 360, a % 360 + delta, t, duration) % 360);
}

struct RGB {
  unsigned r, g, b;
  explicit RGB(uint16_t c) : r(c >> 11), g((c >> 5) & 63), b(c & 31) {}
  RGB(unsigned r_, unsigned g_, unsigned b_) : r(r_), g(g_), b(b_) {}
  uint16_t pack() const {
    return uint16_t((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (b > 31 ? 31 : b));
  }
  unsigned luma() const { return (r + 3*g + b) / 4; }
  RGB operator+(RGB q) const { return {r+q.r, g+q.g, b+q.b}; }
  RGB operator/(unsigned divisor) const { return {r/divisor, g/divisor, b/divisor}; }
};
RGB blend(RGB a, RGB b, unsigned t) {
  return {(a.r*(255-t)+b.r*t+127)/255, (a.g*(255-t)+b.g*t+127)/255,
          (a.b*(255-t)+b.b*t+127)/255};
}
}  // namespace

bool samplePose(const Keyframe *keys, uint16_t count, uint32_t tick,
                Playback playback, Pose &pose) {
  if (!keys || !count || keys[0].tick) return false;
  for (unsigned i = 1; i < count; ++i) if (keys[i].tick <= keys[i-1].tick) return false;
  const unsigned end = keys[count-1].tick;
  if (!end || (playback == Playback::Once && tick >= end)) {
    pose = keys[count-1].pose;
    return true;
  }
  tick %= end;
  unsigned i = 1;
  while (tick > keys[i].tick) ++i;
  const auto &a = keys[i-1].pose, &b = keys[i].pose;
  const auto t = tick - keys[i-1].tick, dt = uint32_t(keys[i].tick - keys[i-1].tick);
  pose = {{int16_t(mix(a.position.x, b.position.x, t, dt)),
           int16_t(mix(a.position.y, b.position.y, t, dt)),
           int16_t(mix(a.position.z, b.position.z, t, dt))},
          angle(a.yaw, b.yaw, t, dt), angle(a.pitch, b.pitch, t, dt), angle(a.roll, b.roll, t, dt)};
  return true;
}

bool View::effect(Effect e, uint8_t strength, EffectBuffer *scratch) {
  auto *out = pixels();
  if (!out || unsigned(e) > unsigned(Effect::Motion)) return false;
  if (!strength) return true;
  constexpr int n = width*height;
  if (e == Effect::Scanlines) {
    for (int y = 1; y < height; y += 2)
      for (int x = 0; x < width; ++x) {
        auto &p = out[y*width+x];
        p = blend(RGB(p), RGB(0), strength).pack();
      }
    return true;
  }
  if (e == Effect::Cel) {
    const unsigned step = 2 + strength/32;
    for (int i = 0; i < n; ++i) {
      const RGB a(out[i]);
      out[i] = RGB(a.r/step*step, a.g/step*step, a.b/step*step).pack();
    }
    return true;
  }
  if (e == Effect::Pixelate) {
    const int block = 2 + strength/16;
    for (int y = 0; y < height; y += block) for (int x = 0; x < width; x += block) {
      const auto sample = out[y*width+x];
      for (int v = y; v < y+block && v < height; ++v)
        for (int u = x; u < x+block && u < width; ++u) out[v*width+u] = sample;
    }
    return true;
  }
  if (!scratch || !scratch->pixels || scratch->count < n) return false;
  auto *in = scratch->pixels;
  auto a = reinterpret_cast<uintptr_t>(in), b = reinterpret_cast<uintptr_t>(out);
  if ((a < b ? b-a : a-b) < n*sizeof(uint16_t)) return false;
  if (e == Effect::Motion) {
    for (int i = 0; i < n; ++i) {
      const auto current = out[i];
      if (scratch->hasHistory) out[i] = blend(RGB(current), RGB(in[i]), strength).pack();
      in[i] = current;
    }
    scratch->hasHistory = true;
    return true;
  }
  scratch->hasHistory = false;
  for (int i = 0; i < n; ++i) in[i] = out[i];
  for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
    const int i = y*width+x;
    const RGB c(in[i]);
    if (e == Effect::Chromatic) {
      const int shift = 1 + strength/64;
      const RGB left(in[x < shift ? i-x : i-shift]), right(in[x+shift >= width ? i+width-1-x : i+shift]);
      out[i] = RGB(left.r,c.g,right.b).pack();
    } else {
      const RGB l(in[x == 0 ? i : i-1]), r(in[x == width-1 ? i : i+1]);
      const RGB u(in[y == 0 ? i : i-width]), d(in[y == height-1 ? i : i+width]);
      const RGB average = (l+r+u+d)/4;
      if (e == Effect::Bloom) {
        auto high = [](RGB p) {
          return RGB(p.r > 20 ? p.r-20 : 0, p.g > 40 ? p.g-40 : 0, p.b > 20 ? p.b-20 : 0);
        };
        out[i] = (c + blend(RGB(0),(high(c)+high(l)+high(r)+high(u)+high(d))/5,strength)).pack();
      } else {
        const int horizontal = int(l.luma()) - int(r.luma());
        const int vertical = int(u.luma()) - int(d.luma());
        if (horizontal > 13 || horizontal < -13 || vertical > 13 || vertical < -13)
          out[i] = blend(c, average, strength).pack();
      }
    }
  }
  return true;
}
}  // namespace arc::jet
