#include <string.h>

#include "settings.h"

namespace settings {
namespace {

constexpr int kNetworks = 12;  // shown: the strongest ones
enum { SEARCH = 100, FORGET, BACK };

ArcNetStatus net;
Rows rows;
char line[160];

int count(void *) {
  api().net_status(&net);
  rows.clear();
  if (!net.scanning) {
    for (int i = 0; i < int(net.count) && i < kNetworks; i++) rows.add(i);
    rows.add(SEARCH);
  }
  if (net.saved) rows.add(FORGET);
  rows.add(BACK);
  return rows.count;
}

void row(void *, int i, ui::Row &r) {
  static char signal[8];
  const int tag = rows.at(i);
  ArcNetwork found;
  if (tag < SEARCH) {
    if (!api().net_network(uint32_t(tag), &found)) return;
    const bool current = net.state == ARC_WIFI_CONNECTED && !strcmp(found.ssid, net.ssid);
    snprintf(r.text, sizeof r.text, "%s%s", current ? "> " : "", found.ssid);
    r.label = r.text;
    const int bars = found.rssi >= -55 ? 4 : found.rssi >= -67 ? 3 : found.rssi >= -78 ? 2 : 1;
    // The console's snprintf has no "%.*s".
    snprintf(signal, sizeof signal, "%s....", found.open ? "" : "* ");
    memset(signal + strlen(signal) - 4, '|', size_t(bars));
    r.value = signal;
  }
  if (tag == SEARCH) r.label = tr("Search again", "Шукати знову");
  if (tag == FORGET) r.label = tr("Forget network", "Забути мережу");
  if (tag == BACK) r.label = kBackLabel();
}

const char *state() {
  switch (net.state) {
    case ARC_WIFI_CONNECTED:
      snprintf(line, sizeof line, "%s %s\n%s", tr("Connected to", "Підключено до"), net.ssid, net.ip);
      break;
    case ARC_WIFI_CONNECTING: snprintf(line, sizeof line, "%s %s...", tr("Connecting to", "Підключаюсь до"), net.ssid); break;
    case ARC_WIFI_FAILED:
      snprintf(line, sizeof line, "%s %s", tr("Could not connect to", "Не вдалося підключитися до"), net.ssid);
      break;
    default: snprintf(line, sizeof line, "%s", tr("Not connected", "Не підключено"));
  }
  return line;
}

const char *message(void *) {
  state();
  const size_t n = strlen(line);
  if (net.scanning) snprintf(line + n, sizeof line - n, "\n%s", tr("Searching for networks...", "Шукаю мережі..."));
  else if (!net.count) snprintf(line + n, sizeof line - n, "\n%s", tr("No networks found.", "Мереж не знайдено."));
  return line;
}

// After a network was chosen: wait for the result, then say how it went. B goes back, and
// the console keeps connecting.
void join(const char *ssid) {
  const SystemApi &s = ui::system();
  while (!ui::closing()) {
    s.next_frame();
    if (ui::navigation() & ARC_BTN_B) return;
    api().net_status(&net);
    if (net.state == ARC_WIFI_CONNECTED && !strcmp(net.ssid, ssid)) return ui::notice(kWifiLabel(), state());
    if (net.state == ARC_WIFI_FAILED) {
      snprintf(line, sizeof line, "%s %s.\n%s", tr("Could not connect to", "Не вдалося підключитися до"), ssid,
               tr("Check the password and try again.", "Перевір пароль і спробуй ще раз."));
      return ui::notice(kWifiLabel(), line);
    }
    snprintf(line, sizeof line, "%s %s...", tr("Connecting to", "Підключаюсь до"), ssid);
    ui::working(kWifiLabel(), line, -1);
  }
}

}  // namespace

void wifiScreen() {
  int selected = 0;
  api().net_scan();
  for (;;) {
    const int choice = ui::list({kWifiLabel(), nullptr, count, row, nullptr, message}, selected);
    const int tag = rows.at(choice);
    if (choice == ui::kBack || tag == BACK) return;
    if (tag == SEARCH) {
      api().net_scan();
    } else if (tag == FORGET) {
      if (ui::confirm(kWifiLabel(), tr("Forget this network?", "Забути цю мережу?"))) api().net_forget();
    } else {
      ArcNetwork found;
      if (!api().net_network(uint32_t(tag), &found)) continue;
      char ssid[40], password[65] = "";
      snprintf(ssid, sizeof ssid, "%s", found.ssid);
      if (!found.open && !ui::keyboard(ssid, tr("Password", "Пароль"), password, 64)) continue;
      api().net_join(ssid, password);
      ui::wipe(password, sizeof password);
      join(ssid);
      selected = 0;
    }
  }
}

}  // namespace settings
