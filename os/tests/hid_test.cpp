// HID gamepad reports -> Arclet buttons and sticks (os/kernel/hid.cpp).
// Run: python3 os/tests/run_hid.py
#include <stdio.h>

#include <string>

#include "boards/board.h"
#include "kernel/hid.h"

using namespace arclet;

namespace {
int failures = 0;
void check(bool ok, const char *what) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) failures++;
}

// The layout of an Xbox Wireless Controller over Bluetooth LE (firmware 5): sticks
// 16 bit, triggers 10 bit, a hat, 15 buttons, Share as a consumer key.
const uint8_t kXboxMap[] = {
    0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x85, 0x01,  //
    0x09, 0x01, 0xA1, 0x00, 0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x27, 0xFF, 0xFF, 0x00, 0x00, 0x95, 0x02, 0x75, 0x10,
    0x81, 0x02, 0xC0,  //
    0x09, 0x01, 0xA1, 0x00, 0x09, 0x32, 0x09, 0x35, 0x15, 0x00, 0x27, 0xFF, 0xFF, 0x00, 0x00, 0x95, 0x02, 0x75, 0x10,
    0x81, 0x02, 0xC0,  //
    0x05, 0x02, 0x09, 0xC5, 0x15, 0x00, 0x26, 0xFF, 0x03, 0x95, 0x01, 0x75, 0x0A, 0x81, 0x02,  //
    0x15, 0x00, 0x25, 0x00, 0x75, 0x06, 0x95, 0x01, 0x81, 0x03,                                //
    0x05, 0x02, 0x09, 0xC4, 0x15, 0x00, 0x26, 0xFF, 0x03, 0x95, 0x01, 0x75, 0x0A, 0x81, 0x02,  //
    0x15, 0x00, 0x25, 0x00, 0x75, 0x06, 0x95, 0x01, 0x81, 0x03,                                //
    0x05, 0x01, 0x09, 0x39, 0x15, 0x01, 0x25, 0x08, 0x35, 0x00, 0x46, 0x3B, 0x01, 0x66, 0x14, 0x00, 0x75, 0x04, 0x95,
    0x01, 0x81, 0x42,  //
    0x75, 0x04, 0x95, 0x01, 0x15, 0x00, 0x25, 0x00, 0x35, 0x00, 0x45, 0x00, 0x65, 0x00, 0x81, 0x03,  //
    0x05, 0x09, 0x19, 0x01, 0x29, 0x0F, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x0F, 0x81, 0x02,  //
    0x15, 0x00, 0x25, 0x00, 0x75, 0x01, 0x95, 0x01, 0x81, 0x03,                                      //
    0x05, 0x0C, 0x0A, 0xB2, 0x00, 0x15, 0x00, 0x25, 0x01, 0x95, 0x01, 0x75, 0x01, 0x81, 0x02,        //
    0x15, 0x00, 0x25, 0x00, 0x75, 0x07, 0x95, 0x01, 0x81, 0x03,                                      //
    0xC0};

struct XboxReport {  // 16 bytes after the report id
  uint8_t b[16] = {};
  void u16(int at, unsigned v) { b[at] = uint8_t(v), b[at + 1] = uint8_t(v >> 8); }
  XboxReport() { u16(0, 32768), u16(2, 32768), u16(4, 32768), u16(6, 32768); }
  void ten(int byte, unsigned v) { u16(byte, v & 0x3FF); }
  void hat(unsigned v) { b[12] = uint8_t((b[12] & 0xF0) | v); }
  void button(int n) { const int bit = 104 + n - 1; b[bit / 8] |= uint8_t(1 << (bit % 8)); }
};

// A typical generic pad: 8-bit sticks X, Y, Z, Rz, a hat 0..7, 12 buttons.
const uint8_t kGenericMap[] = {
    0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x32, 0x09, 0x35, 0x15, 0x00, 0x26, 0xFF,
    0x00, 0x75, 0x08, 0x95, 0x04, 0x81, 0x02, 0x09, 0x39, 0x15, 0x00, 0x25, 0x07, 0x75, 0x04, 0x95, 0x01, 0x81,
    0x42, 0x75, 0x04, 0x95, 0x01, 0x81, 0x03, 0x05, 0x09, 0x19, 0x01, 0x29, 0x0C, 0x15, 0x00, 0x25, 0x01, 0x75,
    0x01, 0x95, 0x0C, 0x81, 0x02, 0x75, 0x04, 0x95, 0x01, 0x81, 0x03, 0xC0};

}  // namespace

