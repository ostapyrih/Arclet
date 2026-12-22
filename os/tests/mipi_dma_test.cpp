// Pump one real display task iteration per present. The SPI mock retains a
// borrowed pointer until the next blocking command, even across waitFrame.
#include "drivers/mipi_dcs.h"
#include "kernel/diagnostics.h"

#include <cassert>
#include <cstring>

using namespace arclet;
namespace {
constexpr int W = 320, H = 240, Rows = drivers::MipiDcs::kBandRows;
uint16_t lines[2][Rows * W];
int allocations;
uint8_t changes[H];
bool mono;
uint16_t color(int x, int y, bool isMono) {
  return uint16_t(y * 257 + x * 13 + changes[y] + (isMono ? 701 : 0));
}
struct Idle {};
bool lit;
uint32_t clock_us, row_us, slept_ms;
}  // namespace

namespace arclet::hal {
struct Task { TaskFn run; void *arg; } display;
struct Sem { unsigned max, count; } dma, slot, ready;
Sem *semCounting(unsigned max, unsigned n) {
  assert(max == 2 && n == 2);
  dma = {max, n};
  return &dma;
}
Sem *semBinary(bool given) {
  Sem *s = given ? &slot : &ready;
  *s = {1, given};
  return s;
}
bool semTake(Sem *s, uint32_t) {
  if (s == &ready && !s->count) throw Idle{};
  assert(s->count);  // a lost DMA permit would block forever
  --s->count;
  return true;
}
void semGive(Sem *s) {
  assert(s->count < s->max);
  ++s->count;
}
void semGiveFromIsr(Sem *s) { semGive(s); }
void *allocDma(size_t n) {
  assert(n == sizeof lines[0] && allocations < 2);
  return lines[allocations++];
}
Task *taskSpawn(const char *, TaskFn fn, void *arg, uint32_t, int, int) {
  display = {fn, arg};
  return &display;
}
void gpioOutput(int, bool) {}
void gpioWrite(int, bool) {}
void delayMs(uint32_t ms) { slept_ms += ms; }
uint32_t micros() { return clock_us; }
bool backlightPwmBegin(int, uint32_t) { return true; }
void backlightPwmWrite(uint8_t v) { lit = v != 0; }
void log(const char *, ...) {}
}  // namespace arclet::hal

namespace arclet::diagnostics {
bool beginCapture(int, int, const char *) { return false; }
void captureBytes(const uint8_t *, size_t) {}
void endCapture() {}
bool profiling() { return false; }
void frameRendered(uint32_t) {}
}  // namespace arclet::diagnostics

namespace arclet::engine {
int fitScale(int, int, int, int) { return 1; }
void monoRowRgb565(const uint8_t *, int y, int w, int, int, uint16_t, uint16_t, uint16_t, uint16_t *row) {
  for (int x = 0; x < w; ++x) row[x] = color(x, y, true);
}
void frameRowRgb565(const FrameRef &, int y, int w, int, int, uint16_t, uint16_t *row) {
  clock_us += row_us;
  for (int x = 0; x < w; ++x) row[x] = color(x, y, false);
}
// Only panels that follow the refresh are written by columns: scan_sync_test.
void frameColumnsRgb565(const FrameRef &, int, int, int, int, int, uint16_t, uint16_t *) { assert(false); }
void monoColumnsRgb565(const uint8_t *, int, int, int, int, int, uint16_t, uint16_t, uint16_t, uint16_t *) {
  assert(false);
}
}  // namespace arclet::engine

