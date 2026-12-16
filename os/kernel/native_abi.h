#pragma once
#include <arclet/system_api.h>

namespace arclet::native_abi {
// 0.1 is the first frozen native table. Do not silently include older
// experimental layouts. A major change needs a separate compatibility policy.
inline constexpr uint16_t kFrozenMajor = 0;
inline constexpr uint16_t kFirstFrozenMinor = 1;
static_assert(ARCLET_ABI_MAJOR == kFrozenMajor, "A new major needs its own compatibility policy");
static_assert(ARCLET_ABI_MINOR >= kFirstFrozenMinor);

constexpr bool accepts(uint16_t major, uint16_t required_minor,
                       uint16_t available_major = ARCLET_ABI_MAJOR,
                       uint16_t available_minor = ARCLET_ABI_MINOR) {
  return major == available_major && available_major == kFrozenMajor &&
         required_minor >= kFirstFrozenMinor && required_minor <= available_minor;
}
}  // namespace arclet::native_abi
