#include "hal/console.h"

#include <cassert>
#include <string>

namespace {
// '~' is a pause on the line: a read that does not wait finds nothing there.
std::string commands(std::string line) {
  std::string out;
  size_t at = 0;
  const auto read = [&](bool wait) -> int {
    if (at < line.size() && line[at] == '~') {
      ++at;
      if (!wait) return -1;
    }
    return at < line.size() ? line[at++] : -1;
  };
  while (at < line.size()) {
    const int c = arclet::hal::nextCommand(read);
    if (c >= 0) out += char(c);
  }
  return out;
}
}  // namespace

int main() {
  assert(commands("RAm") == "RAm");
  assert(commands("--arclet-dev\nm") == "m");
  assert(commands("--arclet-dev\n--arclet-dev\n--arclet-dev\nA") == "A");
  assert(commands("--arc~let-dev\nm") == "m");  // still on its way when the loop looks
  assert(commands("R~--arclet-dev\n~L") == "RL");
  assert(commands("--arclet-de").empty());      // cut off: the next command is not lost with it
}
