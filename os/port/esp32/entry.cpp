// Entry point of the ESP32 port (ESP-IDF app_main): NVS, the serial console, the boot on the
// system core, then the kernel's main loop (launcher and game start) on the game core.
#include "hal/hal.h"
#include <esp_err.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>

#include "kernel/devmode.h"
#include "kernel/kernel.h"

namespace {
// The launcher verifies signed modules and restores Java ME packages on this
// stack in both release firmware and Studio.
constexpr uint32_t kLoopStack = 12 * 1024;

void loopTask(void *) {
  for (;;) arclet::kernel::loop();
}

#if CONFIG_FREERTOS_UNICORE
void bootTask(void *) {
  arclet::kernel::setup();
  loopTask(nullptr);
}
#else
StackType_t *g_stack = nullptr;
StaticTask_t g_task;
TaskHandle_t g_boot = nullptr;

// Drivers must start on the system core, because their interrupts stay where they were
// installed. A task cannot change its core, so the loop takes over the boot task's stack.
void startLoop(void *) {
  vTaskDelete(g_boot);
  g_boot = nullptr;
  xTaskCreateStaticPinnedToCore(loopTask, "loop", kLoopStack, nullptr, arclet::hal::kPrioLauncher, g_stack,
                                &g_task, arclet::hal::kCoreGame);
}

void bootTask(void *) {
  arclet::kernel::setup();
  esp_timer_create_args_t args = {};
  args.callback = startLoop;
  args.name = "loop";
  esp_timer_handle_t timer = nullptr;
  ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
  ESP_ERROR_CHECK(esp_timer_start_once(timer, 1000));
  for (;;) vTaskSuspend(nullptr);
}
#endif
}  // namespace

extern "C" void app_main() {
  esp_err_t e = nvs_flash_init();
  if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {  // NVS cannot be read at all
    nvs_flash_erase();
    nvs_flash_init();
  }
  arclet::hal::consoleBoot(arclet::devmode::on());
#if CONFIG_FREERTOS_UNICORE
  xTaskCreate(bootTask, "loop", kLoopStack, nullptr, arclet::hal::kPrioLauncher, nullptr);
#else
  g_stack = static_cast<StackType_t *>(heap_caps_malloc(kLoopStack, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  if (!g_stack) abort();
  g_boot = xTaskCreateStaticPinnedToCore(bootTask, "loop", kLoopStack, nullptr, arclet::hal::kPrioLauncher, g_stack,
                                         &g_task, arclet::hal::kCoreSystem);
#endif
}
