#include "kernel/input.h"

#include <atomic>
#ifdef ARCLET_STUDIO_QEMU
#include "drivers/qemu_input.h"
#endif

#include "hal/hal.h"

namespace arclet::input {

namespace {
constexpr uint8_t kDebounceMs = 5;  // state must be stable this long

const BoardDesc *g_desc = nullptr;
Board *g_board = nullptr;

uint32_t g_raw_last = 0;
uint8_t g_stable_ms[17] = {};  // 16 game buttons plus HOME
uint32_t g_debounced = 0;
volatile uint32_t g_source[size_t(Source::Count)] = {};
volatile bool g_source_on[size_t(Source::Count)] = {};
volatile uint32_t g_inject = 0;
volatile uint64_t g_inject_until = 0;
std::atomic<uint32_t> g_merged{0}, g_nav_pending{0};

volatile bool g_home = false;
uint32_t g_combo_ms = 0;

uint32_t g_prev = 0, g_now = 0, g_nav_pressed = 0;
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
  // A noisy contact must not restart the debounce on every other button.
  const uint32_t changed = raw ^ g_raw_last;
  for (uint32_t pending = (raw ^ g_debounced) & (BTN_GAME_MASK | BTN_HOME);
       pending; pending &= pending - 1) {
    const unsigned index = __builtin_ctz(pending);
    const uint32_t bit = 1u << index;
    auto &stable = g_stable_ms[index];
    if (changed & bit) stable = 0;
    else if (++stable == kDebounceMs) g_debounced ^= bit;
  }
  g_raw_last = raw;
  uint32_t all = g_debounced | clean;
  for (size_t i = 0; i < size_t(Source::Count); i++)
    if (g_source_on[i]) all |= g_source[i];
  if (g_inject && hal::micros64() < g_inject_until) all |= g_inject;
  const uint32_t previous = g_merged.load(std::memory_order_relaxed);  // only the sampler writes
  g_merged.store(all, std::memory_order_relaxed);
  const uint32_t presses = all & ~previous & BTN_CORE;
  if (presses) g_nav_pending.fetch_or(presses, std::memory_order_relaxed);

  if (all & BTN_HOME) g_home = true;
  const uint32_t combo = g_desc->home_combo;
  if (combo && (all & combo) == combo) {
    if (++g_combo_ms == g_desc->home_combo_ms) g_home = true;
  } else {
    g_combo_ms = 0;
  }
}
}  // namespace

void begin() {
  g_desc = &boardDesc();
  g_board = &board();
  // Runs even with "buttons: none": gamepad, console and HOME go through it.
  hal::timerPeriodic("input", 1000, sample, nullptr);
}

void update() {
  g_nav_pressed = g_nav_pending.exchange(0, std::memory_order_relaxed);
  g_prev = g_now;
  uint32_t s = g_merged.load(std::memory_order_relaxed);
  // System combo -> HOME. Combo buttons stay hidden from the game while it fires.
  const uint32_t combo = g_desc ? g_desc->home_combo : 0;
  if (combo && (s & combo) == combo) {
    if (!g_combo_since) g_combo_since = hal::millis() | 1;
    if (hal::millis() - g_combo_since >= g_desc->home_combo_ms) g_combo_fired = true;
  } else {
    g_combo_since = 0;
    if ((s & combo) == 0) g_combo_fired = false;
  }
  if (g_combo_fired) {
    s = (s & ~combo) | BTN_HOME;
    g_nav_pressed &= ~combo;
  }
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

void consoleKey(int c) {
#ifdef ARCLET_STUDIO_QEMU
  drivers::qemuInput().key(c);
#else
  constexpr char keys[] = "UDLRAB";
  for (int i = 0; keys[i]; ++i)
    if (c == keys[i]) inject(1u << i, 150);
#endif
}

uint32_t available() {
  uint32_t m = 0;
  for (int i = 0; i < g_board->input_count; i++)
    if (g_board->inputs[i]->connected()) m |= g_board->inputs[i]->buttonsAvailable();
  if (g_source_on[size_t(Source::Gamepad)]) m |= BTN_GAME_MASK;
#if ARCLET_DEV_MODE
  if (hal::consoleEnabled()) m |= BTN_CORE;
#endif
  return m;
}

bool anyInput() { return (available() & BTN_CORE) == BTN_CORE; }

uint32_t navigation() { return g_nav_pressed; }

}  // namespace arclet::input
