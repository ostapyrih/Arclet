// Players (spec 6.5): who plays, a shelf of faces. The active player has a page of their own:
// achievements, Arclet ID, the name, deleting the profile.
#include <stdio.h>
#include <string.h>

#include "system/ask.h"
#include "system/covers.h"

namespace players {
namespace {
namespace ui = arc::ui;
using ui::tr;

const ArcSystemApi &api() { return ui::api(); }
const char *title() { return tr("Players", "Гравці"); }

struct {
  ArcPlayers now;
  uint8_t slots[ARC_PLAYERS_MAX + 1];  // the last one may be kAdd
  int count;
} menu;
constexpr uint8_t kAdd = ARC_PLAYERS_MAX;

bool linked(int slot) { return menu.now.linked >> slot & 1; }
const char *active() { return menu.now.names[menu.now.active]; }

void load() {
  api().players(&menu.now);
  menu.count = 0;
  for (int i = 0; i < int(ARC_PLAYERS_MAX); i++)
    if (*menu.now.names[i]) menu.slots[menu.count++] = uint8_t(i);
  if (menu.now.count < ARC_PLAYERS_MAX) menu.slots[menu.count++] = kAdd;
}

void picture(void *, int i, int x, int y, int size) {
  const int slot = menu.slots[i];
  if (slot != kAdd) return ui::face(menu.now.names[slot], x, y, size);
  const ui::Look &l = ui::look();
  const auto &gfx = *ui::system().gfx;
  const int arm = size / 4, thick = size / 12 + 1;
  if (l.mono) ui::outline(x, y, size, size, 1, l.fg, l.bg);
  else gfx.fill_rect(x, y, size, size, l.panel);
  gfx.fill_rect(x + size / 2 - arm, y + (size - thick) / 2, 2 * arm, thick, l.accent);
  gfx.fill_rect(x + (size - thick) / 2, y + size / 2 - arm, thick, 2 * arm, l.accent);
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

// ---------------- the active player's page. True: the player is gone.
bool profile(const ui::Spot &from) {
  enum { AWARDS, ACCOUNT, NAME, ERASE, ACTIONS };
  static ui::GamePage view;
  static ui::Face face;
  const ui::Action actions[ACTIONS] = {{tr("Awards", "Нагороди"), ui::kAward},
                                       {"Arclet ID", ui::kId},
                                       {tr("Rename", "Змінити ім’я"), ui::kPen},
                                       {tr("Delete profile", "Видалити"), ui::kReset}};
  face.person = true, face.glow = ui::look().accent;
  int earned = 0;
  const int all = int(api().awards_load());
  ArcAward award;
  for (int i = 0; i < all; i++) earned += api().award(uint32_t(i), &award) && award.progress >= award.goal;
  view.begin(from);
  int selected = 0;
  while (!ui::closing()) {
    ui::system().core->next_frame();
    load();
    snprintf(face.title, sizeof face.title, "%s", active());
    const bool signedIn = linked(menu.now.active);
    snprintf(face.line[0], sizeof face.line[0], "%s", signedIn ? "Arclet ID" : tr("On this console", "Лише на консолі"));
    face.tone[0] = signedIn ? ui::kGood : ui::kPlain;
    snprintf(face.line[1], sizeof face.line[1], tr("Achievements: %d", "Досягнень: %d"), earned);
    uint32_t nav = ui::navigation();
    if (nav & ARC_BTN_B) return false;
    view.move(nav, ACTIONS, selected);
    if (!(nav & ARC_BTN_A)) {
      view.draw(tr("Player", "Гравець"), face, actions, ACTIONS, selected);
      continue;
    }
    switch (selected) {
      case AWARDS: awardsScreen(); break;
      case ACCOUNT: api().launch_with("arclet-id", ""); return true;
      case NAME:
        if (signedIn) ui::notice(active(), tr("This name comes from\nArclet ID.", "Це ім’я\nз Arclet ID."));
        else typeName(false);
        break;
      case ERASE:
        if (erase()) return true;
        break;
    }
  }
  return false;
}

void run() {
  const ui::Look &l = ui::look();
  ui::Shelf shelf;
  load();
  int selected = 0;
  while (menu.slots[selected] != menu.now.active) ++selected;
  shelf.jump(selected);
  const int big = ui::Shelf::big(), middle = l.bar_h + big / 2 + (l.compact ? 1 : 8);
  while (!ui::closing()) {
    ui::system().core->next_frame();
    load();
    uint32_t nav = ui::navigation();
    if (nav & ARC_BTN_B) return;
    selected += shelf.move(nav, middle);
    if (selected >= menu.count) selected = menu.count - 1;
    if (selected < 0) selected = 0;
    const int slot = menu.slots[selected];
    if (nav & ARC_BTN_A) {
      if (slot == kAdd) {
        if (typeName(true)) return;
      } else if (slot != menu.now.active) {
        api().player_select(uint32_t(slot));
        return;  // to the home screen of this player
      } else if (profile({(l.w - big) / 2, middle - big / 2, big})) {
        return;
      }
      continue;
    }
    ui::frame(title());
    if (!l.mono) ui::glowLines(l.bar_h, big + 14, slot == menu.now.active ? l.accent : 13);
    shelf.draw(selected, menu.count, middle, nullptr, picture);
    const int y = middle + big / 2 + (l.compact ? 0 : 10);
    const bool now = slot == menu.now.active;
    ui::system().text->draw(slot == kAdd ? tr("New player", "Новий гравець") : menu.now.names[slot], l.w / 2, y, l.fg, ARC_ALIGN_CENTER);
    if (!l.compact && slot != kAdd)
      ui::small(now ? tr("Playing now", "Зараз грає") : linked(slot) ? "Arclet ID" : tr("On this console", "Лише на консолі"), l.w / 2,
                y + 13, now ? l.good : l.dim, ARC_ALIGN_CENTER);
    ui::footer(ui::hints(slot == kAdd ? tr("add", "додати") : now ? tr("profile", "профіль") : tr("play", "грати")));
    ui::system().gfx->end_frame();
  }
}

}  // namespace
}  // namespace players

extern "C" int game_main(const ArcSys *sys) {
  if (!arc::ui::begin(sys) || arc::ui::api().hdr.size < sizeof(ArcSystemApi)) return -1;
  players::run();
  return 0;
}
