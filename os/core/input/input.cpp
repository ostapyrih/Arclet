#include "input/input.h"

#include <Arduino.h>
#include <esp_timer.h>

namespace arclet::input {

namespace {
constexpr uint8_t kDebounceMs = 5;  // state must be stable this long

const HardwareProfile *g_hw = nullptr;
esp_timer_handle_t g_timer = nullptr;

// Written by the timer task, read by update().
volatile uint16_t g_debounced = 0;
uint16_t g_raw_last = 0;
uint8_t g_stable_ms = 0;

volatile uint16_t g_inject = 0;      // dev aid: buttons pressed over serial
volatile int64_t g_inject_until = 0;

volatile uint16_t g_source[size_t(Source::Count)] = {};  // buttons held per external source
volatile bool g_source_on[size_t(Source::Count)] = {};
volatile uint16_t g_merged = 0;      // GPIO (debounced) | sources | inject

volatile bool g_home = false;
uint32_t g_combo_ms = 0;  // how long the HOME combo has been held, in the sampler

uint16_t g_prev = 0, g_now = 0;
uint32_t g_combo_since = 0;
bool g_combo_fired = false;

// Runs in the esp_timer task (not an ISR), every 1 ms.
void sample(void *) {
  uint16_t raw = 0;
  for (uint8_t i = 0; i < g_hw->button_count; i++) {
    if (digitalRead(g_hw->buttons[i].gpio) == LOW) raw |= g_hw->buttons[i].button;
  }
  if (raw != g_raw_last) {
    g_raw_last = raw;
    g_stable_ms = 0;
  } else if (g_stable_ms < kDebounceMs) {
    if (++g_stable_ms == kDebounceMs) g_debounced = raw;
  }
  uint16_t all = g_debounced;
  for (size_t i = 0; i < size_t(Source::Count); i++)
    if (g_source_on[i]) all |= g_source[i];
  if (g_inject && esp_timer_get_time() < g_inject_until) all |= g_inject;
  g_merged = all;

  // HOME is caught here, not in update(): it must work while a game hangs.
  if (all & BTN_HOME) g_home = true;
  const uint16_t combo = g_hw->home_combo;
  if (combo && (all & combo) == combo) {
    if (++g_combo_ms == g_hw->home_combo_ms) g_home = true;
  } else {
    g_combo_ms = 0;
  }
}
}  // namespace

void begin(const HardwareProfile &hw) {
  g_hw = &hw;
  for (uint8_t i = 0; i < hw.button_count; i++) pinMode(hw.buttons[i].gpio, INPUT_PULLUP);
  // The sampler runs even with "buttons: none": gamepad, serial and HOME go through it.
  esp_timer_create_args_t args = {};
  args.callback = sample;
  args.name = "input";
  esp_timer_create(&args, &g_timer);
  esp_timer_start_periodic(g_timer, 1000);
}

void update() {
  g_prev = g_now;
  uint16_t s = g_merged;

  // System combo -> HOME. Combo buttons stay hidden from the game while it fires.
  uint16_t combo = g_hw ? g_hw->home_combo : 0;
  if (combo && (s & combo) == combo) {
    if (!g_combo_since) g_combo_since = millis() | 1;
    if (millis() - g_combo_since >= g_hw->home_combo_ms) g_combo_fired = true;
  } else {
    g_combo_since = 0;
    if ((s & combo) == 0) g_combo_fired = false;
  }
  if (g_combo_fired) s = (s & ~combo) | BTN_HOME;

  g_now = s;
}

void inject(uint16_t buttons, uint32_t ms) {
  g_inject_until = esp_timer_get_time() + int64_t(ms) * 1000;
  g_inject = buttons;
}

void setSource(Source src, uint16_t buttons, bool connected) {
  const size_t i = size_t(src);
  g_source[i] = connected ? buttons : 0;
  g_source_on[i] = connected;
}

bool sourceConnected(Source src) { return g_source_on[size_t(src)]; }

bool anyInput() {
  if (g_hw && g_hw->button_count) return true;
  for (size_t i = 0; i < size_t(Source::Count); i++)
    if (g_source_on[i] && Source(i) != Source::Console) return true;
  return false;
}

bool homeRequested() { return g_home; }
void clearHome() { g_home = false; }

uint16_t held() { return g_now; }
uint16_t pressed() { return g_now & ~g_prev; }
uint16_t released() { return g_prev & ~g_now; }

}  // namespace arclet::input
