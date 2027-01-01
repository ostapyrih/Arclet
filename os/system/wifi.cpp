#include <string.h>

#include <stdio.h>

#include "system/ui.h"

namespace arc::ui {
namespace {

constexpr char kName[] = "Wi-Fi";

// The rows that are there now: networks by number, then the actions.
struct Rows {
  static constexpr int kMax = 16;
  uint8_t tags[kMax];
  int count = 0;
  void clear() { count = 0; }
  void add(int tag) { if (count < kMax) tags[count++] = uint8_t(tag); }
  int at(int i) const { return i >= 0 && i < count ? tags[i] : -1; }
};

constexpr int kNetworks = 11;  // shown: the strongest ones
enum { STATE = 100, OTHER, SEARCH, FORGET };

ArcNetStatus net;
Rows rows;
char line[160];

int count(void *) {
  api().net_status(&net);
  rows.clear();
  rows.add(STATE);
  if (!net.scanning) {
    for (int i = 0; i < int(net.count) && i < kNetworks; i++) rows.add(i);
    rows.add(OTHER);
    rows.add(SEARCH);
  }
  if (net.saved) rows.add(FORGET);
  return rows.count;
}

void row(void *, int i, Row &r) {
  const int tag = rows.at(i);
  ArcNetwork found;
  switch (tag) {
    case STATE:
      r.label = kName, r.icon = Icon::kWifi, r.info = true;
      if (net.scanning) r.value = tr("Searching...", "Шукаю...");
      else if (net.state == ARC_WIFI_CONNECTED) r.value = net.ip;
      else if (net.state == ARC_WIFI_CONNECTING) r.value = tr("Connecting...", "Підключаюсь...");
      else if (net.state == ARC_WIFI_FAILED) r.value = tr("No connection", "Немає зв'язку"), r.tone = kWarn;
      else if (!net.count) r.value = tr("No networks", "Немає мереж");
      else r.value = tr("On", "Увімкнено");
      break;
    case OTHER: r.label = tr("Other network", "Інша мережа"), r.icon = Icon::kWifi, r.more = true; break;
    case SEARCH: r.label = tr("Search again", "Шукати знову"), r.more = true; break;
    case FORGET: r.label = tr("Forget network", "Забути мережу"), r.more = true; break;
    default: {
      if (!api().net_network(uint32_t(tag), &found)) return;
      r.label = found.ssid, r.icon = Icon::kWifi;
      if (net.state == ARC_WIFI_CONNECTED && !strcmp(found.ssid, net.ssid)) {
        r.value = look().compact ? "OK" : tr("Connected", "Підключено"), r.tone = kGood;
        return;
      }
      const int bars = found.rssi >= -55 ? 4 : found.rssi >= -67 ? 3 : found.rssi >= -78 ? 2 : 1;
      // The console's snprintf has no "%.*s".
      snprintf(r.text, sizeof r.text, "%s....", found.open ? "" : "* ");
      memset(r.text + strlen(r.text) - 4, '|', size_t(bars));
      r.value = r.text;
    }
  }
}

// After a network was chosen: wait for the result, then say how it went. B goes back, and
// the console keeps connecting.
void join(const char *ssid) {
  const ArcSys &s = system();
  while (!closing()) {
    s.core->next_frame();
    if (navigation() & ARC_BTN_B) return;
    api().net_status(&net);
    if (net.state == ARC_WIFI_CONNECTED && !strcmp(net.ssid, ssid)) {
      snprintf(line, sizeof line, "%s %s\n%s", tr("Connected to", "Підключено до"), net.ssid, net.ip);
      return notice(kName, line);
    }
    if (net.state == ARC_WIFI_FAILED) {
      snprintf(line, sizeof line, "%s %s.\n%s", tr("Could not connect to", "Не вдалося підключитися до"), ssid,
               tr("Check the password and try again.", "Перевір пароль і спробуй ще раз."));
      return notice(kName, line);
    }
    snprintf(line, sizeof line, "%s %s...", tr("Connecting to", "Підключаюсь до"), ssid);
    working(kName, line, -1);
  }
}

}  // namespace

void wifi() {
  int selected = 1;
  api().net_scan();
  for (;;) {
    const int choice = list({kName, nullptr, count, row}, selected);
    if (choice == kBack) return;
    const int tag = rows.at(choice);
    if (tag == SEARCH) {
      api().net_scan();
      selected = 1;
    } else if (tag == FORGET) {
      if (confirm(kName, tr("Forget this network?", "Забути цю мережу?"))) api().net_forget();
    } else {
      ArcNetwork found{};
      char ssid[40] = "", password[65] = "";
      if (tag == OTHER) {  // one that hides its name
        if (!keyboard(kName, tr("Name", "Назва"), ssid, 33, kCyrillic) || !*ssid) continue;
      } else {
        if (!api().net_network(uint32_t(tag), &found)) continue;
        snprintf(ssid, sizeof ssid, "%s", found.ssid);
      }
      if (!found.open && !keyboard(ssid, tr("Password", "Пароль"), password, 64)) continue;
      api().net_join(ssid, password);
      wipe(password, sizeof password);
      join(ssid);
      if (state().wifi == ARC_WIFI_CONNECTED) return;
      selected = 1;
    }
  }
}

}  // namespace arc::ui
