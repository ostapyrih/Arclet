#include "launcher/ui_text.h"

#include <arclet/system_api.h>

namespace arclet::launcher {

namespace {
// Keep labels short: the mono screen fits 21 characters of the main font.
const char *const kEn[S_COUNT] = {
    "Continue", "Settings", "Play", "Back", "Yes", "No", "OK", "No games", "crashed last time.\nIt was not started.",
    "Needs", "System", "This board has no buttons.\nPut a gamepad in pairing mode.", "could not start:", "Games",
    "Store", "Arclet ID", "Find and install new games over Wi-Fi.", "game", "games", "games", "Wi-Fi",
    "System update", "Not connected", "Connecting to", "Connected to", "Could not connect to", "Search again",
    "Forget network", "Forget this network?", "Searching for networks...", "No networks found.", "Check again",
    "Checking for updates...", "The system is up to date.", "Version %s is available.", "Install", "Downloading",
    "Restarting...", "Update failed", "Connect to Wi-Fi first.", "Updated to version %s.",
    "The update did not start.\nThe previous version is back.", "Do not turn the console off.", "Update available",
    "Password", "Check the password and try again.", "Update", "Loading the store...", "Could not load the store",
    "Installing", "%s is installed.", "Could not install", "%s wants to go online, to:", "Allow", "Not now",
    "Install this app (%s)?", "App not found in catalog.", "Gamepad lost",
    "The game is paused.\nTurn the gamepad on.", "The game is paused.\nTurn the gamepad on\nor press a button.",
    "Not enough RAM for this Java game.", "Players", "The catalog took too long.\nCheck Wi-Fi and try again.",
    "One moment...\nB: cancel", "%s stopped with an error.\nUpdate the app or the system.", "Friends", "Chat", "new",
    "Sign in", "It stopped with an error.\nTry again?", "This app is missing.\nUpdate the system.",
    "Waiting to download...", "No progress for 2 minutes.\nThe install may still finish.", "B: Back",
    "Another install is in progress.",
};
const char *const kUk[S_COUNT] = {
    "Продовжити", "Налаштування", "Грати", "Назад", "Так", "Ні", "Гаразд", "Немає ігор",
    "впала минулого разу.\nЇї не запущено.", "Потрібно", "Система",
    "На цій платі немає кнопок.\nУвімкни на геймпаді парування.", "не вдалося запустити:", "Ігри", "Магазин",
    "Arclet ID", "Нові ігри по Wi-Fi: знайти і встановити.", "гра", "гри", "ігор", "Wi-Fi", "Оновлення системи",
    "Не підключено", "Підключаюсь до", "Підключено до", "Не вдалося підключитися до", "Шукати знову",
    "Забути мережу", "Забути цю мережу?", "Шукаю мережі...", "Мереж не знайдено.", "Перевірити ще раз",
    "Шукаю оновлення...", "Система оновлена.", "Доступна версія %s.", "Встановити", "Завантажую", "Перезапуск...",
    "Оновлення не вдалося", "Спершу підключись до Wi-Fi.", "Систему оновлено до версії %s.",
    "Оновлення не запустилося.\nПовернуто попередню версію.", "Не вимикай консоль.", "Є оновлення", "Пароль",
    "Перевір пароль і спробуй ще раз.", "Оновити", "Завантажую магазин...", "Не вдалося завантажити магазин",
    "Встановлюю", "%s встановлено.", "Не вдалося встановити", "%s хоче в інтернет, до:", "Дозволити", "Не зараз",
    "Встановити застосунок (%s)?", "Застосунку немає в каталозі.", "Геймпад відключився",
    "Гра на паузі.\nУвімкни геймпад.", "Гра на паузі.\nУвімкни геймпад\nабо натисни кнопку.",
    "Бракує RAM для цієї Java-гри.", "Гравці", "Каталог не відповів вчасно.\nПеревір Wi-Fi й спробуй ще раз.",
    "Зачекай...\nB: скасувати", "%s: помилка.\nОнови застосунок або систему.", "Друзі", "Чат", "нових", "Увійти",
    "Стався збій.\nСпробувати ще раз?", "Застосунку немає.\nОнови систему.",
    "Чекаю на завантаження...", "2 хвилини без прогресу.\nВстановлення ще може завершитися.", "B: Назад",
    "Вже йде інше встановлення.",
};
}  // namespace

const char *tr(int lang, Str s) {
  if (s < 0 || s >= S_COUNT) return "";
  return lang == ARC_LANG_UK ? kUk[s] : kEn[s];
}

}  // namespace arclet::launcher
