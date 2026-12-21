#pragma once
#include "kernel/store/catalog.h"
#include "kernel/volumes.h"

namespace arclet::store {

inline std::string packageCapacity(const Entry &entry, hal::Fs &volume) {
  if (!entry.size) return "missing package size";
  if (entry.size > kMaxSeekablePackageBytes) return "package exceeds file offset range";
  return volumes::capacity(volume, entry.size);
}

inline std::string available(hal::Fs &fs) {
  if (!fs.mounted()) return "offline";
  const auto usage = fs.usage();
  if (!usage.total || usage.used > usage.total) return "unknown";
  return std::to_string(usage.total - usage.used) + " B free";
}

// Only a fresh, automatic install may fall back across volumes. An update stays
// beside its current copy so that the final rename is atomic on the same volume.
inline std::string selectPackage(const Entry &entry, const std::string &path,
                                 volumes::Destination where, hal::Fs *&out,
                                 bool sdWriteFailed = false) {
  out = nullptr;
  if (!entry.size) return "missing package size";
  if (entry.size > kMaxSeekablePackageBytes) return "package exceeds file offset range";
  if (where != volumes::Destination::DeviceDefault) {
    if (const auto why = volumes::selectInstall(entry.system || entry.driver ? volumes::Apps : volumes::Games,
                                                 path, where, out)) return why;
    return packageCapacity(entry, *out);
  }
  auto &sd = volumes::disk(true), &flash = volumes::disk(false);
  const bool onSd = sd.exists(path.c_str()), onFlash = flash.exists(path.c_str());
  if (onSd && onFlash) return "installed on other storage";
  if (!onFlash && !sdWriteFailed && sd.mounted() && packageCapacity(entry, sd).empty()) out = &sd;
  else if (!onSd && flash.mounted() && packageCapacity(entry, flash).empty()) out = &flash;
  if (out) return {};
  return "Need " + std::to_string(uint64_t(entry.size) + volumes::kWriteReserve) + " B; SD: " +
         (sdWriteFailed ? "not writable" : available(sd)) + "; Flash: " + available(flash) +
         (onSd ? "; update on SD" : onFlash ? "; update on Flash" : "");
}

}  // namespace arclet::store
