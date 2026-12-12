#include "kernel/hid.h"

#include "boards/board.h"

namespace arclet::hid {

namespace {

constexpr int kMaxReportBits = 512 * 8;

struct Globals {
  uint16_t page = 0;
  int32_t lmin = 0, lmax = 0;
  uint32_t size = 0, count = 0;
  uint8_t id = 0;
};

uint32_t udata(const uint8_t *p, int n) {
  uint32_t v = 0;
  for (int i = 0; i < n; i++) v |= uint32_t(p[i]) << (8 * i);
  return v;
}
int32_t sdata(const uint8_t *p, int n) {
  const uint32_t v = udata(p, n);
  if (n == 1) return int8_t(v);
  if (n == 2) return int16_t(v);
  return int32_t(v);
}

}  // namespace

bool parse(const uint8_t *d, size_t len, std::vector<Field> &out) {
  out.clear();
  Globals g;
  std::vector<Globals> stack;
  enum Collection { Other, PadControls, ConsumerControls };
  std::vector<Collection> collections;
  std::vector<uint32_t> usages;  // page << 16 | usage
  uint32_t umin = 0, umax = 0;
  bool range = false, have_min = false;
  uint32_t pos[256] = {};  // input bits used so far, per report id
  bool any_id = false;

  for (size_t i = 0; i < len;) {
    const uint8_t b = d[i++];
    if (b == 0xFE) {  // long item: skip it
      if (i + 1 >= len) return false;
      i += 2 + d[i];
      continue;
    }
    const int n = (b & 3) == 3 ? 4 : (b & 3);
    if (i + size_t(n) > len) return false;
    const uint8_t *p = d + i;
    i += size_t(n);
    const int type = (b >> 2) & 3, tag = b >> 4;
    const uint32_t u = udata(p, n);

    if (type == 1) {  // global
      switch (tag) {
        case 0: g.page = uint16_t(u); break;
        case 1: g.lmin = sdata(p, n); break;
        case 2: g.lmax = sdata(p, n); break;
        case 7: g.size = u; break;
        case 8:
          g.id = uint8_t(u);
          any_id = true;
          break;
        case 9: g.count = u; break;
        case 10: stack.push_back(g); break;
        case 11:
          if (!stack.empty()) {
            g = stack.back();
            stack.pop_back();
          }
          break;
      }
    } else if (type == 2) {  // local
      const uint32_t full = n == 4 ? u : (uint32_t(g.page) << 16 | u);
      if (tag == 0) usages.push_back(full);
      if (tag == 1) umin = full, have_min = true;
      if (tag == 2) umax = full, range = have_min;
    } else if (type == 0) {  // main
      if (tag == 10) {  // nested physical collections inherit their application's controls
        Collection group = collections.empty() ? Other : collections.back();
        if (u == 1) {  // Application
          const uint32_t app = usages.empty() ? 0 : usages.front();
          if (app == 0x10004 || app == 0x10005 || app == 0x10008) group = PadControls;
          else if ((app >> 16) == 0x0c || app == 0x10080) group = ConsumerControls;
          else group = Other;
        }
        collections.push_back(group);
      } else if (tag == 12) {
        if (collections.empty()) return false;
        collections.pop_back();
      } else if (tag == 8) {  // input
        if (g.size == 0 || g.size > 32 || g.count > 1024) return false;
        uint32_t &at = pos[g.id];
        const bool constant = u & 1, variable = u & 2;
        int32_t lmax = g.lmax;
        if (g.lmax < g.lmin) {
          // A maximum written without its sign byte (0x25 0xFF for 255): read it unsigned.
          lmax = int32_t(g.lmax & (g.size >= 32 ? 0xFFFFFFFFu : ((1u << g.size) - 1)));
        }
        if (!constant) {
          for (uint32_t k = 0; k < g.count; k++) {
            Field f;
            f.report_id = g.id;
            f.bit = uint16_t(at + k * g.size);
            f.size = uint8_t(g.size);
            f.lmin = g.lmin;
            f.lmax = lmax;
            uint32_t us;
            if (!variable) {
              f.array = true;
              us = range ? umin : (usages.empty() ? 0 : usages.front());
              const uint32_t last = range ? umax : (usages.empty() ? 0 : usages.back());
              f.usage_max = uint16_t(last);
            } else if (k < usages.size()) {
              us = usages[k];
            } else if (range && umin + k <= umax) {
              us = umin + k;
            } else if (range) {
              us = umax;
            } else {
              us = usages.empty() ? 0 : usages.back();
            }
            f.page = uint16_t(us >> 16);
            f.usage = uint16_t(us);
            const Collection group = collections.empty() ? Other : collections.back();
            if (group == PadControls || (group == ConsumerControls &&
                (f.page == 0x0c || (f.page == 1 && f.usage == 0x85)))) {
              if (f.page || f.usage) out.push_back(f);
            }
          }
        }
        at += g.size * g.count;
        if (at > kMaxReportBits) return false;
      }
      usages.clear();
      range = have_min = false;
      umin = umax = 0;
    }
  }
  for (Field &f : out) {
    if (!any_id) f.report_id = 0;
    f.report_bytes = uint16_t((pos[f.report_id] + 7) / 8);
  }
  return collections.empty() && !out.empty();
}

int32_t value(const Field &f, const uint8_t *data, size_t len) {
  uint32_t v = 0;
  for (int k = 0; k < f.size; k++) {
    const uint32_t bit = f.bit + uint32_t(k);
    if (bit / 8 >= len) break;
    if (data[bit / 8] >> (bit % 8) & 1) v |= 1u << k;
  }
  if (f.lmin < 0 && f.size < 32 && (v >> (f.size - 1) & 1)) v |= ~0u << f.size;  // sign
  return int32_t(v);
}

// ---- button maps: HID button n (1-based) -> Arclet button

namespace {

// Xbox Wireless Controller over Bluetooth LE (firmware 5 and later). 3, 6, 9 and 10
// are not sent.
const uint32_t kXbox[] = {BTN_A, BTN_B, 0, BTN_X, BTN_Y, 0, BTN_L1, BTN_R1, 0, 0,
                          BTN_SELECT, BTN_START, BTN_HOME, BTN_L3, BTN_R3};

// Most other HID gamepads: the order of the common "button 1, 2, ..." numbering.
const uint32_t kGeneric[] = {BTN_A, BTN_B, BTN_X, BTN_Y, BTN_L1, BTN_R1, BTN_L2, BTN_R2,
                             BTN_SELECT, BTN_START, BTN_L3, BTN_R3, BTN_HOME};

constexpr uint16_t kVendorMicrosoft = 0x045E;
constexpr int kStickAsDpad = 16000;  // of 32767: a stick pushed half way is a d-pad press
constexpr int kDeadZone = 3300;      // ~10 %: worn sticks do not rest at the centre
constexpr int kTriggerButton = 64;   // of 255

int16_t axisOf(const Field &f, int32_t v) {
  const int64_t span = int64_t(f.lmax) - f.lmin;
  if (span <= 0) return 0;
  int64_t out = (int64_t(v - f.lmin) * 65534) / span - 32767;
  if (out > -kDeadZone && out < kDeadZone) return 0;
  out = out > 0 ? (out - kDeadZone) * 32767 / (32767 - kDeadZone) : (out + kDeadZone) * 32767 / (32767 - kDeadZone);
  if (out > 32767) out = 32767;
  if (out < -32767) out = -32767;
  return int16_t(out);
}

uint8_t triggerOf(const Field &f, int32_t v) {
  const int64_t span = int64_t(f.lmax) - f.lmin;
  if (span <= 0) return 0;
  int64_t out = int64_t(v - f.lmin) * 255 / span;
  return uint8_t(out < 0 ? 0 : out > 255 ? 255 : out);
}

}  // namespace

void Mapper::setup(const std::vector<Field> &fields, uint16_t vendor, uint16_t product) {
  (void)product;
  if (vendor == kVendorMicrosoft) {
    buttons_ = kXbox;
    button_count_ = int(sizeof kXbox / sizeof kXbox[0]);
    layout_ = "xbox";
  } else {
    buttons_ = kGeneric;
    button_count_ = int(sizeof kGeneric / sizeof kGeneric[0]);
    layout_ = "generic";
  }
  bool rx_ry = false, pedals = false;
  for (const Field &f : fields) {
    if (f.page == 0x01 && (f.usage == 0x33 || f.usage == 0x34)) rx_ry = true;
    if (f.page == 0x02 && (f.usage == 0xC4 || f.usage == 0xC5)) pedals = true;
  }
  uses_.clear();
  for (const Field &f : fields) {
    Use u{f, NONE, 0};
    if (f.array) {
      // Arrays: consumer keys (Home, Back) and, on a few pads, buttons.
      if (f.page == 0x0C || f.page == 0x09) u.role = HOME;  // decoded per value below
    } else if (f.page == 0x09) {
      if (f.usage >= 1 && f.usage <= button_count_ && buttons_[f.usage - 1]) {
        u.role = BUTTON;
        u.button = buttons_[f.usage - 1];
      }
    } else if (f.page == 0x01) {
      switch (f.usage) {
        case 0x30: u.role = LX; break;
        case 0x31: u.role = LY; break;
        case 0x32: u.role = rx_ry ? (pedals ? NONE : LT) : RX; break;
        case 0x35: u.role = rx_ry ? (pedals ? NONE : RT) : RY; break;
        case 0x33: u.role = RX; break;
        case 0x34: u.role = RY; break;
        case 0x39: u.role = HAT; break;
        case 0x85: u.role = HOME; break;  // System Main Menu
        case 0x90: u.role = BUTTON, u.button = BTN_UP; break;
        case 0x91: u.role = BUTTON, u.button = BTN_DOWN; break;
        case 0x92: u.role = BUTTON, u.button = BTN_RIGHT; break;
        case 0x93: u.role = BUTTON, u.button = BTN_LEFT; break;
      }
    } else if (f.page == 0x02) {
      if (f.usage == 0xC4) u.role = RT;  // accelerator
      if (f.usage == 0xC5) u.role = LT;  // brake
    } else if (f.page == 0x0C) {
      if (f.usage == 0x223) u.role = HOME;    // AC Home
      if (f.usage == 0x224) u.role = SELECT;  // AC Back
    }
    if (u.role != NONE) uses_.push_back(u);
  }
}

bool Mapper::decode(uint8_t id, const uint8_t *data, size_t len, Pad &pad) const {
  uint32_t mask = 0, set = 0;
  bool any = false, sticks = false;
  for (const Use &u : uses_) {
    if (u.f.report_id != id) continue;
    if (len < u.f.report_bytes) return false;
    any = true;
    const int32_t v = value(u.f, data, len);
    switch (u.role) {
      case BUTTON:
        mask |= u.button;
        if (v) set |= u.button;
        break;
      case HAT: {
        mask |= BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
        const int32_t h = v - u.f.lmin;  // 0 = up, clockwise in 8 steps; others = centre
        static const uint8_t dirs[8] = {1, 1 | 8, 8, 2 | 8, 2, 2 | 4, 4, 1 | 4};  // up, down, left, right bits
        if (h >= 0 && h < 8 && v <= u.f.lmax) {
          if (dirs[h] & 1) set |= BTN_UP;
          if (dirs[h] & 2) set |= BTN_DOWN;
          if (dirs[h] & 4) set |= BTN_LEFT;
          if (dirs[h] & 8) set |= BTN_RIGHT;
        }
        break;
      }
      case LX: pad.axis[0] = axisOf(u.f, v), sticks = true; break;
      case LY: pad.axis[1] = axisOf(u.f, v), sticks = true; break;
      case RX: pad.axis[2] = axisOf(u.f, v); break;
      case RY: pad.axis[3] = axisOf(u.f, v); break;
      case LT:
        pad.trigger[0] = triggerOf(u.f, v);
        mask |= BTN_L2;
        if (pad.trigger[0] >= kTriggerButton) set |= BTN_L2;
        break;
      case RT:
        pad.trigger[1] = triggerOf(u.f, v);
        mask |= BTN_R2;
        if (pad.trigger[1] >= kTriggerButton) set |= BTN_R2;
        break;
      case HOME:
      case SELECT: {
        uint32_t usage = u.f.usage;
        if (u.f.array) {  // the value picks a usage; lmin is "nothing"
          if (v < u.f.lmin || v > u.f.lmax || v == 0) {
            mask |= BTN_HOME | BTN_SELECT;
            if (u.f.page == 0x09)
              for (int k = 0; k < button_count_; k++) mask |= buttons_[k];
            break;
          }
          usage = u.f.usage + uint32_t(v - u.f.lmin);
          if (u.f.page == 0x09) {  // buttons sent as an array
            for (int k = 0; k < button_count_; k++) mask |= buttons_[k];
            if (usage >= 1 && int(usage) <= button_count_ && buttons_[usage - 1]) set |= buttons_[usage - 1];
            break;
          }
          if (usage == 0x223) set |= BTN_HOME;
          if (usage == 0x224) set |= BTN_SELECT;
          mask |= BTN_HOME | BTN_SELECT;
          break;
        }
        const uint32_t b = u.role == HOME ? BTN_HOME : BTN_SELECT;
        mask |= b;
        if (v) set |= b;
        break;
      }
      default: break;
    }
  }
  if (!any) return false;
  if (sticks) {  // the left stick also steers the d-pad (menus, Arduboy games)
    mask |= BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
    if (pad.axis[0] < -kStickAsDpad) set |= BTN_LEFT;
    if (pad.axis[0] > kStickAsDpad) set |= BTN_RIGHT;
    if (pad.axis[1] < -kStickAsDpad) set |= BTN_UP;
    if (pad.axis[1] > kStickAsDpad) set |= BTN_DOWN;
  }
  pad.buttons = (pad.buttons & ~mask) | set;
  return true;
}

}  // namespace arclet::hid
