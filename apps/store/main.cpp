// Arclet Store (spec 7.1): a system app, installed from the catalog like a game. It
// draws with the launcher's widgets and installs games through the privileged
// ArcSystemApi; the console fetches and checks everything itself.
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
  if (g.missing[0]) return "-";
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
    U->status_bar(kStore());
    S->text_font(S->font_builtin(ARC_FONT_MAIN));
    const int cy = H / 2 - (compact ? 4 : 8);
    snprintf(msg, sizeof msg, "%s %s", T("Installing", "Встановлюю"), title);
    char fitted[160];
    S->text_draw(U->fit(msg, W - 8, fitted, sizeof fitted), W / 2, cy - S->font_builtin(ARC_FONT_MAIN)->h - 4,
                 U->color(ARC_UI_FG), ARC_ALIGN_CENTER);
    const int bw = W - (compact ? 16 : 30);
    U->progress((W - bw) / 2, cy, bw, mine ? st.progress : 0);
    S->gfx_end_frame();
  }
  return false;
}

// ---- one game: tile, details, description, then Install / Update / Play / Back.
void gameScreen(const char *id) {
  enum { GET, PLAY, BACK };
  int sel = 0;
  while (!S->should_exit()) {
    S->next_frame();
    ArcStoreGame g;
    if (!findGame(id, g)) return;
    int acts[3], n = 0;
    const char *names[3];
    if (!g.missing[0] && g.state != ARC_GAME_INSTALLED) {
      acts[n] = GET, names[n++] = g.state == ARC_GAME_UPDATE ? T("Update", "Оновити") : T("Install", "Встановити");
    }
    if (!g.missing[0] && g.state != ARC_GAME_GET) acts[n] = PLAY, names[n++] = T("Play", "Грати");
    acts[n] = BACK, names[n++] = T("Back", "Назад");
    if (sel >= n) sel = n - 1;

    const uint32_t nav = U->navigation();
    if (nav & ARC_BTN_UP) sel = (sel + n - 1) % n;
    if (nav & ARC_BTN_DOWN) sel = (sel + 1) % n;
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
      continue;
    }

    const int W = S->gfx_width(), H = S->gfx_height();
    const bool compact = W < 160 || H < 120;
    const ArcFont *main = S->font_builtin(ARC_FONT_MAIN), *small = S->font_builtin(ARC_FONT_SMALL);
    const uint32_t fg = U->color(ARC_UI_FG), dim = U->color(ARC_UI_DIM);
    char buf[200], fitted[200];
    S->gfx_clear(U->color(ARC_UI_BG));
    U->status_bar(kStore());
    const int ts = compact ? 30 : 52, tx = compact ? 2 : 8, ty = U->metric(ARC_UI_BAR_H) + (compact ? 1 : 6);
    U->game_tile(g.id, g.title, tx, ty, ts, !U->mono(), g.missing[0] != 0);
    const int rx = tx + ts + (compact ? 5 : 8), rw = W - rx - 3;
    S->text_font(main);
    S->text_draw(U->fit(g.title, rw, fitted, sizeof fitted), rx, ty, fg, ARC_ALIGN_LEFT);
    S->text_font(small);
    if (!compact) {
      if (g.author[0]) snprintf(buf, sizeof buf, "%s %s %s", g.version, T("by", "від"), g.author);
      else snprintf(buf, sizeof buf, "%s", g.version);
      S->text_draw(U->fit(buf, rw, fitted, sizeof fitted), rx, ty + main->h + 2, dim, ARC_ALIGN_LEFT);
      char size[16];
      sizeText(g.size, size, sizeof size);
      snprintf(buf, sizeof buf, "%s%s%s%s%s", size, g.genre[0] ? ", " : "", g.genre, g.license[0] ? ", " : "",
               g.license);
      S->text_draw(U->fit(buf, rw, fitted, sizeof fitted), rx, ty + main->h + 2 + small->h + 2, dim, ARC_ALIGN_LEFT);
    } else {
      S->text_draw(U->fit(g.version, rw, fitted, sizeof fitted), rx, ty + main->h + 1, fg, ARC_ALIGN_LEFT);
    }
    int y = compact ? H - small->h - 1 : ty + ts + 6;
    if (g.missing[0]) {
      const int mx = compact ? rx : tx;
      snprintf(buf, sizeof buf, "%s: %s", T("Needs", "Потрібно"), g.missing);
      S->text_draw(U->fit(buf, W - mx - 3, fitted, sizeof fitted), mx, y, U->color(ARC_UI_WARN), ARC_ALIGN_LEFT);
      y += small->h + 3;
    } else if (!compact && g.description[0]) {  // the main font: the small one is capitals only
      S->text_font(main);
      const int box = 2 * (main->h + main->line_gap + 1);
      S->gfx_clip(0, y, W, box);
      const int h = S->text_box(g.description, tx, y, W - 2 * tx, dim, ARC_ALIGN_LEFT);
      S->gfx_clip(0, 0, 0, 0);
      y += (h < box ? h : box) + 3;
    }
    S->text_font(main);
    const int ay = compact ? ty + 11 + main->h : y + 2;
    const int ax = compact ? rx : tx, aw = compact ? rw : W - 2 * tx, rh = main->h + (compact ? 1 : 3);
    const int rows = (H - ay) / rh;
    const int top = sel >= rows ? sel - rows + 1 : 0;
    for (int i = top; i < n && i - top < rows; i++) {
      const int yy = ay + (i - top) * rh;
      const bool on = i == sel;
      if (on) U->box(ax - 2, yy - 1, aw + 2, rh, compact ? 2 : 4, U->color(ARC_UI_SEL_BG));
      S->text_draw(U->fit(names[i], aw - 4, fitted, sizeof fitted), ax + 2, yy + (compact ? 0 : 1),
                   on ? U->color(ARC_UI_SEL_FG) : fg, ARC_ALIGN_LEFT);
    }
    S->gfx_end_frame();
  }
}

