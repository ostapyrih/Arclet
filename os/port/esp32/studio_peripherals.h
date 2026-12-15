#pragma once

#include <stdint.h>

namespace arclet::studio {

// Studio's QEMU loader puts the launch settings beyond the 320x240 framebuffer.
inline uint32_t peripheralConfig() {
  const uint32_t config = *reinterpret_cast<const volatile uint32_t *>(0x20030000);
  return (config >> 16) == 0x4143 ? config & 0xffff : 0xff;
}

constexpr uint32_t kCard = 1 << 8;
constexpr uint32_t kAudio = 1 << 10;

}  // namespace arclet::studio
