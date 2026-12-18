#pragma once
#include <arclet/system_api.h>

namespace arclet::native_abi {
// Until 1.0 the native table changes freely between minors (slots are added,
// removed and reordered), so a module runs only on the minor it was built for.
// Games and apps are rebuilt with each SDK instead of being kept compatible.
static_assert(ARCLET_ABI_MAJOR == 0, "1.0 needs a compatibility policy");

constexpr bool accepts(uint16_t major, uint16_t required_minor,
                       uint16_t available_major = ARCLET_ABI_MAJOR,
                       uint16_t available_minor = ARCLET_ABI_MINOR) {
  return major == available_major && required_minor == available_minor;
}
}  // namespace arclet::native_abi
