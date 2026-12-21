#pragma once
#include "hal/storage.h"
#include "storage_types.h"
#include "kernel/game_policy.h"

namespace arclet::volumes {


inline hal::Fs &disk(bool sd) { return sd ? hal::fsCard() : hal::fsStorage(); }
bool prefersCard(Type type);
bool setDefault(Type type, bool sd);
// Existing files stay on their original volume on update or rewrite.
hal::Fs &target(Type type, const std::string &path);
// Never move an installed file or silently fall back when a card disappears.
inline const char *selectInstall(Type type, const std::string &path, Destination where, hal::Fs *&out) {
  out = nullptr;
  if (where == Destination::Invalid) return "invalid destination";
  if (where == Destination::DeviceDefault && type==Games && gamePolicy()==GamePolicy::Ask) {
    const bool internal=disk(false).exists(path.c_str()),sd=disk(true).exists(path.c_str());
    if(internal && sd) return "installed on other storage";
    if(!internal && !sd) return "choose storage";
    out=&disk(sd);
  }
  else if (where == Destination::DeviceDefault) out = &target(type, path);
  else {
    const bool sd = where == Destination::SD;
    auto &dst = disk(sd);
    if (!dst.mounted()) return sd ? "SD unavailable" : "internal unavailable";
    if (disk(!sd).exists(path.c_str())) return "installed on other storage";
    out = &dst;
  }
  return out->mounted() ? nullptr : "storage unavailable";
}
constexpr uint32_t kWriteReserve = 8192;
inline std::string capacity(hal::Fs &fs, uint32_t bytes, uint32_t reserve = kWriteReserve) {
  const auto usage = fs.usage();
  if (!usage.total || usage.used > usage.total) return "capacity unknown";
  uint64_t free = usage.total - usage.used, need = uint64_t(bytes) + reserve;
  return free >= need ? "" : "need:" + std::to_string(need - free);
}
bool copy(hal::Fs &src, const std::string &from, hal::Fs &dst, const std::string &to, uint32_t size);
bool move(bool fromCard, const std::string &path, uint32_t size);
bool remove(bool fromCard, const std::string &path);
}  // namespace arclet::volumes
