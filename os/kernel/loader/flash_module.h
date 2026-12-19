#pragma once
#include "kernel/loader/loader.h"

namespace arclet::loader {
// The caller holds the spare-slot lease and keeps [0, occupied) for the MIDlet.
// The caller owns module.data on success; mappings belong to the lease.
Error loadJavaRuntime(FILE *file, uint32_t size, const Console &modes, uint32_t occupied, Module &module);
// Installed native games may lease the inactive OTA slot. On success the lease
// belongs to the module until unload(); the fallback borrows file for resource reads.
Error loadNativeFile(FILE *file, uint32_t size, const Console &modes, Module &module,
                     InstallSource source = InstallSource::Normal, const uint8_t *localKey = nullptr);
}
