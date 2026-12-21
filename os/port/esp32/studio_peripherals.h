#pragma once

#include <stdint.h>

namespace arclet::studio {

// Shared virtual S3 boot config, beyond the 320x240 RGB565 framebuffer.
constexpr uintptr_t kConfigAddress = 0x20030000u;
enum class Profile : uint8_t { Kodeck = 0, H1 = 1, Mono = 2 };
// Bits 0-7: battery; bit 8: SD; bit 10: audio; bits 12-13: profile; bits 14-15: power.
inline uint32_t peripheralConfig() {
  const uint32_t config = *reinterpret_cast<const volatile uint32_t *>(kConfigAddress);
  return (config >> 16) == 0x4143 ? config & 0xffff : 0xff;
}

// Optional live host extension; older hosts leave the power bits zero.
enum class BatteryPower : uint8_t { Unknown = 0, Unplugged = 1, Charging = 2, Full = 3 };
struct BatteryReading {
  int percent;
  BatteryPower power;
};
inline constexpr BatteryReading decodeBattery(uint32_t config) {
  const int percent = config & 0xff;
  return {percent <= 100 ? percent : -1, static_cast<BatteryPower>((config >> 14) & 3)};
}
inline BatteryReading batteryReading() { return decodeBattery(peripheralConfig()); }

inline Profile profile() {
  switch ((peripheralConfig() >> 12) & 3) {
    case 1: return Profile::H1;
    case 2: return Profile::Mono;
    default: return Profile::Kodeck;
  }
}

constexpr uint32_t kCard = 1 << 8;
constexpr uint32_t kAudio = 1 << 10;

}  // namespace arclet::studio
