// Bluetooth LE gamepads (spec 6.3, Phase 6). The port is a HID-over-GATT host: it
// scans, connects, pairs (bonds are kept in NVS), reads the HID report map and the
// Device Information ids, subscribes to the input reports and hands them over.
// What the reports mean is the kernel's (os/kernel/hid.cpp).
// One gamepad at a time. Calls come from kernel tasks; the callbacks run in the
// Bluetooth task and must be short.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace arclet::hal::bt {

bool supported();  // false on a port or board without Bluetooth LE
bool start();      // radio and stack on (~60 KB of RAM)
void stop();       // off, its RAM freed; a connected gamepad is dropped
bool started();

// Reconnect: connect to a bonded gamepad when it shows up (turned on near the console).
// Pair: also take the first new gamepad in pairing mode, and bond with it.
enum class Mode : uint8_t { Reconnect, Pair };
void setMode(Mode m);
Mode mode();

enum class Link : uint8_t { None, Connecting, Ready };
struct Device {
  std::string name;
  uint16_t vendor = 0, product = 0;  // USB-style ids from Device Information (0 = unknown)
  std::vector<uint8_t> report_map;   // the HID descriptor
};
Link link();
Device device();  // the connected gamepad (Ready)
void disconnect();

int bondCount();
void forgetAll();  // drops every bond (and the connected gamepad)

struct Events {
  virtual ~Events() = default;
  virtual void ready() = 0;  // a gamepad is connected and subscribed
  virtual void report(uint8_t report_id, const uint8_t *data, size_t len) = 0;
  virtual void lost() = 0;  // it disconnected (or the link failed)
};
void setEvents(Events *e);
uint32_t notifications();  // input reports received since start (diagnostics)

}  // namespace arclet::hal::bt
