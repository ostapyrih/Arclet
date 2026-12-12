// HID gamepads (spec 6.3, Phase 6): the report descriptor parser and the button maps.
// Portable and host-tested (os/tests/run_hid.py): the port only hands over the
// descriptor ("report map") and the input reports it receives over Bluetooth LE.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <vector>

namespace arclet::hid {

// One input value in a report: where it is and what it means.
struct Field {
  uint8_t report_id = 0;  // 0 = the device sends no report ids
  uint16_t page = 0;      // usage page
  uint16_t usage = 0;     // a variable's usage; an array's first usage
  uint16_t usage_max = 0; // arrays: the last usage
  uint16_t bit = 0;       // offset in the report, after the id byte
  uint16_t report_bytes = 0;  // includes padding and fields the mapper ignores
  uint8_t size = 0;       // bits, 1..32
  bool array = false;     // the value is an index into usage..usage_max, not a level
  int32_t lmin = 0, lmax = 0;
};

// The input reports a descriptor declares. False if it cannot be read.
bool parse(const uint8_t *desc, size_t len, std::vector<Field> &out);

// A value from a report (`data` without the report id byte); signed when lmin < 0.
int32_t value(const Field &f, const uint8_t *data, size_t len);

// What a gamepad reports, in Arclet terms.
struct Pad {
  uint32_t buttons = 0;     // BTN_* (board.h), BTN_HOME included
  int16_t axis[4] = {};     // left x, y, right x, y: -32767..32767, y negative = up
  uint8_t trigger[2] = {};  // left, right: 0..255
};

// Turns reports into a Pad. Button numbers differ between makers: the map is picked
// from the vendor and product id (Device Information) and the descriptor.
class Mapper {
 public:
  void setup(const std::vector<Field> &fields, uint16_t vendor, uint16_t product);
  // Applies one input report to `pad` (fields of other reports are left alone).
  // False if no field of this report means anything to us.
  bool decode(uint8_t report_id, const uint8_t *data, size_t len, Pad &pad) const;
  const char *layout() const { return layout_; }

 private:
  enum Role : uint8_t { NONE, BUTTON, HAT, LX, LY, RX, RY, LT, RT, HOME, SELECT };
  struct Use {
    Field f;
    Role role;
    uint32_t button;  // BUTTON: BTN_* bit
  };
  std::vector<Use> uses_;
  const uint32_t *buttons_ = nullptr;  // HID button n (1-based) -> BTN_*
  int button_count_ = 0;
  const char *layout_ = "generic";
};

}  // namespace arclet::hid
