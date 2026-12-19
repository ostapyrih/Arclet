// Device capabilities (spec 3.5): what this console can do right now, and what a
// game is missing to be playable here.
#pragma once
#include <arclet/arc_format.h>
#include <arclet/system_api.h>

namespace arclet::caps {

const ArcCaps &current();  // refreshed on every call (gamepads come and go)
uint32_t displayModes();   // ARC_MODE_* of this console
uint32_t hardware();       // ARC_HW_* present now: the board's plus what is connected

struct Missing {
  uint32_t buttons = 0;  // ARC_BTN_* the game requires and nobody can press
  uint8_t axes = 0;      // analog axes short
  uint32_t features = 0; // ARC_FEAT_*
  bool display = false;  // the game does not support this display class
  bool any() const { return buttons || axes || features || display; }
};
Missing check(const ArcManifest &m);

}  // namespace arclet::caps
