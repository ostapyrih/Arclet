// Arclet Store (spec 7.1): a system app, installed from the catalog like a game. It draws
// with arc::ui and installs games through the System API; the console fetches and checks
// everything itself.
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "system/ui.h"
#include "system/install_wait.h"

namespace store {
namespace {
namespace ui = arc::ui;
using ui::tr;

const ArcSys &sys() { return ui::system(); }
const ArcSystemApi &api() { return ui::api(); }

const char *kStore() { return tr("Store", "Магазин"); }

// The catalog's 16x16 RGB332 icon. False = none, or not a whole one.
bool decodeIcon(const char *base64, uint8_t out[256]) {
  if (!base64 || !*base64) return false;
  uint32_t bits = 0;
  int have = 0, n = 0;
  for (const char *p = base64; *p && *p != '='; ++p) {
    const char c = *p;
    int v;
    if (c >= 'A' && c <= 'Z') v = c - 'A';
    else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
    else if (c >= '0' && c <= '9') v = c - '0' + 52;
    else if (c == '+') v = 62;
    else if (c == '/') v = 63;
    else return false;
    bits = bits << 6 | uint32_t(v);
    have += 6;
    if (have >= 8) {
      have -= 8;
      if (n == 256) return false;
      out[n++] = uint8_t(bits >> have);
    }
  }
  return n == 256;
}

void tile(const ArcStoreGame &g, int x, int y, int size) {
  uint8_t icon[256];
  ui::tile(g.id, g.title, decodeIcon(g.icon_base64, icon) ? icon : nullptr, !*g.missing, x, y, size);
}

bool findGame(const char *id, ArcStoreGame &out) {
  ArcStoreStatus st;
  api().store_status(&st);
  for (uint32_t i = 0; i < st.count; i++)
    if (api().store_game(i, &out) && !strcmp(out.id, id)) return true;
  return false;
}

bool online() {
  ArcStoreStatus st{};
  api().store_status(&st);
  return st.online;
}

// Observe the request without making the Store unusable if the worker stalls.
bool installScreen(const char *id, const char *title) {
  ArcStoreStatus before{};
  api().store_status(&before);
  if (before.job == ARC_JOB_DOWNLOADING) {
    if (!before.job_id || strcmp(before.job_id, id)) {
      ui::notice(kStore(), tr("Another install is in progress.", "Вже йде інше встановлення."));
      return false;
    }
  } else {
    api().store_install(id);  // the kernel chooses writable SD, then Flash; updates keep their volume
  }
  arclet::InstallWait wait(sys().core->millis());
  using Result = arclet::InstallWait::Result;
  while (!ui::closing()) {
    sys().core->next_frame();
    const uint32_t nav = ui::navigation();
    ArcStoreStatus st{};
    api().store_status(&st);
    const bool mine = st.job_id && !strcmp(st.job_id, id);
    const Result result = wait.poll(sys().core->millis(), mine, st.job == ARC_JOB_DONE,
                                    st.job == ARC_JOB_FAILED, st.progress, (nav & ARC_BTN_B) != 0);
    if (result == Result::Done) {
      char msg[160];
      snprintf(msg, sizeof msg, tr("%s is installed.", "%s встановлено."), title);
      ui::notice(kStore(), msg);
      return true;
    }
    if (result == Result::Failed) {
      const char *why = st.job_error ? st.job_error : "";
      if (!strncmp(why, "need:", 5) || !strcmp(why, "no room"))
        why = tr("Not enough space on the selected storage.", "Бракує місця в обраному сховищі.");
      else if (!strcmp(why, "SD unavailable"))
        why = tr("SD card not mounted.", "SD-карту не підключено.");
      else if (!strcmp(why, "installed on other storage"))
        why = tr("Already installed on another volume.", "Вже встановлено в іншому сховищі.");
      else if (!strcmp(why, "choose storage"))
        why = tr("Choose Flash or SD to install.", "Вибери Flash або SD для встановлення.");
      ui::notice(tr("Not installed", "Не встановлено"), why);
      return false;
    }
    if (result == Result::Back) return false;
    if (result == Result::TimedOut) {
      ui::notice(kStore(), tr("No progress for 2 minutes.\nThe install may still finish.",
                              "2 хвилини без прогресу.\nВстановлення ще може завершитися."));
      return false;
    }
    if (result == Result::Progress)
      ui::working(tr("Installing", "Встановлюю"), title, st.progress, ui::hints(nullptr));
    else
      ui::working(kStore(), tr("Waiting to download...", "Чекаю на завантаження..."), -1, ui::hints(nullptr));
  }
  return false;
}

bool gameDetail(const char *id, ArcStoreGame &g) {
  api().store_detail(id);
  while (!ui::closing()) {
    if (!online()) return false;
    const int status = api().store_detail_status(&g);
    if (status == 1) return true;
    if (status == -2) return findGame(id, g);  // a host without details: the list's row
    if (status < 0) {
      ui::notice(kStore(), tr("Game details unavailable", "Не вдалося завантажити деталі гри"));
      return false;
    }
    sys().core->next_frame();
    if (ui::navigation() & ARC_BTN_B) return false;
    ui::working(kStore(), tr("Loading...", "Завантажую..."), -1);
  }
  return false;
}

// ---- one game
struct Detail {
  enum { GET, PLAY, ABOUT };
  const char *id;
  ArcStoreGame game;
  bool there;
  uint32_t checked;
  int actions[3], count;
} detail;

int detailCount(void *) {
  const uint32_t now = sys().core->millis();
  ArcStoreGame &g = detail.game;
  if (now - detail.checked >= 250) {
    detail.checked = now;
    const int status = online() ? api().store_detail_status(&g) : -1;
    detail.there = status == 1 || (status == -2 && findGame(detail.id, g));
  }
  detail.count = 0;
  if (!detail.there) return 0;
  if (!*g.missing && g.state != ARC_GAME_INSTALLED) detail.actions[detail.count++] = Detail::GET;
  if (!*g.missing && g.state != ARC_GAME_GET) detail.actions[detail.count++] = Detail::PLAY;
  if (*g.description) detail.actions[detail.count++] = Detail::ABOUT;
  return detail.count;
}

void detailRow(void *, int i, ui::Row &r) {
  r.more = true;
  switch (detail.actions[i]) {
    case Detail::GET:
      r.label = detail.game.state == ARC_GAME_UPDATE ? tr("Update", "Оновити") : tr("Install", "Встановити");
      break;
    case Detail::PLAY: r.label = tr("Play", "Грати"); break;
    case Detail::ABOUT: r.label = tr("Description", "Опис"); break;
  }
}

void detailCard(void *, ui::Card &c) {
  const ArcStoreGame &g = detail.game;
  if (!detail.there) return;
  char size[16];
  c.title = g.title, c.art = 32;
  snprintf(c.text[0], sizeof c.text[0], "%s / %s", g.version, ui::sizeText(g.size, size, sizeof size));
  c.line1 = c.text[0];
  if (*g.missing) {
    snprintf(c.text[1], sizeof c.text[1], "%s: %s", tr("Needs", "Потрібно"), g.missing);
    c.line2 = c.text[1], c.tone2 = ui::kWarn;
    if (ui::look().compact) c.line1 = c.line2;
  } else {
    snprintf(c.text[1], sizeof c.text[1], "%s%s%s", g.author, *g.author && *g.license ? " / " : "", g.license);
    c.line2 = c.text[1];
  }
}

void gameScreen(const char *id) {
  if (!gameDetail(id, detail.game)) return;
  detail.id = id, detail.there = true, detail.checked = sys().core->millis();
  ui::List list{kStore(), nullptr, detailCount, detailRow, nullptr, nullptr, ""};
  list.card = detailCard, list.art_size = 0;
  list.art = [](void *, int i, int x, int y, int size) {
    if (i < 0 && detail.there) tile(detail.game, x, y, size);
  };
  int selected = 0;
  for (;;) {
    const int i = ui::list(list, selected);
    if (i == ui::kBack) return;
    char title[64];
    snprintf(title, sizeof title, "%s", detail.game.title);
    switch (detail.actions[i]) {
      case Detail::PLAY:
        api().launch_after(detail.game.id);
        sys().core->exit_to_launcher();
        return;
      case Detail::ABOUT: {
        static char text[512];
        snprintf(text, sizeof text, "%s", detail.game.description);
        ui::notice(title, text);
        break;
      }
      case Detail::GET:
        // Back or a timeout leaves the job running. Don't start a detail fetch behind it.
        if (!installScreen(id, title) || !gameDetail(id, detail.game)) return;
        selected = 0;
        break;
    }
  }
}

// ---- rows of the catalog: picture, title, size and what the button will do
void productRow(const ArcStoreGame &g, ui::Row &r) {
  r.label = g.title;
  r.sub = ui::sizeText(g.size, r.text, sizeof r.text);
  r.badge = true;
  if (*g.missing) r.value = tr("N/A", "Не для цієї"), r.badge = false, r.tone = ui::kWarn;
  else if (g.state == ARC_GAME_INSTALLED) r.value = ui::look().compact ? tr("Owned", "Є") : tr("Installed", "Встановлено"), r.tone = ui::kGood;
  else r.value = g.state == ARC_GAME_UPDATE ? tr("Update", "Оновити") : tr("Get", "Взяти");
}

// ---- Drivers: what lets this console run more (the 3D driver). A game that needs one
// brings it along; here they are listed, updated and installed by hand.
void driverScreen(const char *id) {
  ArcStoreGame d;
  ArcStoreStatus st;
  api().store_status(&st);
  bool found = false;
  for (uint32_t i = 0; i < st.drivers && !found; i++) found = api().store_driver(i, &d) && !strcmp(d.id, id);
  if (!found) return;
  char title[64], text[320];
  snprintf(title, sizeof title, "%s", d.title);
  snprintf(text, sizeof text, "v%s\n%s%s", d.version, *d.missing ? tr("Needs: ", "Потрібно: ") : "",
           *d.missing ? d.missing : d.description);
  const bool get = !*d.missing && d.state != ARC_GAME_INSTALLED;
  const char *buttons[] = {tr("Back", "Назад"), d.state == ARC_GAME_UPDATE ? tr("Update", "Оновити") : tr("Install", "Встановити")};
  if (ui::dialog(title, text, buttons, 1 + get, get) == 1) installScreen(id, title);
}

void drivers() {
  ui::List list{tr("Drivers", "Драйвери"), nullptr,
                [](void *) {
                  ArcStoreStatus st{};
                  api().store_status(&st);
                  return int(st.drivers);
                },
                [](void *, int i, ui::Row &r) {
                  ArcStoreGame d;
                  if (api().store_driver(uint32_t(i), &d)) productRow(d, r);
                },
                nullptr, nullptr, tr("None for this console", "Для цієї консолі немає"), tr("details", "деталі")};
  list.tall = true;
  list.art = [](void *, int i, int x, int y, int size) {
    ArcStoreGame d;
    if (api().store_driver(uint32_t(i), &d)) tile(d, x, y, size);
  };
  int selected = 0;
  for (;;) {
    const int i = ui::list(list, selected);
    if (i == ui::kBack) return;
    ArcStoreGame d;
    if (!api().store_driver(uint32_t(i), &d)) continue;
    char id[32];
    snprintf(id, sizeof id, "%s", d.id);
    driverScreen(id);
  }
}

// ---- the catalog, a page at a time; LEFT and RIGHT turn the page
struct Catalog {
  ArcStoreStatus st{};
  uint32_t page = 1, pages = 1;
  int selected = 0;
  bool online = false;
  char title[48] = "", message[160] = "";

