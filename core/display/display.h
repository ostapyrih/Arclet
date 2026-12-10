// Display facade: picks the driver from the hardware profile. The rest of the
// system (and the engine) never knows which panel is connected.
#pragma once
#include <stdint.h>

#include "engine/gfx.h"
#include "hal/profile.h"

namespace arclet::display {

bool begin(const HardwareProfile &hw);
uint32_t displayClass();  // ARC_DISPLAY_MONO / ARC_DISPLAY_COLOR

// 1 KB Arduboy-layout frame (games on Arduboy2, the launcher). On colour
// displays it is shown with the two-colour theme, scaled by an integer.
void presentMono(const uint8_t *frame);
// Engine canvas frame. The display task reads it until the next present.
void presentFrame(const engine::FrameRef &f);
void recoverAfterKill();

void setMonoTheme(uint16_t fg, uint16_t bg);  // RGB565, for Arduboy games on colour displays

}  // namespace arclet::display
