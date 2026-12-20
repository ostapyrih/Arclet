#pragma once
#include <stdint.h>
#include <string>

namespace arclet::volumes {
enum Type { Games, Apps, Saves };
// Only matched remote install jobs override the device default. Invalid never falls back.
enum class GamePolicy : uint8_t { Internal, SD, Ask };
enum class Destination : uint8_t { DeviceDefault, Internal, SD, Invalid };
struct Item {
  std::string id, title, path;
  uint32_t size;
  bool card;
};
}  // namespace arclet::volumes