  enum { WIFI, DRIVERS, REFRESH };
  int extra(int row) const { return !online ? WIFI : row - int(st.count) ? REFRESH : DRIVERS; }

  // A snapshot owns every string until the next store_status call: only visible games are
  // read, each frame.
  int update() {
    api().store_status(&st);
    if (bool(st.online) != online) {
      online = st.online;
      api().store_page(online ? 1 : 0);  // without a network nothing is kept or shown
      selected = 0;
      api().store_status(&st);
    }
    *message = 0;
    snprintf(title, sizeof title, "%s", kStore());
    if (!online) {
      snprintf(message, sizeof message, "%s", tr("Connect to Wi-Fi to see the games.", "Підключи Wi-Fi, щоб побачити ігри."));
      return 1;
    }
    uint32_t loaded = 0;
    api().store_page_info(&loaded, &pages);
    if (loaded && loaded != page && st.state == ARC_STORE_READY) selected = 0;
    if (loaded) page = loaded;
    if (pages > 1) snprintf(title, sizeof title, "%s  %u/%u", kStore(), unsigned(page), unsigned(pages));
    const bool loading = st.state == ARC_STORE_LOADING;
    if (loading) snprintf(message, sizeof message, "%s", tr("Loading...", "Завантажую..."));
    else if (st.error && *st.error) snprintf(message, sizeof message, "%s", st.error);
    else if (st.state == ARC_STORE_FAILED) snprintf(message, sizeof message, "%s", tr("Store unavailable", "Магазин недоступний"));
    else if (!st.count) snprintf(message, sizeof message, "%s", tr("No games yet", "Ігор поки немає"));
    return int(st.count) + (loading ? 0 : 2);
  }
  static int count(void *p) { return static_cast<Catalog *>(p)->update(); }
  static void row(void *p, int i, ui::Row &r) {
    const Catalog &c = *static_cast<Catalog *>(p);
    ArcStoreGame g;
    if (c.online && i < int(c.st.count)) {
      if (api().store_game(uint32_t(i), &g)) productRow(g, r);
      return;
    }
    const int what = c.extra(i);
    r.more = true;
    r.label = what == WIFI ? "Wi-Fi" : what == DRIVERS ? tr("Drivers", "Драйвери") : tr("Refresh", "Оновити список");
  }
  static void art(void *p, int i, int x, int y, int size) {
    const Catalog &c = *static_cast<Catalog *>(p);
    ArcStoreGame g;
    if (c.online && i < int(c.st.count)) {
      if (api().store_game(uint32_t(i), &g)) tile(g, x, y, size);
      return;
    }
    static const uint8_t icons[] = {ui::kWifi, ui::kSettings, ui::kStore};
    ui::icon(icons[c.extra(i)], x + 2, y + 3, 1, ui::look().dim);
  }
  static void turn(void *p, int direction) {
    const Catalog &c = *static_cast<Catalog *>(p);
    const uint32_t to = c.page + uint32_t(direction);
    if (c.online && c.st.state != ARC_STORE_LOADING && to >= 1 && to <= c.pages) api().store_page(to);
  }
} shelf;

void catalog() {
  ui::List list{shelf.title, &shelf, Catalog::count, Catalog::row, nullptr,
                [](void *p) -> const char * { return static_cast<Catalog *>(p)->message; }, "", tr("details", "деталі")};
  list.tall = true, list.art = Catalog::art, list.turn = Catalog::turn;
  for (;;) {
    const int i = ui::list(list, shelf.selected);
    if (i == ui::kBack) return;
    ArcStoreGame g;
    if (shelf.online && i < int(shelf.st.count)) {
      if (!api().store_game(uint32_t(i), &g)) continue;
      char id[32];
      snprintf(id, sizeof id, "%s", g.id);
      gameScreen(id);
      api().store_detail("");
      continue;
    }
    switch (shelf.extra(i)) {
      case Catalog::WIFI: ui::wifi(); break;
      case Catalog::DRIVERS: drivers(); break;
      case Catalog::REFRESH: shelf.selected = 0, api().store_refresh(); break;
    }
  }
}

}  // namespace
}  // namespace store

extern "C" int game_main(const ArcSys *sys) {
  namespace ui = arc::ui;
  if (!ui::begin(sys) || ui::api().hdr.size < offsetof(ArcSystemApi, store_driver) + sizeof(ArcSystemApi::store_driver)) {
    sys->core->log("store: not running as a system app\n");
    return -1;
  }
  store::catalog();
  ui::api().store_page(0);
  return 0;
}
