// Runs a loaded module in its own FreeRTOS task on the game core (core 1).
#pragma once
#include "loader/loader.h"

namespace arclet::loader {

const SystemApi &systemApi();

// Blocks the caller until the game returns. Returns the game's exit code.
int run(const Module &m, uint32_t stack_bytes = 8192);

}  // namespace arclet::loader
