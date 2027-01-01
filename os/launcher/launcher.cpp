#include "launcher/launcher.h"

#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include "engine/api.h"
#include "engine/gfx.h"
#include "hal/features.h"
#include "launcher/ui_text.h"
#include "system/install_wait.h"
#include "system/ui_kernel.h"
#include "system/zones.h"

namespace arclet::launcher {

namespace {

namespace ui = arc::ui;

const ArcSys *S = nullptr;
LauncherHost *H = nullptr;

int lang() { return H->setting("lang"); }
const char *T(Str s) { return tr(lang(), s); }

// ---------------- arc::ui over the launcher's host: what its screens ask the System API for

NetInfo g_net;  // the strings of the last net_status()

void readState(ArcSystemState *out) {
  *out = {};
  out->clock = int16_t(H->clock());
  out->battery = int8_t(std::clamp(H->battery(), -1, 100));
  out->wifi = uint8_t(H->netState());
  out->language = uint8_t(lang());
  out->power = H->powerStatus();
  out->developer = H->developer();
}
void readSettings(ArcSettings *out) {
  *out = {};
  out->language = uint8_t(lang());
  out->zone = uint16_t(H->setting("tz"));
  out->theme_name = "";
}
void writeSetting(uint32_t which, int value) {
  if (which == ARC_SET_ZONE) H->setSetting("tz", value);
}
void readNet(ArcNetStatus *out) {
  g_net = H->net();
  *out = {uint8_t(g_net.state), g_net.saved, g_net.scanning, 0, uint32_t(g_net.networks.size()), g_net.ssid.c_str(), g_net.ip.c_str()};
}
int readNetwork(uint32_t i, ArcNetwork *out) {
  if (i >= g_net.networks.size()) return 0;
  const WifiNet &n = g_net.networks[i];
  *out = {n.ssid.c_str(), int16_t(n.rssi), n.open, 0};
  return 1;
}

const ArcSystemApi &hostApi() {
  static const ArcSystemApi api = [] {
    ArcSystemApi a{};
    a.state = readState;
    a.canvas = [] { engine::beginUi(); };
    a.settings = readSettings, a.set_setting = writeSetting;
    a.net_status = readNet, a.net_network = readNetwork;
    a.net_scan = [] { H->netScan(); };
    a.net_join = [](const char *ssid, const char *password) { H->netJoin(ssid, password); };
    a.net_forget = [] { H->netForget(); };
    return a;
  }();
  return api;
}

constexpr ui::Kernel kKernel = {
    [] { return H->navigation(); },
    [] { return !H->launchRequest().empty(); },  // unwinds every screen back to home()
};

bool g_open = false;
void open(const ArcSys *sys, LauncherHost &host) {
  S = sys;
  H = &host;
  g_open = ui::begin(sys, &hostApi(), &kKernel);
}

int dialog(const std::string &title, const std::string &message, const std::vector<std::string> &buttons, int sel,
           bool show_before_input = false) {
  const char *labels[3];
  const int n = int(std::min(buttons.size(), std::size_t(3)));
  for (int i = 0; i < n; i++) labels[i] = buttons[size_t(i)].c_str();
  return show_before_input ? ui::ask(title.c_str(), message.c_str(), labels, n)
                           : ui::dialog(title.c_str(), message.c_str(), labels, n, sel);
}
void notice(const std::string &title, const std::string &text) { ui::notice(title.c_str(), text.c_str()); }

std::string kb(uint32_t bytes) {
  char b[16];
  return ui::sizeText(bytes, b, sizeof b);
}

std::string fmt(Str s, const std::string &arg) {
  char b[160];
  snprintf(b, sizeof b, T(s), arg.c_str());
  return b;
}

// A list of a few fixed rows, under a card that says what they are about.
struct Menu {
  const char *title;
  ui::Card about;
  std::vector<std::pair<const char *, uint8_t>> rows;  // label, icon
  const char *message = nullptr;
  bool back = true;

