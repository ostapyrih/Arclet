// The command bytes of the serial console.
#pragma once

namespace arclet::hal {

// The host repeats "--arclet-dev\n" until the console answers, so one more copy can arrive after
// that. Its letters are commands: 'v' checks every signature and stops the menu for seconds.
// No command starts with '-', so the whole line is dropped. `read(wait)` returns the next byte or
// -1; with `wait` it gives the rest of a line on its way the time to come.
template <class Read>
int nextCommand(Read read) {
  for (int c; (c = read(false)) >= 0;) {
    if (c != '-') return c;
    while ((c = read(true)) >= 0 && c != '\n') {}
  }
  return -1;
}

}  // namespace arclet::hal
