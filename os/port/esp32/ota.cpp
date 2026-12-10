// System update slots on ESP-IDF: esp_ota_* with the bootloader's app rollback.
#include <esp_ota_ops.h>
#include <esp_partition.h>

#include "hal/hal.h"
#include "hal/ota.h"

// The Arduino core confirms a new image by itself at start-up unless this says
// "later"; the kernel confirms after its own self-check (kernel/update/service.cpp).
extern "C" bool verifyRollbackLater() { return true; }

namespace arclet::hal::ota {

namespace {
esp_ota_handle_t g_handle = 0;
const esp_partition_t *g_target = nullptr;
}  // namespace

uint32_t slotSize() {
  const esp_partition_t *p = esp_ota_get_next_update_partition(nullptr);
  return p ? p->size : 0;
}

bool begin(uint32_t size) {
  g_target = esp_ota_get_next_update_partition(nullptr);
  if (!g_target || size > g_target->size) return false;
  const esp_err_t e = esp_ota_begin(g_target, size, &g_handle);
  if (e != ESP_OK) hal::log("[ota] begin: %s\n", esp_err_to_name(e));
  return e == ESP_OK;
}

bool write(const uint8_t *data, size_t len) { return g_handle && esp_ota_write(g_handle, data, len) == ESP_OK; }

bool end() {
  if (!g_handle) return false;
  const esp_err_t e = esp_ota_end(g_handle);
  g_handle = 0;
  if (e != ESP_OK) hal::log("[ota] end: %s\n", esp_err_to_name(e));
  return e == ESP_OK;
}

void abort() {
  if (g_handle) esp_ota_abort(g_handle);
  g_handle = 0;
}

bool activate() { return g_target && esp_ota_set_boot_partition(g_target) == ESP_OK; }

const char *runningSlot() {
  const esp_partition_t *p = esp_ota_get_running_partition();
  return p ? p->label : "?";
}

bool pending() {
  esp_ota_img_states_t st;
  return esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
}

void confirm() { esp_ota_mark_app_valid_cancel_rollback(); }

void rollback() { esp_ota_mark_app_invalid_rollback_and_reboot(); }

bool rolledBack() { return esp_ota_get_last_invalid_partition() != nullptr; }

}  // namespace arclet::hal::ota
