#include "settings.h"

namespace settings {
namespace {

enum { WIFI, VOLUME, BRIGHTNESS, UPDATE, STORAGE, LANGUAGE, ZONE, THEME, GAMEPAD, ABOUT, RESET, TAGS };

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
  for (int tag = 0; tag < TAGS; tag++) {
    if (tag == THEME && (ui::look().mono || m.now.theme_count < 2)) continue;
    if (tag == GAMEPAD && !m.pad.supported) continue;
    m.rows.add(tag);
  }
  return m.rows.count;
}

void row(void *, int i, ui::Row &r) {
  const int tag = m.rows.at(i);
  const auto slider = [&](int percent) {
    r.level = int8_t(percent), r.adjustable = true;
    snprintf(r.text, sizeof r.text, "%d%%", percent);
    r.value = r.text;
  };
  switch (tag) {
    case WIFI:
      r.label = "Wi-Fi", r.icon = ui::kWifi, r.more = true;
      if (m.net.state == ARC_WIFI_CONNECTED) r.value = m.net.ssid, r.tone = ui::kGood;
      else r.value = m.net.state == ARC_WIFI_CONNECTING ? "..." : tr("Off", "Немає");
      break;
    case VOLUME: r.label = tr("Volume", "Гучність"), r.icon = ui::kVolume, slider(m.now.volume * 10); break;
    case BRIGHTNESS: r.label = tr("Brightness", "Яскравість"), r.icon = ui::kSun, slider(m.now.brightness * 25); break;
    case UPDATE:
      r.label = tr("System update", "Оновлення"), r.icon = ui::kUpdate, r.more = true;
      if (m.update.state == ARC_UPDATE_AVAILABLE) r.value = m.update.version, r.tone = ui::kGood;
      break;
    case STORAGE: r.label = tr("Storage", "Сховище"), r.icon = ui::kStorage, r.more = true; break;
    case LANGUAGE:
      r.label = tr("Language", "Мова"), r.icon = ui::kLanguage, r.adjustable = true;
      r.value = tr("English", "Українська");
      break;
    case ZONE:
      r.label = tr("Time zone", "Часовий пояс"), r.icon = ui::kClock, r.more = true;
      if (!ui::look().compact) {  // its first city
        snprintf(r.text, sizeof r.text, "%s", ui::zoneName(m.now.zone));
        for (char *c = r.text; *c; c++)
          if (*c == ',') c[0] = c[1] = 0;
        r.value = r.text;
      }
      break;
    case THEME:
      r.label = tr("Theme", "Тема"), r.icon = ui::kTheme, r.adjustable = true;
      r.value = m.now.theme_name;
      break;
    case GAMEPAD:
      r.label = tr("Gamepad", "Геймпад"), r.icon = ui::kGames, r.more = true;
      if (m.pad.connected) r.value = *m.pad.name ? m.pad.name : tr("On", "Є"), r.tone = ui::kGood;
      else if (m.pad.pairing || m.pad.connecting) r.value = "...";
      break;
    case ABOUT: r.label = tr("About", "Про систему"), r.icon = ui::kInfo, r.more = true; break;
    case RESET: r.label = tr("Factory reset", "Скинути все"), r.icon = ui::kReset, r.more = true; break;
  }
}

void adjust(void *, int i, int direction) {
  const auto step = [&](uint32_t which, int value, int low, int high) {  // a slider stops at its ends
    value += direction;
    if (value >= low && value <= high) api().set_setting(which, value);
  };
  const auto cycle = [&](uint32_t which, int value, int count) {
    api().set_setting(which, (value + direction + count) % count);
  };
  switch (m.rows.at(i)) {
    case LANGUAGE: cycle(ARC_SET_LANGUAGE, m.now.language, ARC_LANG_COUNT); break;
    case VOLUME: step(ARC_SET_VOLUME, m.now.volume, 0, 10); break;
    case BRIGHTNESS: step(ARC_SET_BRIGHTNESS, m.now.brightness, 1, 4); break;
    case THEME: cycle(ARC_SET_THEME, m.now.theme, m.now.theme_count); break;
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
      case WIFI: ui::wifi(); break;
      case GAMEPAD: gamepadScreen(); break;
      case UPDATE: updateScreen(); break;
      case STORAGE: storageScreen(); break;
      case ZONE: ui::timeZone(); break;
      case ABOUT: aboutScreen(); break;
      case RESET:
        if (reset()) return;
        break;
    }
  }
}

}  // namespace
}  // namespace settings

extern "C" int game_main(const ArcSys *sys) {
  if (!arc::ui::begin(sys)) return -1;
  const ArcSystemApi &a = arc::ui::api();
  if (a.hdr.size < offsetof(ArcSystemApi, dev_mode_set) + sizeof a.dev_mode_set) return -1;
  settings::run();
  return 0;
}
