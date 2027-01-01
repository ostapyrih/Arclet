// Games (spec 6.5): the library, a game's page, deleting a game or its saves.
#include <stdio.h>
#include <string.h>

#include "system/ui.h"

namespace games {
namespace {
namespace ui = arc::ui;
using ui::tr;

constexpr int kTitle = 160;

const ArcSys &sys() { return ui::system(); }
const ArcSystemApi &api() { return ui::api(); }

// The part of the library the kernel has handed over, read again when the library changes.
struct Library {
  int count = 0, first = 0, loaded = 0;
  uint32_t revision = ~0u;

  void load(int from) {
    first = from;
    loaded = int(api().games_load(uint32_t(from)));
  }
  void refresh() {
    uint32_t now;
    count = int(api().games(&now));
    if (now == revision) return;
    revision = now;
    load(first < count ? first : 0);
  }
  // Keeps [low, high) at hand; more than fits in one load is not needed at once.
  void need(int low, int high) {
    if (high > count) high = count;
    if (low >= first && high <= first + loaded) return;
    const int from = low < first ? high - int(ARC_GAMES_PAGE) : low;  // ahead of the way it scrolls
    load(from > 0 ? from : 0);
  }
} library;

void gameTile(uint32_t index, const ArcGame &g, int x, int y, int size) {
  ui::tile(g.id, g.title, g.icon, !*g.missing, x, y, size);
  if (arc_game_runtime(&api(), index) != ARC_GAME_RUNTIME_JAVA_ME) return;
  // A seven-pixel cup with steam and a saucer; contrast does not depend on the icon.
  constexpr uint8_t cup[] = {0b0001000, 0b0010000, 0b0001000, 0b0111110,
                             0b0101010, 0b0111100, 0b1111110};
  const int scale = size >= 36 ? 2 : 1, badge = 7 * scale + 2;
  constexpr int edgeOverhang = 3;
  const int bx = x + size - badge + edgeOverhang, by = y + size - badge + edgeOverhang;
  ui::box(bx, by, badge, badge, 2, 0);
  for (int row = 0; row < 7; ++row)
    for (int col = 0; col < 7; ++col)
      if (cup[row] & (1u << (6 - col)))
        ui::box(bx + 1 + col * scale, by + 1 + row * scale, scale, scale, 0, 7);
}

const char *gamesTitle() { return tr("Games", "Ігри"); }

// ---------------- one game: what it is, then what to do with it
struct Page {
  enum { PLAY, SAVES, DELETE };
  int index;
  char id[64], title[kTitle];
  ArcGame game;
  bool found;
  int action(int row) const { return row && !game.save_bytes ? DELETE : row; }
};

// Something may have arrived or gone in the meantime: follow the game, not its place.
int pageCount(void *p) {
  Page &page = *static_cast<Page *>(p);
  library.refresh();
  page.found = api().game(uint32_t(page.index), &page.game) && !strcmp(page.game.id, page.id);
  for (int i = library.first; !page.found && i < library.first + library.loaded; i++)
    if (api().game(uint32_t(i), &page.game) && !strcmp(page.game.id, page.id)) page.index = i, page.found = true;
  return page.found ? 2 + (page.game.save_bytes != 0) : 0;
}

void pageRow(void *p, int i, ui::Row &r) {
  const Page &page = *static_cast<Page *>(p);
  switch (page.action(i)) {
    case Page::PLAY: r.label = tr("Play", "Грати"), r.more = true, r.enabled = !*page.game.missing; break;
    case Page::SAVES:
      r.label = tr("Erase saves", "Стерти прогрес");
      r.value = ui::sizeText(page.game.save_bytes, r.text, sizeof r.text);
      break;
    case Page::DELETE: r.label = tr("Delete game", "Видалити гру"); break;
  }
}

void pageCard(void *p, ui::Card &c) {
  const Page &page = *static_cast<Page *>(p);
  const ArcGame &g = page.game;
  c.title = page.title, c.art = 32;
  if (!page.found) return;
  if (ui::look().compact && arc_game_runtime(&api(), uint32_t(page.index)) == ARC_GAME_RUNTIME_JAVA_ME) c.value = "Java";
  if (*g.missing) {
    snprintf(c.text[0], sizeof c.text[0], "%s: %s", tr("Needs", "Потрібно"), g.missing);
    c.line1 = c.text[0], c.tone1 = ui::kWarn;
  } else if (!ui::look().compact) {  // a small screen has room for the actions only
    int used = snprintf(c.text[0], sizeof c.text[0], "%s", tr("Installed", "Встановлено"));
    if (g.version)
      snprintf(c.text[0] + used, sizeof c.text[0] - size_t(used), " %u.%u.%u", unsigned(g.version >> 16),
               unsigned(g.version >> 8 & 0xFF), unsigned(g.version & 0xFF));
    c.line1 = c.text[0], c.tone1 = ui::kGood;
  }
  char size[24];
  snprintf(c.text[1], sizeof c.text[1], "%s%s%s", ui::sizeText(g.size, size, sizeof size), *g.author ? ", " : "", g.author);
  c.line2 = c.text[1];
}

void pageArt(void *p, int i, int x, int y, int size) {
  const Page &page = *static_cast<Page *>(p);
  if (i < 0 && page.found) gameTile(uint32_t(page.index), page.game, x, y, size);
}

// True = start the game.
bool gamePage(int index) {
  static Page page;
  library.load(index);
  if (!api().game(uint32_t(index), &page.game)) return false;
  page.index = index;
  snprintf(page.id, sizeof page.id, "%s", page.game.id);
  snprintf(page.title, sizeof page.title, "%s", page.game.title);
  ui::List list{tr("Game", "Гра"), &page, pageCount, pageRow, nullptr, nullptr, tr("No longer here", "Гри вже немає")};
  list.card = pageCard, list.art = pageArt, list.art_size = 0;
  int selected = 0;
  for (;;) {
    const int i = ui::list(list, selected);
    if (i == ui::kBack) return false;
    switch (page.action(i)) {
      case Page::PLAY: api().launch_after(page.id); return true;
      case Page::SAVES:
        if (ui::confirm(page.title, tr("Delete its saves?", "Стерти збереження?"))) api().game_erase_saves(page.id);
        break;
      case Page::DELETE:
        if (!ui::confirm(page.title, tr("Delete this game?", "Видалити цю гру?"))) break;
        if (!api().game_delete(page.id) && !ui::closing())
          ui::notice(page.title, tr("Could not delete it.", "Не вдалося видалити."));
        return false;
    }
  }
}

// ---------------- the library: a list, next to the cover of the chosen game
char heading[32];

int count(void *selected) {
  library.refresh();
  const int sel = *static_cast<int *>(selected);
  library.need(sel > 5 ? sel - 5 : 0, sel + 6);  // whatever part of the list is in sight
  snprintf(heading, sizeof heading, library.count ? "%s  %d/%d" : "%s", gamesTitle(), sel + 1, library.count);
  return library.count;
}

void row(void *, int i, ui::Row &r) {
  ArcGame g;
  if (!api().game(uint32_t(i), &g)) return;  // not while a long jump still loads
  r.label = g.title;
  if (*g.missing) r.value = "!", r.tone = ui::kWarn;
}

void cover(void *, int selected) {
  const ui::Look &look = ui::look();
  const int x = look.pad, y = look.bar_h + 4, w = 57, h = look.h - look.foot_h - 4 - y;
  ArcGame g;
  ui::outline(x, y, w, h, 1, look.accent, look.panel);
  if (!api().game(uint32_t(selected), &g)) return;
  gameTile(uint32_t(selected), g, x + 4, y + 4, 48);
  char fitted[kTitle];
  const auto &draw = *sys().text;
  draw.use(draw.font(look.small));
  ui::fit(g.title, w - 6, fitted, sizeof fitted);
  draw.use(draw.font(look.font));
  ui::small(fitted, x + w / 2, y + h - 22, look.fg, ARC_ALIGN_CENTER);
  draw.use(draw.font(look.small));
  ui::fit(*g.missing ? g.missing : tr("Ready", "Готова"), w - 6, fitted, sizeof fitted);
  draw.use(draw.font(look.font));
  ui::small(fitted, x + w / 2, y + h - 11, *g.missing ? look.warn : look.good, ARC_ALIGN_CENTER);
}

void run() {
  int selected = 0;
  count(&selected);
  ui::List list{heading, &selected, count, row, nullptr, nullptr, tr("No games", "Немає ігор"), tr("details", "деталі")};
  for (;;) {
    const bool panel = library.count > 0;
    list.left = panel ? ui::look().pad + 61 : 0, list.side = panel ? cover : nullptr;
    const int i = ui::list(list, selected);
    if (i == ui::kBack || gamePage(i)) return;
    count(&selected);
  }
}

}  // namespace
}  // namespace games

extern "C" int game_main(const ArcSys *sys) {
  if (!arc::ui::begin(sys)) return -1;
  if (arc::ui::api().hdr.size < sizeof(ArcSystemApi)) return -1;
  games::run();
  return 0;
}
