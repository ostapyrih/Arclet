#pragma once
#include "kernel/loader/loader.h"

namespace arclet::loader {
// The caller holds the spare-slot lease and keeps [0, occupied) for the MIDlet.
// The caller owns module.data on success; mappings belong to the lease.
Error loadJavaRuntime(FILE *file, uint32_t size, uint32_t modes, uint32_t occupied, Module &module);
}
