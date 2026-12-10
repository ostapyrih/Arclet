#include "kernel/input.h"

#include "hal/hal.h"

namespace arclet::input {

namespace {
constexpr uint8_t kDebounceMs = 5;  // state must be stable this long

const BoardDesc *g_desc = nullptr;
Board *g_board = nullptr;

uint32_t g_raw_last = 0;
uint8_t g_stable_ms = 0;
volatile uint32_t g_debounced = 0;  // board devices, debounced
volatile uint32_t g_source[size_t(Source::Count)] = {};
volatile bool g_source_on[size_t(Source::Count)] = {};
volatile uint32_t g_inject = 0;
volatile uint64_t g_inject_until = 0;
volatile uint32_t g_merged = 0;

volatile bool g_home = false;
uint32_t g_combo_ms = 0;

uint32_t g_prev = 0, g_now = 0;
uint32_t g_combo_since = 0;
bool g_combo_fired = false;

// Runs in a system timer context, every 1 ms.
void sample(void *) {
  uint32_t raw = 0, clean = 0;
  for (int i = 0; i < g_board->input_count; i++) {
    hal::InputDevice *d = g_board->inputs[i];
    if (!d->connected()) continue;
    if (d->debounceInKernel()) raw |= d->read();
    else clean |= d->read();
  }
  if (raw != g_raw_last) {
    g_raw_last = raw;
    g_stable_ms = 0;
  } else if (g_stable_ms < kDebounceMs) {
    if (++g_stable_ms == kDebounceMs) g_debounced = raw;
  }
  uint32_t all = g_debounced | clean;
  for (size_t i = 0; i < size_t(Source::Count); i++)
    if (g_source_on[i]) all |= g_source[i];
  if (g_inject && hal::micros64() < g_inject_until) all |= g_inject;
  g_merged = all;

  if (all & BTN_HOME) g_home = true;
  const uint32_t combo = g_desc->home_combo;
  if (combo && (all & combo) == combo) {
    if (++g_combo_ms == g_desc->home_combo_ms) g_home = true;
  } else {
    g_combo_ms = 0;
  }
}

// One-button navigation state.
uint32_t g_nav_down_since = 0;
bool g_nav_down = false, g_nav_fired_select = false, g_nav_fired_back = false;
constexpr uint32_t kSelectMs = 500, kBackMs = 1500;
}  // namespace

void begin() {
  g_desc = &boardDesc();
  g_board = &board();
  // Runs even with "buttons: none": gamepad, console and HOME go through it.
  hal::timerPeriodic("input", 1000, sample, nullptr);
}

void update() {
  g_prev = g_now;
  uint32_t s = g_merged;
  // System combo -> HOME. Combo buttons stay hidden from the game while it fires.
  const uint32_t combo = g_desc ? g_desc->home_combo : 0;
  if (combo && (s & combo) == combo) {
    if (!g_combo_since) g_combo_since = hal::millis() | 1;
    if (hal::millis() - g_combo_since >= g_desc->home_combo_ms) g_combo_fired = true;
  } else {
    g_combo_since = 0;
    if ((s & combo) == 0) g_combo_fired = false;
  }
  if (g_combo_fired) s = (s & ~combo) | BTN_HOME;
  g_now = s;
}

uint32_t held() { return g_now; }
uint32_t pressed() { return g_now & ~g_prev; }
uint32_t released() { return g_prev & ~g_now; }

bool homeRequested() { return g_home; }
void clearHome() { g_home = false; }

void setSource(Source src, uint32_t buttons, bool connected) {
  const size_t i = size_t(src);
  g_source[i] = connected ? buttons : 0;
  g_source_on[i] = connected;
}
bool sourceConnected(Source src) { return g_source_on[size_t(src)]; }

void inject(uint32_t buttons, uint32_t ms) {
  g_inject_until = hal::micros64() + uint64_t(ms) * 1000;
  g_inject = buttons;
}

uint32_t available() {
  uint32_t m = 0;
  for (int i = 0; i < g_board->input_count; i++)
    if (g_board->inputs[i]->connected()) m |= g_board->inputs[i]->buttonsAvailable();
  if (g_source_on[size_t(Source::Gamepad)]) m |= BTN_GAME_MASK;
  return m;
}

bool anyInput() { return available() != 0; }

bool oneButton() {
  const uint32_t a = available();
  return a && (a & (BTN_UP | BTN_DOWN)) != (BTN_UP | BTN_DOWN);
}

uint32_t navigation() {
  if (!oneButton()) return pressed() & (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT | BTN_A | BTN_B);
  // One button (whichever the board has): tap / hold / long hold.
  const bool down = (held() & BTN_GAME_MASK) != 0;
  const uint32_t now = hal::millis();
  uint32_t ev = 0;
  if (down && !g_nav_down) {
    g_nav_down = true;
    g_nav_down_since = now;
    g_nav_fired_select = g_nav_fired_back = false;
  } else if (down && g_nav_down) {
    if (!g_nav_fired_back && now - g_nav_down_since >= kBackMs) {
      g_nav_fired_back = true;
      ev |= BTN_B;
    }
  } else if (!down && g_nav_down) {
    g_nav_down = false;
    const uint32_t t = now - g_nav_down_since;
    if (!g_nav_fired_back) ev |= t >= kSelectMs ? BTN_A : BTN_DOWN;
  }
  return ev;
}

float holdProgress() {
  if (!g_nav_down || g_nav_fired_back) return 0;
  const float t = float(hal::millis() - g_nav_down_since);
  return t < kSelectMs ? 0 : (t > kBackMs ? 1.0f : (t - kSelectMs) / float(kBackMs - kSelectMs));
}

}  // namespace arclet::input
