#include "display/mono_display.h"

#include <Arduino.h>
#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <string.h>

namespace arclet::display {

namespace {
constexpr uint8_t kChunk = 64;  // data bytes per I2C transaction (Wire buffer is 128)

const HardwareProfile *g_hw = nullptr;
uint8_t g_col_offset = 0;  // SH1106 RAM is 132 columns wide, visible area starts at 2

uint8_t g_pending[kFrameBytes];
uint8_t g_sending[kFrameBytes];
SemaphoreHandle_t g_slot_free = nullptr;
TaskHandle_t g_task = nullptr;
volatile uint32_t g_clock_request = 0;
volatile Stats g_stats = {};

void command(const uint8_t *cmds, size_t n) {
  Wire.beginTransmission(g_hw->i2c_addr);
  Wire.write(0x00);
  Wire.write(cmds, n);
  Wire.endTransmission();
}

uint8_t g_shown[kFrameBytes];  // what the panel shows now
bool g_shown_valid = false;      // false after init / bus changes: send everything

// Sends only the 64-byte chunks that changed since the last frame (spec 2.6).
void sendFrame(const uint8_t *fb) {
  for (uint8_t page = 0; page < kHeight / 8; page++) {
    const uint8_t *row = fb + page * kWidth;
    for (int x = 0; x < kWidth; x += kChunk) {
      const int off = page * kWidth + x;
      if (g_shown_valid && memcmp(g_shown + off, row + x, kChunk) == 0) continue;
      const uint8_t col = uint8_t(g_col_offset + x);
      const uint8_t addr[] = {uint8_t(0xB0 | page), uint8_t(col & 0x0F), uint8_t(0x10 | (col >> 4))};
      command(addr, sizeof(addr));
      Wire.beginTransmission(g_hw->i2c_addr);
      Wire.write(0x40);
      Wire.write(row + x, kChunk);
      Wire.endTransmission();
      memcpy(g_shown + off, row + x, kChunk);
    }
  }
  g_shown_valid = true;
}

void initController() {
  const bool sh1106 = g_hw->display == DisplayKind::SH1106_I2C;
  g_col_offset = sh1106 ? 2 : 0;
  const uint8_t common[] = {
      0xAE,        // display off
      0xD5, 0x80,  // clock divide
      0xA8, 0x3F,  // multiplex 64
      0xD3, 0x00,  // display offset
      0x40,        // start line 0
      0xA1,        // segment remap
      0xC8,        // COM scan descending
      0xDA, 0x12,  // COM pins
      0x81, 0xCF,  // contrast
      0xD9, 0xF1,  // pre-charge
      0xDB, 0x40,  // VCOM detect
      0xA4,        // resume to RAM content
      0xA6,        // normal (not inverted)
  };
  command(common, sizeof(common));
  if (sh1106) {
    const uint8_t pump[] = {0xAD, 0x8B};  // DC-DC on
    command(pump, sizeof(pump));
  } else {
    const uint8_t pump[] = {0x8D, 0x14, 0x20, 0x02};  // charge pump on, page addressing
    command(pump, sizeof(pump));
  }
  const uint8_t on[] = {0xAF};
  command(on, sizeof(on));
}

void displayTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    memcpy(g_sending, g_pending, kFrameBytes);
    xSemaphoreGive(g_slot_free);  // the game may submit the next frame now

    if (g_clock_request) {
      Wire.setClock(g_clock_request);
      g_clock_request = 0;
      g_shown_valid = false;
    }
    const int64_t t0 = esp_timer_get_time();
    sendFrame(g_sending);
    g_stats.last_send_us = uint32_t(esp_timer_get_time() - t0);
    g_stats.frames_sent = g_stats.frames_sent + 1;
  }
}
}  // namespace

bool beginMono(const HardwareProfile &hw) {
  g_hw = &hw;
  Wire.begin(hw.i2c_sda, hw.i2c_scl, hw.i2c_hz);
  // Right after flashing, the panel can miss the first probe: retry for ~0.5 s.
  bool found = false;
  for (int attempt = 0; attempt < 10 && !found; attempt++) {
    Wire.beginTransmission(hw.i2c_addr);
    found = Wire.endTransmission() == 0;
    if (!found) delay(50);
  }
  if (!found) return false;
  initController();

  g_slot_free = xSemaphoreCreateBinary();
  xSemaphoreGive(g_slot_free);
  // Core 0, above normal app priority but below audio/input (see spec 2.6).
  xTaskCreatePinnedToCore(displayTask, "display", 3072, nullptr, 5, &g_task, 0);
  return true;
}

void present(const uint8_t *frame) {
  if (!g_task) return;  // no display: frames are dropped instead of crashing
  xSemaphoreTake(g_slot_free, portMAX_DELAY);
  memcpy(g_pending, frame, kFrameBytes);
  xTaskNotifyGive(g_task);
}

void recoverMonoAfterKill() {
  if (g_slot_free) xSemaphoreGive(g_slot_free);  // no-op if it is already free
}

void setBusClock(uint32_t hz) { g_clock_request = hz; }

Stats stats() { return {g_stats.frames_sent, g_stats.last_send_us}; }

}  // namespace arclet::display
