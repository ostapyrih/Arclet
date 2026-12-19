#include <arclet/files_abi.h>
#include "kernel/caps.h"
#include "kernel/network.h"

#include "boards/board.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "kernel/gamepad.h"
#include "kernel/input.h"

namespace arclet::caps {

const ArcCaps &current() {
  static ArcCaps c;
  const BoardDesc &d = boardDesc();
  hal::DisplayDevice *disp = board().display;
  c.size = sizeof(ArcCaps);
  c.display_class = (disp && disp->color()) ? ARC_DISPLAY_COLOR : ARC_DISPLAY_MONO;
  c.display_w = disp ? uint16_t(disp->width()) : 128;
  c.display_h = disp ? uint16_t(disp->height()) : 64;
  c.audio = d.audio.kind == hal::AudioKind::NONE ? 0 : d.audio.kind == hal::AudioKind::PIEZO ? 1 : 4;
  c.buttons = input::available() & BTN_GAME_MASK;
  c.axes = 0;
  for (int i = 0; i < board().input_count; i++) c.axes = uint8_t(c.axes + board().inputs[i]->axesAvailable());
  if (c.axes < gamepad::axes()) c.axes = gamepad::axes();
  c.arch = uint8_t(hal::arch());
  c.flags = ARC_CAP_NET | ARC_CAP_ACHIEVEMENTS | ARC_CAP_GAME_MEMORY | ARC_CAP_PACKAGE_RESOURCES;
  c.flags |= ARC_CAP_NAMED_SAVES;
#ifndef ARCLET_STUDIO_QEMU
  c.flags |= ARC_CAP_LOCAL | ARC_CAP_MATCH | ARC_CAP_SESSIONS;
#endif
  if (hal::fsCard().mounted()) c.flags |= ARC_CAP_SD;
  if (network::serviceAvailable()) c.flags |= ARC_CAP_ARCLET_NETWORK;
  const hal::MemInfo m = hal::memInfo();
  c.ram_free = m.data_largest;
  c.psram_free = m.psram_free;
  if (m.psram_free) c.flags |= ARC_CAP_PSRAM;
  c.hardware = hardware();
  return c;
}

uint32_t hardware() {
  const BoardDesc &d = boardDesc();
  hal::DisplayDevice *disp = board().display;
  uint32_t h = d.hardware;
  h |= (disp && disp->color()) ? ARC_HW_COLOR_DISPLAY : ARC_HW_MONO_DISPLAY;
  if (d.audio.kind == hal::AudioKind::PIEZO) h |= ARC_HW_PIEZO;
  else if (d.audio.kind != hal::AudioKind::NONE) h |= ARC_HW_SPEAKER;
  if (hal::memInfo().psram_free) h |= ARC_HW_PSRAM;
  if (hal::fsCard().mounted()) h |= ARC_HW_SD;
  if (gamepad::axes()) h |= ARC_HW_GAMEPAD;
#ifndef ARCLET_STUDIO_QEMU
  h |= ARC_HW_WIFI;
#endif
  return h;
}

uint32_t displayModes() {
  const auto *display = board().display;
  return display && display->color() ? ARC_MODE_COLOR | ARC_MODE_MONO : ARC_MODE_MONO;
}

Missing check(const ArcManifest &m) {
  const ArcCaps &c = current();
  Missing r;
  r.buttons = m.buttons_required & ~c.buttons;
  r.axes = m.axes_required > c.axes ? uint8_t(m.axes_required - c.axes) : 0;
  uint32_t have = 0;
  if (c.audio) have |= ARC_FEAT_AUDIO;
  if (c.flags & ARC_CAP_NET) have |= ARC_FEAT_NET;
  if (c.flags & ARC_CAP_MATCH) have |= ARC_FEAT_MATCH | ARC_FEAT_SERVER | ARC_FEAT_SESSIONS;
#ifndef ARCLET_STUDIO_QEMU
  // The runtime flag is per trusted launch; installation can advertise support
  // without pre-authorizing a game or requiring the console to be online.
  have |= ARC_FEAT_CLOUD_DATABASE | ARC_FEAT_CLOUD_FILES;
#endif
  if (c.flags & ARC_CAP_LOCAL) have |= ARC_FEAT_LOCAL;
  if (c.flags & ARC_CAP_SD) have |= ARC_FEAT_SD;
  if (c.flags & ARC_CAP_RUMBLE) have |= ARC_FEAT_RUMBLE;
  // A colour console runs 3D through a driver; the Store installs it with the game.
  if (displayModes() & ARC_MODE_COLOR) have |= ARC_FEAT_3D;
  r.features = m.needs & ~have;
  r.display = !(m.display_modes & displayModes());
  return r;
}

}  // namespace arclet::caps
