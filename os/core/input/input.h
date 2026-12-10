// Input Manager: every input source becomes the same virtual buttons (spec 6.2).
// Physical GPIO buttons are sampled and debounced here at 1 kHz; other sources
// (a Bluetooth gamepad, the serial console) report their state with setSource().
// Games and the launcher only ever see the merged virtual buttons.
#pragma once
#include <stdint.h>
#include "hal/profile.h"

namespace arclet::input {

void begin(const HardwareProfile &hw);

enum class Source : uint8_t { Gamepad, Console, Count };  // Console = the serial dev console

// A source reports the buttons it holds now (already debounced by that source).
// connected = false removes it (a gamepad that went away releases its buttons).
void setSource(Source s, uint16_t buttons, bool connected = true);
bool sourceConnected(Source s);

// True when anything can produce input: physical buttons or a connected source.
// A "buttons: none" board without a gamepad has none (spec 6.3: ask for a gamepad).
bool anyInput();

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
