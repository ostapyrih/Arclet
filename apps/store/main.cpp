// Arclet Store (spec 7.1): a system app, installed from the catalog like a game. It draws
// with arc::ui and installs games through the System API; the console fetches and checks
// everything itself.
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "system/covers.h"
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

// ---- one game, or a driver: its page
struct Product {
  enum { GET, PLAY, ABOUT };
  char id[32] = "";
  ui::Face face;
  ui::GamePage view;
  ui::Action actions[3];
  int what[3], count = 0;
  ArcStoreGame game{};

  void describe(const ArcStoreGame &g) {
    char size[16];
    snprintf(id, sizeof id, "%s", g.id);
    snprintf(face.id, sizeof face.id, "%s", g.id);
    snprintf(face.title, sizeof face.title, "%s", g.title);
    face.playable = !*g.missing;
    uint8_t icon[256];
    face.picture(decodeIcon(g.icon_base64, icon) ? icon : nullptr);
    const bool owned = g.state == ARC_GAME_INSTALLED, newer = g.state == ARC_GAME_UPDATE;
    if (*g.missing) snprintf(face.line[0], sizeof face.line[0], "%s: %s", tr("Needs", "Потрібно"), g.missing);
    else snprintf(face.line[0], sizeof face.line[0], "%s / %s", owned ? tr("Installed", "Встановлено") : newer ? tr("New", "Нова") : g.version,
                  owned || newer ? g.version : ui::sizeText(g.size, size, sizeof size));
    face.tone[0] = *g.missing ? ui::kWarn : owned ? ui::kGood : newer ? ui::kAccent : ui::kPlain;
    if (owned || newer || *g.missing)
      snprintf(face.line[1], sizeof face.line[1], "%s%s%s", g.genre, *g.genre ? " / " : "", ui::sizeText(g.size, size, sizeof size));
    else snprintf(face.line[1], sizeof face.line[1], "%s", g.genre);
    snprintf(face.line[2], sizeof face.line[2], "%s%s%s", g.author, *g.author && *g.license ? " / " : "", g.license);
  }

  void offer(const ArcStoreGame &g) {
    count = 0;
    const auto add = [&](int act, const char *label, uint8_t icon) { what[count] = act, actions[count++] = ui::Action{label, icon, true}; };
    if (!*g.missing && g.state != ARC_GAME_INSTALLED)
      add(GET, g.state == ARC_GAME_UPDATE ? tr("Update", "Оновити") : tr("Install", "Встановити"),
          g.state == ARC_GAME_UPDATE ? ui::kUpdate : ui::kStore);
    if (!*g.missing && g.state != ARC_GAME_GET) add(PLAY, tr("Play", "Грати"), ui::kPlay);
    if (*g.description) add(ABOUT, tr("Description", "Опис"), ui::kInfo);
  }

  // Observe the request without making the Store unusable if the worker stalls.
  bool install() {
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
      if (result == Result::Done) return true;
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
      const int percent = result == Result::Progress ? int(st.progress) : ui::GamePage::kWaiting;
      if (percent < 0) snprintf(face.line[0], sizeof face.line[0], "%s", tr("Waiting...", "Чекаю..."));
      else snprintf(face.line[0], sizeof face.line[0], "%s %d%%", tr("Installing", "Встановлюю"), percent);
      face.tone[0] = ui::kAccent;
      view.draw(kStore(), face, nullptr, 0, 0, percent);
    }
    return false;
  }

  void open(const ArcStoreGame &row, const ui::Spot &from) {
    describe(row);  // the page is there at once, its details follow
    view.begin(from);
    api().store_detail(id);
    int selected = 0;
    bool ready = false, seen = false;
    uint32_t checked = 0;
    while (!ui::closing()) {
      sys().core->next_frame();
      const uint32_t now = sys().core->millis();
      if (!ready || now - checked >= 250) {
        checked = now;
        if (!online()) return;
        const int status = api().store_detail_status(&game);
        ready = status == 1 || (status == -2 && findGame(id, game));  // -2: a host without details has the list's row
        if (ready) describe(game), offer(game), seen = true;
        else count = 0;
        if (!ready && status < 0 && !seen) {
          ui::notice(kStore(), tr("Game details unavailable", "Не вдалося завантажити деталі гри"));
          return;
        }
      }
      uint32_t nav = ui::navigation();
      if (nav & ARC_BTN_B) return;
      view.move(nav, count, selected);
      if ((nav & ARC_BTN_A) && count) {
        switch (what[selected]) {
          case PLAY:
            api().launch_after(id);
            ui::GamePage::leave(face);
            sys().core->exit_to_launcher();
            return;
          case ABOUT: {
            static char text[512];
            if (api().store_detail_status(&game) != 1 && !findGame(id, game)) break;
            snprintf(text, sizeof text, "%s", game.description);
            ui::notice(face.title, text);
            break;
          }
          case GET:
            // Back or a timeout leaves the job running. Don't start a detail fetch behind it.
            if (!install()) return;
            api().store_detail(id);
            ready = false, count = 0, selected = 0;
            break;
        }
        continue;
      }
      view.draw(kStore(), face, actions, count, selected);
    }
  }
} product;

