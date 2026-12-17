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
    "System", "Board", "Chip", "Flash", "SD", "Free int. RAM", "Free PSRAM", "Open source: GPL-3.0",
    "Language", "Done", "by",
    "This board has no buttons.\nPut a gamepad in pairing mode.", "could not start:",
    "Games", "Store", "Arclet Network", "Coming soon",
    "Find and install new games over Wi-Fi.", "Wi-Fi, gamepads and playing together.",
    "game", "games", "games", "Erase saves",
    "Wi-Fi", "System update", "Not connected", "Connecting to", "Connected to", "Could not connect to",
    "Search again", "Forget network", "Forget this network?", "Searching for networks...",
    "No networks found.",
    "Check again", "Checking for updates...", "The system is up to date.", "Version %s is available.", "Install",
    "Downloading", "Restarting...",
    "Update failed", "Connect to Wi-Fi first.", "Updated to version %s.",
    "The update did not start.\nThe previous version is back.", "Do not turn the console off.", "Update available",
    "Password", "Check the password and try again.",
    "Update", "Refresh", "Loading the store...", "Offline: the list from %s.", "No games yet.",
    "Could not load the store", "Installing", "%s is installed.", "Could not install", "a newer system",
    "a version for this chip", "Genre",
    "%s wants to go online, to:", "Allow", "Not now",
    "Install this app (%s)?", "Connect to Wi-Fi to install.",
    "App not found in catalog.",
    "Gamepad", "Pair a gamepad", "Stop searching", "Forget gamepad", "Forget the gamepad?\nIt will need pairing again.",
    "Looking for a gamepad...", "Hold its pair button.",
    "Connected: %s", "Turn on the paired gamepad.", "No gamepad is paired.", "Connecting...",
    "Gamepad lost", "The game is paused.\nTurn the gamepad on.", "The game is paused.\nTurn the gamepad on\nor press a button.",
    "Not enough RAM for this Java game.",
    "Players", "Add player", "Rename current", "Name", "Invalid or duplicate name.", "Could not save player.",
    "The catalog took too long.\nCheck Wi-Fi and try again.",
    "One moment...\nB: cancel", "%s stopped with an error.\nUpdate the app or the system.",
};
const char *const kUk[S_COUNT] = {
    "Продовжити", "Бібліотека", "Налаштування", "Про систему",
    "Грати", "Стерти збереження", "Видалити гру", "Назад",
    "Мова", "Гучність", "Яскравість", "Тема", "Скинути все",
    "Так", "Ні", "Гаразд",
    "Видалити цю гру?", "Стерти збереження?", "Скинути налаштування\nі стерти збереження?",
    "Немає ігор", "впала минулого разу.\nЇї не запущено.", "Потрібно", "вбудована", "встановлена", "Збереження", "немає", "Розмір",
    "Система", "Плата", "Чип", "Flash", "SD", "Вільна SRAM", "Вільна PSRAM", "Вільне ПЗ: GPL-3.0",
    "Мова", "Готово", "від",
    "На цій платі немає кнопок.\nУвімкни на геймпаді парування.", "не вдалося запустити:",
    "Ігри", "Магазин", "Arclet Network", "Скоро",
    "Нові ігри по Wi-Fi: знайти і встановити.", "Wi-Fi, геймпади і гра разом.",
    "гра", "гри", "ігор", "Стерти прогрес",
    "Wi-Fi", "Оновлення системи", "Не підключено", "Підключаюсь до", "Підключено до", "Не вдалося підключитися до",
    "Шукати знову", "Забути мережу", "Забути цю мережу?", "Шукаю мережі...",
    "Мереж не знайдено.",
    "Перевірити ще раз", "Шукаю оновлення...", "Система оновлена.", "Доступна версія %s.", "Встановити",
    "Завантажую", "Перезапуск...",
    "Оновлення не вдалося", "Спершу підключись до Wi-Fi.", "Систему оновлено до версії %s.",
    "Оновлення не запустилося.\nПовернуто попередню версію.", "Не вимикай консоль.", "Є оновлення",
    "Пароль", "Перевір пароль і спробуй ще раз.",
    "Оновити", "Оновити список", "Завантажую магазин...", "Офлайн: список від %s.", "Ігор поки немає.",
    "Не вдалося завантажити магазин", "Встановлюю", "%s встановлено.", "Не вдалося встановити", "новіша система",
    "версія для цього чипа", "Жанр",
    "%s хоче в інтернет, до:", "Дозволити", "Не зараз",
    "Встановити застосунок (%s)?", "Для встановлення підключись до Wi-Fi.",
    "Застосунку немає в каталозі.",
    "Геймпад", "Підключити геймпад", "Зупинити пошук", "Забути геймпад", "Забути геймпад?\nЙого треба буде підключити знову.",
    "Шукаю геймпад...", "Затисни на ньому парування.",
    "Підключено: %s", "Увімкни підключений раніше геймпад.", "Геймпад не підключено.", "Підключаюсь...",
    "Геймпад відключився", "Гра на паузі.\nУвімкни геймпад.", "Гра на паузі.\nУвімкни геймпад\nабо натисни кнопку.",
    "Бракує RAM для цієї Java-гри.",
    "Гравці", "Додати гравця", "Змінити ім’я", "Ім’я", "Некоректне або зайняте ім’я.", "Не вдалося зберегти профіль.",
    "Каталог не відповів вчасно.\nПеревір Wi-Fi й спробуй ще раз.",
    "Зачекай...\nB: скасувати", "%s: помилка.\nОнови застосунок або систему.",
};
}  // namespace

const char *tr(int lang, Str s) {
  if (s < 0 || s >= S_COUNT) return "";
  return lang == ARC_LANG_UK ? kUk[s] : kEn[s];
}

}  // namespace arclet::launcher
