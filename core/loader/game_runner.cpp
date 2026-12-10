#include "loader/game_runner.h"

#include <Arduino.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "audio/tone.h"
#include "display/mono_display.h"
#include "input/input.h"
#include "storage/saves.h"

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

// Saves: slots map to records "#0".."#3", the EEPROM image to "#E" (core/storage/saves.h).
bool slotName(uint32_t slot, char out[3]) {
  out[0] = '#';
  out[2] = 0;
  if (slot < ARC_SAVE_SLOTS) out[1] = char('0' + slot);
  else if (slot == ARC_SAVE_EEPROM) out[1] = 'E';
  else return false;
  return true;
}
int32_t apiSaveLoad(uint32_t slot, void *buf, uint32_t size) {
  char n[3];
  return slotName(slot, n) ? saves::get(n, buf, size) : ARC_SAVE_EBADNAME;
}
int32_t apiSaveStore(uint32_t slot, const void *buf, uint32_t size) {
  char n[3];
  return slotName(slot, n) ? saves::set(n, buf, size) : ARC_SAVE_EBADNAME;
}
int32_t apiSaveErase(uint32_t slot) {
  char n[3];
  return slotName(slot, n) ? saves::erase(n) : ARC_SAVE_EBADNAME;
}
int32_t apiKvGet(const char *key, void *buf, uint32_t size) {
  return (key && key[0] != '#') ? saves::get(key, buf, size) : ARC_SAVE_EBADNAME;
}
int32_t apiKvSet(const char *key, const void *buf, uint32_t size) {
  return (key && key[0] != '#') ? saves::set(key, buf, size) : ARC_SAVE_EBADNAME;
}

void apiTone(uint32_t hz, uint32_t ms) { audio::tone(hz, ms); }
void apiToneSequence(const uint16_t *seq) { audio::play(seq); }
void apiToneStop() { audio::stop(); }
int apiTonePlaying() { return audio::playing() ? 1 : 0; }

const SystemApi kApi = {
    ARCLET_ABI_MAJOR, ARCLET_ABI_MINOR,
    apiMillis, apiDelay,
    apiInputUpdate, apiHeld, apiPressed,
    apiPresent,
    apiShouldExit,
    apiLog,
    apiMicros, apiRandom,
    apiSaveLoad, apiSaveStore, apiSaveErase, apiKvGet, apiKvSet,
    apiTone, apiToneSequence, apiToneStop, apiTonePlaying,
};

constexpr UBaseType_t kGamePriority = 3;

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
  saves::open(m.name);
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
    if (!g_exit_requested && (input::homeRequested() || serial_q)) {
      g_exit_requested = true;  // ask nicely first: should_exit() turns true
      exit_since = millis();
    }
    if (g_exit_requested && millis() - exit_since > kGraceMs) {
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
  audio::stop();  // a sequence may point into the game's memory, which goes next
  if (killed) display::recoverAfterKill();  // it may have died inside present()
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
