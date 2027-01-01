// arc::ui for the kernel's own screens (os/launcher): the same code and look as the apps',
// over the launcher's host instead of an open system app.
#pragma once
#include "system/ui.h"

namespace arc::ui {

struct Kernel {
  uint32_t (*navigation)();  // this frame's buttons, directions already repeated
  bool (*closing)();         // something else wants the screen: every screen returns as "back"
};
// Until the next begin(). Both stay with the caller.
bool begin(const ArcSys *sys, const ArcSystemApi *api, const Kernel *kernel);
// dialog() whose first frame is on the display before any button counts.
int ask(const char *title, const char *message, const char *const *buttons, int count);

}  // namespace arc::ui
