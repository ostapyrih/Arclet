// Arclet OS kernel: portable system start-up and the launcher <-> game cycle.
// A port calls setup() once and loop() forever (on ESP32: from Arduino setup/loop).
#pragma once

namespace arclet::kernel {
void setup();
void loop();
}  // namespace arclet::kernel
