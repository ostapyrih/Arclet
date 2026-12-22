// The gamepad, the system update and "About".
#include <string.h>

#include "settings.h"

namespace settings {
namespace {

Rows rows;
char line[600];

// ---------------- gamepad: the state line follows the radio live
enum { PAIR, STOP, FORGET, BACK, CHECK, INSTALL, WIFI };
ArcPadStatus pad;

int padCount(void *) {
  api().pad_status(&pad);
  rows.clear();
  rows.add(pad.pairing ? STOP : PAIR);
  if (pad.paired) rows.add(FORGET);
  rows.add(BACK);
  return rows.count;
}

void actionRow(void *, int i, ui::Row &r) {
  switch (rows.at(i)) {
    case PAIR: r.label = tr("Pair a gamepad", "Підключити геймпад"); break;
    case STOP: r.label = tr("Stop searching", "Зупинити пошук"); break;
    case FORGET: r.label = tr("Forget gamepad", "Забути геймпад"); break;
    case CHECK: r.label = tr("Check again", "Перевірити ще раз"); break;
    case INSTALL: r.label = tr("Install", "Встановити"); break;
    case WIFI: r.label = "Wi-Fi"; break;
    case BACK: r.label = kBackLabel(); break;
  }
}

const char *padMessage(void *) {
  if (pad.connected) {
    snprintf(line, sizeof line, tr("Connected: %s", "Підключено: %s"), *pad.name ? pad.name : tr("Gamepad", "Геймпад"));
    return line;
  }
  if (pad.connecting) return tr("Connecting...", "Підключаюсь...");
  if (pad.pairing) return tr("Looking for a gamepad...\nHold its pair button.", "Шукаю геймпад...\nЗатисни на ньому парування.");
  return pad.paired ? tr("Turn on the paired gamepad.", "Увімкни підключений раніше геймпад.")
                    : tr("No gamepad is paired.", "Геймпад не підключено.");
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
  rows.add(BACK);
  return rows.count;
}

const char *updateMessage(void *) {
  size_t n = size_t(snprintf(line, sizeof line, "%s %s\n", tr("System", "Система"), update.current));
  if (n >= sizeof line) return line;
  char *rest = line + n;
  const size_t room = sizeof line - n;
  if (!online && update.state != ARC_UPDATE_AVAILABLE) {
    snprintf(rest, room, "%s", tr("Connect to Wi-Fi first.", "Спершу підключись до Wi-Fi."));
    return line;
  }
  switch (update.state) {
    case ARC_UPDATE_CHECKING: snprintf(rest, room, "%s", tr("Checking for updates...", "Шукаю оновлення...")); break;
    case ARC_UPDATE_NONE: snprintf(rest, room, "%s", tr("The system is up to date.", "Система оновлена.")); break;
    case ARC_UPDATE_AVAILABLE: {  // the mono screen has no room for the changes and the buttons
      const bool changes = *update.changes && !ui::look().compact;
      snprintf(rest, room, tr("Version %s is available.%s%s", "Доступна версія %s.%s%s"), update.version,
               changes ? "\n" : "", changes ? update.changes : "");
      break;
    }
    case ARC_UPDATE_FAILED:
      snprintf(rest, room, "%s: %s", tr("Update failed", "Оновлення не вдалося"), update.error);
      break;
  }
  return line;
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
enum { NAME, VERSION, DEVELOPER, BOARD, CHIP, FLASH, CARD, RAM, PSRAM, LICENSE, ABOUT_BACK };
ArcSystemInfo info;
ArcDevMode dev;

int presses;  // of A on the system version

int aboutCount(void *) {
  api().system_info(&info);
  api().dev_mode(&dev);
  rows.clear();
  for (int tag = NAME; tag <= ABOUT_BACK; tag++)
    if ((tag != CARD || info.card_total) && (tag != DEVELOPER || dev.on) && (tag != PSRAM || info.psram_total)) rows.add(tag);
  return rows.count;
}

void aboutRow(void *, int i, ui::Row &r) {
  r.value = r.text;
  switch (rows.at(i)) {
    case NAME: r.label = tr("Name", "Ім’я"), r.value = info.name; break;
    case VERSION:
      r.label = tr("System", "Система"), r.value = info.version;
      if (presses >= 2) snprintf(r.text, sizeof r.text, tr("%d more", "ще %d"), 5 - presses), r.value = r.text;
      break;
    case DEVELOPER: r.label = tr("Developer", "Для розробників"), r.value = ">"; break;
    case BOARD: r.label = tr("Board", "Плата"), r.value = info.board; break;
    case CHIP: r.label = tr("Chip", "Чип"), r.value = info.chip; break;
    case FLASH:
      r.label = "Flash";
      if (info.flash_total) usedText(info.flash_used, info.flash_total, r.text, sizeof r.text);
      else r.value = info.storage_pending ? "..." : "-";
      break;
    case CARD: r.label = "SD", usedText(info.card_used, info.card_total, r.text, sizeof r.text); break;
    case RAM: r.label = tr("Free int. RAM", "Вільна SRAM"), ui::sizeText(info.ram_free, r.text, sizeof r.text); break;
    case PSRAM: r.label = tr("Free PSRAM", "Вільна PSRAM"), ui::sizeText(info.psram_free, r.text, sizeof r.text); break;
    case LICENSE: r.label = tr("Open source: GPL-3.0", "Вільне ПЗ: GPL-3.0"), r.value = nullptr; break;
    case ABOUT_BACK: r.label = kBackLabel(), r.value = nullptr; break;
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

enum { DEV_OFF, DEV_BACK };
int devCount(void *) {
  api().dev_mode(&dev);
  rows.clear();
  if (dev.on && !dev.fixed) rows.add(DEV_OFF);
  rows.add(DEV_BACK);
  return rows.count;
}
void devRow(void *, int i, ui::Row &r) {
  r.label = rows.at(i) == DEV_OFF ? tr("Turn it off", "Вимкнути режим") : kBackLabel();
}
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
    if (choice == ui::kBack || rows.at(choice) != DEV_OFF) return;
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

}  // namespace

void gamepadScreen() {
  const char *title = tr("Gamepad", "Геймпад");
  int selected = 0;
  for (;;) {
    const int choice = ui::list({title, nullptr, padCount, actionRow, nullptr, padMessage}, selected);
    if (choice == ui::kBack) return;
    switch (rows.at(choice)) {
      case PAIR: api().pad_command(ARC_PAD_PAIR); break;
      case STOP: api().pad_command(ARC_PAD_CANCEL); break;
      case FORGET:
        if (ui::confirm(title, tr("Forget the gamepad?\nIt will need pairing again.",
                                  "Забути геймпад?\nЙого треба буде підключити знову.")))
          api().pad_command(ARC_PAD_FORGET);
        break;
      case BACK: return;
    }
  }
}

void updateScreen() {
  int selected = 0;
  updateCount(nullptr);
  if (online && update.state != ARC_UPDATE_AVAILABLE && update.state != ARC_UPDATE_CHECKING) api().update_check();
  for (;;) {
    const int choice = ui::list({updateTitle(), nullptr, updateCount, actionRow, nullptr, updateMessage}, selected);
    if (choice == ui::kBack) return;
    switch (rows.at(choice)) {
      case CHECK: api().update_check(); break;
      case INSTALL: install(); break;
      case WIFI: ui::wifi(); break;
      case BACK: return;
    }
  }
}

void aboutScreen() {
  api().storage_measure();
  int selected = 0;
  presses = 0;
  for (;;) {
    const int choice = ui::list({tr("About", "Про систему"), nullptr, aboutCount, aboutRow}, selected);
    if (choice == ui::kBack || rows.at(choice) == ABOUT_BACK) return;
    const int tag = rows.at(choice);
    presses = tag == VERSION && !dev.on ? presses + 1 : 0;
    if (presses >= 5) presses = 0, enableDeveloper();
    if (tag == NAME) rename();
    if (tag == DEVELOPER) developerScreen();
  }
}

}  // namespace settings
