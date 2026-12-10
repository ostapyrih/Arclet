#include "loader/game_runner.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "display/mono_display.h"
#include "input/input.h"

namespace arclet::loader {

namespace {

void apiLog(const char *msg) { Serial.printf("[game] %s\n", msg); }
uint32_t apiMillis() { return millis(); }
void apiDelay(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
void apiInputUpdate() { input::update(); }
uint16_t apiHeld() { return input::held() & 0x3F; }        // HOME is not a game button
uint16_t apiPressed() { return input::pressed() & 0x3F; }
void apiPresent(const uint8_t *frame) { display::present(frame); }
int apiShouldExit() {
  // Dev aid: 'q' on the serial console acts as HOME.
  if (Serial.available() && Serial.read() == 'q') return 1;
  return (input::held() & BTN_HOME) ? 1 : 0;
}

const SystemApi kApi = {
    ARCLET_ABI_MAJOR, ARCLET_ABI_MINOR,
    apiMillis, apiDelay,
    apiInputUpdate, apiHeld, apiPressed,
    apiPresent,
    apiShouldExit,
    apiLog,
};

struct RunCtx {
  const Module *m;
  int result;
  SemaphoreHandle_t done;
};

void gameTask(void *arg) {
  auto *ctx = static_cast<RunCtx *>(arg);
  ctx->result = ctx->m->entry(&kApi);
  xSemaphoreGive(ctx->done);
  vTaskDelete(nullptr);
}

}  // namespace

const SystemApi &systemApi() { return kApi; }

int run(const Module &m, uint32_t stack_bytes) {
  RunCtx ctx{&m, -1, xSemaphoreCreateBinary()};
  xTaskCreatePinnedToCore(gameTask, "game", stack_bytes, &ctx, 3, nullptr, 1);
  xSemaphoreTake(ctx.done, portMAX_DELAY);
  vSemaphoreDelete(ctx.done);
  vTaskDelay(1);  // let the idle task reclaim the game task's stack
  return ctx.result;
}

}  // namespace arclet::loader
