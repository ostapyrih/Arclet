// Bluetooth gamepads (spec 6.3, Phase 6): when the radio is on, pairing, and what a
// connected gamepad presses. The port connects (hal/bt.h); hid.cpp reads the reports;
// the buttons join the board's through input::setSource(Gamepad).
#pragma once
#include <stdint.h>

#include <string>

namespace arclet::gamepad {

// At boot. The radio is turned on when a gamepad was paired before (it reconnects by
// itself), and on a board without buttons, which pairs the first gamepad it finds.
void begin();

struct Status {
  bool supported = false;  // this console has Bluetooth LE
  bool on = false;         // the radio is on
  bool pairing = false;    // looking for a new gamepad
  bool connecting = false;
  bool connected = false;
  bool paired = false;     // a gamepad is remembered
  std::string name;        // the connected one
  const char *layout = "";
};
Status status();

void pair();         // looks for a gamepad in pairing mode for a minute
void cancelPairing();
void forget();       // drops every remembered gamepad; the radio goes off on a board with buttons

int16_t axis(int i);  // 0 lx, 1 ly, 2 rx, 3 ry of the connected gamepad; 0 without one
uint8_t axes();       // 4 while a gamepad is connected
void debugLog();      // serial: reports received and the last one

}  // namespace arclet::gamepad
