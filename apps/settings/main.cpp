#include "settings.h"

namespace settings {
namespace {

enum { WIFI, GAMEPAD, VOLUME, BRIGHTNESS, THEME, LANGUAGE, ZONE };

struct {
  Rows rows;
  ArcSettings now;
  ArcNetStatus net;
  ArcPadStatus pad;
  ArcUpdateStatus update;
  ArcSystemInfo info;
} m;

void look() {
  api().settings(&m.now);
  api().net_status(&m.net);
  api().pad_status(&m.pad);
  api().update_status(&m.update);
  api().system_info(&m.info);
}

const char *city(char *out, size_t size) {  // the first of its zone
  snprintf(out, size, "%s", ui::zoneName(m.now.zone));
  for (char *c = out; *c; c++)
    if (*c == ',') *c = 0;
  return out;
}

// ---------------- a few settings of one kind
enum { NETWORK, SCREEN, STORAGE, LOCALE, UPDATE, ABOUT, PLACES };

template <int kFirst, int kLast>
int count(void *) {
  look();
  m.rows.clear();
  for (int tag = kFirst; tag <= kLast; tag++)
    if ((tag != THEME || (!ui::look().mono && m.now.theme_count > 1)) && (tag != GAMEPAD || m.pad.supported)) m.rows.add(tag);
  return m.rows.count;
}

void row(void *, int i, ui::Row &r) {
  const auto slider = [&](int percent) {
    r.level = int8_t(percent), r.adjustable = true;
    snprintf(r.text, sizeof r.text, "%d%%", percent);
    r.value = r.text;
  };
  switch (m.rows.at(i)) {
    case WIFI:
      r.label = "Wi-Fi", r.icon = ui::kWifi, r.more = true;
      if (m.net.state == ARC_WIFI_CONNECTED) r.value = m.net.ssid, r.tone = ui::kGood;
      else r.value = m.net.state == ARC_WIFI_CONNECTING ? "..." : tr("Off", "Немає");
      break;
    case VOLUME: r.label = tr("Volume", "Гучність"), r.icon = ui::kVolume, slider(m.now.volume * 10); break;
    case BRIGHTNESS: r.label = tr("Brightness", "Яскравість"), r.icon = ui::kSun, slider(m.now.brightness * 25); break;
    case LANGUAGE:
      r.label = tr("Language", "Мова"), r.icon = ui::kLanguage, r.adjustable = true;
      r.value = tr("English", "Українська");
      break;
    case ZONE:
      r.label = tr("Time zone", "Часовий пояс"), r.icon = ui::kClock, r.more = true;
      if (!ui::look().compact) r.value = city(r.text, sizeof r.text);
      break;
    case THEME:
      r.label = tr("Theme", "Тема"), r.icon = ui::kTheme, r.adjustable = true;
      r.value = m.now.theme_name;
      break;
    case GAMEPAD:
      r.label = tr("Gamepad", "Геймпад"), r.icon = ui::kGames, r.more = true;
      if (m.pad.connected) r.value = *m.pad.name ? m.pad.name : tr("On", "Є"), r.tone = ui::kGood;
      else r.value = m.pad.pairing || m.pad.connecting ? "..." : tr("Off", "Немає");
      break;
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

const char *placeName(int place) {
  switch (place) {
    case NETWORK: return m.pad.supported ? tr("Wireless", "З’єднання") : "Wi-Fi";
    case SCREEN: return tr("Sound", "Звук, екран");
    case STORAGE: return tr("Storage", "Сховище");
    case LOCALE: return tr("Language", "Мова і час");
    case UPDATE: return tr("Update", "Оновлення");
  }
  return tr("About", "Про систему");
}

void smallScreen(int place, int (*count)(void *)) {
  int selected = 0;
  for (;;) {
    const int choice = ui::list({placeName(place), nullptr, count, row, adjust}, selected);
    if (choice == ui::kBack) return;
    switch (m.rows.at(choice)) {
      case WIFI: ui::wifi(); break;
      case GAMEPAD: gamepadScreen(); break;
      case ZONE: ui::timeZone(); break;
    }
  }
}

// ---------------- the first screen: six pictures, and how the chosen one stands now
// What it says about itself; `tone` for its colour.
const char *standing(int place, char *out, size_t size, uint8_t &tone) {
  tone = ui::kPlain;
  switch (place) {
    case NETWORK:
      if (m.net.state != ARC_WIFI_CONNECTED) return m.net.state == ARC_WIFI_CONNECTING ? "..." : tr("Not connected", "Не підключено");
      tone = ui::kGood;
      return m.net.ssid;
    case SCREEN:
      snprintf(out, size, tr("Volume %d%%, light %d%%", "Гучність %d%%, яскравість %d%%"), m.now.volume * 10, m.now.brightness * 25);
      return out;
    case STORAGE:
      if (!m.info.flash_total) return "...";
      snprintf(out, size, tr("%d%% free", "Вільно %d%%"), 100 - int(m.info.flash_used * 100 / m.info.flash_total));
      return out;
    case LOCALE: {
      char name[48];
      snprintf(out, size, "%s, %s", tr("English", "Українська"), city(name, sizeof name));
      return out;
    }
    case UPDATE:
      if (m.update.state == ARC_UPDATE_AVAILABLE) {
        tone = ui::kAccent;
        snprintf(out, size, "%s %s", tr("New version", "Нова версія"), m.update.version);
      } else {
        snprintf(out, size, "Arclet OS %s", m.update.current);
      }
      return out;
  }
  return m.info.name;
}

void place(int i, int &x, int &y, int &w, int &h) {
  const ui::Look &l = ui::look();
  if (l.compact) {
    w = 19, h = 14, x = (l.w - PLACES * 21 + 2) / 2 + i * 21, y = l.bar_h + 2;
    return;
  }
  const int gap = 4, room = ui::bottom() - 11 - l.bar_h;
  w = (l.w - 2 * l.pad - 2 * gap) / 3, h = (room - 2 * gap) / 2;
  x = l.pad + i % 3 * (w + gap), y = l.bar_h + gap + i / 3 * (h + gap);
}

void drawPlaces(int selected) {
  static const uint8_t icons[PLACES] = {ui::kWifi, ui::kSun, ui::kStorage, ui::kLanguage, ui::kUpdate, ui::kInfo};
  const ui::Look &l = ui::look();
  const auto &text = *ui::system().text;
  char line[96], fitted[96];
  uint8_t tone;
  const char *now = standing(selected, line, sizeof line, tone);
  const uint32_t inks[] = {l.dim, l.good, l.accent, l.warn};
  ui::frame(tr("Settings", "Налаштування"));
  for (int i = 0; i < PLACES; i++) {
    const bool on = i == selected, mark = i == UPDATE && m.update.state == ARC_UPDATE_AVAILABLE;
    int x, y, w, h;
    place(i, x, y, w, h);
    if (on || !l.mono) ui::box(x, y, w, h, 1, on ? l.accent : l.panel);
    const uint32_t ink = on ? l.sel_fg : l.fg;
    if (l.compact) {
      ui::icon(icons[i], x + (w - ui::kIconW + 1) / 2, y + (h - ui::kIconH) / 2, 1, ink);
    } else {
      ui::icon(icons[i], x + (w - 2 * ui::kIconW) / 2, y + (h - 2 * ui::kIconH - 9) / 2, 2, on ? ink : l.accent);
      text.use(text.font(l.small));
      ui::fit(placeName(i), w, fitted, sizeof fitted);
      text.use(text.font(l.font));
      ui::small(fitted, x + w / 2, y + (h + 2 * ui::kIconH - 9) / 2 + 4, ink, ARC_ALIGN_CENTER);
    }
    if (mark) ui::system().gfx->fill_rect(x + w - 5, y + 2, 3, 3, l.mono ? ink : l.warn);
  }
  int y = ui::bottom() - (l.compact ? 8 : 11);
  if (l.compact) text.draw(placeName(selected), l.w / 2, y - 12, l.fg, ARC_ALIGN_CENTER);
  text.use(text.font(l.small));
  ui::fit(now, l.w - 2 * l.pad, fitted, sizeof fitted);
  text.use(text.font(l.font));
  ui::small(fitted, l.w / 2, y + !l.compact * 2, inks[tone], ARC_ALIGN_CENTER);
  ui::footer(ui::hints(tr("open", "відкрити")));
  ui::system().gfx->end_frame();
}

void run() {
  int selected = NETWORK;
  api().storage_measure();
  while (!ui::closing()) {
    ui::system().core->next_frame();
    look();
    const bool line = ui::look().compact;  // six in a row there, two rows of three here
    uint32_t nav = ui::navigation();
    for (int i = 0; ui::touch().tap && i < PLACES; i++) {
      int x, y, w, h;
      place(i, x, y, w, h);
      if (ui::touch().on(x, y, x + w, y + h)) selected = i, nav |= ARC_BTN_A;
    }
    const int down = line ? 1 : 3;
    selected += (nav & ARC_BTN_RIGHT ? 1 : 0) - (nav & ARC_BTN_LEFT ? 1 : 0) + (nav & ARC_BTN_DOWN ? down : 0) -
                (nav & ARC_BTN_UP ? down : 0) + PLACES;
    selected %= PLACES;
    if (nav & ARC_BTN_B) return;
    if (!(nav & ARC_BTN_A)) {
      drawPlaces(selected);
      continue;
    }
    switch (selected) {
      case NETWORK: m.pad.supported ? smallScreen(NETWORK, count<WIFI, GAMEPAD>) : ui::wifi(); break;
      case SCREEN: smallScreen(SCREEN, count<VOLUME, THEME>); break;
      case STORAGE: storageScreen(); break;
      case LOCALE: smallScreen(LOCALE, count<LANGUAGE, ZONE>); break;
      case UPDATE: updateScreen(); break;
      case ABOUT:
        if (aboutScreen()) return;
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