  int show(int selected = 0) const {
    ui::List list{title, const_cast<Menu *>(this),
                  [](void *p) { return int(static_cast<Menu *>(p)->rows.size()); },
                  [](void *p, int i, ui::Row &r) {
                    const auto &row = static_cast<Menu *>(p)->rows[size_t(i)];
                    r.label = row.first, r.icon = row.second, r.more = true;
                  }};
    if (*about.title) list.card = [](void *p, ui::Card &c) { c = static_cast<Menu *>(p)->about; };
    if (message) list.message = [](void *p) { return static_cast<Menu *>(p)->message; };
    list.back = back;
    return ui::list(list, selected);
  }
};

// ---------------- a new console: language, Wi-Fi, time zone, Arclet ID. B returns a step.

// The app to open at once, or "".
std::string welcome() {
  enum { LANGUAGE, WIFI, ZONE, ACCOUNT, DONE };
  int step = LANGUAGE;
  const auto about = [](const char *title, const char *line, uint8_t icon) {
    ui::Card c;
    c.title = title, c.line1 = line, c.icon = icon;
    return c;
  };
  while (step < DONE) {
    if (step == LANGUAGE) {
      const int pick = Menu{"Language / Мова", about("Arclet", "Hello! / Привіт!", ui::kLanguage),
                            {{"English", 0}, {"Українська", 0}}, nullptr, false}.show(lang());
      if (pick < 0) return "";  // something else opened first: asked again next time
      if (pick != lang() || !H->setting("tz_set")) {
        H->setSetting("lang", pick);
        H->setSetting("tz", pick == ARC_LANG_UK ? zones::kKyiv : zones::kUtc);
      }
      step = WIFI;
      continue;
    }
    int go = 1;
    if (step == WIFI) {
      // Follows the network: a console that knows one may be joining it right now.
      static bool connected;
      static std::string network;
      ui::List list{T(S_WIFI), nullptr,
                    [](void *) {
                      const NetInfo net = H->net();
                      connected = net.state == NetInfo::CONNECTED;
                      network = connected ? net.ssid : T(S_WIFI);
                      return 2;
                    },
                    [](void *, int i, ui::Row &r) {
                      r.more = true;
                      r.label = T(i ? (connected ? S_OTHER_NETWORK : S_NOT_NOW) : connected ? S_NEXT : S_CHOOSE_NETWORK);
                    }};
      list.card = [](void *, ui::Card &c) {
        c.title = network.c_str(), c.icon = ui::kWifi;
        c.line1 = T(connected ? S_CONNECTED : S_WELCOME_WIFI), c.tone1 = connected ? ui::kGood : ui::kPlain;
      };
      int sel = 0;
      const int pick = ui::list(list, sel);
      if (pick < 0) go = -1;
      else if (pick == int(connected)) {
        const bool had = connected;
        ui::wifi();
        go = !had && H->net().state == NetInfo::CONNECTED;
      }
    } else if (step == ZONE) {
      go = ui::timeZone() ? 1 : -1;
      if (go > 0) H->setSetting("tz_set", 1);
    } else if (H->canRun("arclet-id") && !H->idLinked() && H->net().state == NetInfo::CONNECTED) {
      const int pick = Menu{T(S_NETWORK), about(T(S_NETWORK), T(S_WELCOME_ID), ui::kId),
                            {{T(S_SIGN_IN), 0}, {T(S_NOT_NOW), 0}}}.show();
      if (pick == 0) {
        H->setSetting("lang_set", 1);
        return "arclet-id";
      }
      if (pick < 0) go = -1;
    }
    if (ui::closing()) return "";
    step += go;
  }
  H->setSetting("lang_set", 1);
  return "";
}

// ---------------- the home screen: a card about the chosen place, and the dock of all of them

struct Place {
  int tag = 0;
  int icon = ui::kNoIcon;
  std::string title, line, note;  // note: in the accent colour
  bool mark = false;              // something waits there

