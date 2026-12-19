// Device capabilities: what this console has right now (ArcCaps for the running game)
// and its admission profile (loader::Console, the rule in loader/fit.h).
#pragma once
#include <arclet/arc_format.h>
#include <arclet/system_api.h>

#include "kernel/loader/fit.h"

namespace arclet::caps {

const ArcCaps &current();   // refreshed on every call (gamepads come and go)
uint32_t hardware();        // ARC_HW_* present now: the board's plus what is connected
bool color();               // the panel is a colour one
loader::Console console();  // what fit() admits a package against

}  // namespace arclet::caps
