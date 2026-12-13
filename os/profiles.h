#pragma once

#include <string>

namespace arclet {

// Slot numbers are stable. Names are labels only, never filesystem paths.
struct Profiles {
  static constexpr int limit = 4;
  static constexpr size_t nameLimit = 12;
  std::string names[limit] = {"Player 1"};
  int count = 1;
  int active = 0;
  bool chooseAtBoot = true;

  static std::string key(const char *base, int slot) {
    return slot ? std::string(base) + std::to_string(slot + 1) : base;
  }

  template<class Read>
  void load(Read read) {
    *this = Profiles{};
    count = 0;
    for (int i = 0; i < limit; ++i) {
      auto name = read(key("player", i));
      if (i == 0 && name.empty()) name = "Player 1";
      names[i] = name == "\x02" ? "" : name;
      if (!names[i].empty()) ++count;
    }
    if (!count) *this = Profiles{};
    active = slotAt(0);
  }

  int slotAt(int row) const {
    for (int i = 0; i < limit; ++i)
      if (!names[i].empty() && row-- == 0) return i;
    return -1;
  }

  int vacant() const {
    for (int i = 0; i < limit; ++i) if (names[i].empty()) return i;
    return -1;
  }

  bool available(int slot, const std::string &name) const {
    if (slot < 0 || slot >= limit || name.empty() || name.size() > nameLimit ||
        name.front() == ' ' || name.back() == ' ') return false;
    for (int i = 0; i < limit; ++i)
      if (i != slot && names[i] == name) return false;
    return true;
  }
};

}  // namespace arclet
