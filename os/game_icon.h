// 16x16 RGB332 Store listing artwork, independent of the .arc and game ABI.
#pragma once
#include <string>
#include <vector>
#include <stdint.h>

namespace arclet::game_icon {
// Base64 digit value, or -1 for characters outside the alphabet.
inline int base64Value(unsigned char ch) {
  if (ch >= 'A' && ch <= 'Z') return ch - 'A';
  if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
  if (ch >= '0' && ch <= '9') return ch - '0' + 52;
  if (ch == '+') return 62;
  if (ch == '/') return 63;
  return -1;
}

// Base64 decode (RFC 4648, no padding required). Returns empty vector on invalid input.
inline std::vector<uint8_t> decode(const std::string &in) {
  if (in.size() != 342 && !(in.size() == 344 && in.compare(342, 2, "==") == 0)) return {};
  std::vector<uint8_t> out;
  out.reserve(256);
  uint32_t val = 0;
  int bits = 0;
  for (size_t i = 0; i < 342; ++i) {
    int v = base64Value(in[i]);
    if (v < 0) return {};
    val = (val << 6) | uint32_t(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(uint8_t(val >> bits));
    }
  }
  if (val & 15u) return {};  // nonzero padding bits
  return out;
}

}  // namespace arclet::game_icon
