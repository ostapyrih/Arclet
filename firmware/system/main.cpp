// Arclet OS entry point. For now: hardware bring-up and Phase 0 measurements.
// The Arduino loop() runs on core 1 = the game core; display/input live on core 0.
#include <Arduino.h>
#include <esp_heap_caps.h>

#include "display/mono_canvas.h"
#include "display/mono_display.h"
#include "hal/profile.h"
#include "input/input.h"
#include "loader/game_runner.h"
#include "loader/loader.h"

// Phase 0: the test module is embedded in the firmware. Later it comes from the games partition.
extern const uint8_t bounce_arc_start[] asm("_binary_build_games_bounce_arc_start");
extern const uint8_t bounce_arc_end[] asm("_binary_build_games_bounce_arc_end");

using namespace arclet;

static display::MonoCanvas canvas;

static void drawButton(int x, int y, bool on) {
  if (on) canvas.fillRect(x, y, 12, 12);
  else canvas.rect(x, y, 12, 12);
}

static void drawFrame(uint32_t tick) {
  const uint16_t h = input::held();
  canvas.clear();
  canvas.rect(0, 0, display::kWidth, display::kHeight);
  drawButton(22, 12, h & BTN_UP);
  drawButton(22, 40, h & BTN_DOWN);
  drawButton(8, 26, h & BTN_LEFT);
  drawButton(36, 26, h & BTN_RIGHT);
  drawButton(80, 34, h & BTN_B);
  drawButton(100, 22, h & BTN_A);
  canvas.fillRect(2 + (tick % 112), 58, 12, 3);  // moving bar: shows the frame rate by eye
  if (h & BTN_HOME) canvas.fillRect(60, 4, 64, 8);  // HOME combo indicator
}

// Phase 0: how fast can we push full frames at each bus clock?
static void measureBus(uint32_t hz) {
  display::setBusClock(hz);
  for (int i = 0; i < 3; i++) { drawFrame(i); display::present(canvas.buf); }  // settle
  const uint32_t start_frames = display::stats().frames_sent;
  const uint32_t t0 = millis();
  uint32_t tick = 0;
  while (millis() - t0 < 2000) {
    input::update();
    drawFrame(tick++);
    display::present(canvas.buf);
  }
  const auto s = display::stats();
  const float fps = (s.frames_sent - start_frames) * 1000.0f / (millis() - t0);
  Serial.printf("[measure] I2C %4u kHz: %5.1f FPS, %5u us per frame\n", unsigned(hz / 1000), fps, unsigned(s.last_send_us));
}

void setup() {
  Serial.begin(115200);
  delay(100);
  const HardwareProfile &hw = profile();
  Serial.printf("\nArclet OS (dev) — profile %s\n", hw.name);

  input::begin(hw);
  if (!display::begin(hw)) Serial.println("[display] no answer on I2C");

  input::update();
  delay(20);
  input::update();
  if (input::held() & BTN_B) {  // hold B at boot: Phase 0 bus measurement
    measureBus(400000);
    measureBus(1000000);
    display::setBusClock(hw.i2c_hz);
  }

  Serial.printf("[memory] heap free %u, largest block %u, exec (IRAM) free %u, internal free %u\n",
                heap_caps_get_free_size(MALLOC_CAP_8BIT), heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                heap_caps_get_free_size(MALLOC_CAP_EXEC), heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

static void printMemory(const char *when) {
  Serial.printf("[memory] %s: IRAM(exec) free %u, DRAM free %u, largest DRAM block %u\n", when,
                heap_caps_get_free_size(MALLOC_CAP_EXEC), heap_caps_get_free_size(MALLOC_CAP_8BIT),
                heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

static void launchBounce() {
  const size_t size = bounce_arc_end - bounce_arc_start;
  printMemory("before load");
  const int64_t t0 = esp_timer_get_time();
  loader::Module m;
  const loader::Error err = loader::load(bounce_arc_start, size, m);
  const int64_t t1 = esp_timer_get_time();
  if (err != loader::Error::None) {
    Serial.printf("[loader] %s\n", loader::errorName(err));
    return;
  }
  Serial.printf("[loader] '%s' %u B image: text %u B @%p, data+bss %u B @%p, loaded in %lld us\n", m.name,
                unsigned(size), unsigned(m.text_size), m.text, unsigned(m.data_size + m.bss_size), m.data,
                t1 - t0);
  printMemory("game loaded");
  const int code = loader::run(m);
  loader::unload(m);
  Serial.printf("[loader] game exited with code %d\n", code);
  printMemory("after unload");
  while (input::update(), input::held()) delay(10);  // wait until HOME buttons are released
}

// Launcher placeholder: A starts the embedded test game.
void loop() {
  static uint32_t tick = 0;
  input::update();
  const bool serial_start = Serial.available() && Serial.read() == 'a';  // dev aid: 'a' = press A
  if ((input::pressed() & BTN_A) || serial_start) {
    launchBounce();
    return;
  }
  canvas.clear();
  canvas.rect(0, 0, display::kWidth, display::kHeight);
  canvas.rect(44, 20, 40, 24);                          // "game card"
  canvas.fillRect(58, 26 + (tick / 8) % 4, 12, 12);     // breathing block: press A
  tick++;
  display::present(canvas.buf);
}
