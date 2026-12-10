#include "loader/game_runner.h"

#include <Arduino.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "display/display.h"
#include "engine/api.h"
#include "loader/crash.h"
#include "input/input.h"
#include "storage/saves.h"

namespace arclet::loader {

namespace {

// ---- Platform hooks for the portable engine (core/engine/api.cpp builds SystemApi).
uint32_t pMillis() { return millis(); }
uint32_t pMicros() { return micros(); }
void pDelay(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) ? pdMS_TO_TICKS(ms) : 1); }
uint32_t pRandom() { return esp_random(); }
void pLog(const char *msg) { Serial.printf("[game] %s\n", msg); }
uint16_t pButtons() {
  input::update();
  return input::held() & 0x3F;  // HOME is not a game button
}
uint32_t pSources() { return ARC_INPUT_BUTTONS; }  // gamepads: Phase 6
int16_t pStick(uint32_t) { return 0; }
void pPresentMono(const uint8_t *f) { display::presentMono(f); }
void pPresentFrame(const engine::FrameRef &f) { display::presentFrame(f); }
int pLanguage() { return ARC_LANG_EN; }  // default English; the setting comes with the launcher (Phase 3)
int pBattery() { return -1; }

bool g_bound = false;
void bindPlatform() {
  if (g_bound) return;
  engine::Platform p = {};
  p.version = "Arclet OS 0.2-dev";
  p.display_class = display::displayClass();
  p.millis = pMillis; p.micros = pMicros; p.delay_ms = pDelay; p.random32 = pRandom; p.log = pLog;
  p.buttons = pButtons; p.input_sources = pSources; p.stick = pStick;
  p.present_mono = pPresentMono; p.present_frame = pPresentFrame;
  p.save_get = saves::get; p.save_set = saves::set; p.save_erase = saves::erase;
  p.language = pLanguage; p.battery = pBattery; p.rumble = nullptr;
  engine::bind(p);
  g_bound = true;
}

constexpr UBaseType_t kGamePriority = 3;

struct RunCtx {
  const Module *m;
  int result;
  SemaphoreHandle_t done;
};

void gameTask(void *arg) {
  auto *ctx = static_cast<RunCtx *>(arg);
  ctx->result = ctx->m->entry(&engine::api());
  xSemaphoreGive(ctx->done);
  vTaskSuspend(nullptr);  // the runner deletes this task; never return from a FreeRTOS task
}

}  // namespace

const SystemApi &systemApi() {
  bindPlatform();
  return engine::api();
}

int run(const Module &m, uint32_t stack_bytes) {
  constexpr uint32_t kGraceMs = 500;  // time a game gets to return by itself after HOME

  auto *ctx = new RunCtx{&m, -1, xSemaphoreCreateBinary()};
  TaskHandle_t task = nullptr;
  bindPlatform();
  engine::beginGame();
  input::clearHome();
  saves::open(m.name);
  crash::gameStarting(m.name);
  // The runner (system) must outrank the game on the shared core, or a game that
  // never blocks starves it and HOME stops working. It sleeps 20 ms at a time.
  const UBaseType_t old_prio = uxTaskPriorityGet(nullptr);
  vTaskPrioritySet(nullptr, kGamePriority + 1);
  xTaskCreatePinnedToCore(gameTask, "game", stack_bytes, ctx, kGamePriority, &task, 1);

  uint32_t exit_since = 0;
  bool killed = false;
  for (;;) {
    if (xSemaphoreTake(ctx->done, pdMS_TO_TICKS(20)) == pdTRUE) break;  // game returned
    saves::poll();  // deferred save writes happen here, never in the game task

    // HOME comes from the input sampler, so it works even if the game never polls.
    // Dev aid: 'q' on the serial console acts as HOME.
    // Dev aid: U D L R A B on the serial console press that button for 150 ms.
    bool serial_q = false;
    while (Serial.available()) {
      const int c = Serial.read();
      if (c == 'q') serial_q = true;
      const char *keys = "UDLRAB";
      for (int i = 0; keys[i]; i++)
        if (c == keys[i]) input::inject(1u << i, 150);
    }
    if (!engine::exitRequested() && (input::homeRequested() || serial_q)) {
      engine::requestExit();  // ask nicely first: should_exit() turns true, EXIT event
      exit_since = millis();
    }
    if (engine::exitRequested() && !exit_since) exit_since = millis();  // exit_to_launcher()
    if (exit_since && millis() - exit_since > kGraceMs) {
      // The game ignored should_exit() (e.g. stuck in its own loop): stop it below.
      // Where was it? A few samples of the saved frame of the preempted task
      // (Xtensa port: [1]=pc, [3]=a0 = return address of the current function).
      Serial.print("[loader] game did not exit in time, stopping it; pc/caller (text offsets):");
      const uint32_t text = reinterpret_cast<uint32_t>(m.text);
      for (int i = 0; i < 6; i++) {
        vTaskSuspend(task);
        const uint32_t *f = *reinterpret_cast<uint32_t **>(task);
        const uint32_t caller = (f[3] & 0x3fffffff) | 0x40000000;
        Serial.printf(" %x/%x", unsigned(f[1] - text), unsigned(caller - text));
        if (i < 5) { vTaskResume(task); vTaskDelay(pdMS_TO_TICKS(7)); }
      }
      Serial.println();
      ctx->result = -1;
      killed = true;
      break;
    }
  }
  // Either way the task is still alive (suspended after returning, or stuck): delete it.
  vTaskDelete(task);
  if (killed) display::recoverAfterKill();  // it may have died inside present()
  engine::endGame();  // stops sound (sequences may point into the game) and frees the canvas
  crash::gameStopped();
  saves::close();  // a stopped game keeps everything it stored before HOME
  const int result = ctx->result;
  vSemaphoreDelete(ctx->done);
  delete ctx;
  input::clearHome();
  vTaskPrioritySet(nullptr, old_prio);
  vTaskDelay(1);  // let the idle task reclaim the game task's stack
  return result;
}

}  // namespace arclet::loader