  bool operator==(const Place &o) const {
    return tag == o.tag && title == o.title && line == o.line && note == o.note && mark == o.mark;
  }
};

void drawDownload(const CompanionDownload &download, uint32_t now) {
  const ui::Look &L = ui::look();
  const int w = std::min(L.w - 12, 200), h = L.compact ? 40 : 52, x = (L.w - w) / 2, y = (L.h - h) / 2;
  const int bx = x + 7, by = y + h - (L.compact ? 20 : 26), bw = w - 14;
  ui::outline(x, y, w, h, 1, L.accent, L.panel);
  std::string title = download.title;
  for (char &c : title)
    if (uint8_t(c) < 32 || c == 127) c = ' ';
  if (title.empty()) title = T(S_DOWNLOADING);
  char fitted[96];
  S->text->draw(ui::fit(title.c_str(), w - 12, fitted, sizeof fitted), L.w / 2, y + 6, L.fg, ARC_ALIGN_CENTER);
  if (download.progress >= 0) return ui::progress(bx, by, bw, download.progress);
  const int bar = L.compact ? 7 : 9, inner = bw - 4, span = inner / 4, travel = inner - span;
  const int tick = int(now / 16) % (2 * travel);
  S->gfx->rect(bx, by, bw, bar, L.dim);
  S->gfx->fill_rect(bx + 2 + std::min(tick, 2 * travel - tick), by + 2, span, bar - 4, L.accent);
  ui::small(T(S_DOWNLOADING), L.w / 2, by + bar + 4, L.dim, ARC_ALIGN_CENTER);
}

struct Dock {
  int x, y, tile_w, tile_h, pitch;
  explicit Dock(int n) {
    const ui::Look &L = ui::look();
    tile_w = L.compact ? 16 : 17, tile_h = L.compact ? 12 : 21;
    pitch = std::min((L.w - (L.compact ? 0 : 2 * L.pad) + pitchGap()) / n, tile_w + (L.compact ? 4 : 6));
    x = (L.w - pitch * n + pitchGap()) / 2;
    y = ui::bottom() - (L.compact ? 14 : 29);
  }
  static int pitchGap() { return ui::look().compact ? 0 : 2; }
  int at(int px, int n) const { return std::clamp((px - x) / pitch, 0, n - 1); }
};

void drawHome(const std::string &head, const std::vector<Place> &places, int sel) {
  const ui::Look &L = ui::look();
  const int n = int(places.size());
  const Dock dock(n);
  const Place &p = places[size_t(sel)];
  char fitted[96];
  ui::frame(head.c_str(), true);
  if (L.compact) {
    S->gfx->rect(4, 13, 30, 27, L.fg);
    ui::icon(p.icon, 7, 17, 2, L.accent);
    S->text->draw(ui::fit(p.title.c_str(), L.w - 43, fitted, sizeof fitted), 41, 15, L.fg, ARC_ALIGN_LEFT);
    S->text->use(S->text->font(L.small));
    ui::fit((p.note.empty() || p.tag == 0 ? p.line : p.note).c_str(), L.w - 43, fitted, sizeof fitted);
    ui::small(fitted, 41, 27, L.fg);
  } else {
    const int x = L.pad, y = L.bar_h + 4, h = dock.y - 6 - y, tx = x + 57, room = L.w - L.pad - 4 - tx;
    ui::box(x, y, L.w - 2 * x, h, 1, L.panel);
    S->gfx->fill_rect(x, y, 3, h, L.accent);
    S->gfx->rect(x + 8, y + (h - 40) / 2, 40, 40, L.accent);
    ui::icon(p.icon, x + 10, y + (h - 30) / 2, 3, L.accent);
    const int ty = y + (h - 42) / 2;
    S->text->use(S->text->font(L.large));
    const bool wide = S->text->width(p.title.c_str()) > room;
    if (wide) S->text->use(S->text->font(L.font));
    S->text->draw(ui::fit(p.title.c_str(), room, fitted, sizeof fitted), tx, ty + 5 * wide, L.fg, ARC_ALIGN_LEFT);
    S->text->use(S->text->font(L.small));
    ui::small(ui::fit(p.line.c_str(), room, fitted, sizeof fitted), tx, ty + 24, L.dim);
    S->text->use(S->text->font(L.small));
    ui::small(ui::fit(p.note.c_str(), room, fitted, sizeof fitted), tx, ty + 34, L.accent);
  }
  for (int i = 0; i < n; i++) {
    const int x = dock.x + i * dock.pitch;
    const bool on = i == sel;
    if (on || !L.mono) ui::box(x, dock.y, dock.tile_w, dock.tile_h, 1, on ? L.accent : L.panel);
    ui::icon(places[size_t(i)].icon, x + (dock.tile_w - ui::kIconW + 1) / 2, dock.y + (dock.tile_h - ui::kIconH) / 2, 1,
             on ? L.sel_fg : L.fg);
    if (places[size_t(i)].mark) {
      const uint32_t c = L.mono ? (on ? 0 : 7) : 8;
      S->gfx->fill_rect(x + dock.tile_w - 4, dock.y + 1, 3, 3, c);
    }
    if (on && !L.compact) S->gfx->fill_rect(x + 3, dock.y + dock.tile_h + 2, dock.tile_w - 6, 2, L.accent);
  }
  ui::footer(T(S_HOME_HINTS));
}

// Returns the chosen place. The picture is drawn again only when something on it changed.
template <typename Build>
int dockScreen(const std::string &head, const Build &build, int &sel) {
  std::vector<Place> places;
  uint32_t refreshed = 0;
  bool was_downloading = false, drawn = false;
  ArcSystemState last{};
  for (;;) {
    S->core->next_frame();
    const uint32_t now = S->core->millis();
    const CompanionDownload download = H->companion();
    if (places.empty() || (!download.active && (was_downloading || now - refreshed >= 500))) {
      auto next = build();
      if (!(next == places)) places = std::move(next), drawn = false;
      refreshed = now;
    }
    const int n = int(places.size()), before = sel;
    sel = std::clamp(sel, 0, n - 1);
    if (!download.active && ui::closing()) return -1;
    const uint32_t input = ui::navigation();
    uint32_t nav = download.active || was_downloading ? 0 : input;
    if (download.active || was_downloading) drawn = false;
    was_downloading = download.active;
    if (ARCLET_TOUCH && !download.active) {
      ui::Touch &finger = ui::touch();
      const Dock dock(n);
      sel = std::clamp(sel + finger.columns(dock.pitch), 0, n - 1);
      if (finger.tapped(0, dock.y - 3, ui::look().w, ui::look().h)) {  // a place; once more opens it
        const int to = dock.at(finger.x, n);
        if (to == sel) nav |= ARC_BTN_A;
        sel = to;
      } else if (finger.tapped(0, ui::look().bar_h + 2, ui::look().w, ui::look().h)) {
        nav |= ARC_BTN_A;
      }
    }
    if (nav & ARC_BTN_LEFT) sel = (sel + n - 1) % n;
    if (nav & ARC_BTN_RIGHT) sel = (sel + 1) % n;
    if (nav & ARC_BTN_A) return sel;

    ArcSystemState state = ui::state();
    state.reserved = state.wifi == ARC_WIFI_CONNECTING && (now / 500) % 2;  // the mark blinks
    if (drawn && sel == before && !memcmp(&state, &last, sizeof state)) continue;
    last = state, drawn = true;
    drawHome(head, places, sel);
    if (download.active) drawDownload(download, now);
    S->gfx->end_frame();
  }
}

// ---------------- screens

std::string countText(int n) {
  Str s = S_GAME_MANY;
  if (lang() == ARC_LANG_UK) {
    if (n % 10 == 1 && n % 100 != 11) s = S_GAME_ONE;
    else if (n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 12 || n % 100 > 14)) s = S_GAME_FEW;
  } else if (n == 1) {
    s = S_GAME_ONE;
  }
  return std::to_string(n) + " " + T(s);
}

// Downloading: a progress bar until the console restarts (or the download fails). Also
// shown when Settings were left during the download.
void installScreen() {
  for (;;) {
    S->core->next_frame();
    ui::navigation();  // keeps the dev console alive; nothing to choose here
    const UpdateInfo u = H->update();
    if (u.state == UpdateInfo::FAILED) return notice(T(S_UPDATE_FAILED), u.error);
    const bool restarting = u.state == UpdateInfo::RESTARTING;
    ui::working(T(S_SYSTEM_UPDATE), restarting ? T(S_RESTARTING) : (std::string(T(S_DOWNLOADING)) + " " + u.version).c_str(),
                restarting ? 100 : u.progress, T(S_DONT_POWER_OFF));
  }
}

void updateScreen() {
  const UpdateInfo first = H->update();
  const auto online = [] { return H->net().state == NetInfo::CONNECTED; };
  if (first.state != UpdateInfo::AVAILABLE && first.state != UpdateInfo::CHECKING && online()) H->updateCheck();
  int sel = 0;
  enum { CHECK, INSTALL, WIFI, WAIT };
  static int action;
  static std::string text;
  for (;;) {
    const int r = ui::list({T(S_SYSTEM_UPDATE), nullptr,
                            [](void *) {
                              const UpdateInfo u = H->update();
                              const bool found = u.state == UpdateInfo::AVAILABLE;
                              action = H->net().state != NetInfo::CONNECTED ? WIFI : found ? INSTALL
                                       : u.state == UpdateInfo::CHECKING ? WAIT : CHECK;
                              return int(action != WAIT);
                            },
                            [](void *, int, ui::Row &row) {
                              row.label = T(action == WIFI ? S_WIFI : action == INSTALL ? S_INSTALL : S_CHECK_AGAIN);
                              row.more = true;
                            },
                            nullptr,
                            [](void *) {
                              const UpdateInfo u = H->update();
                              text = std::string(T(S_VERSION)) + " " + u.current + "\n";
                              if (action == WIFI && u.state != UpdateInfo::AVAILABLE) text += T(S_NEED_WIFI);
                              else if (u.state == UpdateInfo::CHECKING) text += T(S_CHECKING);
                              else if (u.state == UpdateInfo::UP_TO_DATE) text += T(S_UP_TO_DATE);
                              else if (u.state == UpdateInfo::AVAILABLE) text += fmt(S_UPDATE_AVAILABLE, u.version);
                              else if (u.state == UpdateInfo::FAILED) text += std::string(T(S_UPDATE_FAILED)) + ": " + u.error;
                              return text.c_str();
                            }}, sel);
    if (r < 0) return;
    if (action == CHECK) H->updateCheck();
    if (action == WIFI) ui::wifi();
    if (action == INSTALL) {
      H->updateInstall();
      installScreen();
    }
  }
}

// ---- Store (spec 7.1)

// Observe until completion, or return to the menu without cancelling the worker.
bool storeInstallScreen(const StoreGame &g) {
  const StoreInfo before = H->store();
  if (before.job == StoreInfo::JOB_DOWNLOADING) {
    if (before.job_id != g.id) {
      notice(T(S_STORE), T(S_STORE_INSTALL_BUSY));
      return false;
    }
  } else {
    H->storeInstall(g.id);
  }
  InstallWait wait(S->core->millis());
  using Result = InstallWait::Result;
  while (!ui::closing()) {
#if defined(ARCLET_STUDIO_S3)
    // An overdue frame makes next_frame return without blocking. The
    // system-core launcher outranks the network task, so grant the pending
    // install at least one scheduler tick even while rendering overruns.
    S->core->delay_ms(1);
#endif
    S->core->next_frame();
    const uint32_t nav = ui::navigation();
    const StoreInfo st = H->store();
    const Result result = wait.poll(S->core->millis(), st.job_id == g.id, st.job == StoreInfo::JOB_DONE,
                                    st.job == StoreInfo::JOB_FAILED, st.progress, (nav & ARC_BTN_B) != 0);
    if (result == Result::Done) {
      notice(T(S_STORE), fmt(S_GAME_INSTALLED, g.title));
      return true;
    }
    if (result == Result::Failed) {
      notice(T(S_INSTALL_FAILED), st.job_error);
      return false;
    }
    if (result == Result::Back) return false;
    if (result == Result::TimedOut) {
      S->core->log("[store] launcher left install screen after 2 minutes without progress\n");
      notice(T(S_STORE), T(S_STORE_INSTALL_TIMEOUT));
      return false;
    }
    const bool moving = result == Result::Progress;
    ui::working(T(S_STORE), (std::string(T(S_INSTALLING)) + " " + g.title + (moving ? "" : std::string("\n") + T(S_STORE_WAIT_DOWNLOAD))).c_str(),
                moving ? st.progress : -1, ui::hints(nullptr));
  }
  return false;
}

// The Store is a system app (apps/store), installed from the catalog like a game and
// updated with it. Returns the id to start ("store") or "".
std::string openSystemApp(const char *id, const char *title) {
  const bool shop = strcmp(id, "store") == 0;
  if (!shop && H->appInstalled(id)) return id;
  constexpr uint32_t kCatalogTimeoutMs = 90000;
  constexpr uint32_t kLoadingRedrawMs = 100;
  uint32_t requestedAt = 0;
  uint32_t lastDrawAt = 0;
  bool waiting = false;
  for (int frames = 0;; frames++) {
    const StoreInfo st = H->store();
    const StoreGame *app = nullptr;
    for (auto &g : st.games)
      if (g.system && g.id == id) app = &g;
    if (app && !app->missing.empty()) {
      notice(title, std::string(T(S_NEEDS)) + ": " + app->missing);
      return "";
    }
    if (H->net().state != NetInfo::CONNECTED) {
      if (dialog(title, T(S_NEED_WIFI), {T(S_WIFI), T(S_BACK)}, 0) != 0) return "";
      ui::wifi();
      if (H->net().state != NetInfo::CONNECTED) return "";
      waiting = false;
      continue;
    }
    if (app) {
      if (app->state == StoreGame::INSTALLED) return id;
      const StoreGame g = *app;
      if (st.job == StoreInfo::JOB_DOWNLOADING && st.job_id == g.id)
        return storeInstallScreen(g) ? id : "";
      if (g.state == StoreGame::UPDATE) {
        const bool update = dialog(title, fmt(S_GET_STORE, kb(g.size)), {T(S_UPDATE_GAME), T(S_BACK)}, 0) == 0;
        return update && storeInstallScreen(g) ? id : "";
      }
      if (dialog(title, fmt(S_GET_STORE, kb(g.size)), {T(S_INSTALL), T(S_BACK)}, 0) != 0) return "";
      return storeInstallScreen(g) ? id : "";
    }
    if (!waiting) {  // the catalog lists the Store app: fetch it
      H->storeRefresh();
      requestedAt = S->core->millis();
      waiting = true;
      frames = 0;
    } else if (frames > 2 && (st.state == StoreInfo::FAILED ||
                             (st.state == StoreInfo::READY && !st.error.empty()))) {
      notice(T(S_STORE_FAILED), st.error);
      return "";
    } else if (frames > 2 && st.state == StoreInfo::READY) {
      notice(title, T(S_STORE_MISSING));
      return "";
    } else if (S->core->millis() - requestedAt >= kCatalogTimeoutMs) {
      S->core->log("[store] launcher timed out waiting for the catalog\n");
      notice(T(S_STORE_FAILED), T(S_STORE_TIMEOUT));
      return "";
    }
    S->core->next_frame();
    if (ui::closing() || (ui::navigation() & ARC_BTN_B)) return "";
    // Keep polling input at the UI frame rate, but leave the system core time
    // for networking instead of converting the same panel image every frame.
    const uint32_t now = S->core->millis();
    if (frames && now - lastDrawAt < kLoadingRedrawMs) continue;
    lastDrawAt = now;
    ui::working(title, T(S_LOADING_STORE), -1, ui::hints(nullptr));
  }
}

// A question of the boot: erase this storage, or go on without it.
void offerFormat(Str title, Str question, Str ready, Str failed, bool (LauncherHost::*format)()) {
  if (!ui::confirm(T(title), T(question))) return;
  ui::working(T(title), T(S_FORMATTING), -1);
  notice(T(title), T((H->*format)() ? ready : failed));
}

// Settings are a system app (apps/settings) built into the firmware. When it cannot run,
// these screens still connect the console and bring a working system (PLAN.md 6.5).
// Returns the id to start ("settings": try once more) or "".
std::string recovery() {
  int r = 0;
  for (;;) {
    Menu menu{T(S_SETTINGS), {}, {{T(S_WIFI), ui::kWifi}, {T(S_SYSTEM_UPDATE), ui::kUpdate}}, T(S_SETTINGS_BROKEN)};
    if (H->hasApp("settings")) menu.rows.push_back({T(S_TRY_AGAIN), ui::kSettings});
    r = menu.show(std::max(r, 0));
    if (r == 0) ui::wifi();
    else if (r == 1) updateScreen();
    else return r == 2 ? "settings" : "";
  }
}

// At boot, when the console has more than one player. Everything else about players is in
// the Players app.
void choosePlayer(Profiles &players) {
  int sel = 0;
  while (sel < players.count && players.slotAt(sel) != players.active) ++sel;
  ui::List list{T(S_PLAYERS), &players, [](void *p) { return int(static_cast<Profiles *>(p)->count); },
                [](void *p, int i, ui::Row &r) {
                  auto &all = *static_cast<Profiles *>(p);
                  r.label = all.names[all.slotAt(i)].c_str();
                }};
  list.art = [](void *p, int i, int x, int y, int size) {
    auto &all = *static_cast<Profiles *>(p);
    ui::avatar("", all.names[all.slotAt(i)].c_str(), x, y, size);
  };
  list.art_size = 12;
  list.back = false;
  const int r = ui::list(list, sel);
  if (r >= 0) H->selectPlayer(players.slotAt(r));
}

enum Tag { CONTINUE, GAMES, STORE, NETWORK, FRIENDS, CHAT, SETTINGS, PLAYERS };
int g_opened = -1;  // the card of the app that was open: the launcher starts anew after it

// The app behind a card, or "" when it cannot run.
std::string openCard(int tag) {
  static const struct { int tag; const char *id; Str title; } apps[] = {
      {GAMES, "games", S_GAMES}, {NETWORK, "arclet-id", S_NETWORK}, {FRIENDS, "friends", S_FRIENDS},
      {CHAT, "chat", S_CHAT}, {SETTINGS, "settings", S_SETTINGS}, {PLAYERS, "players", S_PLAYERS}};
  if (tag == STORE) return openSystemApp("store", T(S_STORE));
  for (const auto &app : apps) {
    if (app.tag != tag) continue;
    if (H->canRun(app.id)) return app.id;
    if (tag == SETTINGS) return recovery();
    // Not started since it failed: the player may try again, or update the system in Settings.
    if (H->hasApp(app.id) && ui::confirm(T(app.title), T(S_APP_RETRY))) return app.id;
    if (!H->hasApp(app.id)) notice(T(app.title), T(S_APP_MISSING));
  }
  return "";
}

std::string home() {
  int sel = 0, want = -1;  // want: keep the cursor on this place when the set changes
  // One app may open another, and its place in the dock waits for the way back.
  if (!H->launchRequest().empty() && H->hasApp(H->launchRequest())) return H->launchRequest();
  std::swap(want, g_opened);
  for (;;) {
    std::vector<int> tags;
    GameEntry last;
    const Profiles *players = H->profiles();
    const int r = dockScreen(
        players && players->count > 1 ? players->names[players->active] : "Arclet",
        [&] {
          std::vector<Place> v;
          tags.clear();
          const std::string id = H->lastGame();
          last = id.empty() ? GameEntry{} : H->gameById(id);
          const auto add = [&](int tag, Str title, int icon, const std::string &line, const std::string &note = "") {
            v.push_back({tag, icon, T(title), line, note, false});
            tags.push_back(tag);
          };
          const bool again = !last.id.empty() && last.missing.empty();
          if (again) add(CONTINUE, S_CONTINUE, ui::kPlay, last.title);
          add(GAMES, S_GAMES, ui::kGames, countText(H->gameCount()), again ? std::string(T(S_LAST)) + " " + last.title : "");
          int updates = 0, games = 0;
          for (const auto &g : H->store().games) {
            if (g.system) continue;
            games++;
            updates += g.state == StoreGame::UPDATE && g.missing.empty();
          }
          add(STORE, S_STORE, ui::kStore, games ? countText(games) : std::string(T(S_STORE_TEXT)),
              updates ? std::string(T(S_UPDATES)) + " " + std::to_string(updates) : "");
          const bool linked = H->idLinked();
          const std::string me = players ? players->names[players->active] : "";
          add(NETWORK, S_NETWORK, ui::kId, linked ? me : T(S_SIGN_IN));
          if (linked) {
            const int unread = H->unread();
            add(FRIENDS, S_FRIENDS, ui::kFriends, T(S_FRIENDS_TEXT));
            add(CHAT, S_CHAT, ui::kChat, T(S_CHAT_TEXT), unread ? std::string(T(S_UNREAD)) + " " + std::to_string(unread) : "");
            v.back().mark = unread > 0;
          }
          const UpdateInfo update = H->update();
          const bool newer = update.state == UpdateInfo::AVAILABLE;
          add(SETTINGS, S_SETTINGS, ui::kSettings, std::string(T(S_VERSION)) + " " + update.current, newer ? T(S_UPDATE_BADGE) : "");
          v.back().mark = newer;
          if (players) add(PLAYERS, S_PLAYERS, ui::kPlayer, me);
          for (size_t i = 0; want >= 0 && i < tags.size(); i++)
            if (tags[i] == want) sel = int(i);
          want = -1;
          return v;
        },
        sel);
    if (!H->launchRequest().empty()) return H->launchRequest();
    if (r < 0) continue;
    want = tags[size_t(r)];
    const std::string id = want == CONTINUE ? last.id : openCard(want);
    if (!H->launchRequest().empty()) return H->launchRequest();
    if (id.empty()) continue;
    if (want != CONTINUE && want != STORE) g_opened = want;
    return id;
  }
}

}  // namespace

