#include "launcher/launcher.h"

#include <stdio.h>
#include <string.h>

#include <functional>
#include <vector>

#include "launcher/strings.h"

namespace arclet::launcher {

namespace {

const SystemApi *S = nullptr;
LauncherHost *H = nullptr;

struct Look {
  int w, h, bar_h, row_h, pad;
  bool mono;
  uint32_t bg, fg, bar, bar_fg, sel_bg, sel_fg, dim, warn;
  const ArcFont *font, *small;
} L;

int lang() { return H->setting("lang"); }
const char *T(Str s) { return tr(lang(), s); }

void setupLook() {
  L.mono = S->display_class() != ARC_DISPLAY_COLOR;
  S->gfx_begin(L.mono ? ARC_GFX_MONO : ARC_GFX_COLOR16);
  L.w = S->gfx_width();
  L.h = S->gfx_height();
  L.font = S->font_builtin(ARC_FONT_MAIN);
  L.small = S->font_builtin(ARC_FONT_SMALL);
  L.pad = 3;
  if (L.mono) {
    L.bar_h = L.small->h + 2;
    L.row_h = L.font->h + 1;
    L.bg = 0, L.fg = 7, L.bar = 7, L.bar_fg = 0, L.sel_bg = 7, L.sel_fg = 0, L.dim = 7, L.warn = 7;
  } else {
    L.bar_h = L.font->h + 3;
    L.row_h = L.font->h + 2;
    L.bg = 1, L.fg = 7, L.bar = 0, L.bar_fg = 6, L.sel_bg = 12, L.sel_fg = 7, L.dim = 13, L.warn = 8;
  }
  S->set_frame_rate(30);
}

// Cuts text to fit max_w pixels, ending in "..".
std::string fit(const std::string &s, int max_w) {
  if (S->text_width(s.c_str()) <= max_w) return s;
  std::string t = s;
  while (!t.empty()) {
    do t.pop_back();
    while (!t.empty() && (uint8_t(t.back()) & 0xC0) == 0x80);  // whole UTF-8 characters
    if (!t.empty() && (uint8_t(t.back()) & 0xC0) == 0xC0) t.pop_back();
    if (S->text_width((t + "..").c_str()) <= max_w) return t + "..";
  }
  return "..";
}

void statusBar(const std::string &title) {
  S->gfx_fill_rect(0, 0, L.w, L.bar_h, L.bar);
  const ArcFont *f = L.mono ? L.small : L.font;
  S->text_font(f);
  int right = L.w - L.pad;
  const int bat = H->battery();
  if (bat >= 0) {
    char b[8];
    snprintf(b, sizeof b, "%d%%", bat);
    right -= S->text_draw(b, right, (L.bar_h - f->h) / 2 + 1, L.bar_fg, ARC_ALIGN_RIGHT) + 4;
  }
  S->text_draw(fit(title, right - L.pad).c_str(), L.pad, (L.bar_h - f->h) / 2 + 1, L.bar_fg, ARC_ALIGN_LEFT);
  S->text_font(L.font);
}

// One-button boards: a thin bar shows how far a hold has gone towards "back".
void holdBar() {
  const float p = H->holdProgress();
  if (p > 0) S->gfx_fill_rect(0, L.h - 2, int(L.w * p), 2, L.warn);
}

struct Item {
  std::string label, value;
  bool enabled = true;
  bool adjustable = false;  // LEFT/RIGHT (or select) change the value
  bool info = false;        // a read-only line: drawn, skipped by the cursor... unless all are info
};

struct ListResult {
  int index;  // chosen item, or -1 = back
};

// A full-screen list. `build` refills the items every frame (labels follow the
// language). `adjust(i, dir)` changes an adjustable item. `message` is drawn above.
int list(const std::function<std::string()> &title, const std::function<void(std::vector<Item> &)> &build,
         int &sel, const std::function<void(int, int)> &adjust = nullptr,
         const std::function<std::string()> &message = nullptr, bool back_allowed = true) {
  std::vector<Item> items;
  int top = 0;
  for (;;) {
    S->next_frame();
    items.clear();
    build(items);
    const int n = int(items.size());
    if (sel >= n) sel = n - 1;
    if (sel < 0) sel = 0;
    auto selectable = [&](int i) { return i >= 0 && i < n && !items[i].info; };
    if (n && !selectable(sel)) {
      int i = 0;
      while (i < n && !selectable(i)) i++;
      if (i < n) sel = i;
    }

    if (!H->launchRequest().empty()) return -1;  // unwinds every screen back to home()
    const uint32_t nav = H->navigation();
    auto step = [&](int dir) {
      for (int k = 1; k <= n; k++) {
        const int i = ((sel + dir * k) % n + n) % n;
        if (selectable(i)) { sel = i; return; }
      }
    };
    if (n && (nav & ARC_BTN_DOWN)) step(1);
    if (n && (nav & ARC_BTN_UP)) step(-1);
    if (n && selectable(sel) && items[sel].adjustable && adjust) {
      if (nav & ARC_BTN_RIGHT) adjust(sel, 1);
      if (nav & ARC_BTN_LEFT) adjust(sel, -1);
      if (nav & ARC_BTN_A) adjust(sel, 1);  // also the way to change it with one button
    } else if ((nav & ARC_BTN_A) && n && selectable(sel) && items[sel].enabled) {
      return sel;
    }
    if ((nav & ARC_BTN_B) && back_allowed) return -1;

    // ---- draw
    S->gfx_clear(L.bg);
    statusBar(title());
    int y = L.bar_h + 2;
    if (message) {
      const std::string m = message();
      if (!m.empty()) y += S->text_box(m.c_str(), L.pad, y, L.w - 2 * L.pad, L.fg, ARC_ALIGN_LEFT) + 3;
    }
    const int rows = (L.h - y) / L.row_h;
    if (rows > 0) {
      if (sel < top) top = sel;
      if (sel >= top + rows) top = sel - rows + 1;
      if (top > n - rows) top = n - rows > 0 ? n - rows : 0;
    }
    if (!n) S->text_draw(T(S_NO_GAMES), L.w / 2, y + 4, L.fg, ARC_ALIGN_CENTER);
    for (int r = 0; r < rows && top + r < n; r++) {
      const int i = top + r;
      const Item &it = items[i];
      const int ry = y + r * L.row_h;
      const bool on = i == sel && selectable(i);
      uint32_t c = it.enabled ? L.fg : L.dim;
      if (on) {
        S->gfx_fill_rect(0, ry - 1, L.w, L.row_h, L.sel_bg);
        c = L.sel_fg;
      }
      int vx = L.w - L.pad;
      int vw = 0;
      if (!it.value.empty()) {
        std::string v = it.value;
        if (on && it.adjustable && !H->oneButton()) v = "< " + v + " >";
        v = fit(v, L.w / 2);
        vw = S->text_draw(v.c_str(), vx, ry, c, ARC_ALIGN_RIGHT);
      }
      S->text_draw(fit(it.label, L.w - 2 * L.pad - vw - (vw ? 4 : 0)).c_str(), L.pad, ry, c, ARC_ALIGN_LEFT);
    }
    // scroll marks
    if (top > 0) S->gfx_fill_rect(L.w - 2, y, 2, 3, L.fg);
    if (top + rows < n) S->gfx_fill_rect(L.w - 2, L.h - 5, 2, 3, L.fg);
    holdBar();
    S->gfx_end_frame();
  }
}

bool confirm(const std::string &title, Str question) {
  int sel = 0;
  const int r = list([&] { return title; },
                     [](std::vector<Item> &v) {
                       v.push_back({T(S_NO)});
                       v.push_back({T(S_YES)});
                     },
                     sel, nullptr, [&] { return std::string(T(question)); });
  return r == 1;
}

void notice(const std::string &title, const std::string &text) {
  int sel = 0;
  list([&] { return title; }, [](std::vector<Item> &v) { v.push_back({T(S_OK)}); }, sel, nullptr,
       [&] { return text; });
}

std::string versionText(uint32_t v) {
  char b[16];
  snprintf(b, sizeof b, "%u.%u.%u", unsigned(v >> 16), unsigned(v >> 8 & 0xFF), unsigned(v & 0xFF));
  return b;
}

std::string kb(uint32_t bytes) {
  char b[16];
  if (bytes >= 1024 * 1024) snprintf(b, sizeof b, "%u.%u MB", unsigned(bytes >> 20), unsigned((bytes >> 20) ? (bytes % (1 << 20)) * 10 >> 20 : 0));
  else snprintf(b, sizeof b, "%u KB", unsigned((bytes + 1023) / 1024));
  return b;
}

// ---------------- screens

void firstRun() {
  int sel = 0;
  const int r = list([] { return std::string("Language / Мова"); },
                     [](std::vector<Item> &v) {
                       v.push_back({"English"});
                       v.push_back({"Українська"});
                     },
                     sel, nullptr,
                     [] { return std::string(H->oneButton() ? tr(ARC_LANG_EN, S_HINT_ONE_BUTTON) : ""); }, false);
  H->setSetting("lang", r == 1 ? ARC_LANG_UK : ARC_LANG_EN);
  H->setSetting("lang_set", 1);
}

// Returns the id to launch, or "" to go back.
std::string gameScreen(const std::string &id) {
  int sel = 0;
  enum { PLAY, SAVES, DELETE, BACK };
  for (;;) {
    GameEntry g;
    bool found = false;
    for (int i = 0; i < H->gameCount(); i++)
      if (H->game(i).id == id) { g = H->game(i); found = true; }
    if (!found) return "";
    std::vector<int> tags;
    const int r = list(
        [&] { return g.title; },
        [&](std::vector<Item> &v) {
          tags.clear();
          Item play{T(S_PLAY)};
          play.enabled = g.missing.empty();
          v.push_back(play), tags.push_back(PLAY);
          if (g.save_bytes) v.push_back({T(S_DELETE_SAVES), kb(g.save_bytes)}), tags.push_back(SAVES);
          v.push_back({T(S_DELETE_GAME)}), tags.push_back(DELETE);
          v.push_back({T(S_BACK)}), tags.push_back(BACK);
        },
        sel, nullptr,
        [&] {
          std::string m = versionText(g.version);
          if (!g.author.empty()) m += std::string(" ") + T(S_BY) + " " + g.author;
          if (!g.missing.empty()) m += std::string("\n") + T(S_NEEDS) + ": " + g.missing;
          return m;
        });
    if (r < 0 || tags[r] == BACK) return "";
    if (tags[r] == PLAY) return g.id;
    if (tags[r] == SAVES && confirm(g.title, S_CONFIRM_DELETE_SAVES)) H->deleteSaves(g.id);
    if (tags[r] == DELETE && confirm(g.title, S_CONFIRM_DELETE_GAME)) {
      H->deleteGame(g.id);
      return "";
    }
  }
}

std::string library() {
  int sel = 0;
  for (;;) {
    std::vector<std::string> ids;
    const int r = list([] { return std::string(T(S_LIBRARY)); },
                       [&](std::vector<Item> &v) {
                         ids.clear();
                         for (int i = 0; i < H->gameCount(); i++) {
                           const GameEntry g = H->game(i);
                           Item it{g.title};
                           it.value = g.missing.empty() ? "" : "!";
                           v.push_back(it);
                           ids.push_back(g.id);
                         }
                       },
                       sel);
    if (r < 0) return "";
    const std::string id = gameScreen(ids[r]);
    if (!id.empty()) return id;
  }
}

void settings() {
  int sel = 0;
  enum { LANG, VOL, BRIGHT, THEME, RESET, BACK };
  std::vector<int> tags;
  for (;;) {
    const int r = list(
        [] { return std::string(T(S_SETTINGS)); },
        [&](std::vector<Item> &v) {
          tags.clear();
          auto add = [&](Str label, const std::string &value, int tag, bool adj) {
            Item it{T(label), value};
            it.adjustable = adj;
            v.push_back(it);
            tags.push_back(tag);
          };
          add(S_LANGUAGE, lang() == ARC_LANG_UK ? "Українська" : "English", LANG, true);
          add(S_VOLUME, std::to_string(H->setting("volume")), VOL, true);
          add(S_BRIGHTNESS, std::to_string(H->setting("bright")), BRIGHT, true);
          if (H->info().color && H->themeCount() > 1) add(S_THEME, H->themeName(H->setting("theme")), THEME, true);
          add(S_RESET, "", RESET, false);
          add(S_BACK, "", BACK, false);
        },
        sel,
        [&](int i, int dir) {
          auto cycle = [&](const char *key, int lo, int hi) {
            int x = H->setting(key) + dir;
            if (x > hi) x = lo;
            if (x < lo) x = hi;
            H->setSetting(key, x);
          };
          switch (tags[i]) {
            case LANG: cycle("lang", 0, ARC_LANG_COUNT - 1); break;
            case VOL: cycle("volume", 0, 10); break;
            case BRIGHT: cycle("bright", 1, 4); break;
            case THEME: cycle("theme", 0, H->themeCount() - 1); break;
          }
        });
    if (r < 0 || tags[r] == BACK) return;
    if (tags[r] == RESET && confirm(T(S_SETTINGS), S_CONFIRM_RESET)) {
      H->factoryReset();
      firstRun();
      return;  // a fresh start: back to the home screen
    }
  }
}

void about() {
  int sel = 0;
  list([] { return std::string(T(S_ABOUT)); },
       [](std::vector<Item> &v) {
         const SystemInfo s = H->info();
         auto line = [&](Str label, const std::string &value) {
           Item it{T(label), value};
           it.info = true;
           v.push_back(it);
         };
         line(S_VERSION, s.version);
         line(S_BOARD, s.board);
         line(S_CHIP, s.chip);
         line(S_STORAGE, kb(s.storage_used) + "/" + kb(s.storage_total));
         line(S_GAMES_SPACE, kb(s.games_used) + "/" + kb(s.games_total));
         line(S_MEMORY, kb(s.ram_free));
         Item lic{T(S_LICENSE)};
         lic.info = true;
         v.push_back(lic);
         v.push_back({T(S_BACK)});
       },
       sel);
}

std::string home() {
  int sel = 0, want = -1;  // want: keep the cursor on this item when the list changes
  enum { CONTINUE, LIBRARY, SETTINGS, ABOUT };
  for (;;) {
    std::vector<int> tags;
    GameEntry last;
    const int r = list(
        [] { return std::string("Arclet"); },
        [&](std::vector<Item> &v) {
          tags.clear();
          const std::string id = H->lastGame();
          last = GameEntry{};
          for (int i = 0; !id.empty() && i < H->gameCount(); i++)
            if (H->game(i).id == id) last = H->game(i);
          if (!last.id.empty() && last.missing.empty()) v.push_back({T(S_CONTINUE), last.title}), tags.push_back(CONTINUE);
          v.push_back({T(S_LIBRARY), std::to_string(H->gameCount())}), tags.push_back(LIBRARY);
          v.push_back({T(S_SETTINGS)}), tags.push_back(SETTINGS);
          v.push_back({T(S_ABOUT)}), tags.push_back(ABOUT);
          for (size_t i = 0; want >= 0 && i < tags.size(); i++)
            if (tags[i] == want) sel = int(i);
          want = -1;
        },
        sel, nullptr, nullptr, false);
    if (!H->launchRequest().empty()) return H->launchRequest();
    if (r < 0) continue;
    want = tags[r];
    switch (tags[r]) {
      case CONTINUE: return last.id;
      case LIBRARY: {
        const std::string id = library();
        if (!id.empty()) return id;
        break;
      }
      case SETTINGS: settings(); break;
      case ABOUT: about(); break;
    }
  }
}

}  // namespace

std::string run(const SystemApi *sys, LauncherHost &host) {
  L.font = nullptr;
  S = sys;
  H = &host;
  setupLook();
  if (!H->setting("lang_set")) firstRun();
  const std::string msg = H->message();
  if (!msg.empty()) {
    notice("Arclet", msg);
    H->clearMessage();
  }
  return home();
}

void showText(const SystemApi *sys, LauncherHost &host, const char *title, const char *text) {
  S = sys;
  H = &host;
  if (!L.font) setupLook();
  S->gfx_clear(L.bg);
  statusBar(title);
  S->text_box(text, L.pad, L.bar_h + 4, L.w - 2 * L.pad, L.fg, ARC_ALIGN_CENTER);
  S->gfx_end_frame();
}

const char *uiText(int lang, int id) { return tr(lang, Str(id)); }

}  // namespace arclet::launcher
