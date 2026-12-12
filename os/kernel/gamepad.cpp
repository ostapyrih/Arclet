#include "kernel/gamepad.h"

#include <stdio.h>
#include <string.h>

#include <atomic>
#include <mutex>
#include <vector>

#include "boards/board.h"
#include "hal/bt.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "kernel/hid.h"
#include "kernel/input.h"

namespace arclet::gamepad {

namespace {

constexpr uint32_t kPairingMs = 60000;
const char *const kKey = "pad";  // 1 once a gamepad was paired

bool g_buttons = true;  // the board can be used without a gamepad
std::atomic<uint32_t> g_pair_until{0};
std::atomic<bool> g_paired{false};

std::mutex g_mu;  // g_mapper, g_layout
hid::Mapper g_mapper;
hid::Pad g_pad;
const char *g_layout = "";
std::string g_name;
std::atomic<int16_t> g_axis[4];
std::atomic<uint32_t> g_decoded{0}, g_ignored{0};
uint8_t g_last[20];
std::atomic<uint8_t> g_last_len{0}, g_last_id{0};

struct Events : hal::bt::Events {
  void ready() override {
    const hal::bt::Device d = hal::bt::device();
    std::vector<hid::Field> fields;
    const bool ok = hid::parse(d.report_map.data(), d.report_map.size(), fields);
    {
      std::lock_guard<std::mutex> l(g_mu);
      if (!ok) fields.clear();
      g_mapper.setup(fields, d.vendor, d.product);
      g_pad = hid::Pad{};
      g_layout = g_mapper.layout();
      g_name = d.name;
    }
    hal::log("[pad] %s (%04x:%04x): %u fields, %s layout%s\n", d.name.c_str(), d.vendor, d.product,
             unsigned(fields.size()), g_layout, ok ? "" : ", report map not understood");
    if (!g_paired) {
      g_paired = true;
      hal::kv::setInt(kKey, 1);
    }
    g_pair_until = 0;
    hal::bt::setMode(hal::bt::Mode::Reconnect);
    input::setSource(input::Source::Gamepad, 0, true);
  }
  void report(uint8_t id, const uint8_t *data, size_t len) override {
    uint32_t buttons;
    {
      std::lock_guard<std::mutex> l(g_mu);
      const size_t n = len < sizeof g_last ? len : sizeof g_last;
      memcpy(g_last, data, n);
      g_last_len = uint8_t(n);
      g_last_id = id;
      if (!g_mapper.decode(id, data, len, g_pad)) {
        g_ignored++;
        return;
      }
      g_decoded++;
#if defined(ARCLET_DEV_MODE) && ARCLET_DEV_MODE
      static uint32_t shown = 0;  // dev builds: every change of the buttons goes to the log
      if (hal::consoleEnabled() && g_pad.buttons != shown) {
        shown = g_pad.buttons;
        char hex[3 * sizeof g_last + 1] = "";
        for (size_t i = 0; i < n; i++) snprintf(hex + 3 * i, 4, "%02x ", data[i]);
        hal::log("[pad] buttons %05x: %s\n", unsigned(shown), hex);
      }
#endif
      buttons = g_pad.buttons;
      for (int i = 0; i < 4; i++) g_axis[i] = g_pad.axis[i];
    }
    input::setSource(input::Source::Gamepad, buttons, true);
  }
  void lost() override {
    hal::log("[pad] disconnected\n");
    for (auto &a : g_axis) a = 0;
    input::setSource(input::Source::Gamepad, 0, false);
  }
} g_events;

// Once a second: pairing ends after a minute, unless the board needs a gamepad.
void tick(void *) {
  const uint32_t until = g_pair_until;
  if (until && int32_t(hal::millis() - until) >= 0) {
    g_pair_until = 0;
    if (g_buttons) hal::bt::setMode(hal::bt::Mode::Reconnect);
  }
}

}  // namespace

void begin() {
  for (auto &a : g_axis) a = 0;
  if (!hal::bt::supported()) return;
  g_buttons = input::anyInput();
  g_paired = hal::kv::getInt(kKey, 0) != 0;
  hal::bt::setEvents(&g_events);
  hal::timerPeriodic("pad", 1000000, tick, nullptr);
  if (!g_buttons) {
    // Nothing else can steer this console: look for a gamepad all the time.
    hal::bt::setMode(hal::bt::Mode::Pair);
    hal::bt::start();
    hal::log("[pad] no buttons: waiting for a gamepad in pairing mode\n");
  } else if (g_paired) {
    hal::bt::setMode(hal::bt::Mode::Reconnect);
    hal::bt::start();
    hal::log("[pad] waiting for the paired gamepad\n");
  }
}

Status status() {
  Status s;
  s.supported = hal::bt::supported();
  s.on = hal::bt::started();
  s.pairing = s.on && hal::bt::mode() == hal::bt::Mode::Pair;
  const hal::bt::Link l = hal::bt::link();
  s.connecting = s.on && l == hal::bt::Link::Connecting;
  s.connected = s.on && l == hal::bt::Link::Ready;
  s.paired = g_paired;
  if (s.connected) {
    std::lock_guard<std::mutex> lock(g_mu);
    s.name = g_name;
    s.layout = g_layout;
  }
  return s;
}

void pair() {
  if (!hal::bt::supported()) return;
  g_pair_until = (hal::millis() + kPairingMs) | 1;
  hal::bt::setMode(hal::bt::Mode::Pair);
  if (!hal::bt::started()) hal::bt::start();
  if (hal::bt::link() == hal::bt::Link::Ready) hal::bt::disconnect();  // make room for the new one
  hal::log("[pad] pairing for %u s\n", unsigned(kPairingMs / 1000));
}

void cancelPairing() {
  g_pair_until = 0;
  if (g_buttons) hal::bt::setMode(hal::bt::Mode::Reconnect);
  if (g_buttons && !g_paired && hal::bt::link() == hal::bt::Link::None) hal::bt::stop();  // nothing to wait for
}

void forget() {
  if (!hal::bt::supported()) return;
  hal::bt::forgetAll();
  g_paired = false;
  hal::kv::setInt(kKey, 0);
  g_pair_until = 0;
  if (g_buttons) {
    hal::bt::stop();
  } else {
    hal::bt::setMode(hal::bt::Mode::Pair);
  }
  hal::log("[pad] forgot every gamepad\n");
}

int16_t axis(int i) { return i >= 0 && i < 4 && input::sourceConnected(input::Source::Gamepad) ? g_axis[i].load() : 0; }
uint8_t axes() { return input::sourceConnected(input::Source::Gamepad) ? 4 : 0; }

}  // namespace arclet::gamepad

namespace arclet::gamepad {
void debugLog() {
  char hex[3 * sizeof g_last + 1] = "";
  {
    std::lock_guard<std::mutex> l(g_mu);
    for (int i = 0; i < g_last_len; i++) snprintf(hex + 3 * i, 4, "%02x ", g_last[i]);
  }
  hal::log("[pad] notifications %u, decoded %u, ignored %u, last id %u: %s\n", unsigned(hal::bt::notifications()),
           unsigned(g_decoded.load()), unsigned(g_ignored.load()), unsigned(g_last_id.load()), hex);
}
}  // namespace arclet::gamepad
