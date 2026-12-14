// Entry point of the ESP32 port (ESP-IDF app_main): NVS, the serial console, then the
// kernel's loop on the foreground core with the display.
#include "hal/hal.h"
#include <esp_err.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>

#include "kernel/kernel.h"

namespace {
void loopTask(void *) {
  arclet::kernel::setup();
  for (;;) arclet::kernel::loop();
}
}  // namespace

extern "C" void app_main() {
  esp_err_t e = nvs_flash_init();
  if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {  // NVS cannot be read at all
    nvs_flash_erase();
    nvs_flash_init();
  }
  arclet::hal::consoleBoot();
#if CONFIG_FREERTOS_UNICORE
  const int core = 0;
#else
  const int core = arclet::hal::kCoreGame;
#endif
  // The launcher verifies signed modules and restores Java ME packages on this
  // stack in both release firmware and Studio.
  constexpr uint32_t loop_stack = 12 * 1024;
  xTaskCreatePinnedToCore(loopTask, "loop", loop_stack, nullptr, 2, nullptr, core);
}
