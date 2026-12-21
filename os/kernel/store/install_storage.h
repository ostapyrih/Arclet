#pragma once
#include "kernel/store/catalog.h"
#include "kernel/volumes.h"

namespace arclet::store {

// The caller selects the existing or explicitly requested volume first;
// a large update never moves Flash data or falls back to another volume.
inline std::string packageCapacity(const Entry &entry, hal::Fs &volume) {
  if (!entry.size) return "missing package size";
  if (entry.size > kSmallPackageMax) {
    if (entry.system || entry.driver) return "package size unsupported";
    if (entry.size > kMaxSeekablePackageBytes) return "package exceeds file offset range";
    if (&volume != &volumes::disk(true)) return "requires SD";
  }
  return volumes::capacity(volume, entry.size);
}

}  // namespace arclet::store
