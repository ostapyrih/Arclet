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

// The cover of what is being installed fills with colour from below.
struct Arriving {
  const char *id, *title;
  uint8_t icon[256];
  bool drawn;

  void set(const ArcStoreGame &g, const char *name) {  // g's strings do not last
    id = g.id, title = name, drawn = decodeIcon(g.icon_base64, icon);
  }
  void frame(int percent) const {
    const ui::Look &look = ui::look();
    ui::frame(percent < 0 ? kStore() : tr("Installing", "Встановлюю"));
    const int side = ui::Shelf::big(), x = look.compact ? look.pad + 2 : (look.w - side) / 2;
    const int y = look.bar_h + (look.compact ? 5 : 7), line = y + side - side * (percent < 0 ? 0 : percent) / 100;
    if (!look.compact) ui::coverRing(x, y, side);
    ui::tile(id, title, drawn ? icon : nullptr, true, x, y, side);
    for (int row = y; row < line; row++) {  // still to come: every other pixel
      if (!look.mono && (row & 1)) sys().gfx->fill_rect(x, row, side, 1, look.bg);
      else for (int col = x + (row & 1); col < x + side; col += 2) sys().gfx->pixel(col, row, look.bg);
    }
    if (percent > 0 && percent < 100) sys().gfx->fill_rect(x, line, side, 1, look.mono ? look.fg : look.accent);
    const char *wait = tr("Waiting to download...", "Чекаю на завантаження...");
    const auto &draw = *sys().text;
    if (look.compact) {
      const int tx = x + side + 5, w = look.w - tx - 2;
      char fitted[64], number[8];
      draw.draw(ui::fit(title, w, fitted, sizeof fitted), tx, y + 2, look.fg, ARC_ALIGN_LEFT);
      snprintf(number, sizeof number, "%d%%", percent);
      draw.use(draw.font(percent < 0 ? look.small : look.large));
      if (percent < 0) draw.box(tr("Waiting...", "Чекаю..."), tx, y + 15, w, look.fg, ARC_ALIGN_LEFT);
      else draw.draw(number, tx, y + 14, look.fg, ARC_ALIGN_LEFT);
      draw.use(draw.font(look.font));
    } else {
      const int ty = y + side + 6;
      ui::runningText(title, look.pad, ty, look.w - 2 * look.pad, look.fg, sys().core->frame_count());
      if (percent < 0) ui::small(wait, look.w / 2, ty + look.font->h + 5, look.dim, ARC_ALIGN_CENTER);
      else ui::progress(30, ty + look.font->h + 3, look.w - 60, percent);
    }
    ui::footer(ui::hints(nullptr));
    sys().gfx->end_frame();
  }
} arriving;

// Observe the request without making the Store unusable if the worker stalls.
bool installScreen(const ArcStoreGame &g, const char *id, const char *title) {
  arriving.set(g, title);
  arriving.id = id;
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
    arriving.frame(result == Result::Progress ? int(st.progress) : -1);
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
        if (!installScreen(detail.game, id, title) || !gameDetail(id, detail.game)) return;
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
  if (ui::dialog(title, text, buttons, 1 + get, get) == 1) installScreen(d, id, title);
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
    if (shelf.still < 2 || !glow) {  // it changes with the choice, not with every frame
      glow = ui::look().accent;
      if (game(selected) && api().store_game(uint32_t(selected), &g) && decodeIcon(g.icon_base64, icon)) {
        uint8_t seen[16] = {}, most = 0;
        for (int i = 0; i < 256; i += 3) {
          const uint8_t ink = ui::paletteOf(icon[i]);
          if (ink < 2 || (ink >= 5 && ink <= 7)) continue;  // black, navy, greys and white glow in no colour
          if (++seen[ink] > most) most = seen[ink], glow = ink;
        }
      }
    }
    const int w = ui::look().w;
    sys().gfx->fill_rect(0, y, w, h, ui::look().panel);
    int line = y + h;
    for (int thick = 4, apart = 1; line - thick > y + 6; apart++) {
      line -= thick;
      sys().gfx->fill_rect(0, line, w, thick, glow);
      line -= apart;
      if (thick > 1) thick--;
    }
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

  void open() {
    if (game(selected)) {
      ArcStoreGame g;
      if (!api().store_game(uint32_t(selected), &g)) return;
      char id[32];
      snprintf(id, sizeof id, "%s", g.id);
      gameScreen(id);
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
        open();
        continue;
      }
      char title[48];
      if (loading && count) snprintf(title, sizeof title, "%s", message);  // the next page is on its way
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
