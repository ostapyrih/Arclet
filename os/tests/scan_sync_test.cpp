// The picture must change behind the refresh: a panel with a running refresh and a real
// SPI speed records what each pass showed, line by line. Also: columns equal rows.
#include "drivers/mipi_dcs.h"
#include "engine/gfx.h"
#include "kernel/diagnostics.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace arclet;
namespace {
constexpr int W = 320, H = 240, kTotal = 324;
struct Idle {};
double now_us;                 // the clock of the whole simulation
double busy_until;             // the bus
struct Done { double at; };
std::vector<Done> done;
bool answers = true, noise = false;
double period = 16390;
uint32_t readings;
}  // namespace

namespace arclet::hal {
struct Task { TaskFn run; void *arg; } display;
struct Sem { unsigned max, count; } dma, slot, ready;
static void settle() {
  while (!done.empty() && done.front().at <= now_us) { done.erase(done.begin()); ++dma.count; }
}
Sem *semCounting(unsigned max, unsigned n) { dma = {max, n}; return &dma; }
Sem *semBinary(bool given) { Sem *s = given ? &slot : &ready; *s = {1, given}; return s; }
bool semTake(Sem *s, uint32_t) {
  if (s == &ready && !s->count) throw Idle{};
  settle();
  if (s == &dma && !s->count) { assert(!done.empty()); now_us = done.front().at + 15; settle(); }
  assert(s->count);
  --s->count;
  return true;
}
void semGive(Sem *s) { ++s->count; assert(s->count <= s->max); }
void semGiveFromIsr(Sem *s) { semGive(s); }
void *allocDma(size_t n) { assert(n == H * 8 * 2); return malloc(n); }
Task *taskSpawn(const char *, TaskFn fn, void *arg, uint32_t, int, int) { display = {fn, arg}; return &display; }
void gpioOutput(int, bool) {}
void gpioWrite(int, bool) {}
void delayMs(uint32_t ms) { now_us += ms * 1000.0 - 400; }  // a tick is already under way
uint32_t micros() { now_us += 0.3; return uint32_t(uint64_t(now_us)); }
bool backlightPwmBegin(int, uint32_t) { return true; }
void backlightPwmWrite(uint8_t) {}
void log(const char *, ...) {}
}  // namespace arclet::hal
namespace arclet::diagnostics {
bool beginCapture(int, int, const char *) { return false; }
void captureBytes(const uint8_t *, size_t) {}
void endCapture() {}
bool profiling() { return false; }
void frameRendered(uint32_t) {}
}  // namespace arclet::diagnostics

struct Panel : hal::SpiPanelBus {
  struct Write { double from, to; uint32_t frame; };
  std::vector<Write> writes[W];  // of each panel line (picture column)
  uint8_t madctl = 0;
  int row = 0, x1 = 0, bottom = 0;
  uint32_t frame = 0;
  double bus_us = 0;  // per byte
  void wait() {
    if (busy_until > now_us) now_us = busy_until;
    hal::settle();
  }
  bool command(uint8_t op, const uint8_t *d, size_t n) override {
    wait();
    now_us += 12;
    if (op == 0x36) madctl = d[0];
    if (op == 0x2a) x1 = d[2] * 256 + d[3];
    if (op == 0x2b) row = d[0] * 256 + d[1], bottom = d[2] * 256 + d[3];
    return n || true;
  }
  bool pixels(uint8_t, const void *, size_t size) override {
    wait();
    now_us += 20;  // the command byte and the driver
    const double each = H * 2 * bus_us;
    if (madctl == 0) {
      assert(x1 == H - 1 && bottom == W - 1 && size % (H * 2) == 0);
      for (size_t i = 0; i < size / (H * 2); i++, row++) {
        assert(row < W);
        writes[row].push_back({now_us + i * each, now_us + (i + 1) * each, frame});
      }
    } else {
      assert(x1 == W - 1 && bottom == H - 1);
    }
    busy_until = now_us + size * bus_us;
    done.push_back({busy_until});
    return true;
  }
  int scanLine() override {
    wait();
    now_us += 45;
    ++readings;
    if (!answers) return 0xFFFF;
    if (noise) return int(readings * 7919u % 320);
    const int line = int(now_us / period * kTotal) % kTotal;
    now_us += 10;
    return line > 321 ? 0 : line;
  }
  // Passes that showed two frames at once, of those between two moments.
  int torn(double from, double to, int x0, int x1) {
    int bad = 0;
    for (int64_t pass = int64_t(from / period) + 1; (pass + 1) * period < to; pass++) {
      uint32_t low = ~0u, high = 0;
      for (int y = x0; y < x1; y++) {
        const double at = (pass + double(y) / kTotal) * period;
        uint32_t shown = 0;
        for (auto &w : writes[y]) if (w.from <= at) shown = w.frame;
        low = shown < low ? shown : low;
        high = shown > high ? shown : high;
      }
      bad += low != high;
    }
    return bad;
  }
};

static uint8_t picture[2][W * H];
static uint16_t palette[256];

