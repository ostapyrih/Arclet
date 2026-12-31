// arc::ui lives in the firmware once; system apps reach it through this table
// (ArcSystemApi::ui, since OS 0.1.47) instead of carrying their own copy.
//
// The table, Look, Row and List are an ABI between the firmware and installed apps: only
// append to the table and to Touch, and do not change the other structs. An app built against a newer table
// sets min_system to the OS that first has it.
#pragma once
#include "system/ask.h"
#include "system/ui.h"

namespace arc::ui {

struct Api {
  uint16_t size;  // sizeof(Api)
  uint16_t reserved;
  bool (*begin)(const ArcSys *sys);
  ArcSystemState (*state)();
  bool (*closing)();
  const char *(*tr)(const char *en, const char *uk);
  const Look &(*look)();
  uint32_t (*navigation)();
  void (*frame)(const char *title);
  void (*box)(int x, int y, int w, int h, int radius, uint32_t color);
  void (*outline)(int x, int y, int w, int h, int radius, uint32_t color, uint32_t inside);
  const char *(*fit)(const char *text, int max_w, char *out, size_t size);
  void (*progress)(int x, int y, int w, int percent);
  const char *(*sizeText)(uint32_t bytes, char *out, size_t size);
  void (*tile)(const char *id, const char *title, const uint8_t *icon, bool playable, int x, int y, int size,
               bool selected);
  int (*list)(const List &list, int &selected);
  int (*dialog)(const char *title, const char *message, const char *const *buttons, int count, int selected);
  void (*notice)(const char *title, const char *message);
  int (*choose)(const char *title, const char *const *choices, int count, int selected);
  bool (*confirm)(const char *title, const char *question);
  bool (*keyboard)(const char *title, const char *prompt, char *text, size_t size, uint32_t flags);
  void (*wifi)();
  void (*working)(const char *title, const char *message, int percent, const char *hint);
  bool (*ask)(const ArcIdRequest &request, ArcIdAnswer &answer);
  bool (*signedIn)(const char *title);
  Touch &(*touch)();
};

// The firmware's table (os/system/ui_table.cpp).
const Api &firmwareApi();

}  // namespace arc::ui