std::string run(const ArcSys *sys, LauncherHost &host) {
  open(sys, host);
  if (!H->setting("lang_set")) {
    const std::string app = welcome();
    if (!app.empty()) {
      g_opened = NETWORK;
      return app;
    }
  }
  if (auto *p = H->profiles(); p && p->chooseAtBoot) {
    p->chooseAtBoot = false;
    if (p->count > 1) choosePlayer(*p);
  }
  const std::string msg = H->message();
  if (!msg.empty()) {
    notice("Arclet", msg);
    H->clearMessage();
  }
  // Another firmware's data in the internal storage: no saves until it is formatted.
  if (H->offerStorageFormat())
    offerFormat(S_STORAGE, S_STORAGE_ASK, S_STORAGE_READY, S_STORAGE_FAILED, &LauncherHost::formatStorage);
  if (H->offerCardFormat()) offerFormat(S_CARD, S_CARD_ASK, S_CARD_READY, S_CARD_FAILED, &LauncherHost::formatCard);
  const auto update = H->update().state;
  if (update == UpdateInfo::DOWNLOADING || update == UpdateInfo::RESTARTING) installScreen();
  return home();
}

void showBoot(const ArcSys *sys) {
  ArcDisplayInfo panel{};
  sys->display->info(&panel);
  // The logo is 72x42 pixels: a larger panel gets a smaller canvas, shown in bigger pixels.
  const int zoom = std::max(1, std::min(panel.w / 80, panel.h / 60));
  const int w = panel.w / zoom, h = panel.h / zoom, top = (h - 42) / 2;
  if (engine::gfxBegin(w, h, 4, zoom) != 0) return;
  sys->gfx->clear(0);
  // Match the web mark's #bcfa75, quantized to RGB565, for this boot frame only.
  constexpr uint32_t white = 7, brandIndex = 11;
  constexpr uint16_t brandGreen = 0xbfce;
  const uint32_t markInk = panel.panel == ARC_PANEL_MONO ? white : brandIndex;
  if (markInk == brandIndex) engine::gfxPalette(brandIndex, 1, &brandGreen);
  // The same pixel A as the Arclet web wordmark.
  constexpr const char *mark[] = {
      "...####...", "..######..", "..######..", ".###..###.",
      ".###..###.", "##########", "###....###", "###....###",
  };
  constexpr int scale = 3;
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 10; ++x)
      if (mark[y][x] == '#') sys->gfx->fill_rect(w / 2 - 15 + x * scale, top + y * scale, scale, scale, markInk);
  sys->text->use(ARC_FONT_LARGE);
  sys->text->draw("Arclet", w / 2, top + 30, white, ARC_ALIGN_CENTER);
  sys->gfx->end_frame();
  // The display reads the canvas in place after end_frame: free it only once that is done.
  engine::waitFrame();
  engine::gfxShutdown();
}

