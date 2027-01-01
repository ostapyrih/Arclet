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

uint8_t presence(const char *status) {
  return !strcmp(status, "online") || !strcmp(status, "playing") ? 11 : !strcmp(status, "away") || !strcmp(status, "dnd") ? 9 : 5;
}

// "Playing Snake", "Online", "Request".
const char *doing(const ArcIdItem &item, char *out, size_t size) {
  const char *what = label(*item.status ? item.status : item.state);
  const bool game = !strcmp(item.status, "playing") && *item.game && !ui::look().compact;
  snprintf(out, size, game ? "%s %s" : "%s", what, item.game);
  return out;
}

// ---------------- a list that comes in pages: the items, "More", rows after it
struct Page {
  ArcIdAnswer answer;
  const char *const *after;  // labels under the items
  int below;
  bool games;                // dates and games instead of people
  int more() const { return answer.next ? int(answer.items) : -1; }
  int rest() const { return int(answer.items) + (answer.next != 0); }  // where `after` starts

  static int count(void *p) {
    const auto &l = *static_cast<Page *>(p);
    return l.rest() + l.below;
  }
  static void row(void *p, int i, ui::Row &r) {
    const auto &l = *static_cast<Page *>(p);
    ArcIdItem item;
    if (i < int(l.answer.items) && api().id_item(uint32_t(i), &item)) {
      if (l.games) {
        // The date part of an ISO time; the SDK's printf has no precision for %s.
        const char *at = item.at ? item.at : "";
        size_t n = 0;
        for (; n < 10 && at[n]; ++n) r.text[n] = at[n];
        r.text[n] = 0;
        r.label = item.game, r.value = strlen(r.text) == 10 ? r.text + 5 : r.text;
        return;
      }
      r.label = item.nick;
      doing(item, r.text, sizeof r.text);
      if (ui::look().compact) r.value = r.text;
      else r.sub = r.text, r.dot = presence(item.status);
      return;
    }
    r.more = true;
    r.label = i == l.more() ? tr("More", "Далі") : l.after[i - l.rest()];
  }
  static void art(void *p, int i, int x, int y, int size) {
    const auto &l = *static_cast<Page *>(p);
    ArcIdItem item;
    if (i < int(l.answer.items)) {
      if (api().id_item(uint32_t(i), &item)) ui::avatar(item.avatar, item.nick, x, y, size);
    } else {
      ui::icon(i == l.more() ? ui::kFriends : i == l.rest() ? ui::kPlayer : ui::kId, x + 6, y + 7, 1, ui::look().dim);
    }
  }
  int show(const char *title, int &selected) {
    ui::List list{title, this, count, row, nullptr, nullptr, tr("Nothing here yet", "Тут поки порожньо")};
    if (!games) list.tall = true, list.art = art, list.art_size = 24, list.verb = tr("profile", "профіль");
    return ui::list(list, selected);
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
      const int i = page.show(label(kind), selected);
      if (i == ui::kBack) return;
      if (i == page.more()) break;
      ArcIdItem item;
      if (api().id_item(uint32_t(i), &item)) ui::notice(nick, page.games ? item.game : item.nick);
    }
    cursor = page.answer.next;
  }
}

// ---------------- one person
struct Person {
  char nick[24], state[16], status[16], avatar[145], doing[64];
  const char *actions[8];
  int count;
};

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
  doing(item, p.doing, sizeof p.doing);
  p.count = actionsFor(p.state, p.actions);
  ui::List list{tr("Profile", "Профіль"), &p, [](void *ctx) { return static_cast<Person *>(ctx)->count; },
                [](void *ctx, int i, ui::Row &r) {
                  r.label = label(static_cast<Person *>(ctx)->actions[i]), r.more = true;
                }};
  list.card = [](void *ctx, ui::Card &c) {
    const Person &who = *static_cast<Person *>(ctx);
    c.title = who.nick, c.line1 = who.doing, c.art = 24;
    c.tone1 = presence(who.status) == 11 ? ui::kGood : ui::kPlain;
  };
  list.art = [](void *ctx, int i, int x, int y, int size) {
    const Person &who = *static_cast<Person *>(ctx);
    if (i < 0) ui::avatar(who.avatar, who.nick, x, y, size);
  };
  list.art_size = 0;
  int selected = 0;
  while (!ui::closing()) {
    const int i = ui::list(list, selected);
    if (i == ui::kBack) return false;
    const char *action = p.actions[i];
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
    const char *after[] = {tr("Find by nick", "Пошук за ніком"), tr("My profile", "Мій профіль")};
    Page page = {{}, after, 2, false};
    if (!ask(page.answer, "contacts", "", "", cursor)) return;
    const int i = page.show(title(), selected);
    char nick[24] = "";
    ArcIdItem item;
    if (i == ui::kBack) {
      if (!cursor) return;
      cursor = 0, selected = 0;  // from a later page: the first one
    } else if (i == page.more()) {
      cursor = page.answer.next, selected = 0;
    } else if (i == page.rest()) {
      if (ui::keyboard(title(), tr("Nick", "Нік"), nick, 21) && *nick && profile(nick)) return;
    } else if (i > page.rest()) {
      if (profile("")) return;
    } else if (api().id_item(uint32_t(i), &item)) {
      snprintf(nick, sizeof nick, "%s", item.nick);
      if (profile(nick)) return;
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
