#pragma once

#include <stdint.h>

namespace arclet::studio {

// Shared virtual S3 boot config, beyond the 320x240 RGB565 framebuffer.
constexpr uintptr_t kConfigAddress = 0x20030000u;
constexpr uintptr_t kClockAddress = kConfigAddress + 8;
constexpr uint32_t kClockMagic = 0x41525443u;
enum class Profile : uint8_t { Kodeck = 0, H1 = 1, Mono = 2 };
// Bits 0-7: battery; bit 8: SD; bit 10: audio; bits 12-13: profile.
inline uint32_t peripheralConfig() {
  const uint32_t config = *reinterpret_cast<const volatile uint32_t *>(kConfigAddress);
  return (config >> 16) == 0x4143 ? config & 0xffff : 0xff;
}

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
