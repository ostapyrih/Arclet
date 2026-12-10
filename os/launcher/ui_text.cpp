#include "launcher/ui_text.h"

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
    "Language", "Done", "by",
    "This board has no buttons.\nConnect a gamepad.", "could not start:",
    "Games", "Store", "Arclet Network", "Coming soon",
    "Find and install new games over Wi-Fi.", "Wi-Fi, gamepads and playing together.",
    "game", "games", "games", "Erase saves",
};
const char *const kUk[S_COUNT] = {
    "Продовжити", "Бібліотека", "Налаштування", "Про систему",
    "Грати", "Стерти збереження", "Видалити гру", "Назад",
    "Мова", "Гучність", "Яскравість", "Тема", "Скинути все",
    "Так", "Ні", "Гаразд",
    "Видалити цю гру?", "Стерти збереження?", "Скинути налаштування\nі стерти збереження?",
    "Немає ігор", "впала минулого разу.\nЇї не запущено.", "Потрібно", "вбудована", "встановлена", "Збереження", "немає", "Розмір",
    "Система", "Плата", "Чип", "Пам'ять", "Місце для ігор", "Вільна RAM", "Вільне ПЗ: GPL-3.0",
    "Мова", "Готово", "від",
    "На цій платі немає кнопок.\nПідключіть геймпад.", "не вдалося запустити:",
    "Ігри", "Магазин", "Arclet Network", "Скоро",
    "Нові ігри по Wi-Fi: знайти і встановити.", "Wi-Fi, геймпади і гра разом.",
    "гра", "гри", "ігор", "Стерти прогрес",
};
}  // namespace

const char *tr(int lang, Str s) {
  if (s < 0 || s >= S_COUNT) return "";
  return lang == ARC_LANG_UK ? kUk[s] : kEn[s];
}

}  // namespace arclet::launcher
