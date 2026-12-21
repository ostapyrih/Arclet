#include "port/esp32/studio_peripherals.h"

using arclet::studio::BatteryPower;
using arclet::studio::decodeBattery;

static_assert(decodeBattery(0x41433550).percent == 80);
static_assert(decodeBattery(0x41433550).power == BatteryPower::Unknown);
static_assert(decodeBattery(0x4143b539).percent == 57);
static_assert(decodeBattery(0x4143b539).power == BatteryPower::Charging);
static_assert(decodeBattery(0x4143f564).percent == 100);
static_assert(decodeBattery(0x4143f564).power == BatteryPower::Full);
static_assert(decodeBattery(0x41437500).percent == 0);
static_assert(decodeBattery(0x41437500).power == BatteryPower::Unplugged);
static_assert(decodeBattery(0x414335ff).percent == -1);
static_assert(decodeBattery(0x4143b5ff).percent == -1);
static_assert(decodeBattery(0x4143b5ff).power == BatteryPower::Charging);
static_assert(decodeBattery(0x414335aa).percent == -1);
int main() {}
