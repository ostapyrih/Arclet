#include "settings.h"

namespace settings {
namespace {

enum { LANGUAGE, VOLUME, BRIGHTNESS, THEME, WIFI, GAMEPAD, UPDATE, STORAGE, ABOUT, RESET, BACK };

struct Menu {
  Rows rows;
  ArcSettings now;
  ArcNetStatus net;
  ArcPadStatus pad;
  ArcUpdateStatus update;
} m;

int count(void *) {
  api().settings(&m.now);
  api().net_status(&m.net);
  api().pad_status(&m.pad);
  api().update_status(&m.update);
  m.rows.clear();
  for (int tag = LANGUAGE; tag <= BACK; tag++) {
    if (tag == THEME && (ui::look().mono || m.now.theme_count < 2)) continue;
    if (tag == GAMEPAD && !m.pad.supported) continue;
    m.rows.add(tag);
  }
  return m.rows.count;
}

void row(void *, int i, ui::Row &r) {
  const int tag = m.rows.at(i);
  const auto number = [&](int n) {
    snprintf(r.text, sizeof r.text, "%d", n);
    r.value = r.text;
  };
  r.adjustable = tag <= THEME;
  switch (tag) {
    case LANGUAGE:
      r.label = tr("Language", "Мова");
      r.value = tr("English", "Українська");
      break;
    case VOLUME: r.label = tr("Volume", "Гучність"), number(m.now.volume); break;
    case BRIGHTNESS: r.label = tr("Brightness", "Яскравість"), number(m.now.brightness); break;
    case THEME: r.label = tr("Theme", "Тема"), r.value = m.now.theme_name; break;
    case WIFI:
      r.label = kWifiLabel();
      r.value = m.net.state == ARC_WIFI_CONNECTED ? m.net.ssid : m.net.state == ARC_WIFI_CONNECTING ? "..." : "-";
      break;
    case GAMEPAD:
      r.label = tr("Gamepad", "Геймпад");
      r.value = m.pad.connected ? (*m.pad.name ? m.pad.name : "+") : m.pad.pairing || m.pad.connecting ? "..." : "-";
      break;
    case UPDATE:
      r.label = tr("System update", "Оновлення системи");
      if (m.update.state == ARC_UPDATE_AVAILABLE) r.value = "!";
      break;
    case STORAGE: r.label = tr("Storage", "Сховище"), r.value = ">"; break;
    case ABOUT: r.label = tr("About", "Про систему"); break;
    case RESET: r.label = tr("Factory reset", "Скинути все"); break;
    case BACK: r.label = kBackLabel(); break;
  }
}

void adjust(void *, int i, int direction) {
  const auto cycle = [&](uint32_t which, int value, int low, int high) {
    value += direction;
    api().set_setting(which, value > high ? low : value < low ? high : value);
  };
  switch (m.rows.at(i)) {
    case LANGUAGE: cycle(ARC_SET_LANGUAGE, m.now.language, 0, ARC_LANG_COUNT - 1); break;
    case VOLUME: cycle(ARC_SET_VOLUME, m.now.volume, 0, 10); break;
    case BRIGHTNESS: cycle(ARC_SET_BRIGHTNESS, m.now.brightness, 1, 4); break;
    case THEME: cycle(ARC_SET_THEME, m.now.theme, 0, m.now.theme_count - 1); break;
  }
}

// True: everything was erased, and the console starts again from the first screen.
bool reset() {
  const char *title = tr("Factory reset", "Скинути все");
  if (!ui::confirm(title, tr("Reset all settings\nand delete saves?", "Скинути налаштування\nі стерти збереження?")))
    return false;
  ui::working(title, tr("One moment...", "Зачекай..."), -1);
  return api().factory_reset() != 0;
}

void run() {
  int selected = 0;
  for (;;) {
    const int choice = ui::list({tr("Settings", "Налаштування"), nullptr, count, row, adjust}, selected);
    if (choice == ui::kBack) return;
    switch (m.rows.at(choice)) {
      case WIFI: wifiScreen(); break;
      case GAMEPAD: gamepadScreen(); break;
      case UPDATE: updateScreen(); break;
      case STORAGE: storageScreen(); break;
      case ABOUT: aboutScreen(); break;
      case RESET:
        if (reset()) return;
        break;
      case BACK: return;
    }
  }
}

}  // namespace
}  // namespace settings

extern "C" int game_main(const SystemApi *sys) {
  if (!arc::ui::begin(sys)) return -1;
  const ArcSystemApi &a = arc::ui::api();
  if (a.size < offsetof(ArcSystemApi, factory_reset) + sizeof a.factory_reset) return -1;
  settings::run();
  return 0;
}
