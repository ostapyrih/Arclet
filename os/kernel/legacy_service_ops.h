#pragma once
#include <arclet/system_api.h>

namespace arclet {
// Keep the published numeric slots. Old clients get the existing "not available"
// result at admission; no mailbox/HTTP request or substitute storage is opened.
constexpr bool retiredDataOp(unsigned action) {
  return action>=ARC_DATA_READ && action<=ARC_DATA_LIST;
}
}  // namespace arclet
