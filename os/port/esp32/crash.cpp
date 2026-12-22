// Crash record for the HAL (spec 5.3): RTC memory survives a panic or watchdog
// reset, not a power cycle.
#include <esp_attr.h>
#include <esp_system.h>
#include <string.h>

#include "hal/hal.h"

namespace arclet::hal {

namespace {
constexpr uint32_t kMagic = 0xA7C1E7C3;
struct Record {
  uint32_t magic;
  char id[36];  // a library ID: dev.<package>
};
RTC_NOINIT_ATTR Record g_rec;
char g_crashed[28];
}  // namespace

void crashSet(const char *id) {
  strncpy(g_rec.id, id, sizeof g_rec.id - 1);
  g_rec.id[sizeof g_rec.id - 1] = 0;
  g_rec.magic = kMagic;
}

void crashClear() { g_rec.magic = 0; }

const char *crashTake() {
  const esp_reset_reason_t r = esp_reset_reason();
  const bool crash = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
  const bool had_game = g_rec.magic == kMagic;
  g_rec.magic = 0;
  if (!crash || !had_game) return nullptr;
  memcpy(g_crashed, g_rec.id, sizeof g_crashed);
  g_crashed[sizeof g_crashed - 1] = 0;
  return g_crashed;
}

}  // namespace arclet::hal
