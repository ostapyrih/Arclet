// The gamepad, the system update and "About".
#include <string.h>

#include "settings.h"

namespace settings {
namespace {

Rows rows;
char line[600];

// ---------------- gamepad: the state line follows the radio live
enum { PAIR, STOP, FORGET, CHECK, INSTALL, NOTES, WIFI };
ArcPadStatus pad;

int padCount(void *) {
  api().pad_status(&pad);
  rows.clear();
  rows.add(pad.pairing ? STOP : PAIR);
  if (pad.paired) rows.add(FORGET);
  return rows.count;
}

void actionRow(void *, int i, ui::Row &r) {
  r.more = true;
  switch (rows.at(i)) {
    case PAIR: r.label = tr("Pair a gamepad", "Підключити"); break;
    case STOP: r.label = tr("Stop searching", "Зупинити пошук"); break;
    case FORGET: r.label = tr("Forget gamepad", "Забути геймпад"); break;
    case CHECK: r.label = tr("Check again", "Перевірити ще раз"); break;
    case INSTALL: r.label = tr("Install update", "Встановити"); break;
    case NOTES: r.label = tr("Release notes", "Що нового"); break;
    case WIFI: r.label = "Wi-Fi"; break;
  }
}

void padCard(void *, ui::Card &c) {
  c.icon = ui::kGames;
  c.title = pad.connected && *pad.name ? pad.name : tr("Gamepad", "Геймпад");
  c.tone1 = pad.connected ? ui::kGood : ui::kAccent;
  if (pad.connected) c.line1 = tr("Connected", "Підключено");
  else if (pad.connecting) c.line1 = tr("Connecting...", "Підключаюсь...");
  else if (pad.pairing) c.line1 = tr("Hold its pair button", "Затисни парування");
  else c.line1 = pad.paired ? tr("Turn it on", "Увімкни його") : tr("Not paired", "Не підключено"), c.tone1 = ui::kPlain;
}

// ---------------- system update
ArcUpdateStatus update;
bool online;

const char *updateTitle() { return tr("System update", "Оновлення системи"); }

int updateCount(void *) {
  api().update_status(&update);
  online = ui::state().wifi == ARC_WIFI_CONNECTED;
  rows.clear();
  if (!online) rows.add(WIFI);
  else if (update.state == ARC_UPDATE_AVAILABLE) rows.add(INSTALL);
  else if (update.state != ARC_UPDATE_CHECKING) rows.add(CHECK);
  if (update.state == ARC_UPDATE_AVAILABLE && *update.changes) rows.add(NOTES);
  return rows.count;
}

void updateCard(void *, ui::Card &c) {
  const char *version = update.current;
  c.icon = ui::kUpdate;
  c.line2 = online ? tr("Wi-Fi connected", "Wi-Fi підключено") : tr("Connect to Wi-Fi", "Підключи Wi-Fi");
  c.tone2 = online ? ui::kGood : ui::kWarn;
  switch (update.state) {
    case ARC_UPDATE_CHECKING: c.title = tr("Checking...", "Перевіряю..."); break;
    case ARC_UPDATE_NONE: c.title = tr("Up to date", "Усе оновлено"); break;
    case ARC_UPDATE_AVAILABLE: c.title = tr("Update ready", "Є оновлення"), version = update.version; break;
    case ARC_UPDATE_FAILED: c.title = tr("Update failed", "Не вдалося"); break;
    default: c.title = "Arclet OS";
  }
  snprintf(c.text[0], sizeof c.text[0], "%s %s", version == update.version ? tr("New version", "Нова версія") : tr("Version", "Версія"),
           version);
  c.line1 = update.state == ARC_UPDATE_FAILED ? update.error : c.text[0];
  if (ui::look().compact && !online) c.line1 = c.line2;
}

// A progress bar until the console restarts, or the download fails. HOME leaves the app;
// the home screen then shows the same download.
void install() {
  const ArcSys &s = ui::system();
  api().update_install();
  while (!ui::closing()) {
    s.core->next_frame();
    api().update_status(&update);
    if (update.state == ARC_UPDATE_FAILED) {
      snprintf(line, sizeof line, "%s", update.error);
      return ui::notice(tr("Update failed", "Оновлення не вдалося"), line);
    }
    const bool restarting = update.state == ARC_UPDATE_RESTARTING;
    snprintf(line, sizeof line, "%s %s", tr("Downloading", "Завантажую"), update.version);
    ui::working(updateTitle(), restarting ? tr("Restarting...", "Перезапуск...") : line,
                restarting ? 100 : update.progress, tr("Do not turn the console off.", "Не вимикай консоль."));
  }
}

// ---------------- about: every line can be reached, so a 128x64 display scrolls through it
enum { NAME, VERSION, DEVELOPER, BOARD, CHIP, RAM, PSRAM, LICENSE, RESET, ABOUT_ROWS };
ArcSystemInfo info;
ArcDevMode dev;

int presses;  // of A on the system version

int aboutCount(void *) {
  api().system_info(&info);
  api().dev_mode(&dev);
  rows.clear();
  for (int tag = NAME; tag < ABOUT_ROWS; tag++)
    if ((tag != DEVELOPER || dev.on) && (tag != PSRAM || info.psram_total)) rows.add(tag);
  return rows.count;
}

void aboutRow(void *, int i, ui::Row &r) {
  r.value = r.text;
  switch (rows.at(i)) {
    case NAME: r.label = tr("Name", "Ім’я"), r.value = info.name, r.more = true; break;
    case VERSION:
      r.label = tr("System", "Система"), r.value = info.version;
      if (presses >= 2) snprintf(r.text, sizeof r.text, tr("%d more", "ще %d"), 5 - presses), r.value = r.text;
      break;
    case DEVELOPER: r.label = tr("Developer", "Для розробників"), r.value = nullptr, r.more = true; break;
    case BOARD: r.label = tr("Board", "Плата"), r.value = info.board; break;
    case CHIP: r.label = tr("Chip", "Чип"), r.value = info.chip; break;
    case RAM: r.label = tr("Free int. RAM", "Вільна SRAM"), ui::sizeText(info.ram_free, r.text, sizeof r.text); break;
    case PSRAM: r.label = tr("Free PSRAM", "Вільна PSRAM"), ui::sizeText(info.psram_free, r.text, sizeof r.text); break;
    case LICENSE: r.label = tr("Open source: GPL-3.0", "Вільне ПЗ: GPL-3.0"), r.value = nullptr; break;
    case RESET: r.label = tr("Factory reset", "Скинути все"), r.value = nullptr, r.more = true; break;
  }
}

// ---------------- developer mode: five presses on the system version, as on a phone
const char *devTitle() { return tr("Developer", "Для розробників"); }

void enableDeveloper() {
  if (!ui::confirm(devTitle(), tr("Allow unchecked games over USB?",
                                  "Дозволити неперевірені ігри через USB?"))) return;
  if (!api().dev_mode_set(1)) return ui::notice(devTitle(), tr("It did not work", "Не вдалося"));
  ui::notice(devTitle(), tr("Developer mode is on. Connect USB to Studio.", "Режим увімкнено. Підключай USB до Studio."));
}

int devCount(void *) {
  api().dev_mode(&dev);
  return dev.on && !dev.fixed;
}
void devRow(void *, int, ui::Row &r) { r.label = tr("Turn it off", "Вимкнути режим"), r.more = true; }
const char *devMessage(void *) {
  char size[24];
  ui::sizeText(dev.bytes, size, sizeof size);
  snprintf(line, sizeof line, tr("Games: %u, drivers: %u\n%s with saves", "Ігор: %u, драйверів: %u\n%s зі збереженнями"),
           unsigned(dev.games), unsigned(dev.drivers), size);
  return line;
}

void developerScreen() {
  int selected = 0;
  for (;;) {
    const int choice = ui::list({devTitle(), nullptr, devCount, devRow, nullptr, devMessage}, selected);
    if (choice == ui::kBack) return;
    snprintf(line, sizeof line, tr("Erase games: %u, drivers: %u and their saves?", "Стерти ігор: %u, драйверів: %u та їхні збереження?"),
             unsigned(dev.games), unsigned(dev.drivers));
    if (!ui::confirm(devTitle(), line)) continue;
    ui::working(devTitle(), tr("One moment...", "Зачекай..."), -1);
    const bool ok = api().dev_mode_set(0);
    ui::notice(devTitle(), ok ? tr("Developer mode is off.", "Режим вимкнено.")
                              : tr("Not everything was erased.\nRestart to finish.", "Стерто не все.\nПерезапусти консоль."));
    if (ok) return;
  }
}

// Waits for Arclet Network. False: it said no (and the player was told), or HOME.
bool askName(const char *name, ArcConsoleName &answer) {
  const char *title = tr("Name", "Ім’я");
  api().console_name_request(name);
  for (;;) {
    ui::system().core->next_frame();
    if (ui::closing()) return false;
    api().console_name(&answer);
    if (answer.state == ARC_NAME_DONE) break;
    ui::working(title, tr("Connecting...", "Зачекай..."), -1);
  }
  if (answer.status == 200 && answer.owner) return true;
  const char *why = tr("Service offline", "Немає зв'язку");
  if (!answer.linked) why = tr("Sign in as the owner with Arclet ID", "Увійди як власник в Arclet ID");
  else if (answer.status == 200 || answer.status == 401) why = tr("Only the owner can rename", "Назву змінює власник");
  else if (answer.status == 409) why = tr("Invalid name", "Неприпустима назва");
  else if (answer.status == 429) why = tr("Try in one minute", "Спробуй за хвилину");
  else if (answer.status == 507) why = tr("Session write failed", "Помилка запису");
  ui::notice(title, why);
  return false;
}

void rename() {
  const char *title = tr("Name", "Ім’я");
  ArcConsoleName answer;
  if (!askName(nullptr, answer)) return;
  char name[49], before[49];
  snprintf(name, sizeof name, "%s", answer.name);
  strcpy(before, name);
  if (!ui::keyboard(title, title, name, sizeof name, ui::kCyrillic | ui::kKeep) || !strcmp(name, before)) return;
  if (askName(name, answer)) {
    snprintf(name, sizeof name, "%s", answer.name);
    ui::notice(title, name);
  }
}

bool reset() {
  const char *title = tr("Factory reset", "Скинути все");
  if (!ui::confirm(title, tr("Reset all settings\nand delete saves?", "Скинути налаштування\nі стерти збереження?")))
    return false;
  ui::working(title, tr("One moment...", "Зачекай..."), -1);
  return api().factory_reset() != 0;
}

}  // namespace

void gamepadScreen() {
  const char *title = tr("Gamepad", "Геймпад");
  int selected = 0;
  for (;;) {
    const int choice = ui::list({title, nullptr, padCount, actionRow, nullptr, nullptr, "", nullptr, padCard}, selected);
    if (choice == ui::kBack) return;
    switch (rows.at(choice)) {
      case PAIR: api().pad_command(ARC_PAD_PAIR); break;
      case STOP: api().pad_command(ARC_PAD_CANCEL); break;
      case FORGET:
        if (ui::confirm(title, tr("Forget the gamepad?\nIt will need pairing again.",
                                  "Забути геймпад?\nЙого треба буде підключити знову.")))
          api().pad_command(ARC_PAD_FORGET);
        break;
    }
  }
}

void updateScreen() {
  int selected = 0;
  updateCount(nullptr);
  if (online && update.state != ARC_UPDATE_AVAILABLE && update.state != ARC_UPDATE_CHECKING) api().update_check();
  for (;;) {
    const int choice = ui::list({updateTitle(), nullptr, updateCount, actionRow, nullptr, nullptr, "", nullptr, updateCard}, selected);
    if (choice == ui::kBack) return;
    switch (rows.at(choice)) {
      case CHECK: api().update_check(); break;
      case INSTALL: install(); break;
      case NOTES: {
        char notes[512];  // the next status takes the kernel's copy away
        snprintf(notes, sizeof notes, "%s", update.changes);
        ui::notice(tr("Release notes", "Що нового"), notes);
        break;
      }
      case WIFI: ui::wifi(); break;
    }
  }
}

bool aboutScreen() {
  int selected = 0;
  presses = 0;
  for (;;) {
    const int choice = ui::list({tr("About", "Про систему"), nullptr, aboutCount, aboutRow}, selected);
    if (choice == ui::kBack) return false;
    const int tag = rows.at(choice);
    presses = tag == VERSION && !dev.on ? presses + 1 : 0;
    if (presses >= 5) presses = 0, enableDeveloper();
    if (tag == NAME) rename();
    if (tag == DEVELOPER) developerScreen();
    if (tag == RESET && reset()) return true;
  }
}

}  // namespace settings
