#include "launcher/ui_text.h"

#include <arclet/system_api.h>

namespace arclet::launcher {

namespace {
// Keep labels short: the mono screen fits 21 characters of the main font.
const char *const kEn[S_COUNT] = {
    "Continue", "Settings", "Play", "Delete game", "Back", "Yes", "No", "OK", "Delete this game?",
    "Delete its saves?", "No games", "crashed last time.\nIt was not started.", "Needs", "Saves", "System", "by",
    "This board has no buttons.\nPut a gamepad in pairing mode.", "could not start:", "Games", "Store",
    "Arclet Network", "Find and install new games over Wi-Fi.", "game", "games", "games", "Erase saves", "Wi-Fi",
    "System update", "Not connected", "Connecting to", "Connected to", "Could not connect to", "Search again",
    "Forget network", "Forget this network?", "Searching for networks...", "No networks found.", "Check again",
    "Checking for updates...", "The system is up to date.", "Version %s is available.", "Install", "Downloading",
    "Restarting...", "Update failed", "Connect to Wi-Fi first.", "Updated to version %s.",
    "The update did not start.\nThe previous version is back.", "Do not turn the console off.", "Update available",
    "Password", "Check the password and try again.", "Update", "Loading the store...", "Could not load the store",
    "Installing", "%s is installed.", "Could not install", "%s wants to go online, to:", "Allow", "Not now",
    "Install this app (%s)?", "App not found in catalog.", "Gamepad lost",
    "The game is paused.\nTurn the gamepad on.", "The game is paused.\nTurn the gamepad on\nor press a button.",
    "Not enough RAM for this Java game.", "Players", "Add player", "Rename current", "Name",
    "Invalid or duplicate name.", "Could not save player.", "The catalog took too long.\nCheck Wi-Fi and try again.",
    "One moment...\nB: cancel", "%s stopped with an error.\nUpdate the app or the system.",
};
const char *const kUk[S_COUNT] = {
    "Продовжити", "Налаштування", "Грати", "Видалити гру", "Назад", "Так", "Ні", "Гаразд", "Видалити цю гру?",
    "Стерти збереження?", "Немає ігор", "впала минулого разу.\nЇї не запущено.", "Потрібно", "Збереження", "Система",
    "від", "На цій платі немає кнопок.\nУвімкни на геймпаді парування.", "не вдалося запустити:", "Ігри", "Магазин",
    "Arclet Network", "Нові ігри по Wi-Fi: знайти і встановити.", "гра", "гри", "ігор", "Стерти прогрес", "Wi-Fi",
    "Оновлення системи", "Не підключено", "Підключаюсь до", "Підключено до", "Не вдалося підключитися до",
    "Шукати знову", "Забути мережу", "Забути цю мережу?", "Шукаю мережі...", "Мереж не знайдено.",
    "Перевірити ще раз", "Шукаю оновлення...", "Система оновлена.", "Доступна версія %s.", "Встановити", "Завантажую",
    "Перезапуск...", "Оновлення не вдалося", "Спершу підключись до Wi-Fi.", "Систему оновлено до версії %s.",
    "Оновлення не запустилося.\nПовернуто попередню версію.", "Не вимикай консоль.", "Є оновлення", "Пароль",
    "Перевір пароль і спробуй ще раз.", "Оновити", "Завантажую магазин...", "Не вдалося завантажити магазин",
    "Встановлюю", "%s встановлено.", "Не вдалося встановити", "%s хоче в інтернет, до:", "Дозволити", "Не зараз",
    "Встановити застосунок (%s)?", "Застосунку немає в каталозі.", "Геймпад відключився",
    "Гра на паузі.\nУвімкни геймпад.", "Гра на паузі.\nУвімкни геймпад\nабо натисни кнопку.",
    "Бракує RAM для цієї Java-гри.", "Гравці", "Додати гравця", "Змінити ім’я", "Ім’я",
    "Некоректне або зайняте ім’я.", "Не вдалося зберегти профіль.",
    "Каталог не відповів вчасно.\nПеревір Wi-Fi й спробуй ще раз.", "Зачекай...\nB: скасувати",
    "%s: помилка.\nОнови застосунок або систему.",
};
}  // namespace

const char *tr(int lang, Str s) {
  if (s < 0 || s >= S_COUNT) return "";
  return lang == ARC_LANG_UK ? kUk[s] : kEn[s];
}

}  // namespace arclet::launcher
