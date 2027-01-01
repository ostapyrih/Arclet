// The firmware's arc::ui, handed to system apps through ArcSystemApi::ui.
#include "system/ui_api.h"

namespace arc::ui {

const Api &firmwareApi() {
  static const Api api = {
      kVersion, sizeof(Api), begin, state, closing, tr, look, navigation, touch, frame, footer, hints, bottom,
      box, outline, selection, icon, button, buttonHeight, small, fit, progress, sizeText, tile, avatar, list,
      dialog, notice, choose, confirm, keyboard, wifi, zoneName, timeZone, working, ask, signedIn,
  };
  return api;
}

}  // namespace arc::ui
