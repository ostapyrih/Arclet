// Input Manager (spec 6.2): every input device becomes the same virtual buttons.
// Board devices (GPIO buttons, an I2C expander, later a gamepad) are sampled at
// 1 kHz; raw contacts are debounced here. Other sources (the serial console)
// report with setSource(). Games and the launcher only see the merged buttons.
#pragma once
#include <stdint.h>

#include "boards/board.h"

namespace arclet::input {

void begin();  // after boardInit()

// Call once per frame. Takes a consistent snapshot for held/pressed/released.
void update();
uint32_t held();      // buttons down now (combo buttons are masked while HOME fires)
uint32_t pressed();   // went down since the previous update()
uint32_t released();  // went up since the previous update()

// HOME (button or system combo), caught in the 1 kHz sampler itself, so it works
// even when nobody calls update() -- e.g. a game stuck in its own loop.
bool homeRequested();
void clearHome();

enum class Source : uint8_t { Gamepad, Console, Count };  // Console = the serial dev console
void setSource(Source s, uint32_t buttons, bool connected = true);
bool sourceConnected(Source s);
void inject(uint32_t buttons, uint32_t ms);  // dev aid: act as if held for ms

// What can be pressed right now: board devices plus connected sources.
uint32_t available();
bool anyInput();  // false on a "buttons: none" board without a gamepad (spec 6.3)

// System UI navigation (launcher, dialogs). With a d-pad it is the d-pad and A/B;
// on a one-button board (spec 3.5): tap = DOWN (next), hold 0.5 s = A (select),
// hold 1.5 s = B (back). Returns this frame's events as BTN_UP/DOWN/LEFT/RIGHT/A/B.
uint32_t navigation();
bool oneButton();
float holdProgress();  // one-button mode: 0..1 towards "back", for an on-screen hint

inline bool isHeld(uint32_t b) { return held() & b; }

}  // namespace arclet::input
