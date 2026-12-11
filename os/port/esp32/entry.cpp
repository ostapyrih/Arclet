// Entry point of the ESP32 port (ESP-IDF app_main): NVS, the serial console, then the
// kernel's loop in its own task on core 1 (core 0 is for display, sound and the radio).
#include <driver/uart.h>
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
  // Serial console on UART0: the log goes out, developer commands come in (hal::consoleRead).
  uart_driver_install(UART_NUM_0, 512, 0, 0, nullptr, 0);
#if CONFIG_FREERTOS_UNICORE
  const int core = 0;
#else
  const int core = 1;
#endif
  xTaskCreatePinnedToCore(loopTask, "loop", 8192, nullptr, 1, nullptr, core);
}
