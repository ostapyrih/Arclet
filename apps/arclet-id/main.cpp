// Arclet ID (spec 6.5): signs the active player in and out, and answers the owner's requests
// from the web Store. Passwords and recovery codes are wiped as soon as they are used; the
// session itself never reaches the app.
#include <stdio.h>
#include <string.h>

#include "qr.h"
#include "system/ask.h"

namespace account {
namespace {
namespace ui = arc::ui;
using ui::tr;

constexpr char kName[] = "Arclet ID";
const ArcSystemApi &api() { return ui::api(); }

char title[48];
char nick[21];

bool ask(uint32_t op, ArcIdAnswer &answer) {
  ArcIdRequest r = {};
  r.op = op;
  return ui::ask(r, answer);
}

void welcome(const ArcIdAnswer &a) { ui::notice(a.owner ? tr("Owner", "Власник") : kName, a.nick); }

void nameTitle() {
  ArcPlayers p;
  api().players(&p);
  snprintf(title, sizeof title, "ID: %s", p.names[p.active]);
}

// ---------------- each player of the console keeps one Arclet ID, also after signing out
// Offers the player this account may use. True = that player is active now, ask again.
bool anotherPlayer(const char *why) {
  ArcPlayers p;
  api().players(&p);
  int to = -1;
  if (!strncmp(why, "slot:", 5)) {
    to = why[5] - '0';
    if (to < 0 || to >= int(ARC_PLAYERS_MAX) || !*p.names[to]) {
      ui::notice(title, tr("Another player\nhas this ID", "Цей ID має\nінший гравець"));
      return false;
    }
  } else {
    for (int i = 0; i < int(ARC_PLAYERS_MAX); i++)
      if (i != p.active && !strcmp(p.names[i], nick)) to = i;
  }
  char text[96];
  if (to >= 0) {
    snprintf(text, sizeof text, "%s\n%s", tr("You play here as", "Ти тут гравець"), p.names[to]);
    const char *buttons[] = {tr("Switch", "Перейти"), tr("Back", "Назад")};
    if (ui::dialog(title, text, buttons, 2) != 0 || !api().player_select(uint32_t(to))) return false;
  } else {
    const bool full = p.count >= ARC_PLAYERS_MAX;
    snprintf(text, sizeof text, "%s\n%s", p.names[p.active],
             full ? tr("has another ID.\nNo free player.", "має інший ID.\nВільних нема.")
                  : tr("has another ID.\nAdd a player?", "має інший ID.\nДодати гравця?"));
    if (full) {
      ui::notice(title, text);
      return false;
    }
    const char *buttons[] = {tr("Add", "Додати"), tr("Back", "Назад")};
    if (ui::dialog(title, text, buttons, 2) != 0) return false;
    char name[ARC_PLAYER_NAME_MAX + 1];  // the sign-in gives it the whole nick
    snprintf(name, sizeof name, "%.*s", int(sizeof name) - 1, nick);
    if (!api().player_add(name)) {
      ui::notice(title, tr("Add a player\nin Players", "Додай гравця\nв Гравцях"));
      return false;
    }
  }
  nameTitle();
  return true;
}

bool enter(const ArcIdRequest &request, ArcIdAnswer &answer) {
  while (!ui::ask(request, answer)) {
    if (ui::closing() || answer.status != 409 || !*answer.code) return false;
    char why[16];
    snprintf(why, sizeof why, "%s", answer.code);
    if (!anotherPlayer(why)) return false;
  }
  return true;
}

// Eight characters per line even on the 128x64 display.
void showRecovery(const char *code) {
  if (strlen(code) != 32) return;
  for (int i = 0; i < 2; i++) {
    char text[64], head[16], half[2][9];
    for (int k = 0; k < 2; k++) memcpy(half[k], code + 16 * i + 8 * k, 8), half[k][8] = 0;
    snprintf(text, sizeof text, "%s\n%s\n%s", tr("Write it down:", "Запиши код:"), half[0], half[1]);
    ui::wipe(half, sizeof half);
    snprintf(head, sizeof head, "%s %d/2", tr("Code", "Код"), i + 1);
    ui::notice(head, text);
    ui::wipe(text, sizeof text);
  }
}

// ---------------- through the browser
bool pairingScreen(const char *code) {
  const ArcSys &s = ui::system();
  const auto &look = ui::look();
  // Four white modules on all sides, even on a 64-pixel-tall panel.
  constexpr int quiet = 4, cells = kQrSize + 2 * quiet, text_w = 60;
  const int area = look.w - text_w, scale = (area < look.h ? area : look.h) / cells, size = cells * scale;
  const int x = (area - size) / 2, y = (look.h - size) / 2, tx = area + text_w / 2, cy = look.h / 2;
  while (!ui::closing()) {
    s.core->next_frame();
    const uint32_t nav = ui::navigation();
    // By touch: the words next to the code.
    if ((nav & ARC_BTN_B) || ui::touch().tapped(area, cy + 16, text_w, look.h)) return false;
    if ((nav & ARC_BTN_A) || ui::touch().tapped(area, 0, text_w, cy + 16)) return true;
    s.gfx->clear(look.bg);
    s.gfx->fill_rect(x, y, size, size, 7);
    for (int row = 0; row < kQrSize; row++)
      for (int col = 0; col < kQrSize; col++)
        if (kQr[row] >> (kQrSize - 1 - col) & 1)
          s.gfx->fill_rect(x + (quiet + col) * scale, y + (quiet + row) * scale, scale, scale, 0);
    s.text->use(s.text->font(look.font));
    s.text->draw(kName, tx, cy - 18, look.fg, ARC_ALIGN_CENTER);
    s.text->draw(code, tx, cy - 5, look.fg, ARC_ALIGN_CENTER);
    s.text->use(s.text->font(look.small));
    s.text->draw(tr("A: Check", "A: Перевір"), tx, cy + 8, look.fg, ARC_ALIGN_CENTER);
    s.text->draw(tr("B: Back", "B: Назад"), tx, cy + 17, look.fg, ARC_ALIGN_CENTER);
    s.text->use(s.text->font(look.font));
    s.gfx->end_frame();
  }
  return false;
}

bool confirmNick() {
  char question[24];
  snprintf(question, sizeof question, "%s?", nick);
  return ui::confirm(title, question);
}

void browser() {
  ArcIdAnswer answer;
  char code[16];
  if (!ask(ARC_ID_BROWSER, answer)) return;
  snprintf(code, sizeof code, "%s", answer.code);
  do {
    if (!pairingScreen(code) || !ask(ARC_ID_BROWSER_CHECK, answer)) return;
    if (!*answer.nick) ui::notice(kName, tr("Enter code on site", "Введи код на сайті"));
  } while (!*answer.nick);
  snprintf(nick, sizeof nick, "%s", answer.nick);
  ArcIdRequest finish = {};
  finish.op = ARC_ID_BROWSER_FINISH;
  if (confirmNick() && enter(finish, answer)) welcome(answer);
}

// ---------------- with the on-screen keyboard
struct Secrets {
  char password[64] = "", repeat[64] = "", recovery[33] = "", email[97] = "";
  ~Secrets() { ui::wipe(this, sizeof *this); }
};

bool nickFits() {
  const size_t n = strlen(nick);
  for (const char *p = nick; *p; ++p)
    if (!(*p >= '0' && *p <= '9') && !((*p | 32) >= 'a' && (*p | 32) <= 'z') && *p != '_') return false;
  return n >= 3;
}

void form(uint32_t op) {
  Secrets in;
  if (!ui::keyboard(title, tr("Nick", "Нік"), nick, sizeof nick)) return;
  if (!nickFits()) return ui::notice(title, "3-20: A-Z a-z 0-9 _");
  const bool recover = op == ARC_ID_RECOVER;
  if (recover && !ui::keyboard(title, tr("Code", "Код"), in.recovery, sizeof in.recovery, ui::kHidden)) return;
  if (!ui::keyboard(title, recover ? tr("New", "Новий") : tr("Password", "Пароль"), in.password, sizeof in.password,
                    ui::kHidden)) return;
  if (strlen(in.password) < 10) return ui::notice(title, tr("Password: 10+ chars", "Пароль: 10+ знаків"));
  if (op != ARC_ID_LOGIN) {
    if (!ui::keyboard(title, tr("Repeat", "Повтори"), in.repeat, sizeof in.repeat, ui::kHidden)) return;
    if (strcmp(in.repeat, in.password)) return ui::notice(title, tr("Passwords differ", "Паролі різні"));
  }
  if (op == ARC_ID_REGISTER && ui::confirm(title, tr("Add email?", "Додати пошту?")) &&
      !ui::keyboard(title, "Email", in.email, sizeof in.email)) return;
  if (!confirmNick()) return;
  ArcIdRequest r = {};
  r.op = op, r.nick = nick, r.password = in.password, r.email = in.email, r.recovery = in.recovery;
  ArcIdAnswer answer;
  const bool ok = enter(r, answer);
  showRecovery(answer.recovery ? answer.recovery : "");
  if (ok) welcome(answer);
}

// False = leave the app.
bool signIn() {
  const char *ways[] = {tr("Use browser", "Через браузер"), tr("Sign in", "Увійти"), tr("Register", "Реєстрація"),
                        tr("Recover", "Відновлення")};
  static int way = 0;
  const int i = ui::choose(title, ways, 4, way);
  if (i == ui::kBack) return false;
  way = i;
  if (i == 0) browser();
  else form(i == 1 ? ARC_ID_LOGIN : i == 2 ? ARC_ID_REGISTER : ARC_ID_RECOVER);
  return true;
}

// ---------------- signed in
void storeRequest() {
  ArcIdAnswer a;
  if (!ask(ARC_ID_PENDING, a)) return;
  if (!a.waiting) return ui::notice(title, tr("No requests", "Немає запитів"));
  const char *what = !strcmp(a.operation, "import")   ? "Java ME"
                     : !strcmp(a.operation, "remove") ? tr("Remove", "Видалити")
                     : !strcmp(a.operation, "update") ? tr("Update", "Оновити")
                                                      : tr("Install", "Встановити");
  // What is asked for, then the answers: three buttons do not fit a dialog on 128 pixels.
  const char *lines[] = {what, tr("Accept", "Схвалити"), tr("Reject", "Відхилити"), tr("Back", "Назад"), a.game};
  int selected = 3;
  const int i = ui::list({a.requester, lines, [](void *) { return 4; },
                          [](void *p, int row, ui::Row &r) {
                            const auto *all = static_cast<const char **>(p);
                            r.label = all[row];
                            if (!row) r.value = all[4], r.info = true;
                          }}, selected) - 1;
  if ((i == 0 || i == 1) && ask(i ? ARC_ID_REJECT : ARC_ID_ACCEPT, a)) ui::notice(title, tr("Done", "Готово"));
}

bool owner;
int count(void *) { return owner ? 4 : 3; }
void row(void *, int i, ui::Row &r) {
  if (i == 0) r.label = nick, r.value = owner ? tr("Owner", "Власник") : "", r.info = true;
  else if (owner && i == 1) r.label = tr("Store requests", "Запити Store"), r.value = ">";
  else if (i == count(nullptr) - 2) r.label = tr("Sign out", "Вийти з ID");
  else r.label = tr("Back", "Назад");
}

bool signedIn() {
  ArcIdAnswer answer;
  if (!ask(ARC_ID_ME, answer)) return false;
  snprintf(nick, sizeof nick, "%s", answer.nick);
  owner = answer.owner;
  int selected = 1;
  for (;;) {
    const int i = ui::list({title, nullptr, count, row}, selected);
    if (i == ui::kBack || i == count(nullptr) - 1) return false;
    if (owner && i == 1) storeRequest();
    else if (ui::confirm(title, tr("Sign out?", "Вийти з ID?"))) return ask(ARC_ID_LOGOUT, answer);
  }
}

void run() {
  while (!ui::closing()) {
    ArcIdAnswer now;
    api().id_answer(&now);
    nameTitle();
    if (!(now.linked ? signedIn() : signIn())) return;
  }
}

}  // namespace
}  // namespace account

extern "C" int game_main(const ArcSys *sys) {
  if (!arc::ui::begin(sys) || arc::ui::api().hdr.size < sizeof(ArcSystemApi)) return -1;
  account::run();
  return 0;
}