static void columnsEqualRows() {
  static uint8_t px[W * H];
  uint32_t seed = 1;
  for (auto &p : px) p = uint8_t((seed = seed * 1103515245 + 12345) >> 16);
  uint8_t mono[1024];
  for (auto &p : mono) p = uint8_t((seed = seed * 1103515245 + 12345) >> 16);
  static uint16_t rows[H][W], cols[W][H];
  int cases = 0;
  auto compare = [&] {
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) assert(rows[y][x] == cols[x][y]);
    ++cases;
  };
  const int sizes[][2] = {{320, 240}, {160, 120}, {128, 64}, {101, 77}, {240, 320}, {176, 208}, {400, 100}};
  for (auto &size : sizes) for (int bpp : {4, 8}) for (int lines : {0, 90}) for (int blocks : {0, 5})
    for (bool fit : {false, true}) {
      if (size[0] * size[1] > W * H) continue;
      engine::FrameRef f;
      f.pixels = px, f.w = size[0], f.h = size[1], f.bpp = bpp, f.palette = palette;
      f.scanlines = uint8_t(lines), f.pixelate = uint8_t(blocks), f.fit_to_panel = fit;
      const int s = engine::frameScale(f, W, H);
      for (int y = 0; y < H; y++) engine::frameRowRgb565(f, y, W, H, s, 0x1234, rows[y]);
      for (int x = 0; x < W; x += 8) engine::frameColumnsRgb565(f, x, 8, W, H, s, 0x1234, cols[x]);
      compare();
    }
  for (int s : {1, 2}) {
    for (int y = 0; y < H; y++) engine::monoRowRgb565(mono, y, W, H, s, 0xAAAA, 0x5555, 0x1234, rows[y]);
    for (int x = 0; x < W; x += 8) engine::monoColumnsRgb565(mono, x, 8, W, H, s, 0xAAAA, 0x5555, 0x1234, cols[x]);
    compare();
  }
  printf("columns equal rows in %d cases\n", cases);
}

struct Result { int torn; double fps; };
// `changed` columns of every frame differ from the one before; the game needs `think_us`.
static Result play(double mhz, double real_period, int from, int changed, double think_us, bool followed = true) {
  now_us = 1000, busy_until = 0, done.clear();
  period = real_period;
  drivers::DcsConfig cfg{};
  cfg.width = W, cfg.height = H, cfg.rst = 14, cfg.backlight = 21;
  cfg.swap_xy = cfg.mirror_x = cfg.flip_frame_y = cfg.invert_colors = cfg.ili9341 = cfg.scan_sync = true;
  auto *driver = new drivers::MipiDcs(cfg);  // tasks are never freed, like on the console
  Panel panel;
  panel.bus_us = 8 / mhz;
  assert(driver->begin(&panel));
  engine::FrameRef f;
  f.w = W, f.h = H, f.palette = palette;
  double start = 0;
  constexpr int kFrames = 120, kWarm = 15;
  memset(picture, 0, sizeof picture);
  double presented = now_us;
  for (uint32_t n = 1; n <= kFrames; n++) {
    auto *px = picture[n & 1];
    for (int y = 0; y < H; y++) for (int x = from; x < from + changed; x++) px[y * W + x] = uint8_t(n);
    f.pixels = px;
    if (now_us < presented + think_us) now_us = presented + think_us;
    presented = now_us;
    panel.frame = n;
    if (n == kWarm) start = now_us;
    driver->presentFrame(f);
    try { hal::display.run(hal::display.arg); } catch (Idle &) {}
    driver->waitFrame();
  }
  const double end = now_us;
  assert((panel.madctl == 0) == followed);
  const Result r = {followed ? panel.torn(start, end, from, from + changed) : -1, (kFrames - kWarm) / (end - start) * 1e6};
  printf("%2.0f MHz, %.1f Hz, %3d columns, game %4.1f ms: %3d torn passes, %.1f FPS\n", mhz, 1e6 / real_period, changed,
         think_us / 1000, r.torn, r.fps);
  return r;
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  for (int i = 0; i < 256; i++) palette[i] = uint16_t(i * 257 + 3);
  columnsEqualRows();
  // A frame that is a moment late may tear near its end instead of losing a whole pass.
  for (double p : {16390.0, 17000.0}) {
    const auto full = play(40, p, 0, 320, 10000);
    assert(!full.torn && full.fps > 28);
  }
  // Too fast a refresh for 40 MHz: never slower than without following it.
  assert(play(40, 15000, 0, 320, 10000).fps > 28);
  assert(!play(40, 16390, 160, 32, 5000).torn);
  const auto half = play(40, 16390, 0, 160, 5000);
  assert(!half.torn && half.fps > 55);
  assert(!play(40, 16390, 0, 320, 40000).torn);
  const auto fast = play(80, 16390, 0, 320, 5000);
  assert(!fast.torn && fast.fps > 55);
  // No answer, or noise that looks like lines: the usual way of drawing.
  answers = false;
  play(40, 16390, 0, 320, 10000, false);
  answers = noise = true;
  play(40, 16390, 0, 320, 10000, false);
}
