// Arclet OS entry point. For now: hardware bring-up and Phase 0 measurements.
// The Arduino loop() runs on core 1 = the game core; display/input live on core 0.
#include <Arduino.h>
#include <esp_heap_caps.h>

#include "display/mono_canvas.h"
#include "display/mono_display.h"
#include "hal/profile.h"
#include "input/input.h"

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
  Serial.printf("[measure] I2C %4u kHz: %5.1f FPS, %5u us per frame\n", hz / 1000, fps, s.last_send_us);
}

void setup() {
  Serial.begin(115200);
  delay(100);
  const HardwareProfile &hw = profile();
  Serial.printf("\nArclet OS (dev) — profile %s\n", hw.name);

  input::begin(hw);
  if (!display::begin(hw)) Serial.println("[display] no answer on I2C");

  measureBus(400000);
  measureBus(1000000);
  display::setBusClock(hw.i2c_hz);

  Serial.printf("[memory] heap free %u, largest block %u, exec (IRAM) free %u, internal free %u\n",
                heap_caps_get_free_size(MALLOC_CAP_8BIT), heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                heap_caps_get_free_size(MALLOC_CAP_EXEC), heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

void loop() {
  static uint32_t tick = 0;
  input::update();
  const uint16_t p = input::pressed(), r = input::released();
  if (p | r) Serial.printf("[input] pressed %02x released %02x held %02x\n", p, r, input::held());
  drawFrame(tick++);
  display::present(canvas.buf);
}
