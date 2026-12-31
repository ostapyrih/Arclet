// Friends (spec 6.5): the contacts of the active player's Arclet ID, requests, profiles and
// this player's own status. Messages are the Chat app's.
#include <stdio.h>
#include <string.h>

#include "system/ask.h"

namespace friends {
namespace {
namespace ui = arc::ui;
using ui::tr;

const ArcSystemApi &api() { return ui::api(); }
const char *title() { return tr("Friends", "Друзі"); }

const char *label(const char *key) {
  static const struct { const char *key, *en, *uk; } words[] = {
    {"online", "Online", "Онлайн"}, {"playing", "Playing", "У грі"}, {"away", "Away", "Відійшов"},
    {"offline", "Offline", "Офлайн"}, {"invisible", "Invisible", "Невидимий"},
    {"dnd", "Do not disturb", "Не турбувати"}, {"incoming", "Request", "Запит"},
    {"outgoing", "Sent", "Надіслано"}, {"blocked", "Blocked", "Заблоковано"},
    {"request", "Add friend", "Додати в друзі"}, {"accept", "Accept", "Прийняти"},
    {"reject", "Reject", "Відхилити"}, {"cancel", "Cancel request", "Скасувати запит"},
    {"remove", "Unfriend", "Видалити з друзів"}, {"block", "Block", "Заблокувати"},
    {"unblock", "Unblock", "Розблокувати"}, {"report", "Report", "Скарга"}, {"chat", "Chat", "Чат"},
    {"contacts", "Friends", "Друзі"}, {"activity", "Recent games", "Історія ігор"},
    {"status", "Status", "Статус"}, {"avatar", "Avatar", "Аватар"},
  };
  for (const auto &w : words)
    if (!strcmp(key, w.key)) return tr(w.en, w.uk);
  return key;
}

bool ask(ArcIdAnswer &answer, const char *action, const char *nick = "", const char *text = "", uint64_t cursor = 0) {
  ArcIdRequest r = {};
  r.op = ARC_ID_SOCIAL;
  r.action = action, r.nick = nick, r.text = text, r.cursor = cursor;
  return ui::ask(r, answer);
}

// ---------------- a list that comes in pages: rows before it, the items, "More"
struct Page {
  ArcIdAnswer answer;
  const char *const *before;  // labels above the items
  int above;
  bool games;                 // dates and games instead of people
  static int count(void *p) {
    const auto &l = *static_cast<Page *>(p);
    return l.above + int(l.answer.items) + (l.answer.next != 0) + 1;
  }
  static void row(void *p, int i, ui::Row &r) {
    const auto &l = *static_cast<Page *>(p);
    ArcIdItem item;
    if (i < l.above) r.label = l.before[i], r.value = ">";
    else if (api().id_item(uint32_t(i - l.above), &item)) {
      if (l.games) {
        // The date part of an ISO time; the SDK's printf has no precision for %s.
        const char *at = item.at ? item.at : "";
        size_t n = 0;
        for (; n < 10 && at[n]; ++n) r.text[n] = at[n];
        r.text[n] = 0;
        r.label = item.game, r.value = strlen(r.text) == 10 ? r.text + 5 : r.text;
      } else {
        r.label = item.nick, r.value = label(*item.status ? item.status : item.state);
      }
    } else if (l.answer.next && i == count(p) - 2) r.label = tr("More", "Далі");
    else r.label = tr("Back", "Назад");
  }
};

// What a friend plays, or who a friend's friends are.
void inspect(const char *nick, const char *kind) {
  uint64_t cursor = 0;
  for (;;) {
    Page page = {{}, nullptr, 0, !strcmp(kind, "activity")};
    if (!ask(page.answer, kind, nick, "", cursor)) return;
    int selected = 0;
    for (;;) {
      const int i = ui::list({label(kind), &page, Page::count, Page::row}, selected);
      ArcIdItem item;
      if (i != ui::kBack && api().id_item(uint32_t(i), &item)) {
        ui::notice(nick, page.games ? item.game : item.nick);
        continue;
      }
      if (i == ui::kBack || !page.answer.next || i != Page::count(&page) - 2) return;
      cursor = page.answer.next;
      break;
    }
  }
}

// ---------------- one person
struct Person {
  char nick[24], state[16], status[16], avatar[145], game[49];
};

void portrait(const Person &p) {
  const ArcSys &s = ui::system();
  const auto &look = ui::look();
  const bool drawn = strlen(p.avatar) == 144;
  const int seed = strlen(p.avatar) == 1 ? p.avatar[0] - '0' : 0, scale = look.compact ? 3 : 7;
  while (!ui::closing()) {
    s.core->next_frame();
    if ((ui::navigation() & (ARC_BTN_A | ARC_BTN_B)) || ui::touch().tap) return;
    ui::frame(p.nick);
    for (int y = 0; y < 12; y++) {
      for (int x = 0; x < 12; x++) {
        int color = 1;
        if (drawn) {
          const char c = p.avatar[y * 12 + x];
          color = c <= '9' ? c - '0' : c - 'a' + 10;
        } else if (x && x < 11 && y && y < 11 && (((x < 6 ? x : 11 - x) + 1) * 13 + (y + 1) * 7 + seed * 3) % 11 < 6) {
          color = 8 + seed;
        }
        if (look.mono) color = color >= 6 ? 7 : 0;
        s.gfx->fill_rect((look.w - 12 * scale) / 2 + x * scale, look.bar_h + y * scale, scale, scale, uint32_t(color));
      }
    }
    char line[80], fitted[80];
    snprintf(line, sizeof line, "%s %s", label(p.status), p.game);
    s.text->use(s.text->font(look.small));
    s.text->draw(ui::fit(line, look.w - 4, fitted, sizeof fitted), look.w / 2, look.h - look.small->h - 1, look.fg,
                ARC_ALIGN_CENTER);
    s.text->use(s.text->font(look.font));
    s.gfx->end_frame();
  }
}

// What can be done with this person, by how they are connected to the player.
int actionsFor(const char *state, const char *out[8]) {
  static const struct { const char *state, *actions[5]; } table[] = {
    {"self", {"status", "avatar", "activity"}},
    {"friend", {"chat", "activity", "contacts", "remove"}},
    {"none", {"request"}},
    {"incoming", {"accept", "reject"}},
    {"outgoing", {"cancel"}},
  };
  int n = 0;
  for (const auto &t : table)
    if (!strcmp(state, t.state))
      while (n < 5 && t.actions[n]) out[n] = t.actions[n], n++;
  if (!strcmp(state, "self")) return n;
  out[n++] = strcmp(state, "blocked") ? "block" : "unblock";
  out[n++] = "report";
  return n;
}

// True = the app ends: Chat opens.
bool profile(const char *who) {
  static Person p;
  ArcIdAnswer answer;
  ArcIdItem item;
  if (!ask(answer, "profile", who) || !api().id_item(0, &item)) return false;
  snprintf(p.nick, sizeof p.nick, "%s", item.nick);
  snprintf(p.state, sizeof p.state, "%s", item.state);
  snprintf(p.status, sizeof p.status, "%s", item.status);
  snprintf(p.avatar, sizeof p.avatar, "%s", item.avatar);
  snprintf(p.game, sizeof p.game, "%s", item.game);
  portrait(p);
  const char *actions[8], *labels[8];
  const int n = actionsFor(p.state, actions);
  int selected = 0;
  while (!ui::closing()) {
    for (int i = 0; i < n; i++) labels[i] = label(actions[i]);
    const int i = ui::choose(p.nick, labels, n, selected);
    if (i == ui::kBack) return false;
    selected = i;
    const char *action = actions[i];
    char value[145] = "";
    if (!strcmp(action, "chat")) {
      api().launch_with("chat", p.nick);
      return true;
    }
    if (!strcmp(action, "activity") || !strcmp(action, "contacts")) {
      inspect(p.nick, action);
      continue;
    }
    if (!strcmp(action, "status")) {
      static const char *const modes[] = {"online", "away", "dnd", "invisible", "offline"};
      const char *names[5];
      for (int m = 0; m < 5; m++) names[m] = label(modes[m]);
      const int m = ui::choose(label(action), names, 5);
      if (m == ui::kBack) continue;
      strcpy(value, modes[m]);
    } else if (!strcmp(action, "avatar")) {
      static const char *const numbers[] = {"1", "2", "3", "4", "5", "6"};
      const int a = ui::choose(label(action), numbers, 6);
      if (a == ui::kBack) continue;
      value[0] = char('0' + a);
    } else if (!strcmp(action, "report")) {
      if (!ui::keyboard(p.nick, label(action), value, sizeof value, ui::kCyrillic) || !*value) continue;
    } else {
      char question[48];
      snprintf(question, sizeof question, "%s?", label(action));
      if (!ui::confirm(p.nick, question)) continue;
    }
    if (ask(answer, action, p.nick, value)) ui::notice(p.nick, "OK");
    return false;
  }
  return false;
}

void run() {
  uint64_t cursor = 0;
  int selected = 0;
  while (!ui::closing()) {
    const char *before[] = {tr("My profile", "Мій профіль"), tr("Find by nick", "Пошук за ніком")};
    Page page = {{}, before, 2, false};
    if (!ask(page.answer, "contacts", "", "", cursor)) return;
    const int i = ui::list({title(), &page, Page::count, Page::row}, selected);
    char nick[24] = "";
    ArcIdItem item;
    if (i == 0) {
      if (profile("")) return;
    } else if (i == 1) {
      if (ui::keyboard(title(), tr("Nick", "Нік"), nick, 21) && *nick && profile(nick)) return;
    } else if (i != ui::kBack && api().id_item(uint32_t(i - 2), &item)) {
      snprintf(nick, sizeof nick, "%s", item.nick);
      if (profile(nick)) return;
    } else if (i != ui::kBack && page.answer.next && i == Page::count(&page) - 2) {
      cursor = page.answer.next, selected = 2;
    } else {
      if (!cursor) return;
      cursor = 0, selected = 0;  // "Back" from a later page: the first one
    }
  }
}

}  // namespace
}  // namespace friends

extern "C" int game_main(const ArcSys *sys) {
  if (!arc::ui::begin(sys) || arc::ui::api().hdr.size < sizeof(ArcSystemApi)) return -1;
  if (arc::ui::signedIn(friends::title())) friends::run();
  return 0;
}
