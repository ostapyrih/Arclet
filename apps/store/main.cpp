// Arclet Store (spec 7.1): a system app, installed from the catalog like a game. It
// draws with the launcher's widgets and installs games through the privileged
// ArcSystemApi; the console fetches and checks everything itself.
#include <stddef.h>
#include <arclet/arclet.h>
#include <arclet/system_app.h>
#include <stdio.h>
#include <string.h>

namespace {

const SystemApi *S;
const ArcSystemApi *A;
const ArcUi *U;

bool uk() { return S->language() == ARC_LANG_UK; }
const char *T(const char *en, const char *ua) { return uk() ? ua : en; }

const char *kStore() { return T("Store", "Магазин"); }

void sizeText(uint32_t bytes, char *out, size_t n) {
  if (bytes >= 1024 * 1024) snprintf(out, n, "%u.%u MB", unsigned(bytes >> 20), unsigned((bytes % (1u << 20)) * 10 >> 20));
  else snprintf(out, n, "%u KB", unsigned((bytes + 1023) / 1024));
}

const char *stateText(const ArcStoreGame &g) {
  if (g.missing[0]) return T("Unavailable", "Недоступно");
  if (g.state == ARC_GAME_INSTALLED) return T("Installed", "Встановлено");
  if (g.state == ARC_GAME_UPDATE) return T("Update", "Оновити");
  return T("Install", "Встановити");
}

void notice(const char *title, const char *text) {
  const char *ok[] = {T("OK", "Гаразд")};
  U->dialog(title, text, ok, 1, 0);
}

bool findGame(const char *id, ArcStoreGame &out) {
  ArcStoreStatus st;
  A->store_status(&st);
  for (uint32_t i = 0; i < st.count; i++)
    if (A->store_game(i, &out) && !strcmp(out.id, id)) return true;
  return false;
}

// ---- downloading a game: a progress bar, then what happened. True = installed.
bool installScreen(const char *id, const char *title) {
  A->store_install(id);
  for (int frames = 0; !S->should_exit(); frames++) {
    S->next_frame();
    U->navigation();
    ArcStoreStatus st;
    A->store_status(&st);
    const bool mine = st.job_id && !strcmp(st.job_id, id);
    char msg[160];
    if (frames > 2 && mine && st.job == ARC_JOB_DONE) {
      snprintf(msg, sizeof msg, T("%s is installed.", "%s встановлено."), title);
      notice(kStore(), msg);
      return true;
    }
    if (frames > 2 && mine && st.job == ARC_JOB_FAILED) {
      notice(T("Not installed", "Не встановлено"), st.job_error);
      return false;
    }
    const int W = S->gfx_width(), H = S->gfx_height();
    const bool compact = W < 160 || H < 120;
    S->gfx_clear(U->color(ARC_UI_BG));
    U->status_bar(T("Installing", "Встановлюю"));
    S->text_font(S->font_builtin(ARC_FONT_MAIN));
    const int cy = H / 2 - (compact ? 4 : 8);
    char fitted[160];
    S->text_draw(U->fit(title, W - 8, fitted, sizeof fitted), W / 2, cy - S->font_builtin(ARC_FONT_MAIN)->h - 4,
                 U->color(ARC_UI_FG), ARC_ALIGN_CENTER);
    const int bw = W - (compact ? 16 : 30);
    U->progress((W - bw) / 2, cy, bw, mine ? st.progress : 0);
    S->gfx_end_frame();
  }
  return false;
}

bool needWifi() {
  const char *actions[] = {"Wi-Fi", T("Back", "Назад")};
  if (U->dialog(kStore(), T("Connect to Wi-Fi", "Підключи Wi-Fi"), actions, 2, 0) != 0) return false;
  U->wifi_settings();
  ArcStoreStatus st{};
  A->store_status(&st);
  return st.online;
}

bool gameDetail(const char *id, ArcStoreGame &g) {
  A->store_detail(id);
  ArcStoreStatus st{};
  while (!S->should_exit()) {
    A->store_status(&st);
    if (!st.online) return false;
    const int status = A->store_detail_status(&g);
    if (status == 1) return true;
    if (status == -2) return findGame(id, g); // test host uses its fixture
    if (status < 0) {
      notice(kStore(), T("Game details unavailable", "Не вдалося завантажити деталі гри"));
      return false;
    }
    S->next_frame();
    if (U->navigation() & ARC_BTN_B) return false;
    S->gfx_clear(U->color(ARC_UI_BG));
    U->status_bar(kStore());
    S->text_font(S->font_builtin(ARC_FONT_MAIN));
    S->text_draw(T("Loading...", "Завантажую..."), S->gfx_width()/2, S->gfx_height()/2,
                 U->color(ARC_UI_FG), ARC_ALIGN_CENTER);
    S->gfx_end_frame();
  }
  return false;
}

// ---- one game: tile, details, description, then Install / Update / Play / Back.
void gameScreen(const char *id) {
  enum { GET, PLAY, BACK };
  int sel = 0;
  ArcStoreGame g;
  if (!gameDetail(id, g)) return;
  uint32_t onlineChecked = S->millis();
  while (!S->should_exit()) {
    S->next_frame();

    if (S->millis() - onlineChecked >= 250) {
      onlineChecked = S->millis();
      ArcStoreStatus connection{};
      A->store_status(&connection);
      if (!connection.online) return;
      const int detail = A->store_detail_status(&g);
      if (detail == -2 && !findGame(id, g)) return;
      if (detail != 1 && detail != -2) return;
    }
    int acts[3], n = 0;
    const char *names[3];
    if (!g.missing[0] && g.state != ARC_GAME_INSTALLED) {
      acts[n] = GET, names[n++] = g.state == ARC_GAME_UPDATE ? T("Update", "Оновити") : T("Install", "Встановити");
    }
    if (!g.missing[0] && g.state != ARC_GAME_GET) acts[n] = PLAY, names[n++] = T("Play", "Грати");
    acts[n] = BACK, names[n++] = T("Back", "Назад");
    if (sel >= n) sel = n - 1;

    const uint32_t nav = U->navigation();
    if (nav & (ARC_BTN_UP | ARC_BTN_LEFT)) sel = (sel + n - 1) % n;
    if (nav & (ARC_BTN_DOWN | ARC_BTN_RIGHT)) sel = (sel + 1) % n;
    if (nav & ARC_BTN_B) return;
    if (nav & ARC_BTN_A) {
      if (acts[sel] == BACK) return;
      if (acts[sel] == PLAY) {
        A->launch_after(g.id);
        S->exit_to_launcher();
        return;
      }
      char title[64];
      snprintf(title, sizeof title, "%s", g.title);
      if (installScreen(id, title)) sel = 0;
      if (!gameDetail(id, g)) return;
      continue;
    }

    const int W = S->gfx_width(), H = S->gfx_height();
    const bool compact = W < 160 || H < 120;
    const ArcFont *main = S->font_builtin(ARC_FONT_MAIN), *small = S->font_builtin(ARC_FONT_SMALL);
    const uint32_t fg = U->color(ARC_UI_FG), dim = U->color(ARC_UI_DIM);
    char buf[200], fitted[200];
    S->gfx_clear(U->color(ARC_UI_BG));
    U->status_bar(kStore());
    const int ts = compact ? 28 : 44, tx = compact ? 3 : 6, ty = U->metric(ARC_UI_BAR_H) + (compact ? 2 : 5);
    U->game_tile(g.id, g.title, g.icon_base64, tx, ty, ts, 0, *g.missing != 0);
    const int rx = tx + ts + (compact ? 5 : 8), rw = W - rx - 3;
    S->text_font(main);
    S->text_draw(U->fit(g.title, rw, fitted, sizeof fitted), rx, ty, fg, ARC_ALIGN_LEFT);
    S->text_font(small);
    char size[16];
    sizeText(g.size, size, sizeof size);
    snprintf(buf, sizeof buf, "v%s  /  %s", g.version, size);
    int line = ty + main->h + 2;
    S->text_draw(U->fit(buf, rw, fitted, sizeof fitted), rx, line, dim, ARC_ALIGN_LEFT);
    line += small->h + 2;
    if (*g.missing) snprintf(buf, sizeof buf, "%s: %s", T("Needs", "Потрібно"), g.missing);
    else snprintf(buf, sizeof buf, "%s", g.author);
    S->text_draw(U->fit(buf, rw, fitted, sizeof fitted), rx, line,
                 *g.missing ? U->color(ARC_UI_WARN) : dim, ARC_ALIGN_LEFT);
    if (!compact) {
      snprintf(buf, sizeof buf, "%s%s%s", g.genre, *g.genre && *g.license ? " / " : "", g.license);
      S->text_draw(U->fit(buf, rw, fitted, sizeof fitted), rx, line + small->h + 2, dim, ARC_ALIGN_LEFT);
    }
    const int button = main->h + (compact ? 5 : 9), ay = H - button - 2;
    S->text_font(main);
    if (!compact && *g.description) {
      const int y = ty + ts + 5;
      const int step = main->h + main->line_gap;
      const int box = (ay - y - 2) / step * step;
      S->gfx_clip(0, y, W, box);
      S->text_box(g.description, tx, y, W - 2 * tx, dim, ARC_ALIGN_LEFT);
      S->gfx_clip(0, 0, 0, 0);
    }
    // Reserve room for the translated primary action ("Встановити").
    const int primary = n == 1 ? W - 4 : (W - 4) / 2;
    const int rest = n == 1 ? 0 : (W - 4 - primary) / (n - 1);
    for (int i = 0; i < n; ++i) {
      const int x = i ? 2 + primary + (i - 1) * rest : 2;
      const int width = (i ? rest : primary) - 1;
      U->box(x, ay, width, button, 3, U->color(i == sel ? ARC_UI_SEL_BG : ARC_UI_PANEL));
      S->text_draw(U->fit(names[i], width - 2, fitted, sizeof fitted), x + width / 2,
                   ay + (button - main->h) / 2, i == sel ? U->color(ARC_UI_SEL_FG) : fg, ARC_ALIGN_CENTER);
    }
    S->gfx_end_frame();
  }
}

// A snapshot owns every string until the next store_status call. Read only
// visible games and keep selection independent of the old list widget's limit.
void card(const ArcStoreGame &g, int y, int w, int h, bool on) {
  const auto fg = U->color(on ? ARC_UI_SEL_FG : ARC_UI_FG);
  const auto sub = on ? fg : U->color(g.missing[0] ? ARC_UI_WARN : ARC_UI_DIM);
  const int tile = h - 6, x = tile + 9;
  U->box(1, y, w - 2, h, 4, U->color(on ? ARC_UI_SEL_BG : ARC_UI_PANEL));
  U->game_tile(g.id, g.title, g.icon_base64, 4, y + 3, tile, 0, *g.missing != 0);

  const ArcFont *main = S->font_builtin(ARC_FONT_MAIN), *small = S->font_builtin(ARC_FONT_SMALL);
  const int top = y + (h - main->h - small->h - 2) / 2;
  char fit[96], size[16];
  S->text_font(main);
  S->text_draw(U->fit(g.title, w - x - 15, fit, sizeof fit), x, top, fg, ARC_ALIGN_LEFT);
  S->text_font(small);
  sizeText(g.size, size, sizeof size);
  const int sy = top + main->h + 2;
  const int right = w - 7;
  S->text_draw(size, right, sy, sub, ARC_ALIGN_RIGHT);
  const char *label = stateText(g);
  S->text_draw(U->fit(label, right - x - S->text_width(size) - 3, fit, sizeof fit),
               x, sy, !on && g.state == ARC_GAME_UPDATE && !*g.missing ? U->color(ARC_UI_ACCENT) : sub, ARC_ALIGN_LEFT);
  if (on) {
    const int mid = top + main->h / 2;
    S->gfx_line(right - 3, mid - 3, right, mid, fg);
    S->gfx_line(right, mid, right - 3, mid + 3, fg);
  }
}

void catalog() {
  int sel = 0, top = 0;
  const int w = S->gfx_width(), h = S->gfx_height(), bar = U->metric(ARC_UI_BAR_H);
  const bool compact = w < 160 || h < 120;
  const ArcFont *main = S->font_builtin(ARC_FONT_MAIN), *small = S->font_builtin(ARC_FONT_SMALL);
  ArcStoreStatus st{};
  bool refresh = true;
  uint32_t page = 1, pages = 1;
  uint32_t last = 0;
  while (!S->should_exit()) {
    S->next_frame();
    const uint32_t nav = U->navigation();
    if (nav & ARC_BTN_B) return;
    if (refresh || st.state == ARC_STORE_LOADING || S->millis() - last >= 500) {
      A->store_status(&st);
      if (!st.online) {
        A->store_page(0);
        if (!needWifi()) return;
        A->store_page(1);
        sel = top = 0;
        continue;
      }
      uint32_t loadedPage = 0;
      A->store_page_info(&loadedPage, &pages);
      if (loadedPage && loadedPage != page && st.state == ARC_STORE_READY) sel = top = 0;
      if (loadedPage) page = loadedPage;
      last = S->millis();
      refresh = false;
    }
    const int games = int(st.count);
    const bool loading = st.state == ARC_STORE_LOADING;
    const bool action = !st.online || !loading;
    const int count = games + int(action) + 1;
    const char *tool = st.online ? T("Refresh", "Оновити список") : "Wi-Fi";
    char msg[160] = {};
    if (loading) snprintf(msg, sizeof msg, "%s", T("Loading...", "Завантажую..."));
    else if (!st.online && !games) snprintf(msg, sizeof msg, "%s", T("Connect to Wi-Fi", "Підключи Wi-Fi"));
    else if (!st.online) snprintf(msg, sizeof msg, "%s %s", T("Offline", "Офлайн"), st.date);
    else if (st.error && *st.error) snprintf(msg, sizeof msg, "%s", st.error);
    else if (st.state == ARC_STORE_FAILED) snprintf(msg, sizeof msg, "%s", T("Store unavailable", "Магазин недоступний"));
    else if (!games) snprintf(msg, sizeof msg, "%s", T("No games yet", "Ігор поки немає"));

    const int start = bar + 1 + (*msg ? small->h + 3 : 0);
    const int rows = (h - start) / (compact ? 22 : 33);
    const int visible = rows > 0 ? rows : 1;
    const int pitch = (h - start) / visible;
    if (sel >= count) sel = 0;
    if (nav & ARC_BTN_UP) sel = (sel + count - 1) % count;
    if (nav & ARC_BTN_DOWN) sel = (sel + 1) % count;
    if (!loading && ((nav & ARC_BTN_LEFT && page > 1) || (nav & ARC_BTN_RIGHT && page < pages))) {
      A->store_page(nav & ARC_BTN_LEFT ? page - 1 : page + 1);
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
        A->store_refresh();
      } else {
        ArcStoreGame g;
        if (A->store_game(sel, &g)) {
          char id[32];
          snprintf(id, sizeof id, "%s", g.id);
          gameScreen(id);
          A->store_detail("");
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
    S->gfx_clear(U->color(ARC_UI_BG));
    U->status_bar(sel < games ? title : kStore());
    if (*msg) {
      S->text_font(small);
      S->text_draw(U->fit(msg, w - 6, fit, sizeof fit), 3, bar + 1, U->color(ARC_UI_DIM), ARC_ALIGN_LEFT);
    }
    const int width = w - (visible < count ? 4 : 0);
    for (int i = top; i < count && i < top + visible; ++i) {
      const int y = start + (i - top) * pitch;
      const int height = pitch - (compact ? 1 : 3);
      if (i < games) {
        ArcStoreGame g;
        if (A->store_game(i, &g)) card(g, y, width, height, sel == i);
      } else {
        S->text_font(main);
        if (sel == i) U->box(1, y, width - 2, height, 4, U->color(ARC_UI_SEL_BG));
        const char *label = i == count - 1 ? T("Back", "Назад") : tool;
        S->text_draw(U->fit(label, width - 8, fit, sizeof fit), width / 2, y + (height - main->h) / 2,
                     U->color(sel == i ? ARC_UI_SEL_FG : ARC_UI_DIM), ARC_ALIGN_CENTER);
      }
    }
    if (visible < count) {
      int track = h - start - 2;
      int thumb = track * visible / count;
      if (thumb < 4) thumb = 4;
      S->gfx_fill_rect(w - 3, start + top * (track - thumb) / (count - visible), 2, thumb, U->color(ARC_UI_ACCENT));
    }
    S->gfx_end_frame();
  }
}

}  // namespace

extern "C" int game_main(const SystemApi *sys) {
  S = sys;
  A = static_cast<const ArcSystemApi *>(sys->system_app());
  constexpr size_t required_api = offsetof(ArcSystemApi, store_detail_status) +
                                  sizeof(ArcSystemApi::store_detail_status);
  constexpr size_t required_ui = offsetof(ArcUi, wifi_settings) + sizeof(ArcUi::wifi_settings);
  if (!A || A->size < required_api || !A->ui || A->ui->size < required_ui) {
    sys->log("store: not running as a system app");
    return -1;
  }
  U = A->ui;
  U->begin();
  ArcStoreStatus st{};
  A->store_status(&st);
  if (!st.online && !needWifi()) return 0;
  A->store_page(1);
  catalog();
  A->store_page(0);
  return 0;
}
