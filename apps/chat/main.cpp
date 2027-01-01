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

// What a message says, without the formatting of the site.
void messageText(const ArcIdItem &m, char *out, size_t size) {
  if (!*m.game) return readable(m.text, out, size);
  const size_t n = strlen(m.text);  // a lobby code, or nothing
  const bool code = n == 12 || n == 8;
  snprintf(out, size, "%s %s%s%s", tr("Play together:", "Граймо разом:"), m.game, code ? "\n" : "", code ? m.text : "");
}

bool severalLines(const char *s) {
  while (*s && *s != '\n') s++;
  return *s;
}

// ---------------- what to send; false = nothing
enum { WRITE, QUICK, REFRESH, BUTTONS };
bool compose(int how, const char *with, char *text) {
  if (how == WRITE) return ui::keyboard(with, tr("Text", "Текст"), text, kMessage, ui::kCyrillic) && *text;
  constexpr int phrases = 5, emoji = 6;
  const char *quick[phrases + emoji] = {tr("Hey!", "Привіт!"), tr("Play?", "Граємо?"), tr("Yes", "Так"),
                                        tr("Later", "Пізніше"), tr("Thanks!", "Дякую!")};
  for (int i = 0; i < emoji; i++) quick[phrases + i] = kEmoji[i].shown;
  const int i = ui::choose(tr("Quick replies", "Швидкі відповіді"), quick, phrases + emoji);
  if (i == ui::kBack) return false;
  strcpy(text, i < phrases ? quick[i] : kEmoji[i - phrases].emoji);
  return true;
}

// ---------------- one conversation: the newest message at the bottom, over the buttons
struct Talk {
  ArcIdAnswer answer;
  const char *with;
  int height;  // of all the messages on this page

  // Draws the messages with the bottom of the newest one at y.
  void draw(int top, int bottom, int scroll) {
    static char text[2 * kMessage + 64];
    const ArcSys &s = ui::system();
    const ui::Look &L = ui::look();
    const int widest = L.w * 3 / 4, edge = L.mono ? 0 : 4, name_h = L.small->h + 2;
    int y = bottom + scroll;
    s.gfx->clip(0, top, L.w, bottom - top);
    for (uint32_t i = 0; i < answer.items; i++) {
      ArcIdItem m;
      if (!api().id_item(i, &m)) continue;
      const bool theirs = !strcmp(m.nick, with);
      messageText(m, text, sizeof text);
      int w = s.text->width(text);
      if (w > widest || severalLines(text)) w = widest;
      const int text_h = s.text->box(text, 0, -4096, w + 1, L.fg, ARC_ALIGN_LEFT), h = text_h + edge;
      const int x = theirs ? L.pad : L.w - L.pad - w - 2 * edge;
      y -= h + 2;
      if (!L.mono) {
        ui::box(x, y, w + 2 * edge, h, 1, L.panel);
        if (!theirs) s.gfx->fill_rect(x + w + 2 * edge - 2, y, 2, h, L.accent);
      }
      s.text->box(text, x + edge, y + edge / 2 + !L.mono, w + 1, L.fg, ARC_ALIGN_LEFT);
      ArcIdItem older;  // the name once above everything a person said in a row
      if (!api().id_item(i + 1, &older) || strcmp(older.nick, m.nick)) {
        y -= name_h;
        ui::small(theirs ? m.nick : tr("Me", "Я"), theirs ? x : L.w - L.pad, y, L.dim, theirs ? ARC_ALIGN_LEFT : ARC_ALIGN_RIGHT);
      }
      y -= 2;
    }
    s.gfx->clip(0, 0, 0, 0);
    height = bottom + scroll - y;
  }
} talk;

