// Every arc::ui screen, for os/tests/run_system_ui.py. Not shipped: only tests and emulator checks build it.
#include <stdio.h>
#include <string.h>

#include "system/ui.h"

namespace ui = arc::ui;

namespace {
const ArcSys *S;
int volume = 3;

template <class... Args>
void say(const char *format, Args... args) {
  char line[128];
  snprintf(line, sizeof line, format, args...);
  S->core->log(line);
}
void say(const char *line) { S->core->log(line); }

char name[24] = "Олена";

enum { OWN, TILES, CONFIRM, KEYBOARD, PASSWORD, WORK, NETWORK, VOLUME, CLOSED, INFO, LAST };
const char *const kLabels[LAST] = {
    "Own list", "Tiles", "Confirm", "Keyboard", "Password", "Progress", "Wi-Fi", "Volume", "Not now",
    "A line to read"};

int count(void *) { return LAST; }
void row(void *, int i, ui::Row &r) {
  r.label = kLabels[i];
  if (i == VOLUME) {
    snprintf(r.text, sizeof r.text, "%d", volume);
    r.value = r.text;
    r.adjustable = true;
  }
  if (i == KEYBOARD) r.value = name;
  r.enabled = i != CLOSED;
  r.info = i == INFO;
}
void adjust(void *, int, int direction) {
  volume += direction;
  say("[ui] volume %d\n", volume);
}

// The same 30 rows for both implementations.
const char *message(void *) { return "A message over the list"; }
void longRow(void *, int i, ui::Row &r) {
  snprintf(r.text, sizeof r.text, "Row %d", i);
  r.label = r.text;
  r.value = i % 3 ? "value" : "a value that is far too long for its row";
  r.enabled = i % 5 != 4;
  r.info = i % 10 == 2;
}
// Tiles until B: initials, an icon, and a game that cannot be played here.
void tiles() {
  static uint8_t icon[256];
  for (int i = 0; i < 256; i++) icon[i] = uint8_t((i / 16) << 5 | (i % 16) / 2 << 2 | (i / 64));
  const ui::Look &L = ui::look();
  while (!ui::closing()) {
    S->core->next_frame();
    if (ui::navigation() & ARC_BTN_B) return;
    ui::frame("Tiles");
    const int size = L.compact ? 24 : 40, y = L.bar_h + 4;
    ui::tile("tiny-dungeon", "Tiny Dungeon", nullptr, true, 4, y, size, false);
    ui::tile("microcity", "MicroCity", icon, true, 8 + size, y, size, true);
    ui::tile("ardubreakout", "ArduBreakout", nullptr, false, 12 + 2 * size, y, size, false);
    S->gfx->end_frame();
  }
}
}  // namespace

extern "C" int game_main(const ArcSys *sys) {
  S = sys;
  if (!ui::begin(sys)) {
    say("[ui] not a system app\n");
    return -1;
  }
  const ArcSystemState st = ui::state();
  say("[ui] permissions %u wifi %d language %d\n", unsigned(ui::api().permissions), st.wifi, st.language);

  char cut[12];
  sys->text->use(sys->text->font(ui::look().font));
  say("[ui] fit '%s'\n", ui::fit("Привіт, світе", 1000, cut, sizeof cut));

  int sel = 0;
  const ui::List menu{"UI test", nullptr, count, row, adjust};
  for (;;) {
    const int choice = ui::list(menu, sel);
    if (choice == ui::kBack) break;
    say("[ui] chose %d\n", choice);
    int at = 0;
    switch (choice) {
      case OWN: {
        const int r = ui::list({"Same list", nullptr, [](void *) { return 30; }, longRow, nullptr, message}, at);
        say("[ui] own %d\n", r);
        const char *buttons[] = {"One", "Two"};
        say("[ui] own dialog %d\n", ui::dialog("Dialog", "Some words that need more than one line here", buttons, 2));
        break;
      }
      case TILES:
        tiles();
        say("[ui] tiles\n");
        break;
      case CONFIRM: say("[ui] confirm %d\n", ui::confirm("Sure?", "Delete everything?")); break;
      case KEYBOARD: {
        const bool ok = ui::keyboard("Name", "Name", name, sizeof name, ui::kCyrillic | ui::kKeep);
        say("[ui] name %d '%s'\n", ok, name);
        break;
      }
      case PASSWORD: {
        char password[16] = "unchanged";
        const bool ok = ui::keyboard("Wi-Fi", "Password", password, sizeof password, ui::kHidden);
        say("[ui] password %d '%s'\n", ok, password);
        break;
      }
      case WORK:
        for (int i = 0; i <= 100 && !ui::closing(); i += 5) {
          sys->core->next_frame();
          ui::working("Installing", "Дуже довга назва того, що встановлюється", i);
        }
        break;
      case NETWORK: ui::wifi(); break;
    }
  }
  say("[ui] done, closing %d\n", ui::closing());
  return 0;
}
