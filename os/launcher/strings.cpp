#include "launcher/strings.h"

#include <arclet/system_api.h>

namespace arclet::launcher {

namespace {
// Keep labels short: the mono screen fits 21 characters of the main font.
const char *const kEn[S_COUNT] = {
    "Continue", "Library", "Settings", "About",
    "Play", "Delete saves", "Delete game", "Back",
    "Language", "Volume", "Brightness", "Theme", "Factory reset",
    "Yes", "No", "OK",
    "Delete this game?", "Delete its saves?", "Reset all settings\nand delete saves?",
    "No games", "crashed last time.\nIt was not started.", "Needs", "built in", "installed", "Saves", "no saves", "Size",
    "System", "Board", "Chip", "Storage", "Games space", "Free RAM", "Free software: GPL-3.0",
    "Language", "tap: next  hold: OK", "A: OK  B: back", "Done", "by",
    "This board has no buttons.\nConnect a gamepad.", "could not start:",
};
const char *const kUk[S_COUNT] = {
    "Продовжити", "Бібліотека", "Налаштування", "Про систему",
    "Грати", "Стерти збереження", "Видалити гру", "Назад",
    "Мова", "Гучність", "Яскравість", "Тема", "Скинути все",
    "Так", "Ні", "Гаразд",
    "Видалити цю гру?", "Стерти збереження?", "Скинути налаштування\nі стерти збереження?",
    "Немає ігор", "впала минулого разу.\nЇї не запущено.", "Потрібно", "вбудована", "встановлена", "Збереження", "немає", "Розмір",
    "Система", "Плата", "Чип", "Пам'ять", "Місце для ігор", "Вільна RAM", "Вільне ПЗ: GPL-3.0",
    "Мова", "тап: далі  тримай: ОК", "A: ОК  B: назад", "Готово", "від",
    "На цій платі немає кнопок.\nПідключіть геймпад.", "не вдалося запустити:",
};
}  // namespace

const char *tr(int lang, Str s) {
  if (s < 0 || s >= S_COUNT) return "";
  return lang == ARC_LANG_UK ? kUk[s] : kEn[s];
}

}  // namespace arclet::launcher
