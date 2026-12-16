// System update slots on ESP-IDF: esp_ota_* with the bootloader's app rollback.
#include <esp_ota_ops.h>
#include <esp_partition.h>

#include <atomic>
#include <cstring>

#include "hal/hal.h"
#include "hal/ota.h"

// A new image stays "pending verify" until the kernel's self-check confirms it
// (kernel/update/boot.cpp); a reset before that rolls back.

namespace arclet::hal::ota {

namespace {
esp_ota_handle_t g_handle = 0;
const esp_partition_t *g_target = nullptr;
std::atomic<bool> g_slot_busy{false};
const esp_partition_t *g_cache = nullptr;  // only accessed by the cache lease holder
}  // namespace

uint32_t slotSize() {
  const esp_partition_t *p = esp_ota_get_next_update_partition(nullptr);
  return p ? p->size : 0;
}

bool begin(uint32_t size) {
  if (g_slot_busy.exchange(true)) return false;
  g_target = esp_ota_get_next_update_partition(nullptr);
  if (g_target && size <= g_target->size) {
    const esp_err_t e = esp_ota_begin(g_target, size, &g_handle);
    if (e == ESP_OK) return true;
    hal::log("[ota] begin: %s\n", esp_err_to_name(e));
  }
  g_target = nullptr;
  g_slot_busy = false;
  return false;
}

bool write(const uint8_t *data, size_t len) { return g_handle && esp_ota_write(g_handle, data, len) == ESP_OK; }

bool end() {
  if (!g_handle) return false;
  const esp_err_t e = esp_ota_end(g_handle);
  g_handle = 0;
  if (e != ESP_OK) {
    hal::log("[ota] end: %s\n", esp_err_to_name(e));
    abort();
  }
  return e == ESP_OK;
}

void abort() {
  if (!g_target) return;
  if (g_handle) esp_ota_abort(g_handle);
  g_handle = 0;
  g_target = nullptr;
  g_slot_busy = false;
}

bool activate() {
  if (!g_target) return false;
  if (esp_ota_set_boot_partition(g_target) == ESP_OK) return true;  // held until reboot
  abort();
  return false;
}

const char *runningSlot() {
  const esp_partition_t *p = esp_ota_get_running_partition();
  return p ? p->label : "?";
}

State state() {
  const auto *running = esp_ota_get_running_partition();
  if (!running) return State::Unknown;
  if (running->subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY) return State::Stable;
  esp_ota_img_states_t st;
  const esp_err_t err = esp_ota_get_state_partition(running, &st);
  // A USB factory install may boot an OTA slot without any otadata yet.
  if (err == ESP_ERR_NOT_FOUND) return State::Stable;
  if (err != ESP_OK) {
    hal::log("[ota] read state: %s\n", esp_err_to_name(err));
    return State::Unknown;
  }
  if (st == ESP_OTA_IMG_PENDING_VERIFY) return State::Pending;
  return st == ESP_OTA_IMG_VALID || st == ESP_OTA_IMG_UNDEFINED ? State::Stable : State::Unknown;
}

int confirm() { return esp_ota_mark_app_valid_cancel_rollback(); }

int rollback() { return esp_ota_mark_app_invalid_rollback_and_reboot(); }

bool rolledBack() { return esp_ota_get_last_invalid_partition() != nullptr; }

namespace {
esp_partition_mmap_handle_t g_map = 0;
bool g_mapped = false;
esp_partition_mmap_handle_t runtime_maps[2];
bool runtime_mapped[2] = {};
void unmapRuntime() {
  for (int i = 0; i < 2; ++i) {
    if (runtime_mapped[i]) esp_partition_munmap(runtime_maps[i]);
    runtime_mapped[i] = false;
  }
}
const esp_partition_t *spare() { return state() == State::Stable ? esp_ota_get_next_update_partition(nullptr) : nullptr; }
}  // namespace

bool spareAcquire() {
  if (g_slot_busy.exchange(true)) return false;
  const esp_partition_t *running = esp_ota_get_running_partition();
  if (running && esp_ota_get_boot_partition() == running) g_cache = spare();
  if (g_cache) return true;
  g_slot_busy = false;
  return false;
}

void spareRelease() {
  unmapRuntime();
  spareUnmap();
  g_cache = nullptr;
  g_slot_busy = false;
}

bool spareErase(uint32_t size) {
  if (!g_cache || !size || size > g_cache->size) return false;
  const uint32_t erase = g_cache->erase_size;
  const uint32_t rounded = ((size - 1) / erase + 1) * erase;
  return rounded <= g_cache->size && esp_partition_erase_range(g_cache, 0, rounded) == ESP_OK;
}

bool spareWrite(uint32_t offset, const void *buf, size_t len) {
  return g_cache && offset <= g_cache->size && len <= g_cache->size - offset &&
         esp_partition_write(g_cache, offset, buf, len) == ESP_OK;
}

const void *spareMapRuntime(uint32_t offset, size_t len, bool instructions) {
  const int i = instructions ? 1 : 0;
  if (!g_cache || runtime_mapped[i] || offset > g_cache->size || len > g_cache->size - offset) return nullptr;
  const void *ptr = nullptr;
  runtime_mapped[i] = esp_partition_mmap(g_cache, offset, len,
      instructions ? ESP_PARTITION_MMAP_INST : ESP_PARTITION_MMAP_DATA, &ptr, &runtime_maps[i]) == ESP_OK;
  return runtime_mapped[i] ? ptr : nullptr;
}

#if defined(ARCLET_STUDIO_QEMU) && defined(CONFIG_IDF_TARGET_ESP32S3)
void spareUnmapRuntime() { unmapRuntime(); }
#endif

bool spareReplaceSector(uint32_t offset, const void *sector) {
  constexpr uint32_t size = 4096;
  if (!g_cache || g_cache->erase_size != size || offset % size || offset > g_cache->size ||
      size > g_cache->size - offset) return false;
  uint8_t previous[256];
  for (size_t i = 0; i < size; i += sizeof previous) {
    if (esp_partition_read(g_cache, offset + i, previous, sizeof previous) != ESP_OK) return false;
    if (memcmp(previous, static_cast<const uint8_t *>(sector) + i, sizeof previous) != 0)
      return esp_partition_erase_range(g_cache, offset, size) == ESP_OK && spareWrite(offset, sector, size);
  }
  return true;
}

bool spareRead(uint32_t offset, void *buf, size_t len) {
  const esp_partition_t *p = spare();
  return p && offset + len <= p->size && esp_partition_read(p, offset, buf, len) == ESP_OK;
}

const uint8_t *spareMap(uint32_t offset, size_t len) {
  spareUnmap();
  const esp_partition_t *p = g_cache;
  if (!p || offset > p->size || len > p->size - offset) return nullptr;
  const void *ptr = nullptr;
  const esp_err_t e = esp_partition_mmap(p, offset, len, ESP_PARTITION_MMAP_DATA, &ptr, &g_map);
  if (e != ESP_OK) {
    hal::log("[ota] map %u bytes of %s: %s\n", unsigned(len), p->label, esp_err_to_name(e));
    return nullptr;
  }
  g_mapped = true;
  return static_cast<const uint8_t *>(ptr);
}

void spareUnmap() {
  if (g_mapped) esp_partition_munmap(g_map);
  g_mapped = false;
}

}  // namespace arclet::hal::ota