void beginText(const ArcSys *sys, LauncherHost &host) { open(sys, host); }

void showText(const ArcSys *sys, LauncherHost &host, const char *title, const char *text) {
  if (!g_open) open(sys, host);
  ui::working(title, text, -1);
}

bool confirmTest(const std::string &game,const std::string &pin) {
  const bool ua=lang()==ARC_LANG_UK;
  if (dialog(game,(ua?"Доступ до пам’яті!":"Can read memory!") + ("\n"+pin.substr(0,12)),
             {T(S_BACK),ua?"Тест":"Test"},0)!=1) return false;
  return dialog(game,ua?"Довіряєте коду?":"Trust this code?",{T(S_NO),T(S_YES)},0)==1;
}

void testDownloadFailed(const std::string &game, int status) {
  const bool ua = lang() == ARC_LANG_UK;
  std::string message = ua ? "Збій завантаження тесту" : "Test download failed";
  switch (status) {
    case 0:
      message += ua ? "\nПередачу перервано" : "\nTransfer interrupted";
      break;
    case 403:
      message = ua ? "Тест недоступний" : "Test not authorized";
      break;
    case 410:
      message = ua ? "Строк тесту минув" : "Test expired";
      break;
    case 507:
      message += ua ? "\nПеревір пам’ять Flash" : "\nCheck Flash storage";
      break;
    default:
      message += "\n" + std::to_string(status);
      break;
  }
  notice(game, message);
}

