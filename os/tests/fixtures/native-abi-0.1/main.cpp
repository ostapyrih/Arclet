// SPDX-License-Identifier: MIT
// Redistributable regression cartridge, built once with the official old SDK.
#include <arclet/system_api.h>
extern "C" int game_main(const ArcSys *sys) {
  sys->core->log("ABI 0.1 baseline");
  return sys->core->caps() ? 0 : -1;
}
