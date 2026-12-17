// Settings (spec 6.5): a system app over the System API, drawn with arc::ui. Each screen
// samples the kernel's state once a frame, in its list's count().
#pragma once
#include <stdio.h>

#include "system/ui.h"

namespace settings {

namespace ui = arc::ui;

void wifiScreen();
void gamepadScreen();
void updateScreen();
void storageScreen();
void aboutScreen();

inline const ArcSystemApi &api() { return ui::api(); }
inline const char *tr(const char *en, const char *uk) { return ui::tr(en, uk); }

inline const char *kBackLabel() { return tr("Back", "Назад"); }
inline const char *kWifiLabel() { return "Wi-Fi"; }

const char *sizeText(uint32_t bytes, char *out, size_t n);                    // "12 KB", "1.5 MB"
const char *usedText(uint64_t used, uint64_t total, char *out, size_t n);     // "12/960 KB"

// A list whose rows come and go: add() them in order, ask at() which one was chosen.
struct Rows {
  static constexpr int kMax = 24;
  uint8_t tags[kMax];
  int count = 0;
  void clear() { count = 0; }
  void add(int tag) { if (count < kMax) tags[count++] = uint8_t(tag); }
  int at(int i) const { return i >= 0 && i < count ? tags[i] : -1; }
};

}  // namespace settings
