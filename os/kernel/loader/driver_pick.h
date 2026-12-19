#pragma once
// Which driver a console uses (PLAN 2.7): one rule for the kernel (what it loads next to
// a game), the Store (what it installs with one) and the catalog publisher. The caller has
// already kept the packages that fit the chip, the ABI and the OS (fit.h, systemMisfit).
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <arclet/arc_format.h>

namespace arclet::loader {

struct DriverFacts {
  uint8_t provides = 0;      // ARC_DRIVER_*; 0 = not a driver
  uint8_t version = 0;       // the interface version it implements
  uint16_t priority = 0;     // the highest that fits wins
  uint32_t hardware = 0;     // ARC_HW_* it needs, all of it
  uint32_t game_version = 0; // the package version: newer wins a tie
};

// The driver block of a driver's manifest: it follows ArcSystemManifest, whose own size
// says where. `extra` is what follows ArcManifest. False if missing or malformed.
inline bool driverFacts(const uint8_t *extra, size_t size, uint32_t game_version, DriverFacts &out) {
  out = DriverFacts{};
  if (size < 8) return false;
  uint16_t system_size;
  memcpy(&system_size, extra + 4, 2);
  if (system_size < 8 || system_size > size || size - system_size < sizeof(ArcDriverManifest)) return false;
  ArcDriverManifest d;
  memcpy(&d, extra + system_size, sizeof d);
  if (d.magic != ARC_DRIVER_MANIFEST_MAGIC || d.size < sizeof d || d.size > size - system_size || !d.provides)
    return false;
  out.provides = d.provides;
  out.version = d.version;
  out.priority = d.priority;
  out.hardware = d.hardware;
  out.game_version = game_version;
  return true;
}

inline bool driverFits(const DriverFacts &d, uint8_t provides, uint8_t version, uint32_t hardware) {
  return d.provides == provides && d.version == version && (d.hardware & ~hardware) == 0;
}

inline bool driverBetter(const DriverFacts &a, const DriverFacts &b) {
  return a.priority != b.priority ? a.priority > b.priority : a.game_version > b.game_version;
}

// The index of the driver to use among `n`, or -1. facts(i) -> const DriverFacts *
// (nullptr = skip: not a driver, or it does not fit the chip, the ABI or the OS).
template <class Facts>
int pickDriver(size_t n, uint8_t provides, uint8_t version, uint32_t hardware, Facts facts) {
  int best = -1;
  const DriverFacts *top = nullptr;
  for (size_t i = 0; i < n; ++i) {
    const DriverFacts *d = facts(i);
    if (!d || !driverFits(*d, provides, version, hardware)) continue;
    if (!top || driverBetter(*d, *top)) top = d, best = int(i);
  }
  return best;
}

}  // namespace arclet::loader