// ---- the list: every game in the catalog, then Wi-Fi / Refresh and Back
enum { TAG_REFRESH = 10000, TAG_WIFI, TAG_BACK };
constexpr uint32_t kMaxRows = 64;
int g_tags[kMaxRows];
char g_msg[160];

uint32_t fill(void *, ArcUiItem *items, uint32_t max, const char **message) {
  ArcStoreStatus st;
  A->store_status(&st);
  uint32_t n = 0;
  if (max > kMaxRows) max = kMaxRows;
  for (uint32_t i = 0; i < st.count && n + 2 < max; i++) {
    ArcStoreGame g;
    if (!A->store_game(i, &g)) continue;
    items[n] = ArcUiItem{g.title, stateText(g), 1, 0, {0, 0}};
    g_tags[n++] = int(i);
  }
  if (!st.online) items[n] = ArcUiItem{T("Wi-Fi", "Wi-Fi"), nullptr, 1, 0, {0, 0}}, g_tags[n++] = TAG_WIFI;
  else if (st.state != ARC_STORE_LOADING)
    items[n] = ArcUiItem{T("Refresh", "Оновити список"), nullptr, 1, 0, {0, 0}}, g_tags[n++] = TAG_REFRESH;
  items[n] = ArcUiItem{T("Back", "Назад"), nullptr, 1, 0, {0, 0}}, g_tags[n++] = TAG_BACK;

  g_msg[0] = 0;
  if (st.state == ARC_STORE_LOADING) {
    snprintf(g_msg, sizeof g_msg, "%s", T("Loading the store...", "Завантажую магазин..."));
  } else if (!st.count) {
    if (!st.online) snprintf(g_msg, sizeof g_msg, "%s", T("Connect to Wi-Fi to see the games.", "Підключи Wi-Fi, щоб побачити ігри."));
    else if (st.state == ARC_STORE_FAILED) snprintf(g_msg, sizeof g_msg, "%s: %s", T("Store unavailable", "Магазин недоступний"), st.error);
    else if (st.state == ARC_STORE_READY) snprintf(g_msg, sizeof g_msg, "%s", T("No games yet.", "Ігор поки немає."));
  } else if (st.cached && !st.online) {
    snprintf(g_msg, sizeof g_msg, T("Offline: the list from %s.", "Офлайн: список від %s."), st.date);
  } else if (st.error && st.error[0]) {
    snprintf(g_msg, sizeof g_msg, "%s: %s", T("Store unavailable", "Магазин недоступний"), st.error);
  }
  *message = g_msg[0] ? g_msg : nullptr;
  return n;
}

}  // namespace

extern "C" int game_main(const SystemApi *sys) {
  S = sys;
  A = static_cast<const ArcSystemApi *>(sys->system_app());
  if (!A || A->size < sizeof(ArcSystemApi)) {
    sys->log("store: not running as a system app");
    return -1;
  }
  U = A->ui;
  U->begin();
  {
    ArcStoreStatus st;
    A->store_status(&st);
    if ((st.state == ARC_STORE_EMPTY || st.state == ARC_STORE_FAILED || st.cached) && st.online) A->store_refresh();
  }
  int sel = 0;
  while (!S->should_exit()) {
    const int r = U->list(kStore(), fill, nullptr, &sel);
    if (r < 0 || g_tags[r] == TAG_BACK) break;
    if (g_tags[r] == TAG_REFRESH) A->store_refresh();
    else if (g_tags[r] == TAG_WIFI) U->wifi_settings();
    else {
      ArcStoreGame g;
      if (A->store_game(uint32_t(g_tags[r]), &g)) {
        char id[32];
        snprintf(id, sizeof id, "%s", g.id);
        gameScreen(id);
      }
    }
  }
  return 0;
}
