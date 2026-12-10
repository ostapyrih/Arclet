// Remembers which game was running across a crash reboot (spec 5.3): a record
// in RTC memory survives a panic or watchdog reset, not a power cycle.
#pragma once

namespace arclet::crash {
void gameStarting(const char *id);
void gameStopped();
// At boot: the id of the game that crashed the last run, or nullptr. Clears it.
const char *crashedGame();
}
