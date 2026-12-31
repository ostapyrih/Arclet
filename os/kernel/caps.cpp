#include "kernel/caps.h"

#include "boards/board.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "kernel/gamepad.h"
#include "kernel/input.h"
#include "kernel/loader/loader.h"
#include "kernel/network.h"
#include "system/system_app.h"

namespace arclet::caps {
namespace {
uint8_t axes() {
  uint8_t n = 0;
  for (int i = 0; i < board().input_count; i++) n = uint8_t(n + board().inputs[i]->axesAvailable());
  return n < gamepad::axes() ? uint8_t(gamepad::axes()) : n;
}

// The interface versions this firmware offers a game it admits. The 3D interface needs
// a driver, which the Store installs with the game, so a colour panel offers it.
uint16_t offered(uint16_t id) {
  switch (id) {
    case ARC_IF_CORE: case ARC_IF_DISPLAY: case ARC_IF_GFX: case ARC_IF_TEXT: case ARC_IF_INPUT:
    case ARC_IF_SAVES: case ARC_IF_MEMORY: case ARC_IF_RESOURCES: case ARC_IF_NET:
    case ARC_IF_DATABASE: case ARC_IF_FILES: case ARC_IF_ACHIEVEMENTS:
      return ARC_VERSION(1, 0);
    case ARC_IF_AUDIO:
#ifdef ARC_AUDIO_STEREO
      return ARC_VERSION(1, 2);  // pan, stereo
#elif defined(ARC_AUDIO_STREAM)
      return ARC_VERSION(1, 1);  // stream_*
#else
      return ARC_VERSION(1, 0);
#endif
    case ARC_IF_LOCAL:
      return ARC_VERSION(1, 0);
    case ARC_IF_ONLINE:
      return ARC_VERSION(1, 1);  // the server module is not in the package
    case ARC_IF_R3D:
      return color() ? ARC_VERSION(1, 0) : 0;
    case ARC_IF_SYSTEM:
      return ARC_SYSTEM_VERSION;
    default:
      return 0;
  }
}
}  // namespace

bool color() {
  const auto *d = board().display;
  return d && d->color();
}

const ArcCaps &current() {
  static ArcCaps c;
  const BoardDesc &d = boardDesc();
  c = ArcCaps{};
  c.size = sizeof(ArcCaps);
  c.arch = uint8_t(hal::arch());
  c.audio = d.audio.kind == hal::AudioKind::NONE ? 0 : d.audio.kind == hal::AudioKind::PIEZO ? 1 : 4;
  c.hardware = hardware();
  if (network::serviceAvailable()) c.services |= ARC_SERVICE_ARCLET_NETWORK;
  c.services |= ARC_SERVICE_CLOUD_DATABASE | ARC_SERVICE_CLOUD_FILES;
  const hal::MemInfo m = hal::memInfo();
  c.ram_free = m.data_largest;
  c.psram_free = m.psram_free;
  return c;
}

uint32_t hardware() {
  const BoardDesc &d = boardDesc();
  uint32_t h = d.hardware;
  h |= color() ? ARC_HW_COLOR_DISPLAY : ARC_HW_MONO_DISPLAY;
  if (d.audio.kind == hal::AudioKind::PIEZO) h |= ARC_HW_PIEZO;
  else if (d.audio.kind != hal::AudioKind::NONE) h |= ARC_HW_SPEAKER;
#ifdef ARC_HW_STEREO
  if (d.audio.stereo) h |= ARC_HW_STEREO;
#endif
  if (hal::memInfo().psram_free) h |= ARC_HW_PSRAM;
  if (hal::fsCard().mounted()) h |= ARC_HW_SD;
  if (gamepad::axes()) h |= ARC_HW_GAMEPAD;
  h |= ARC_HW_WIFI;
  return h;
}

loader::Console console() {
  loader::Console c;
  const auto *d = board().display;
  c.arch = uint8_t(hal::arch());
  c.os = loader::systemVersion();
  c.interface = offered;
  c.panel = color() ? ARC_PANEL_COLOR : ARC_PANEL_MONO;
  c.width = d ? uint16_t(d->width()) : 128;
  c.height = d ? uint16_t(d->height()) : 64;
  c.formats = 1u << ARC_CANVAS_INDEX4 | 1u << ARC_CANVAS_INDEX8;
  c.buttons = uint16_t(input::available() & BTN_GAME_MASK);
  c.axes = axes();
  c.pointer = board().touch != nullptr;
  c.hardware = hardware();
  return c;
}

}  // namespace arclet::caps
