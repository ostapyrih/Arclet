// arc::ui lives in the firmware once; system apps reach it through this table
// (ArcSystemApi::ui, since OS 0.1.47) instead of carrying their own copy.
//
// The table and the structs of ui.h are an ABI between the firmware and installed apps. Any
// change but a new entry at the table's end raises kVersion: an app of another version does
// not start, and the Store brings the one that fits. An app built against a newer table sets
// min_system to the OS that first has it.
#pragma once
#include "system/ask.h"
#include "system/ui.h"

namespace arc::ui {

constexpr uint16_t kVersion = 2;

struct Api {
  uint16_t version;  // kVersion. Apps before it read a table size here, too small for them
  uint16_t size;     // sizeof(Api)
  bool (*begin)(const ArcSys *sys);
  ArcSystemState (*state)();
  bool (*closing)();
  const char *(*tr)(const char *en, const char *uk);
  const Look &(*look)();
  uint32_t (*navigation)();
  Touch &(*touch)();
  void (*frame)(const char *title, bool clock);
  void (*footer)(const char *hints);
  const char *(*hints)(const char *verb);
  int (*bottom)();
  void (*box)(int x, int y, int w, int h, int radius, uint32_t color);
  void (*outline)(int x, int y, int w, int h, int radius, uint32_t color, uint32_t inside);
  void (*selection)(int x, int y, int w, int h);
  void (*icon)(int icon, int x, int y, int scale, uint32_t color);
  void (*button)(const char *label, int x, int y, int w, bool on);
  int (*buttonHeight)();
  int (*small)(const char *text, int x, int y, uint32_t color, uint32_t align);
  const char *(*fit)(const char *text, int max_w, char *out, size_t size);
  void (*progress)(int x, int y, int w, int percent);
  const char *(*sizeText)(uint32_t bytes, char *out, size_t size);
  void (*tile)(const char *id, const char *title, const uint8_t *icon, bool playable, int x, int y, int size);
  void (*avatar)(const char *art, const char *name, int x, int y, int size);
  int (*list)(const List &list, int &selected);
  int (*dialog)(const char *title, const char *message, const char *const *buttons, int count, int selected);
  void (*notice)(const char *title, const char *message);
  int (*choose)(const char *title, const char *const *choices, int count, int selected);
  bool (*confirm)(const char *title, const char *question);
  bool (*keyboard)(const char *title, const char *prompt, char *text, size_t size, uint32_t flags);
  void (*wifi)();
  const char *(*zoneName)(int zone);
  bool (*timeZone)();
  void (*working)(const char *title, const char *message, int percent, const char *hint);
  bool (*ask)(const ArcIdRequest &request, ArcIdAnswer &answer);
  bool (*signedIn)(const char *title);
};

// The firmware's table (os/system/ui_table.cpp).
const Api &firmwareApi();

}  // namespace arc::ui
