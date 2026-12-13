// Runs a loaded module in its own task on the game core.
#pragma once
#include "kernel/loader/loader.h"

namespace arclet::runner {

bool connectMatch(const char *ticket, const std::string &host);
void closeMatch();
void bindEngine();  // the engine's platform hooks (also used by the launcher)

// Blocks the caller until the game returns or is stopped after HOME.
// Returns the game's exit code (-1 if it was stopped).
int run(const loader::Module &m, uint32_t stack_bytes = 8192, int no_task_memory = -1);

}  // namespace arclet::runner
