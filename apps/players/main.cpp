// Players (spec 6.5): who plays, their names and achievements, deleting a profile.
#include <stdio.h>
#include <string.h>

#include "system/ask.h"

namespace players {
namespace {
namespace ui = arc::ui;
using ui::tr;

const ArcSystemApi &api() { return ui::api(); }
const char *title() { return tr("Players", "Гравці"); }

enum { PLAYER = 0, ADD = ARC_PLAYERS_MAX, ACCOUNT, RENAME, AWARDS, ERASE, BACK };  // PLAYER + slot
struct {
  ArcPlayers now;
  uint8_t tags[ARC_PLAYERS_MAX + 6];
  int count;
} menu;

bool linked(int slot) { return menu.now.linked >> slot & 1; }
const char *active() { return menu.now.names[menu.now.active]; }

int count(void *) {
  api().players(&menu.now);
  menu.count = 0;
  for (int i = 0; i < int(ARC_PLAYERS_MAX); i++)
    if (*menu.now.names[i]) menu.tags[menu.count++] = uint8_t(PLAYER + i);
  for (int tag = ADD; tag <= BACK; tag++)
    if (tag != ADD || menu.now.count < ARC_PLAYERS_MAX) menu.tags[menu.count++] = uint8_t(tag);
  return menu.count;
}

void row(void *, int i, ui::Row &r) {
  const int tag = menu.tags[i];
  switch (tag) {
    case ADD: r.label = tr("Add player", "Додати гравця"); break;
    case ACCOUNT: r.label = "Arclet ID", r.value = ">"; break;
    case RENAME:
      r.label = tr("Rename", "Змінити ім’я");
      if (linked(menu.now.active)) r.value = "Arclet ID";
      break;
    case AWARDS: r.label = tr("Achievements", "Досягнення"), r.value = ">"; break;
    case ERASE: r.label = tr("Delete profile", "Видалити профіль"), r.value = active(); break;
    case BACK: r.label = tr("Back", "Назад"); break;
    default:
      r.label = menu.now.names[tag];
      r.value = tag == menu.now.active ? (linked(tag) ? "ID *" : "*") : linked(tag) ? "ID" : "";
  }
}

// True = saved.
bool typeName(bool add) {
  char name[ARC_PLAYER_NAME_MAX + 1] = "";
  if (!ui::keyboard(add ? tr("Add player", "Додати гравця") : active(), tr("Name", "Ім’я"), name, sizeof name)) return false;
  if (add ? api().player_add(name) : api().player_rename(name)) return true;
  if (!ui::closing()) ui::notice(title(), tr("Invalid or duplicate name.", "Некоректне або зайняте ім’я."));
  return false;
}

// ---------------- achievements
int awards;
int awardCount(void *) { return awards + 1; }
void awardRow(void *, int i, ui::Row &r) {
  ArcAward a;
  if (!api().award(uint32_t(i), &a)) {
    r.label = tr("Back", "Назад");
    return;
  }
  r.label = a.title;
  snprintf(r.text, sizeof r.text, "%u/%u", unsigned(a.progress), unsigned(a.goal));
  r.value = r.text;
}
void awardsScreen() {
  const char *name = tr("Achievements", "Досягнення");
  awards = int(api().awards_load());
  if (!awards) return ui::notice(name, tr("No achievements yet", "Поки порожньо"));
  int selected = 0;
  for (;;) {
    const int i = ui::list({name, nullptr, awardCount, awardRow}, selected);
    ArcAward a;
    if (i == ui::kBack || !api().award(uint32_t(i), &a)) return;
    char text[96];
    snprintf(text, sizeof text, "%s\n%u/%u", a.title, unsigned(a.progress), unsigned(a.goal));
    ui::notice(a.game, text);
  }
}

// ---------------- deleting a profile
// Unlinks it from Arclet ID first; an owner hands the console over to somebody else.
bool detach(const char *name) {
  ArcIdRequest request = {};
  ArcIdAnswer answer;
  request.op = ARC_ID_LINKS;
  if (!ui::ask(request, answer)) return false;
  const bool known = *answer.nick;
  static char heir[32];
  heir[0] = 0;
  if (answer.owner && answer.items) {
    const char *nicks[8];
    int n = 0;
    ArcIdItem item;
    while (n < 8 && api().id_item(uint32_t(n), &item)) nicks[n++] = item.nick;
    const int i = ui::choose(tr("New owner", "Новий власник"), nicks, n);
    if (i == ui::kBack) return false;
    snprintf(heir, sizeof heir, "%s", nicks[i]);
    if (!ui::confirm(heir, tr("Transfer ownership?", "Передати консоль?"))) return false;
  }
  if (!ui::confirm(name, tr("Erase profile and all local data?", "Стерти профіль і всі локальні дані?"))) return false;
  if (!known) return true;
  request.op = ARC_ID_DETACH;
  request.nick = heir;
  return ui::ask(request, answer);
}

bool erase() {
  const char *what = tr("Delete profile", "Видалити профіль");
  char name[32];
  snprintf(name, sizeof name, "%s", active());
  if (!api().player_can_erase()) {
    if (!ui::closing()) ui::notice(what, tr("Insert save SD card", "Встав SD із сейвами"));
    return false;
  }
  if (menu.now.attached ? !detach(name)
                        : !ui::confirm(name, tr("Erase profile and all local data?", "Стерти профіль і всі локальні дані?")))
    return false;
  ui::working(what, tr("One moment...", "Зачекай..."), -1);
  if (api().player_erase()) return true;
  if (!ui::closing()) ui::notice(what, tr("Could not save the profile.", "Не вдалося зберегти профіль."));
  return false;
}

void run() {
  count(nullptr);
  int selected = 0;
  while (menu.tags[selected] != menu.now.active) ++selected;
  for (;;) {
    const int i = ui::list({title(), nullptr, count, row}, selected);
    if (i == ui::kBack) return;
    switch (const int tag = menu.tags[i]) {
      case ADD:
        if (typeName(true)) return;
        break;
      case ACCOUNT: return api().launch_with("arclet-id", "");
      case RENAME:
        if (linked(menu.now.active)) {
          ui::notice(active(), tr("This name comes from\nArclet ID.", "Це ім’я\nз Arclet ID."));
        } else {
          typeName(false);
        }
        break;
      case AWARDS: awardsScreen(); break;
      case ERASE:
        if (erase()) return;
        break;
      case BACK: return;
      default:
        api().player_select(uint32_t(tag));
        return;  // to the home screen of this player
    }
  }
}

}  // namespace
}  // namespace players

extern "C" int game_main(const SystemApi *sys) {
  if (!arc::ui::begin(sys) || arc::ui::api().size < sizeof(ArcSystemApi)) return -1;
  players::run();
  return 0;
}
