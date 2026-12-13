#pragma once
#include <stdint.h>
#include <string>

namespace arclet {
struct Achievement {
  std::string game, code, title;
  uint32_t goal = 0, progress = 0;
  bool dirty = false;
  bool valid() const {
    for (unsigned char ch : title) if (ch < 32 || ch == 127) return false;
    return !game.empty() && game.size() <= 32 &&
        game.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos &&
        !code.empty() && code.size() <= 24 && code[0] >= 'a' && code[0] <= 'z' &&
        code.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos &&
        !title.empty() && title.size() <= 48 && title.find_first_not_of(" ") != std::string::npos &&
        goal && goal <= INT32_MAX && progress <= goal;
  }
};
}