int chooseCloud(const ArcSys *sys, LauncherHost &host, const std::string &id, const std::string &remote) {
  open(sys, host);
  bool ua=lang()==ARC_LANG_UK;
  return dialog(id,(ua?"Дві версії. Хмара\n":"Two saves. Cloud\n")+remote+" UTC",
                {T(S_BACK),ua?"Локальна":"Local",ua?"Хмара":"Cloud"},0);
}

bool askOnline(const ArcSys *sys, LauncherHost &host, const std::string &title, const std::string &hosts) {
  // HOME has already released its canvas; the permission prompt owns a fresh
  // temporary UI session and gives the memory back before the game is loaded.
  engine::beginGame();
  open(sys, host);
  std::string h = hosts;
  for (auto &c : h)
    if (c == ',') c = '\n';
  const bool allowed = engine::gfxActive() &&
      dialog(title, fmt(S_NET_ASK, title) + "\n" + h, {T(S_ALLOW), T(S_NOT_NOW)}, 0, true) == 0;
  engine::endGame();
  return allowed;
}

const char *uiText(int lang, int id) { return tr(lang, Str(id)); }

bool prepareJavaRuntime(const ArcSys *sys, LauncherHost &host) {
  open(sys, host);
  if (!H->appInstalled("j2me")) return !openSystemApp("j2me", "Java ME").empty();

  // An installed runtime is usable offline. Give Wi-Fi a chance to reconnect
  // after the previous game and never offer a version from a stale catalog.
  const uint32_t start = S->core->millis();
  bool refreshing = false;
  StoreGame update;
  for (;;) {
    const auto net = H->net();
    const uint32_t elapsed = S->core->millis() - start;
    if (net.state == NetInfo::CONNECTED) {
      const auto st = H->store();
      if (!refreshing) {
        if (st.state != StoreInfo::LOADING) H->storeRefresh();
        refreshing = true;
      } else if (st.state != StoreInfo::LOADING && st.job != StoreInfo::JOB_DOWNLOADING) {
        if (st.state != StoreInfo::READY || st.cached || !st.error.empty()) return true;
        for (const auto &g : st.games)
          if (g.system && g.id == "j2me" && g.state == StoreGame::UPDATE && g.missing.empty())
            update = g;
        break;
      }
    } else if (refreshing || net.state == NetInfo::FAILED || !net.saved || elapsed >= 3000) {
      return true;
    }
    if (elapsed >= 10000) return true;
    S->core->next_frame();
    if (ui::closing()) return false;
    if (ui::navigation() & ARC_BTN_B) return true;
    ui::working("Java ME", T(S_CHECKING), -1, ui::hints(nullptr));
  }
  if (!update.id.empty() &&
      dialog("Java ME", fmt(S_UPDATE_AVAILABLE, update.version), {T(S_UPDATE_GAME), T(S_PLAY)}, 0) == 0) {
    // The verified download replaces the old runtime atomically. On failure
    // the installation screen reports the error and the old copy still works.
    storeInstallScreen(update);
  }
  return H->appInstalled("j2me");
}

}  // namespace arclet::launcher
