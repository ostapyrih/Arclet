// What a system app links instead of arc::ui itself: each call goes to the firmware's copy
// (system/ui_api.h). Only system(), api() and wipe() stay here.
#include <stddef.h>

#include "system/ui_api.h"

namespace arc::ui {
namespace {
const SystemApi *S;
const ArcSystemApi *A;
const Api *U;
}  // namespace

bool begin(const SystemApi *sys) {
  S = sys;
  A = static_cast<const ArcSystemApi *>(sys->system_app());
  if (!A || A->size < offsetof(ArcSystemApi, ui) + sizeof(A->ui) || !A->ui) return false;
  U = static_cast<const Api *>(A->ui);
  if (U->size < sizeof(Api)) return false;
  return U->begin(sys);
}

const SystemApi &system() { return *S; }
const ArcSystemApi &api() { return *A; }
void wipe(void *secret, size_t size) {
  for (volatile char *p = static_cast<char *>(secret); size--; ++p) *p = 0;
}

ArcSystemState state() { return U->state(); }
bool closing() { return U->closing(); }
const char *tr(const char *en, const char *uk) { return U->tr(en, uk); }
const Look &look() { return U->look(); }
uint32_t navigation() { return U->navigation(); }
void frame(const char *title) { U->frame(title); }
void box(int x, int y, int w, int h, int radius, uint32_t color) { U->box(x, y, w, h, radius, color); }
void outline(int x, int y, int w, int h, int radius, uint32_t color, uint32_t inside) {
  U->outline(x, y, w, h, radius, color, inside);
}
const char *fit(const char *text, int max_w, char *out, size_t size) { return U->fit(text, max_w, out, size); }
void progress(int x, int y, int w, int percent) { U->progress(x, y, w, percent); }
const char *sizeText(uint32_t bytes, char *out, size_t size) { return U->sizeText(bytes, out, size); }
void tile(const char *id, const char *title, const uint8_t *icon, bool playable, int x, int y, int size,
          bool selected) {
  U->tile(id, title, icon, playable, x, y, size, selected);
}
int list(const List &list, int &selected) { return U->list(list, selected); }
int dialog(const char *title, const char *message, const char *const *buttons, int count, int selected) {
  return U->dialog(title, message, buttons, count, selected);
}
void notice(const char *title, const char *message) { U->notice(title, message); }
int choose(const char *title, const char *const *choices, int count, int selected) {
  return U->choose(title, choices, count, selected);
}
bool confirm(const char *title, const char *question) { return U->confirm(title, question); }
bool keyboard(const char *title, const char *prompt, char *text, size_t size, uint32_t flags) {
  return U->keyboard(title, prompt, text, size, flags);
}
void wifi() { U->wifi(); }
void working(const char *title, const char *message, int percent, const char *hint) {
  U->working(title, message, percent, hint);
}
bool ask(const ArcIdRequest &request, ArcIdAnswer &answer) { return U->ask(request, answer); }
bool signedIn(const char *title) { return U->signedIn(title); }

}  // namespace arc::ui
