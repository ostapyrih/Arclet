// Online clock: the online API in one small game (spec 7.4). Network time, a text
// downloaded over HTTPS from one listed host, and that text kept as content for
// offline. LEFT/RIGHT change the time zone, A fetches the message again.
#include <arclet/arclet.h>
#include <stdio.h>
#include <string.h>

namespace {
const char *kMotdUrl = "https://ostapyrih.github.io/Arclet-Store/motd.txt";

bool uk() { return arc::sys().language() == ARC_LANG_UK; }
const char *T(const char *en, const char *ua) { return uk() ? ua : en; }

char motd[512];
char note[64];

void loadCached() {
  const int32_t n = arc::sys().content_load("motd.txt", 0, motd, sizeof motd - 1);
  motd[n > 0 ? n : 0] = 0;
}

// Blocks for a few seconds: the caller draws "loading" first.
void fetch() {
  static char buf[sizeof motd];
  int32_t status = 0;
  const int32_t n = arc::sys().http_get(kMotdUrl, buf, sizeof buf - 1, &status);
  if (n >= 0) {
    buf[n] = 0;
    memcpy(motd, buf, size_t(n) + 1);
    arc::sys().content_save("motd.txt", motd, uint32_t(n));
    snprintf(note, sizeof note, "%s", T("Updated.", "Оновлено."));
  } else if (n == ARC_NET_EDENIED) {
    snprintf(note, sizeof note, "%s", T("Not allowed online.", "Без дозволу на інтернет."));
  } else if (n == ARC_NET_EOFFLINE) {
    snprintf(note, sizeof note, "%s", T("Offline.", "Немає мережі."));
  } else {
    snprintf(note, sizeof note, "%s %d/%d", T("Failed:", "Помилка:"), int(n), int(status));
  }
}

const char *netText(int s) {
  switch (s) {
    case ARC_NET_ONLINE: return T("online", "в мережі");
    case ARC_NET_CONNECTING: return T("connecting", "підключаюсь");
    case ARC_NET_DENIED: return T("not allowed", "без дозволу");
    default: return T("offline", "офлайн");
  }
}
}  // namespace

extern "C" int game_main(const SystemApi *sys) {
  const bool mono = sys->display_class() == ARC_DISPLAY_MONO;
  if (sys->gfx_begin(mono ? ARC_GFX_MONO : ARC_GFX_COLOR16) != 0) return -1;
  const int W = arc::width(), H = arc::height();
  const uint32_t fg = 7, bg = mono ? 0 : 1, accent = mono ? 7 : 10, dim = mono ? 7 : 6;
  arc::frameRate(10);
  int tz = 2;  // hours from UTC; Kyiv in winter
  arc::saveRead("tz", tz);
  loadCached();
  bool want_fetch = sys->net_status() == ARC_NET_ONLINE && !motd[0];

  while (arc::running()) {
    arc::nextFrame();
    if (arc::pressed(ARC_BTN_LEFT) && tz > -12) tz--, arc::saveWrite("tz", tz);
    if (arc::pressed(ARC_BTN_RIGHT) && tz < 14) tz++, arc::saveWrite("tz", tz);
    if (arc::pressed(ARC_BTN_A)) want_fetch = true;

    const uint32_t now = sys->time_unix();
    char clock[16], zone[16];
    if (now) {
      const uint32_t t = uint32_t(int64_t(now) + tz * 3600) % 86400;
      snprintf(clock, sizeof clock, "%02u:%02u:%02u", unsigned(t / 3600), unsigned(t / 60 % 60), unsigned(t % 60));
    } else {
      snprintf(clock, sizeof clock, "--:--:--");
    }
    snprintf(zone, sizeof zone, "UTC%+d", tz);

    arc::clear(bg);
    arc::font(ARC_FONT_LARGE);
    arc::text(clock, W / 2, mono ? 2 : 10, accent, ARC_ALIGN_CENTER);
    arc::font(ARC_FONT_SMALL);
    char line[64];
    snprintf(line, sizeof line, "%s  %s", zone, netText(sys->net_status()));
    arc::text(line, W / 2, mono ? 20 : 30, dim, ARC_ALIGN_CENTER);
    arc::font(ARC_FONT_MAIN);
    const int my = mono ? 28 : 44;
    if (want_fetch) {
      arc::text(T("Loading...", "Завантажую..."), W / 2, my, fg, ARC_ALIGN_CENTER);
      arc::endFrame();
      fetch();
      want_fetch = false;
      continue;
    }
    sys->text_box(motd[0] ? motd : T("A: get the message of the day", "A: отримати повідомлення дня"), 3, my, W - 6,
                  fg, ARC_ALIGN_CENTER);
    if (note[0]) {
      arc::font(ARC_FONT_SMALL);
      arc::text(note, W / 2, H - 7, dim, ARC_ALIGN_CENTER);
    }
    arc::endFrame();
  }
  return 0;
}
