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

const char *stateText(const ArcStoreGame &g) {
  if (g.missing[0]) return tr("Unavailable", "Недоступно");
  if (g.state == ARC_GAME_INSTALLED) return tr("Installed", "Встановлено");
  if (g.state == ARC_GAME_UPDATE) return tr("Update", "Оновити");
  return tr("Install", "Встановити");
}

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

void tile(const ArcStoreGame &g, int x, int y, int size, bool selected) {
  uint8_t icon[256];
  ui::tile(g.id, g.title, decodeIcon(g.icon_base64, icon) ? icon : nullptr, !*g.missing, x, y, size, selected);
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

const char *targetName(int target) { return target == ARC_GAME_STORAGE_SD ? "SD" : "Flash"; }
const char *targetReason(int state) {
  switch (state) {
    case ARC_INSTALL_TARGET_READY: return "";
    case ARC_INSTALL_TARGET_UNMOUNTED: return tr("Not mounted", "Не підключено");
    case ARC_INSTALL_TARGET_FULL: return tr("Not enough space", "Бракує місця");
    case ARC_INSTALL_TARGET_SD_REQUIRED: return tr("Requires SD card", "Потрібна SD-карта");
    case ARC_INSTALL_TARGET_OTHER_VOLUME: return tr("Installed elsewhere", "Встановлено в іншому місці");
  }
  return tr("Unavailable", "Недоступно");
}

bool requestGameInstall(const char *id) {
  auto &a = api();
  if (!arc_has_game_storage(&a) || !a.game_storage_policy || !a.store_game_targets || !a.store_install_to) {
    a.store_install(id);  // older system app interface
    return true;
  }
  const int policy = a.game_storage_policy();
  if (policy < 0) return false;
  const int choice = policy & ~ARC_GAME_STORAGE_CONFLICT;
  const char *title = tr("Install on", "Встановити на");
  const auto status = [&](int option) { return int(a.store_game_targets(id) >> (8 * option)) & 255; };
  int destination = choice;
  if (choice == ARC_GAME_STORAGE_ASK || (policy & ARC_GAME_STORAGE_CONFLICT)) {
    uint32_t targets = a.store_game_targets(id);
    int selected = (targets & 255) != ARC_INSTALL_TARGET_READY &&
                   (targets >> 8 & 255) == ARC_INSTALL_TARGET_READY ? ARC_GAME_STORAGE_SD : ARC_GAME_STORAGE_FLASH;
    for (;;) {
      destination = ui::list({title, &targets, [](void *) { return 3; }, [](void *ctx, int i, ui::Row &r) {
        if (i == 2) {
          r.label = tr("Back", "Назад");
        } else {
          r.label = targetName(i);
          const int state = int(*static_cast<uint32_t *>(ctx) >> (8 * i)) & 255;
          r.value = targetReason(state);
        }
      }}, selected);
      if (destination < 0 || destination > ARC_GAME_STORAGE_SD) return false;
      const int checked = status(destination);
      if (checked == ARC_INSTALL_TARGET_READY) break;
      ui::notice(targetName(destination), targetReason(checked));
      if (ui::closing()) return false;
      targets = a.store_game_targets(id);
    }
  } else if (destination == ARC_GAME_STORAGE_FLASH || destination == ARC_GAME_STORAGE_SD) {
    const int checked = status(destination);
    if (checked != ARC_INSTALL_TARGET_READY) {
      ui::notice(targetName(destination), targetReason(checked));
      return false;
    }
  } else return false;
  // This choice applies only to the current job. The kernel rechecks it
  // before writing, including if SD was removed after the picker appeared.
  if (a.store_install_to(id, uint32_t(destination))) return true;
  if (!ui::closing()) ui::notice(kStore(), tr("Could not start the install.", "Не вдалося почати встановлення."));
  return false;
}

// Observe the request without making the Store unusable if the worker stalls.
bool installScreen(const char *id, const char *title, bool newGame = false, bool *stay = nullptr) {
  ArcStoreStatus before{};
  api().store_status(&before);
  if (before.job == ARC_JOB_DOWNLOADING) {
    if (!before.job_id || strcmp(before.job_id, id)) {
      ui::notice(kStore(), tr("Another install is in progress.", "Вже йде інше встановлення."));
      return false;
    }
  } else if (newGame) {
    if (!requestGameInstall(id)) {
      if (stay) *stay = true;
      return false;
    }
  } else {
    api().store_install(id);  // updates retain their volume; drivers keep Apps policy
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
      else if (!strcmp(why, "requires SD"))
        why = tr("This game needs an SD card.", "Для цієї гри потрібна SD-карта.");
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
      ui::working(tr("Installing", "Встановлюю"), title, st.progress, tr("B: Back", "B: Назад"));
    else
      ui::working(kStore(), tr("Waiting to download...\nB: Back", "Чекаю на завантаження...\nB: Назад"), -1);
  }
  return false;
}

bool needWifi() {
  const char *actions[] = {"Wi-Fi", tr("Back", "Назад")};
  if (ui::dialog(kStore(), tr("Connect to Wi-Fi", "Підключи Wi-Fi"), actions, 2) != 0) return false;
  ui::wifi();
  return online();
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

// ---- one game: tile, details, description, then Install / Update / Play / Back.
void gameScreen(const char *id) {
  enum { GET, PLAY, BACK };
  int sel = 0;
  ArcStoreGame g;
  if (!gameDetail(id, g)) return;
  uint32_t checked = sys().core->millis();
  while (!ui::closing()) {
    sys().core->next_frame();
    if (sys().core->millis() - checked >= 250) {
      checked = sys().core->millis();
      if (!online()) return;
      const int detail = api().store_detail_status(&g);
      if (detail == -2 && !findGame(id, g)) return;
      if (detail != 1 && detail != -2) return;
    }
    int acts[3], n = 0;
    const char *names[3];
    if (!g.missing[0] && g.state != ARC_GAME_INSTALLED)
      acts[n] = GET, names[n++] = g.state == ARC_GAME_UPDATE ? tr("Update", "Оновити") : tr("Install", "Встановити");
    if (!g.missing[0] && g.state != ARC_GAME_GET) acts[n] = PLAY, names[n++] = tr("Play", "Грати");
    acts[n] = BACK, names[n++] = tr("Back", "Назад");
    if (sel >= n) sel = n - 1;

    const uint32_t nav = ui::navigation();
    if (nav & (ARC_BTN_UP | ARC_BTN_LEFT)) sel = (sel + n - 1) % n;
    if (nav & (ARC_BTN_DOWN | ARC_BTN_RIGHT)) sel = (sel + 1) % n;
    if (nav & ARC_BTN_B) return;
    if (nav & ARC_BTN_A) {
      if (acts[sel] == BACK) return;
      if (acts[sel] == PLAY) {
        api().launch_after(g.id);
        sys().core->exit_to_launcher();
        return;
      }
      char title[64];
      snprintf(title, sizeof title, "%s", g.title);
      // Back or a timeout leaves the job running. Don't start a detail fetch behind it.
      bool stay = false;
      if (!installScreen(id, title, g.state == ARC_GAME_GET, &stay)) {
        if (stay) continue;  // backing out of storage choice returns to the game
        return;
      }
      sel = 0;
      if (!gameDetail(id, g)) return;
      continue;
    }

    const ui::Look &L = ui::look();
    const ArcSys &s = sys();
    char buf[200], fitted[200];
    ui::frame(kStore());
    const int ts = L.compact ? 28 : 44, tx = L.compact ? 3 : 6, ty = L.bar_h + (L.compact ? 2 : 5);
    tile(g, tx, ty, ts, false);
    const int rx = tx + ts + (L.compact ? 5 : 8), rw = L.w - rx - 3;
    s.text->use(s.text->font(L.font));
    s.text->draw(ui::fit(g.title, rw, fitted, sizeof fitted), rx, ty, L.fg, ARC_ALIGN_LEFT);
    s.text->use(s.text->font(L.small));
    char size[16];
    snprintf(buf, sizeof buf, "v%s  /  %s", g.version, ui::sizeText(g.size, size, sizeof size));
    int line = ty + L.font->h + 2;
    s.text->draw(ui::fit(buf, rw, fitted, sizeof fitted), rx, line, L.dim, ARC_ALIGN_LEFT);
    line += L.small->h + 2;
    if (*g.missing) snprintf(buf, sizeof buf, "%s: %s", tr("Needs", "Потрібно"), g.missing);
    else snprintf(buf, sizeof buf, "%s", g.author);
    s.text->draw(ui::fit(buf, rw, fitted, sizeof fitted), rx, line, *g.missing ? L.warn : L.dim, ARC_ALIGN_LEFT);
    if (!L.compact) {
      snprintf(buf, sizeof buf, "%s%s%s", g.genre, *g.genre && *g.license ? " / " : "", g.license);
      s.text->draw(ui::fit(buf, rw, fitted, sizeof fitted), rx, line + L.small->h + 2, L.dim, ARC_ALIGN_LEFT);
    }
    const int button = L.font->h + (L.compact ? 5 : 9), ay = L.h - button - 2;
    s.text->use(s.text->font(L.font));
    if (!L.compact && *g.description) {
      const int y = ty + ts + 5;
      const int step = L.font->h + L.font->line_gap;
      const int box = (ay - y - 2) / step * step;
      s.gfx->clip(0, y, L.w, box);
      s.text->box(g.description, tx, y, L.w - 2 * tx, L.dim, ARC_ALIGN_LEFT);
      s.gfx->clip(0, 0, 0, 0);
    }
    // Room for the translated primary action ("Встановити").
    const int primary = n == 1 ? L.w - 4 : (L.w - 4) / 2;
    const int rest = n == 1 ? 0 : (L.w - 4 - primary) / (n - 1);
    for (int i = 0; i < n; ++i) {
      const int x = i ? 2 + primary + (i - 1) * rest : 2;
      const int width = (i ? rest : primary) - 1;
      if (L.mono && i != sel) ui::outline(x, ay, width, button, 3, 7, 0);
      else ui::box(x, ay, width, button, 3, i == sel ? L.sel_bg : L.panel);
      s.text->draw(ui::fit(names[i], width - 2, fitted, sizeof fitted), x + width / 2, ay + (button - L.font->h) / 2,
                  i == sel ? L.sel_fg : L.fg, ARC_ALIGN_CENTER);
    }
    s.gfx->end_frame();
  }
}

// A row of the catalog: tile, title, state and size.
void card(const ArcStoreGame &g, int y, int w, int h, bool on) {
  const ui::Look &L = ui::look();
  const ArcSys &s = sys();
  const uint32_t fg = on ? L.sel_fg : L.fg;
  const uint32_t sub = on ? fg : g.missing[0] ? L.warn : L.dim;
  const int size = h - 6, x = size + 9;
  if (on || !L.mono) ui::box(1, y, w - 2, h, 4, on ? L.sel_bg : L.panel);
  tile(g, 4, y + 3, size, on);

  const int top = y + (h - L.font->h - L.small->h - 2) / 2;
  char fit[96], bytes[16];
  s.text->use(s.text->font(L.font));
  s.text->draw(ui::fit(g.title, w - x - 15, fit, sizeof fit), x, top, fg, ARC_ALIGN_LEFT);
  s.text->use(s.text->font(L.small));
  ui::sizeText(g.size, bytes, sizeof bytes);
  const int sy = top + L.font->h + 2, right = w - 7;
  s.text->draw(bytes, right, sy, sub, ARC_ALIGN_RIGHT);
  s.text->draw(ui::fit(stateText(g), right - x - s.text->width(bytes) - 3, fit, sizeof fit), x, sy,
              !on && g.state == ARC_GAME_UPDATE && !*g.missing ? L.accent : sub, ARC_ALIGN_LEFT);
  if (on) {
    const int mid = top + L.font->h / 2;
    s.gfx->line(right - 3, mid - 3, right, mid, fg);
    s.gfx->line(right, mid, right - 3, mid + 3, fg);
  }
  s.text->use(s.text->font(L.font));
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
  const char *install[] = {d.state == ARC_GAME_UPDATE ? tr("Update", "Оновити") : tr("Install", "Встановити"),
                           tr("Back", "Назад")};
  const char *back[] = {tr("Back", "Назад")};
  if (ui::dialog(title, text, get ? install : back, get ? 2 : 1) == 0 && get) installScreen(id, title);
}

void drivers() {
  const ui::Look &L = ui::look();
  const ArcSys &s = sys();
  int sel = 0, top = 0;
  while (!ui::closing()) {
    s.core->next_frame();
    ArcStoreStatus st{};
    api().store_status(&st);
    const int count = int(st.drivers) + 1;  // the drivers, Back
    const uint32_t nav = ui::navigation();
    if (nav & ARC_BTN_B) return;
    if (sel >= count) sel = 0;
    if (nav & ARC_BTN_UP) sel = (sel + count - 1) % count;
    if (nav & ARC_BTN_DOWN) sel = (sel + 1) % count;
    if (nav & ARC_BTN_A) {
      if (sel == count - 1) return;
      ArcStoreGame d;
      if (api().store_driver(uint32_t(sel), &d)) {
        char id[32];
        snprintf(id, sizeof id, "%s", d.id);
        driverScreen(id);
      }
      continue;
    }
    const int start = L.bar_h + 1 + L.small->h + 3;
    const int rows = (L.h - start) / (L.compact ? 22 : 33);
    const int visible = rows > 0 ? rows : 1, pitch = (L.h - start) / visible;
    if (sel < top) top = sel;
    if (sel >= top + visible) top = sel - visible + 1;
    char fit[160];
    ui::frame(tr("Drivers", "Драйвери"));
    s.text->use(s.text->font(L.small));
    const char *note = st.drivers ? tr("Games that need one install it too", "Гра, якій потрібен драйвер, встановить його сама")
                                  : tr("No drivers for this console", "Для цієї консолі драйверів немає");
    s.text->draw(ui::fit(note, L.w - 6, fit, sizeof fit), 3, L.bar_h + 1, L.dim, ARC_ALIGN_LEFT);
    s.text->use(s.text->font(L.font));
    for (int i = top; i < count && i < top + visible; ++i) {
      const int y = start + (i - top) * pitch, height = pitch - (L.compact ? 1 : 3);
      ArcStoreGame d;
      if (i < count - 1) {
        if (api().store_driver(uint32_t(i), &d)) card(d, y, L.w, height, sel == i);
      } else {
        if (sel == i) ui::box(1, y, L.w - 2, height, 4, L.sel_bg);
        s.text->draw(tr("Back", "Назад"), L.w / 2, y + (height - L.font->h) / 2, sel == i ? L.sel_fg : L.dim, ARC_ALIGN_CENTER);
      }
    }
    s.gfx->end_frame();
  }
}

// A snapshot owns every string until the next store_status call: only visible games are
// read, each frame.
void catalog() {
  const ui::Look &L = ui::look();
  const ArcSys &s = sys();
  int sel = 0, top = 0;
  ArcStoreStatus st{};
  bool refresh = true;
  uint32_t page = 1, pages = 1, last = 0;
  while (!ui::closing()) {
    s.core->next_frame();
    const uint32_t nav = ui::navigation();
    if (nav & ARC_BTN_B) return;
    if (refresh || st.state == ARC_STORE_LOADING || s.core->millis() - last >= 500) {
      api().store_status(&st);
      if (!st.online) {
        api().store_page(0);
        if (!needWifi()) return;
        api().store_page(1);
        sel = top = 0;
        continue;
      }
      uint32_t loaded = 0;
      api().store_page_info(&loaded, &pages);
      if (loaded && loaded != page && st.state == ARC_STORE_READY) sel = top = 0;
      if (loaded) page = loaded;
      last = s.core->millis();
      refresh = false;
    }
    const int games = int(st.count);
    const bool loading = st.state == ARC_STORE_LOADING;
    const int count = games + 2 * int(!loading) + 1;  // the games, Refresh, Drivers, Back
    char msg[160] = {};
    if (loading) snprintf(msg, sizeof msg, "%s", tr("Loading...", "Завантажую..."));
    else if (st.error && *st.error) snprintf(msg, sizeof msg, "%s", st.error);
    else if (st.state == ARC_STORE_FAILED) snprintf(msg, sizeof msg, "%s", tr("Store unavailable", "Магазин недоступний"));
    else if (!games) snprintf(msg, sizeof msg, "%s", tr("No games yet", "Ігор поки немає"));

    const int start = L.bar_h + 1 + (*msg ? L.small->h + 3 : 0);
    const int rows = (L.h - start) / (L.compact ? 22 : 33);
    const int visible = rows > 0 ? rows : 1;
    const int pitch = (L.h - start) / visible;
    if (sel >= count) sel = 0;
    if (nav & ARC_BTN_UP) sel = (sel + count - 1) % count;
    if (nav & ARC_BTN_DOWN) sel = (sel + 1) % count;
    if (!loading && ((nav & ARC_BTN_LEFT && page > 1) || (nav & ARC_BTN_RIGHT && page < pages))) {
      api().store_page(nav & ARC_BTN_LEFT ? page - 1 : page + 1);
      refresh = true;
      continue;
    }
    if (!loading && pages <= 1) {
      if (nav & ARC_BTN_LEFT) sel = sel < visible ? 0 : sel - visible;
      if (nav & ARC_BTN_RIGHT) sel = sel + visible < count ? sel + visible : count - 1;
    }
    if (nav & ARC_BTN_A) {
      if (sel == count - 1) return;
      if (sel == games) {
        sel = top = 0;
        api().store_refresh();
      } else if (sel == games + 1) {
        drivers();
      } else {
        ArcStoreGame g;
        if (api().store_game(uint32_t(sel), &g)) {
          char id[32];
          snprintf(id, sizeof id, "%s", g.id);
          gameScreen(id);
          api().store_detail("");
        }
      }
      refresh = true;
      continue;
    }
    if (top + visible > count) top = count > visible ? count - visible : 0;
    if (sel < top) top = sel;
    if (sel >= top + visible) top = sel - visible + 1;

    char title[48], fit[160];
    snprintf(title, sizeof title, "%s  %u/%u", kStore(), unsigned(page), unsigned(pages ? pages : 1));
    ui::frame(sel < games ? title : kStore());
    if (*msg) {
      s.text->use(s.text->font(L.small));
      s.text->draw(ui::fit(msg, L.w - 6, fit, sizeof fit), 3, L.bar_h + 1, L.dim, ARC_ALIGN_LEFT);
      s.text->use(s.text->font(L.font));
    }
    const int width = L.w - (visible < count ? 4 : 0);
    for (int i = top; i < count && i < top + visible; ++i) {
      const int y = start + (i - top) * pitch;
      const int height = pitch - (L.compact ? 1 : 3);
      if (i < games) {
        ArcStoreGame g;
        if (api().store_game(uint32_t(i), &g)) card(g, y, width, height, sel == i);
      } else {
        if (sel == i) ui::box(1, y, width - 2, height, 4, L.sel_bg);
        const char *label = i == count - 1 ? tr("Back", "Назад")
                            : i == games ? tr("Refresh", "Оновити список") : tr("Drivers", "Драйвери");
        s.text->draw(ui::fit(label, width - 8, fit, sizeof fit), width / 2, y + (height - L.font->h) / 2,
                    sel == i ? L.sel_fg : L.dim, ARC_ALIGN_CENTER);
      }
    }
    if (visible < count) {
      const int track = L.h - start - 2;
      int thumb = track * visible / count;
      if (thumb < 4) thumb = 4;
      s.gfx->fill_rect(L.w - 3, start + top * (track - thumb) / (count - visible), 2, thumb, L.accent);
    }
    s.gfx->end_frame();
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
  if (!store::online() && !store::needWifi()) return 0;
  ui::api().store_page(1);
  store::catalog();
  ui::api().store_page(0);
  return 0;
}
