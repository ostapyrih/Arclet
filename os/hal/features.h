// What this firmware is built with. Flash is scarce: a board without the part does not
// carry its code. The simulator and the host tests have everything.
#pragma once

#if !defined(ESP_PLATFORM) || defined(ARCLET_BOARD_KODECK_V05)
#define ARCLET_TOUCH 1
#else
#define ARCLET_TOUCH 0
#endif
