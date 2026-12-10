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

bool pending();     // this run is a fresh update that has not confirmed itself yet
void confirm();     // self-check passed: keep this version
void rollback();    // self-check failed: back to the previous version (reboots)
bool rolledBack();  // an update was rolled back since this slot was installed

}  // namespace arclet::hal::ota
