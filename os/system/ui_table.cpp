// The firmware's arc::ui, handed to system apps through ArcSystemApi::ui.
#include "system/ui_api.h"

namespace arc::ui {

const Api &firmwareApi() {
  static const Api api = {
      sizeof(Api), 0, begin, state, closing, tr, look, navigation, frame, box, outline, fit, progress, sizeText,
      tile, list, dialog, notice, choose, confirm, keyboard, wifi, working, ask, signedIn, touch,
  };
  return api;
}

}  // namespace arc::ui