// ---- rows of the catalog: picture, title, size and what the button will do
void productRow(const ArcStoreGame &g, ui::Row &r) {
  r.label = g.title;
  r.sub = ui::sizeText(g.size, r.text, sizeof r.text);
  r.badge = true;
  if (*g.missing) r.value = tr("N/A", "Не йде"), r.badge = false, r.tone = ui::kWarn;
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
  if (ui::dialog(title, text, buttons, 1 + get, get) == 1 && found) {
    for (uint32_t i = 0; i < st.drivers; i++)  // the dialog took its time: read it again
      if (api().store_driver(i, &d) && !strcmp(d.id, id)) {
        product.describe(d);
        product.view.begin(ui::GamePage::home());
        product.install();
        return;
      }
  }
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

// ---- the catalog: a window of covers, over the colours of the chosen one. The pages
// follow one another; what is not a game stands after the last.
struct Catalog {
  enum Extra : uint8_t { WIFI, DRIVERS, REFRESH };
  ArcStoreStatus st{};
  uint32_t page = 1, pages = 1;
  int selected = 0, count = 0;
  bool online = false, loading = false;
  bool from_end = false;  // the page being loaded was entered from the next one
  char message[160] = "";

  bool game(int i) const { return online && i < int(st.count); }
  Extra extra(int i) const { return !online ? WIFI : i - int(st.count) ? REFRESH : DRIVERS; }

  // A snapshot owns every string until the next store_status call: only visible games are
  // read, each frame.
  void update() {
    api().store_status(&st);
    if (bool(st.online) != online) {
      online = st.online;
      api().store_page(online ? 1 : 0);  // without a network nothing is kept or shown
      selected = 0, from_end = false;
      api().store_status(&st);
    }
    *message = 0;
    loading = online && st.state == ARC_STORE_LOADING;
    if (!online) {
      snprintf(message, sizeof message, "%s", tr("Connect to Wi-Fi to see the games.", "Підключи Wi-Fi, щоб побачити ігри."));
      count = 1;
      return;
    }
    uint32_t loaded = 0;
    api().store_page_info(&loaded, &pages);
    if (loaded && !loading && loaded != page) {
      page = loaded;
      selected = from_end && st.count ? int(st.count) - 1 : 0;
      from_end = false;
      shelf.jump(selected);
    }
    if (loading) snprintf(message, sizeof message, "%s", tr("Loading...", "Завантажую..."));
    else if (st.error && *st.error) snprintf(message, sizeof message, "%s", st.error);
    else if (st.state == ARC_STORE_FAILED) snprintf(message, sizeof message, "%s", tr("Store unavailable", "Магазин недоступний"));
    else if (!st.count) snprintf(message, sizeof message, "%s", tr("No games yet", "Ігор поки немає"));
    count = int(st.count) + (loading || (page < pages && st.count) ? 0 : 2);
    if (selected >= count) selected = count ? count - 1 : 0;
  }

  void turn(uint32_t to, bool end) {
    from_end = end;
    api().store_page(to);
  }
  void step(int by) {
    const int to = selected + by;
    if (to >= 0 && to < count) selected = to;
    else if (!online || loading) return;
    else if (to >= count && page < pages) turn(page + 1, false);
    else if (to < 0 && page > 1) turn(page - 1, true);
    else if (pages > 1) turn(to < 0 ? pages : 1, to < 0);  // around the whole catalog
    else selected = to < 0 ? count - 1 : 0;
  }

  static void cover(void *p, int i, int x, int y, int size) {
    const Catalog &c = *static_cast<Catalog *>(p);
    const ui::Look &look = ui::look();
    if (c.game(i)) {
      ArcStoreGame g;
      if (!api().store_game(uint32_t(i), &g)) return;
      tile(g, x, y, size);
      if (*g.missing || g.state == ARC_GAME_GET || look.mono) return;
      const int dot = size >= 40 ? 6 : 5;  // owned, or something new for it
      ui::box(x + size - dot - 1, y + 1, dot + 1, dot + 1, 1, look.bg);
      ui::box(x + size - dot, y + 1, dot, dot, 1, g.state == ARC_GAME_UPDATE ? look.accent : look.good);
      return;
    }
    const int scale = size / 16, ix = x + (size - ui::kIconW * scale) / 2, iy = y + (size - ui::kIconH * scale) / 2;
    const uint32_t ink = i == c.selected ? look.accent : look.dim;
    ui::outline(x, y, size, size, 1, look.mono ? look.fg : look.panel, look.panel);
    if (c.extra(i) != REFRESH) return ui::icon(c.extra(i) == WIFI ? ui::kWifi : ui::kSettings, ix, iy, scale, ink);
    static const uint16_t turning[ui::kIconH] = {  // an arrow around
        0b000111100010, 0b001111110110, 0b011000011110, 0b011000111110, 0b011000000000,
        0b011000000000, 0b011000000110, 0b011000000110, 0b001111111100, 0b000111111000};
    for (int row = 0; row < ui::kIconH; row++)
      for (int col = 0; col < ui::kIconW; col++)
        if (turning[row] >> (ui::kIconW - 1 - col) & 1) ui::box(ix + col * scale, iy + row * scale, scale, scale, 0, ink);
  }

  // A glow in the main colour of the chosen picture: lines, closer together lower down.
  void backdrop(int y, int h) {
    ArcStoreGame g;
    uint8_t icon[256];
    if (shelf.still < 2 || !glow)  // it changes with the choice, not with every frame
      glow = ui::glowOf(game(selected) && api().store_game(uint32_t(selected), &g) && decodeIcon(g.icon_base64, icon) ? icon : nullptr);
    ui::glowLines(y, h, glow);
  }

  // What the chosen one is and what A will find there.
  void caption(int y) const {
    const ui::Look &look = ui::look();
    const auto &draw = *sys().text;
    const int w = look.w - 2 * look.pad;
    if (!game(selected)) {
      const Extra what = extra(selected);
      const char *name = what == WIFI ? "Wi-Fi" : what == DRIVERS ? tr("Drivers", "Драйвери") : tr("Refresh", "Оновити список");
      const bool instead = look.compact && *message;  // no room for both: the picture says the name
      if (!instead) draw.draw(name, look.w / 2, y, look.fg, ARC_ALIGN_CENTER);
      draw.use(draw.font(look.small));
      ui::runningText(message, look.pad, instead ? y + 1 : y + look.font->h + 3, w, look.dim, sys().core->frame_count());
      draw.use(draw.font(look.font));
      return;
    }
    ArcStoreGame g;
    if (!api().store_game(uint32_t(selected), &g)) return;
    ui::Row r;
    productRow(g, r);
    if (look.compact) {
      draw.use(draw.font(look.small));
      const int value = draw.width(r.value);
      draw.use(draw.font(look.font));
      ui::small(r.value, look.w - 2, y + 1, look.fg, ARC_ALIGN_RIGHT);
      ui::runningText(g.title, 2, y, look.w - value - 9, look.fg, shelf.still);
      return;
    }
    ui::runningText(g.title, look.pad, y, w, look.fg, shelf.still);
    char line[96], fitted[96], size[16];
    if (*g.missing) snprintf(line, sizeof line, "%s: %s", tr("Needs", "Потрібно"), g.missing);
    else snprintf(line, sizeof line, "%s%s%s", g.genre, *g.genre ? " / " : "", ui::sizeText(g.size, size, sizeof size));
    // the line and the badge share a row, in the middle together
    draw.use(draw.font(look.small));
    const int badge = draw.width(r.value) + 10;
    ui::fit(line, w - badge - 6, fitted, sizeof fitted);
    const int all = draw.width(fitted) + 6 + badge, x = (look.w - all) / 2, ty = y + look.font->h + 5;
    draw.use(draw.font(look.font));
    ui::small(fitted, x, ty, look.dim);
    const bool get = r.badge && g.state != ARC_GAME_INSTALLED;
    ui::box(x + all - badge, ty - 3, badge, look.small->h + 5, 1, *g.missing ? look.panel : get ? look.accent : 3);
    ui::small(r.value, x + all - badge / 2, ty, *g.missing ? look.warn : get ? look.sel_fg : look.fg, ARC_ALIGN_CENTER);
  }

  void open(int middle) {
    const ui::Look &look = ui::look();
    if (game(selected)) {
      ArcStoreGame g;
      if (!api().store_game(uint32_t(selected), &g)) return;
      const int big = ui::Shelf::big();
      product.open(g, {(look.w - big) / 2, middle - big / 2, big});
      api().store_detail("");
      return;
    }
    switch (extra(selected)) {
      case WIFI: ui::wifi(); break;
      case DRIVERS: drivers(); break;
      case REFRESH: selected = 0, shelf.jump(0), api().store_refresh(); break;
    }
  }

  void run() {
    const ui::Look &look = ui::look();
    const int big = ui::Shelf::big(), stage = look.compact ? big + 1 : big + 12, middle = look.bar_h + stage / 2;
    while (!ui::closing()) {
      sys().core->next_frame();
      update();
      uint32_t nav = ui::navigation();
      if (nav & ARC_BTN_B) return;
      if (const int by = count ? shelf.move(nav, middle) : 0) step(by);
      if ((nav & ARC_BTN_A) && count) {
        open(middle);
        continue;
      }
      char title[48];
      if (loading && count) snprintf(title, sizeof title, "%s", tr("Loading...", "Завантажую..."));  // the next page is on its way
      else if (pages > 1 && online) snprintf(title, sizeof title, "%s  %u/%u", kStore(), unsigned(page), unsigned(pages));
      else snprintf(title, sizeof title, "%s", kStore());
      ui::frame(title);
      if (count) {
        if (!look.mono) backdrop(look.bar_h, stage);
        shelf.draw(selected, count, middle, this, cover);
        caption(look.bar_h + stage + (look.compact ? 0 : 4));
      } else {
        sys().text->box(message, look.pad, look.h / 2 - look.font->h, look.w - 2 * look.pad, look.dim, ARC_ALIGN_CENTER);
      }
      ui::footer(ui::hints(count ? tr("open", "відкрити") : nullptr));
      sys().gfx->end_frame();
    }
  }
  ui::Shelf shelf;
  uint32_t glow = 0;
} catalog;

}  // namespace
}  // namespace store

extern "C" int game_main(const ArcSys *sys) {
  namespace ui = arc::ui;
  if (!ui::begin(sys) || ui::api().hdr.size < offsetof(ArcSystemApi, store_driver) + sizeof(ArcSystemApi::store_driver)) {
    sys->core->log("store: not running as a system app\n");
    return -1;
  }
  store::catalog.run();
  ui::api().store_page(0);
  return 0;
}
