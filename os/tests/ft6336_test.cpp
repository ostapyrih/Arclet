// The touch driver with the registers of the chip on Kodeck v0.5.
#include <cassert>
#include <cstring>

#include "drivers/ft6336.h"
#include "hal/hal.h"

using namespace arclet;
namespace {
struct Bus : hal::I2cBus {
  uint8_t registers[5] = {};
  bool answers = true;
  int probes = 0;
  bool probe(uint8_t addr) override { return addr == 0x38 && ++probes > 2; }  // still starting
  bool write(uint8_t, const uint8_t *, size_t, const uint8_t *, size_t) override { return true; }
  void setClock(uint32_t) override {}
  bool read(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) override {
    assert(addr == 0x38 && reg == 2 && len == 5);
    if (answers) memcpy(buf, registers, len);
    return answers;
  }
  void finger(int raw_x, int raw_y) {
    const uint8_t r[] = {1, uint8_t(0x80 | raw_x >> 8), uint8_t(raw_x), uint8_t(raw_y >> 8), uint8_t(raw_y)};
    memcpy(registers, r, sizeof r);
  }
  void lift() { registers[0] = 0; }
} bus;
int spawned = 0;
}  // namespace

namespace arclet::hal {
Task *taskSpawn(const char *, TaskFn, void *, uint32_t, int, int core) {
  assert(core == kCoreSystem);
  ++spawned;
  return reinterpret_cast<Task *>(1);
}
void delayMs(uint32_t) {}
}  // namespace arclet::hal

int main() {
  const TouchPanel cfg = {3, 8, 100000, 0x38, true, false, true};
  drivers::Ft6336 touch(&bus, cfg, 320, 240);
  assert(touch.begin() && spawned == 1);
  int16_t x, y;
  touch.poll();
  assert(!touch.read(&x, &y));

  bus.finger(239, 0);  // the raw axes are the portrait panel's
  touch.poll();
  assert(touch.read(&x, &y) && x == 0 && y == 0);
  bus.finger(0, 319);
  touch.poll();
  assert(touch.read(&x, &y) && x == 319 && y == 239);
  assert(touch.read(&x, &y));  // still held
  bus.lift();
  touch.poll();
  assert(!touch.read(&x, &y) && x == 319 && y == 239);

  bus.finger(200, 100);  // a tap between two frames
  touch.poll();
  bus.lift();
  touch.poll();
  assert(touch.read(&x, &y) && x == 100 && y == 39);
  assert(!touch.read(&x, &y));

  bus.finger(200, 100);  // one lost transfer is no lift, a silent chip is
  touch.poll();
  bus.answers = false;
  touch.poll();
  assert(touch.read(&x, &y) && touch.read(&x, &y));
  for (int i = 0; i < 5; i++) touch.poll();
  assert(!touch.read(&x, &y));
  bus.answers = true;
  bus.registers[0] = 0xFF;
  touch.poll();
  assert(!touch.read(&x, &y));

  hal::I2cBus *none = nullptr;
  assert(!drivers::Ft6336(none, cfg, 320, 240).begin());
}