int main() {
  std::vector<hid::Field> f;
  check(hid::parse(kXboxMap, sizeof kXboxMap, f), "xbox: descriptor parses");
  check(f.size() == 4 + 2 + 1 + 15 + 1, "xbox: 23 input fields");
  bool ids = true;
  for (auto &x : f) ids = ids && x.report_id == 1;
  check(ids, "xbox: all in report 1");
  check(f[4].page == 0x02 && f[4].usage == 0xC5 && f[4].bit == 64 && f[4].size == 10, "xbox: brake at bit 64, 10 bits");
  check(f[6].usage == 0x39 && f[6].bit == 96 && f[6].lmin == 1, "xbox: hat at bit 96");
  check(f[7].page == 0x09 && f[7].usage == 1 && f[7].bit == 104, "xbox: button 1 at bit 104");
  check(f[7 + 14].usage == 15 && f[7 + 14].bit == 118, "xbox: button 15 at bit 118");
  check(f[22].page == 0x0C && f[22].usage == 0xB2 && f[22].bit == 120, "xbox: share key at bit 120");

  hid::Mapper m;
  m.setup(f, 0x045E, 0x0B13);
  check(std::string(m.layout()) == "xbox", "xbox: picked by vendor id");
  hid::Pad pad;
  XboxReport r;
  check(m.decode(1, r.b, 16, pad) && pad.buttons == 0, "xbox: at rest nothing is pressed");
  check(pad.axis[0] == 0 && pad.axis[1] == 0 && pad.axis[2] == 0 && pad.axis[3] == 0, "xbox: sticks centred");
  check(!m.decode(2, r.b, 16, pad), "xbox: another report id is ignored");

  r.button(1), r.button(13), r.hat(1), r.u16(0, 65535), r.ten(10, 1023);
  m.decode(1, r.b, 16, pad);
  check(pad.buttons == (BTN_A | BTN_HOME | BTN_UP | BTN_RIGHT | BTN_R2), "xbox: A, Xbox button, hat up, stick right, RT");
  check(pad.axis[0] == 32767 && pad.trigger[1] == 255 && pad.trigger[0] == 0, "xbox: stick and trigger values");

  XboxReport r2;
  r2.button(2), r2.button(4), r2.button(5), r2.button(7), r2.button(8), r2.button(11), r2.button(12), r2.button(14),
      r2.button(15);
  r2.hat(6), r2.u16(2, 0), r2.u16(6, 65535), r2.ten(8, 600);
  m.decode(1, r2.b, 16, pad);
  check(pad.buttons == (BTN_B | BTN_X | BTN_Y | BTN_L1 | BTN_R1 | BTN_SELECT | BTN_START | BTN_L3 | BTN_R3 | BTN_DOWN |
                        BTN_LEFT | BTN_UP | BTN_L2),
        "xbox: B X Y LB RB View Menu LS RS, hat down-left, stick up, LT");
  check(pad.axis[1] == -32767 && pad.axis[3] == 32767, "xbox: y up is negative");

  XboxReport r3;
  r3.u16(0, 32768 + 2000);
  m.decode(1, r3.b, 16, pad);
  check(pad.axis[0] == 0 && pad.buttons == 0, "xbox: a small push is in the dead zone; released");

  check(hid::parse(kGenericMap, sizeof kGenericMap, f), "generic: descriptor parses");
  check(f.size() == 4 + 1 + 12 && f[0].report_id == 0, "generic: 17 fields, no report id");
  m.setup(f, 0x1234, 0x0001);
  uint8_t g[7] = {128, 128, 128, 128, 2, 0, 0};  // hat 2 = right
  g[5] = 1 << 2;                                 // button 3
  m.decode(0, g, sizeof g, pad);
  check(pad.buttons == (BTN_RIGHT | BTN_X), "generic: hat right, button 3 is X");
  g[4] = 8;  // hat out of range = centred
  g[5] = 0, g[6] = 1 << 0;  // button 9
  m.decode(0, g, sizeof g, pad);
  check(pad.buttons == BTN_SELECT, "generic: button 9 is Select, hat 8 is centred");

  // A composite controller's mouse click uses HID Button 1 too; it must not activate a card.
  std::vector<uint8_t> composite(kGenericMap, kGenericMap + sizeof kGenericMap);
  const uint8_t mouse[] = {0x05,1, 0x09,2, 0xa1,1, 0x85,2, 0x05,9, 0x09,1, 0x75,1, 0x95,1, 0x81,2, 0xc0};
  composite.insert(composite.end(), mouse, mouse + sizeof mouse);
  check(hid::parse(composite.data(), composite.size(), f), "composite: descriptor parses");
  m.setup(f, 0, 0);
  const uint8_t click = 1;
  check(!m.decode(2, &click, 1, pad) && pad.buttons == BTN_SELECT, "mouse click does not press A");
  g[4] = 2;
  check(!m.decode(0, g, 5, pad) && pad.buttons == BTN_SELECT, "short notification does not release held buttons");
  g[6] = 0;
  check(m.decode(0, g, sizeof g, pad) && pad.buttons == BTN_RIGHT, "full report moves right without activating");

  const uint8_t broken[] = {0x05, 0x01, 0x75};
  check(!hid::parse(broken, sizeof broken, f), "a cut descriptor is refused");

  printf("%s\n", failures ? "FAILED" : "all ok");
  return failures ? 1 : 0;
}
