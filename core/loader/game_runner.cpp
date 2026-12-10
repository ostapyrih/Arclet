#include "loader/game_runner.h"

#include <Arduino.h>
#include <esp_random.h>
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
volatile bool g_exit_requested = false;
int apiShouldExit() { return g_exit_requested ? 1 : 0; }

uint32_t apiMicros() { return micros(); }
uint32_t apiRandom() { return esp_random(); }

const SystemApi kApi = {
    ARCLET_ABI_MAJOR, ARCLET_ABI_MINOR,
    apiMillis, apiDelay,
    apiInputUpdate, apiHeld, apiPressed,
    apiPresent,
    apiShouldExit,
    apiLog,
    apiMicros, apiRandom,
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
  vTaskSuspend(nullptr);  // the runner deletes this task; never return from a FreeRTOS task
}

}  // namespace

const SystemApi &systemApi() { return kApi; }

int run(const Module &m, uint32_t stack_bytes) {
  constexpr uint32_t kGraceMs = 500;  // time a game gets to return by itself after HOME

  auto *ctx = new RunCtx{&m, -1, xSemaphoreCreateBinary()};
  TaskHandle_t task = nullptr;
  g_exit_requested = false;
  input::clearHome();
  xTaskCreatePinnedToCore(gameTask, "game", stack_bytes, ctx, 3, &task, 1);

  uint32_t exit_since = 0;
  bool killed = false;
  for (;;) {
    if (xSemaphoreTake(ctx->done, pdMS_TO_TICKS(20)) == pdTRUE) break;  // game returned

    // HOME comes from the input sampler, so it works even if the game never polls.
    // Dev aid: 'q' on the serial console acts as HOME.
    const bool serial_q = Serial.available() && Serial.read() == 'q';
    if (!g_exit_requested && (input::homeRequested() || serial_q)) {
      g_exit_requested = true;  // ask nicely first: should_exit() turns true
      exit_since = millis();
    }
    if (g_exit_requested && millis() - exit_since > kGraceMs) {
      // The game ignored should_exit() (e.g. stuck in its own loop): stop it below.
      Serial.println("[loader] game did not exit in time, stopping its task");
      ctx->result = -1;
      killed = true;
      break;
    }
  }
  // Either way the task is still alive (suspended after returning, or stuck): delete it.
  vTaskDelete(task);
  if (killed) display::recoverAfterKill();  // it may have died inside present()
  const int result = ctx->result;
  vSemaphoreDelete(ctx->done);
  delete ctx;
  input::clearHome();
  vTaskDelay(1);  // let the idle task reclaim the game task's stack
  return result;
}

}  // namespace arclet::loader
