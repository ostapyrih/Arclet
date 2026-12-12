#pragma once
#include <stdint.h>
#include <string>

namespace arclet::volumes {
enum Type { Games, Apps, Saves };
struct Item {
  std::string id, title, path;
  uint32_t size;
  bool card;
};
}  // namespace arclet::volumes
