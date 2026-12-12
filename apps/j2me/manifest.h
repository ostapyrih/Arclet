#pragma once

#include <string>
#include <string_view>
#include <strings.h>

namespace arclet::j2me {

inline constexpr char kScreenProfile[] = "\001screen";

// Read a main-section JAR attribute, including folded continuation lines.
inline std::string manifestValue(std::string_view text, std::string_view key) {
  bool found = false;
  std::string value;
  while (!text.empty()) {
    size_t end = text.find_first_of("\r\n");
    auto line = text.substr(0, end);
    if (end == text.npos) text = {};
    else {
      if (text.substr(end, 2) == "\r\n") end++;
      text.remove_prefix(end + 1);
    }
    if (line.empty()) break;
    if (line.front() == ' ') {
      if (found) value.append(line.substr(1));
    } else {
      if (found) break;
      if (line.size() > key.size() && line[key.size()] == ':' &&
          strncasecmp(line.data(), key.data(), key.size()) == 0) {
        found = true;
        value.assign(line.substr(key.size() + 1));
      }
    }
  }
  const size_t start = value.find_first_not_of(" \t");
  return start == value.npos ? "" : value.substr(start, value.find_last_not_of(" \t") - start + 1);
}

}  // namespace arclet::j2me
