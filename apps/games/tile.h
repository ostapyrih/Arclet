// A game's tile: its icon, or a coloured square with its initials.
#pragma once
#include "system/ui.h"

namespace games {
void tile(const ArcGame &game, int x, int y, int size, bool selected);
}