struct Panel : hal::SpiPanelBus {
  drivers::MipiDcs *driver;
  int y0 = 0, bottom = 0, sent = 0, windows = 0, fail = 0, enabled = 0, setup = 0;
  bool configured = false;
  const void *pending = nullptr;
  uint8_t snapshot[sizeof lines[0]];
  size_t bytes = 0;
  void check() {
    if (pending) assert(!memcmp(snapshot, pending, bytes) && "overwrote live DMA buffer");
  }
  void finish() {
    if (!pending) return;
    check();
    pending = nullptr;
    drivers::MipiDcs::onDmaDone(driver);
  }
  bool command(uint8_t op, const uint8_t *d, size_t n) override {
    finish();
    if (op == fail) { fail = 0; return false; }
    if (op == 0x36) { assert(n == 1 && d[0] == 0xe0); configured = true; }
    if (op == 0x29) { assert(configured && !lit); ++enabled; }
    if (op == 0x2a) assert(n == 4 && !d[0] && !d[1] && (d[2] * 256 + d[3]) == W - 1);
    if (op == 0x2b) {
      assert(n == 4);
      y0 = d[0] * 256 + d[1];
      bottom = d[2] * 256 + d[3];
      ++windows;
    }
    if (op == 0xb1) { assert(n == 2 && d[1] == 0x1b); ++setup; }  // the ILI9341 list is walked whole
    if (op == 0xe1) { assert(n == 15 && d[14] == 0x0f && !configured); ++setup; }
    return true;
  }
  bool pixels(uint8_t op, const void *data, size_t size) override {
    finish();  // like esp_lcd, which waits for queued pixels before the next command byte
    // 0x3c continues after the previous rows, 0x2c starts at the window's top.
    assert(!pending && (op == 0x2c || op == 0x3c) && bottom == H - 1 && size == size_t(Rows) * W * 2);
    if (fail == op) { fail = 0; return false; }
    const int y1 = y0 + Rows - 1;
    assert(y1 < H);
    ++sent;
    pending = data;
    bytes = size;
    memcpy(snapshot, pending, bytes);
    auto p = snapshot;
    for (int y = y0; y <= y1; ++y)
      for (int x = 0; x < W; ++x, p += 2)
        assert((p[0] * 256 + p[1]) == color(x, H - 1 - y, mono));
    y0 = y1 + 1;
    return true;
  }
};

int main() {
  drivers::DcsConfig cfg{};
  cfg.width = W;
  cfg.height = H;
  cfg.swap_xy = cfg.mirror_x = cfg.mirror_y = cfg.flip_frame_y = cfg.invert_colors = true;
  cfg.rst = 14;
  cfg.backlight = 21;
  cfg.backlight_pwm_hz = 20000;
  cfg.ili9341 = true;
  cfg.invert_colors = true;  // IPS glass, like Kodeck
  drivers::MipiDcs driver(cfg);
  Panel panel;
  panel.driver = &driver;
  assert(driver.begin(&panel) && allocations == 2 && !lit && !panel.enabled && panel.setup == 2);
  auto present = [&](int expected) {
    panel.sent = 0;
    uint8_t frame[hal::kMonoBytes] = {};
    if (mono) driver.presentMono(frame);
    else driver.presentFrame({});
    try { hal::display.run(hal::display.arg); } catch (Idle &) {}
    driver.waitFrame();
    panel.check();
    assert(panel.sent == expected && lit && panel.enabled == 1 && !panel.fail);
    assert(hal::dma.count == (panel.pending ? 1u : 2u));
  };
  present(60);
  assert(panel.windows == 1);  // one window for the whole frame
  ++changes[0];  // last panel band (flipped)
  present(1);
  ++changes[H - 1];
  present(1);
  present(0);
  ++changes[4]; ++changes[12];
  present(2);
  ++changes[0]; ++changes[8]; ++changes[16];
  present(3);
  present(0);
  // Even a static screen leaves a fifth of the core to the network task.
  slept_ms = 0;
  present(0);
  assert(slept_ms == 0);  // the mock clock stood still
  row_us = 100;           // 24 ms per frame
  present(0);
  assert(slept_ms == 6);
  {  // and most of it to a TLS handshake, which servers do not wait for
    hal::Handshake running;
    slept_ms = 0;
    present(0);
    assert(slept_ms == 96);
  }
  slept_ms = 0;
  present(0);
  assert(slept_ms == 6);
  row_us = 0;
  for (int op = 0x2a; op <= 0x2c; ++op) {
    ++changes[H - 1];
    panel.fail = op;
    present(0);
    present(1);
    present(0);
  }
  for (auto &c : changes) ++c;
  panel.fail = 0x3c;  // a refused continuation starts a new window after it
  present(59);
  present(1);
  present(0);
  mono = true;
  driver.setTheme(0xffff, 0);
  panel.fail = 0x2c;
  present(59);
  present(60);
  present(0);
  panel.finish();
  assert(hal::dma.count == 2);
}