// The chosen button, kOlder, kNewest or ui::kBack.
constexpr int kOlder = BUTTONS, kNewest = BUTTONS + 1;
int conversationScreen(bool later_page, int &sel) {
  const ArcSys &s = ui::system();
  const ui::Look &L = ui::look();
  char title[48];
  snprintf(title, sizeof title, "%s / %s", chat::title(), talk.with);
  const char *labels[] = {tr("Write", "Писати"), tr("Replies", "Фрази"), tr("Refresh", "Оновити")};
  const int step = L.font->h + L.font->line_gap, gap = L.compact ? 3 : 4;
  const int w = (L.w - 2 * L.pad - gap * (BUTTONS - 1)) / BUTTONS;
  const int by = ui::bottom() - ui::buttonHeight() - (L.compact ? 1 : 4);
  const int top = L.bar_h + (L.compact ? 0 : 2), bottom = by - 2;
  int scroll = 0;
  while (!ui::closing()) {
    s.core->next_frame();
    uint32_t nav = ui::navigation();
    ui::Touch &finger = ui::touch();
    int move = -finger.rows(step) * step;
    if (finger.on(0, by - 2, L.w, ui::bottom())) {
      sel = (finger.x - L.pad) / (w + gap);
      sel = sel < 0 ? 0 : sel >= BUTTONS ? BUTTONS - 1 : sel;
      if (finger.tap) nav |= ARC_BTN_A;
    }
    if (nav & ARC_BTN_B) return ui::kBack;
    if (nav & ARC_BTN_A) return sel;
    if (nav & ARC_BTN_LEFT) sel = (sel + BUTTONS - 1) % BUTTONS;
    if (nav & ARC_BTN_RIGHT) sel = (sel + 1) % BUTTONS;
    if (nav & ARC_BTN_UP) move += 2 * step;
    if (nav & ARC_BTN_DOWN) move -= 2 * step;
    const int room = bottom - top, most = talk.height > room ? talk.height - room : 0;
    if (move > 0 && scroll >= most && talk.height && talk.answer.next) return kOlder;
    if (move < 0 && scroll <= 0 && later_page) return kNewest;
    scroll += move;
    scroll = scroll > most ? most : scroll < 0 ? 0 : scroll;

    ui::frame(title);
    if (talk.answer.items) talk.draw(top, bottom, scroll);
    else s.text->draw(tr("No messages yet", "Повідомлень ще немає"), L.w / 2, (top + bottom - L.font->h) / 2, L.dim, ARC_ALIGN_CENTER);
    if (scroll < most || talk.answer.next) s.gfx->fill_rect(L.w - 3, top, 2, 4, L.accent);  // there is more above
    if (scroll > 0 || later_page) s.gfx->fill_rect(L.w - 3, bottom - 4, 2, 4, L.accent);
    for (int i = 0; i < BUTTONS; i++) ui::button(labels[i], L.pad + i * (w + gap), by, w, i == sel);
    ui::footer(ui::hints(tr("select", "вибрати")));
    s.gfx->end_frame();
  }
  return ui::kBack;
}

void conversation(const char *nick) {
  talk.with = nick;
  uint64_t cursor = 0;
  int selected = WRITE;
  while (ask(talk.answer, "history", nick, "", cursor)) {
    talk.height = 0;
    ArcIdItem newest;
    if (!cursor && talk.answer.unread && api().id_item(0, &newest)) {
      // Nothing waits for this answer: the messages on screen stay readable until the next one.
      ArcIdRequest seen;
      prepare(seen, "read", nick, "", newest.id);
      api().id_request(&seen);
    }
    for (;;) {
      const int what = conversationScreen(cursor != 0, selected);
      if (what == ui::kBack) return;
      if (what == WRITE || what == QUICK) {
        char text[kMessage] = "";
        if (!compose(what, nick, text)) continue;
        ArcIdAnswer sent;
        if (!ask(sent, "send", nick, text)) return;
      }
      cursor = what == kOlder ? talk.answer.next : 0;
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

void friendRow(void *, int i, ui::Row &r) {
  ArcIdItem f;
  r.more = true;
  if (i >= list.count || !api().id_item(list.rows[i], &f)) {
    r.label = tr("More", "Далі");
    return;
  }
  r.label = f.nick;
  if (f.unread) {
    snprintf(r.text, sizeof r.text, "%s %u", tr("New", "Нових"), unsigned(f.unread));
    r.value = r.text, r.tone = ui::kGood;
  }
}
void friendArt(void *, int i, int x, int y, int size) {
  ArcIdItem f;
  if (i < list.count && api().id_item(list.rows[i], &f)) ui::avatar(f.avatar, f.nick, x, y, size);
}

void run() {
  uint64_t cursor = 0;
  int selected = 0;
  ui::List view{title(), nullptr, [](void *) { return list.count + (list.answer.next != 0); }, friendRow, nullptr, nullptr,
                tr("No friends here yet", "Тут ще немає друзів"), tr("open", "відкрити")};
  view.art = friendArt, view.art_size = 12;
  while (ask(list.answer, "contacts", "", "", cursor)) {
    list.count = 0;
    ArcIdItem f;
    for (uint32_t i = 0; i < list.answer.items && list.count < int(sizeof list.rows); i++)
      if (api().id_item(i, &f) && !strcmp(f.state, "friend")) list.rows[list.count++] = uint8_t(i);
    const int i = ui::list(view, selected);
    if (i == ui::kBack) {
      if (!cursor) return;
      cursor = 0, selected = 0;
    } else if (i < list.count && api().id_item(list.rows[i], &f)) {
      static char nick[24];
      snprintf(nick, sizeof nick, "%s", f.nick);
      conversation(nick);
    } else {
      cursor = list.answer.next, selected = 0;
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
