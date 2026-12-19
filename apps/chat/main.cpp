// Chat (spec 6.5): messages between the active player and their Arclet ID friends. Opened
// from the home screen it lists the friends; opened by the Friends app it shows one of them.
#include <stdio.h>
#include <string.h>

#include "system/ask.h"

namespace chat {
namespace {
namespace ui = arc::ui;
using ui::tr;

constexpr size_t kMessage = 145;  // 144 bytes: the server's limit

const ArcSystemApi &api() { return ui::api(); }
const char *title() { return tr("Chat", "Чат"); }

void prepare(ArcIdRequest &r, const char *action, const char *nick, const char *text, uint64_t cursor) {
  r = {};
  r.op = ARC_ID_SOCIAL;
  r.action = action, r.nick = nick, r.text = text, r.cursor = cursor;
}
bool ask(ArcIdAnswer &answer, const char *action, const char *nick = "", const char *text = "", uint64_t cursor = 0) {
  ArcIdRequest r;
  prepare(r, action, nick, text, cursor);
  return ui::ask(r, answer);
}

// ---------------- text
const struct { const char *emoji, *shown; } kEmoji[] = {
  {"👋", "[Hi]"}, {"👍", "[OK]"}, {"❤️", "<3"}, {"😂", ":D"}, {"🎮", "[Game]"}, {"🔥", "[Fire]"}};

// The console's font has no emoji.
void readable(const char *in, char *out, size_t size) {
  size_t n = 0;
  while (*in && n + 8 < size) {
    const char *shown = nullptr;
    for (const auto &e : kEmoji)
      if (!strncmp(in, e.emoji, strlen(e.emoji))) shown = e.shown, in += strlen(e.emoji);
    if (!shown) {
      out[n++] = *in++;
      continue;
    }
    strcpy(out + n, shown);
    n += strlen(shown);
  }
  out[n] = 0;
}

// The compact screen has room for two lines above the dialog button.
void read(const ArcIdItem &m) {
  static char text[2 * kMessage + 64];
  if (*m.game) {
    const size_t n = strlen(m.text);  // a lobby code, or nothing
    snprintf(text, sizeof text, "%s%s%s %s", n == 12 || n == 8 ? m.text : "", n == 12 || n == 8 ? " " : "",
             tr("Invite to game", "Запросити до гри"), m.game);
  } else {
    readable(m.text, text, sizeof text);
  }
  const int chars = ui::look().compact ? 16 : 32;
  for (const char *p = text; *p;) {
    char part[4 * 32 + 1];
    size_t n = 0;
    for (int i = 0; i < chars && *p; i++)
      do part[n++] = *p++;
      while ((*p & 0xC0) == 0x80 && n + 1 < sizeof part);
    part[n] = 0;
    const char *button = *p ? tr("More", "Далі") : "OK";
    if (ui::dialog(m.nick, part, &button, 1) == ui::kBack) return;
  }
}

// ---------------- one conversation
struct Talk {
  ArcIdAnswer answer;
  const char *with;
} talk;
enum { WRITE, QUICK, EMOJI, REFRESH, MORE, BACK };

int count(void *) { return int(talk.answer.items) + BACK + (talk.answer.next != 0); }
int action(int row) {
  const int i = row - int(talk.answer.items);
  return i == MORE && !talk.answer.next ? BACK : i;
}
void row(void *, int i, ui::Row &r) {
  static char line[2 * kMessage];
  ArcIdItem m;
  if (api().id_item(uint32_t(i), &m)) {
    strcpy(line, strcmp(m.nick, talk.with) ? "< " : "> ");
    if (*m.game) snprintf(line + 2, sizeof line - 2, "[Game] %s", m.game);
    else readable(m.text, line + 2, sizeof line - 2);
    r.label = line;
    return;
  }
  switch (action(i)) {
    case WRITE: r.label = tr("Write", "Написати"); break;
    case QUICK: r.label = tr("Quick replies", "Швидкі відповіді"); break;
    case EMOJI: r.label = tr("Emoji", "Емодзі"); break;
    case REFRESH: r.label = tr("Refresh", "Оновити"); break;
    case MORE: r.label = tr("More", "Далі"); break;
    case BACK: r.label = tr("Back", "Назад"); break;
  }
}

// What to send; false = nothing.
bool compose(int how, char *text) {
  if (how == WRITE) return ui::keyboard(talk.with, tr("Text", "Текст"), text, kMessage, ui::kCyrillic) && *text;
  if (how == QUICK) {
    const char *quick[] = {tr("Hey!", "Привіт!"), tr("Play?", "Граємо?"), tr("Yes", "Так"), tr("Later", "Пізніше"),
                           tr("Thanks!", "Дякую!")};
    const int i = ui::choose(talk.with, quick, 5);
    if (i != ui::kBack) strcpy(text, quick[i]);
    return i != ui::kBack;
  }
  const char *shown[6];
  for (int i = 0; i < 6; i++) shown[i] = kEmoji[i].shown;
  const int i = ui::choose(talk.with, shown, 6);
  if (i != ui::kBack) strcpy(text, kEmoji[i].emoji);
  return i != ui::kBack;
}

void conversation(const char *nick) {
  talk.with = nick;
  uint64_t cursor = 0;
  while (ask(talk.answer, "history", nick, "", cursor)) {
    ArcIdItem newest;
    if (!cursor && talk.answer.unread && api().id_item(0, &newest)) {
      // Nothing waits for this answer: the messages on screen stay readable until the next one.
      ArcIdRequest seen;
      prepare(seen, "read", nick, "", newest.id);
      api().id_request(&seen);
    }
    int selected = 0;
    for (;;) {
      const int i = ui::list({nick, nullptr, count, row}, selected);
      if (i == ui::kBack) return;
      ArcIdItem m;
      if (api().id_item(uint32_t(i), &m)) {
        read(m);
        continue;
      }
      const int what = action(i);
      if (what == BACK) return;
      if (what == REFRESH || what == MORE) {
        cursor = what == MORE ? talk.answer.next : 0;
        break;
      }
      char text[kMessage] = "";
      if (!compose(what, text)) continue;
      ArcIdAnswer sent;
      if (!ask(sent, "send", nick, text)) return;
      cursor = 0;
      break;
    }
  }
}

// ---------------- the friends to talk to
struct Friends {
  ArcIdAnswer answer;
  uint8_t rows[64];
  int count;
} list;

int friendCount(void *) { return list.count + (list.answer.next != 0) + 1; }
void friendRow(void *, int i, ui::Row &r) {
  ArcIdItem f;
  if (i < list.count && api().id_item(list.rows[i], &f)) {
    r.label = f.nick;
    if (f.unread) {
      snprintf(r.text, sizeof r.text, "%u!", unsigned(f.unread));
      r.value = r.text;
    }
  } else {
    r.label = i == list.count && list.answer.next ? tr("More", "Далі") : tr("Back", "Назад");
  }
}
const char *nobody(void *) { return list.count ? nullptr : tr("No friends here yet.", "Тут ще немає друзів."); }

void run() {
  uint64_t cursor = 0;
  int selected = 0;
  while (ask(list.answer, "contacts", "", "", cursor)) {
    list.count = 0;
    ArcIdItem f;
    for (uint32_t i = 0; i < list.answer.items && list.count < int(sizeof list.rows); i++)
      if (api().id_item(i, &f) && !strcmp(f.state, "friend")) list.rows[list.count++] = uint8_t(i);
    const int i = ui::list({title(), nullptr, friendCount, friendRow, nullptr, nobody}, selected);
    if (i != ui::kBack && i < list.count && api().id_item(list.rows[i], &f)) {
      static char nick[24];
      snprintf(nick, sizeof nick, "%s", f.nick);
      conversation(nick);
    } else if (i != ui::kBack && i == list.count && list.answer.next) {
      cursor = list.answer.next, selected = 0;
    } else {
      if (!cursor) return;
      cursor = 0, selected = 0;
    }
  }
}

}  // namespace
}  // namespace chat

extern "C" int game_main(const ArcSys *sys) {
  if (!arc::ui::begin(sys) || arc::ui::api().hdr.size < sizeof(ArcSystemApi)) return -1;
  if (!arc::ui::signedIn(chat::title())) return 0;
  const char *from_friends = arc::ui::api().launch_argument();
  if (*from_friends) {
    chat::conversation(from_friends);
    if (!arc::ui::closing()) arc::ui::api().launch_with("friends", "");
  } else {
    chat::run();
  }
  return 0;
}
