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

enum { PLAYER = 0, ADD = ARC_PLAYERS_MAX, AWARDS, ACCOUNT, RENAME, ERASE, TAGS };  // PLAYER + slot
struct {
  ArcPlayers now;
  uint8_t tags[TAGS];
  int count;
} menu;

bool linked(int slot) { return menu.now.linked >> slot & 1; }
const char *active() { return menu.now.names[menu.now.active]; }

int count(void *) {
  api().players(&menu.now);
  menu.count = 0;
  for (int i = 0; i < int(ARC_PLAYERS_MAX); i++)
    if (*menu.now.names[i]) menu.tags[menu.count++] = uint8_t(PLAYER + i);
  for (int tag = ADD; tag < TAGS; tag++)
    if (tag != ADD || menu.now.count < ARC_PLAYERS_MAX) menu.tags[menu.count++] = uint8_t(tag);
  return menu.count;
}

void row(void *, int i, ui::Row &r) {
  const int tag = menu.tags[i];
  r.more = tag >= ADD;
  switch (tag) {
    case ADD: r.label = tr("Add player", "Додати гравця"); break;
    case ACCOUNT: r.label = "Arclet ID"; break;
    case RENAME: r.label = tr("Rename", "Змінити ім’я"); break;
    case AWARDS: r.label = tr("Achievements", "Досягнення"); break;
    case ERASE: r.label = tr("Delete profile", "Видалити профіль"); break;
    default:
      r.label = menu.now.names[tag];
      if (tag == menu.now.active) r.value = tr("Active", "Активний"), r.tone = ui::kGood;
      else r.value = linked(tag) ? "ID" : tr("Local", "Локальний");
  }
}

void picture(void *, int i, int x, int y, int size) {
  const int tag = menu.tags[i];
  static const uint8_t icons[] = {ui::kPlayer, ui::kPlay, ui::kId, ui::kSettings, ui::kReset};
  if (tag >= ADD) ui::icon(icons[tag - ADD], x, y + 1, 1, ui::look().dim);
  else ui::avatar("", menu.now.names[tag], x, y, size);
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
int awardCount(void *) { return awards; }
void awardRow(void *, int i, ui::Row &r) {
  ArcAward a;
  if (!api().award(uint32_t(i), &a)) return;
  r.more = true;
  // An unearned local record does not carry its current Store visibility.
  // Show its title/progress only in details after the service says it is visible.
  if (a.progress < a.goal) {
    r.label = tr("Locked achievement", "Нездобуте досягнення");
    return;
  }
  r.label = a.title;
  snprintf(r.text, sizeof r.text, "%u/%u", unsigned(a.progress), unsigned(a.goal));
  r.value = r.text, r.tone = ui::kGood;
}

int hexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

bool decodeBadge(const char *text, uint8_t *out, size_t count) {
  if (!text || strlen(text) != 2 * count) return false;
  for (size_t i = 0; i < count; ++i) {
    const int hi = hexNibble(text[2*i]), lo = hexNibble(text[2*i+1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = uint8_t((hi << 4) | lo);
  }
  return true;
}

void awardDetails(uint32_t index, const ArcAward &a) {
  const auto &look = ui::look();
  const auto &sys = ui::system();
  const bool earned = a.progress >= a.goal;
  const int iconSize = look.mono ? 16 : 32;
  uint8_t bitmap[512];   // one selected Color badge (Mono uses 32 bytes)
  bool drawn = false, hidden = !earned, pending = false;
  ArcPlayers profiles{};
  api().players(&profiles);
  if ((profiles.linked & (1u << profiles.active)) && ui::state().wifi == ARC_WIFI_CONNECTED) {
    ArcIdRequest q{};
    q.op = ARC_ID_AWARD_ART;
    q.cursor = index;
    pending = api().id_request(&q) != 0;
  }
  char progress[26];
  snprintf(progress, sizeof progress, "%u/%u", unsigned(a.progress), unsigned(a.goal));
  while (!ui::closing()) {
    sys.core->next_frame();
    if (ui::closing() || (ui::navigation() & (ARC_BTN_A | ARC_BTN_B)) || ui::touch().tap) return;
    if (pending) {
      ArcIdAnswer response{};
      api().id_answer(&response);
      if (response.state == ARC_ID_DONE) {
        pending = false;
        if (response.status == 200) {
          if (!strcmp(response.operation, "visible")) {
            hidden = false;
            drawn = decodeBadge(response.code, bitmap, look.mono ? 32 : 512);
          } else if (!strcmp(response.operation, "hidden")) hidden = true;
        }
      }
    }
    ui::frame(a.game);
    const int edge = look.compact ? 1 : 6, x = look.pad + edge, y = look.bar_h + 4 + edge;
    if (!look.compact) ui::box(look.pad, look.bar_h + 4, look.w - 2 * look.pad, iconSize + 2 * edge, 1, look.panel);
    ui::outline(x - 1, y - 1, iconSize + 2, iconSize + 2, 2, earned ? look.accent : look.dim, look.bg);
    if (drawn && !hidden) {
      // Locked non-secret Color badges use the same bitmap with a gray palette.
      static constexpr uint8_t gray[16] = {0,5,5,5,5,5,6,7,5,6,7,6,6,6,6,7};
      for (int i = 0; i < iconSize * iconSize; ++i) {
        uint8_t ink = look.mono ? ((bitmap[i/8] >> (7-i%8)) & 1 ? 7 : 0)
                               : (bitmap[i/2] >> (4*(1-i%2))) & 15;
        if (!look.mono && !earned) ink = gray[ink];
        sys.gfx->pixel(x + i%iconSize, y + i/iconSize, ink);
      }
    } else {
      sys.text->use(sys.text->font(look.font));
      sys.text->draw(hidden ? "?" : earned ? "+" : "-", x + iconSize / 2,
                    y + (iconSize - look.font->h) / 2, look.fg, ARC_ALIGN_CENTER);
    }
    const int tx = x + iconSize + 6;
    char fitted[96];
    sys.text->use(sys.text->font(look.font));
    sys.text->draw(ui::fit(hidden ? tr("Locked achievement", "Нездобуте досягнення") : a.title,
                          look.w - tx - look.pad - edge, fitted, sizeof fitted), tx, y, look.fg, ARC_ALIGN_LEFT);
    sys.text->use(sys.text->font(look.small));
    if (!hidden) sys.text->draw(progress, tx, y + look.font->h + 3, earned ? look.good : look.dim, ARC_ALIGN_LEFT);
    else if (pending) sys.text->draw(tr("Loading…", "Зачекай…"), tx, y + look.font->h + 3, look.dim, ARC_ALIGN_LEFT);
    sys.text->use(sys.text->font(look.font));
    ui::footer(ui::hints(nullptr));
    sys.gfx->end_frame();
  }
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
    awardDetails(uint32_t(i), a);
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
  ui::List list{title(), nullptr, count, row};
  list.art = picture, list.art_size = 12;
  for (;;) {
    const int i = ui::list(list, selected);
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
      default:
        api().player_select(uint32_t(tag));
        return;  // to the home screen of this player
    }
  }
}

}  // namespace
}  // namespace players

extern "C" int game_main(const ArcSys *sys) {
  if (!arc::ui::begin(sys) || arc::ui::api().hdr.size < sizeof(ArcSystemApi)) return -1;
  players::run();
  return 0;
}
