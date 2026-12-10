#include "loader/crash.h"

#include <esp_attr.h>
#include <esp_system.h>
#include <string.h>

namespace arclet::crash {

namespace {
constexpr uint32_t kMagic = 0xA7C1E7C3;
struct Record {
  uint32_t magic;
  char id[28];
};
RTC_NOINIT_ATTR Record g_rec;
char g_crashed[28];
}  // namespace

void gameStarting(const char *id) {
  strncpy(g_rec.id, id, sizeof g_rec.id - 1);
  g_rec.id[sizeof g_rec.id - 1] = 0;
  g_rec.magic = kMagic;
}

void gameStopped() { g_rec.magic = 0; }

const char *crashedGame() {
  const esp_reset_reason_t r = esp_reset_reason();
  const bool crash = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
  const bool had_game = g_rec.magic == kMagic;
  g_rec.magic = 0;
  if (!crash || !had_game) return nullptr;
  memcpy(g_crashed, g_rec.id, sizeof g_crashed);
  g_crashed[sizeof g_crashed - 1] = 0;
  return g_crashed;
}

}  // namespace arclet::crash
