// Input Manager: samples physical buttons at 1 kHz, debounces, exposes virtual buttons.
#pragma once
#include <stdint.h>
#include "hal/profile.h"

namespace arclet::input {

void begin(const HardwareProfile &hw);

// Call once per frame. Takes a consistent snapshot for held/pressed/released.
void update();

uint16_t held();       // buttons down now (HOME combo buttons are masked while it fires)
uint16_t pressed();    // went down since the previous update()
uint16_t released();   // went up since the previous update()

// HOME (button or system combo), detected in the 1 kHz sampler itself, so it
// works even when nobody calls update() -- e.g. a game stuck in its own loop.
bool homeRequested();

// Dev aid: act as if `buttons` were held for `ms` (serial button presses).
void inject(uint16_t buttons, uint32_t ms);
void clearHome();

inline bool isHeld(Button b) { return held() & b; }
inline bool justPressed(Button b) { return pressed() & b; }

}  // namespace arclet::input
