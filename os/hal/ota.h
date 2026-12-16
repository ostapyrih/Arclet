// System update slots (spec 8.1, 8.2): system_a / system_b with a rollback-capable
// bootloader. The kernel streams a verified image into the inactive slot, switches,
// and the new version confirms itself only after its self-check.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace arclet::hal::ota {

uint32_t slotSize();                         // bytes available for an image
bool begin(uint32_t size);                   // erase the inactive slot
bool write(const uint8_t *data, size_t len);
bool end();                                  // image complete and valid for this chip
void abort();
bool activate();                             // boot the new image next time
const char *runningSlot();

enum class State { Stable, Pending, Unknown };
State state();      // read once per boot decision; a failed read is not a rollback
int confirm();      // zero on success; otherwise the port's error code
int rollback();     // reboots on success; any return leaves the running image unverified
bool rolledBack();  // an update was rolled back since this slot was installed

// The inactive slot caches mapped native modules and Java ME images.
// Only in State::Stable: a rollback needs that slot. An update overwrites it.
bool spareRead(uint32_t offset, void *buf, size_t len);
const uint8_t *spareMap(uint32_t offset, size_t len);  // read-only, from flash; nullptr = failed
void spareUnmap();
// A cache lease excludes firmware updates until release, including while mapped.
bool spareAcquire();
void spareRelease();
bool spareErase(uint32_t size);
bool spareWrite(uint32_t offset, const void *buf, size_t len);
// Page-aligned XIP mappings live until spareRelease, alongside the game data map.
const void *spareMapRuntime(uint32_t offset, size_t len, bool instructions);
#if defined(ARCLET_STUDIO_QEMU) && defined(CONFIG_IDF_TARGET_ESP32S3)
void spareUnmapRuntime();
#endif
bool spareReplaceSector(uint32_t offset, const void *sector);

}  // namespace arclet::hal::ota
