#pragma once

#include "hal/ota.h"

namespace arclet::update {
enum class Boot { Normal, Updated, RolledBack, Failed };

// Resolve the running image once the local checks and task startup finish.
Boot afterBoot(hal::ota::State state, bool healthy, const char *version);
}  // namespace arclet::update
