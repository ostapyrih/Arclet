// Games (spec 6.5): the library, a game's page, deleting a game or its saves.
#include <stdio.h>
#include <string.h>

#include "system/covers.h"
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

void javaBadge(uint32_t index, int x, int y, int size) {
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

void gameTile(uint32_t index, const ArcGame &g, int x, int y, int size) {
  ui::tile(g.id, g.title, g.icon, !*g.missing, x, y, size);
  javaBadge(index, x, y, size);
}

const char *gamesTitle() { return tr("Games", "Ігри"); }

// ---------------- one game: its cover, what there is to know, what to do with it
struct Page {
  enum { PLAY, SAVES, DELETE };
  int index = 0;
  ArcGame game{};
  ui::Face face;
  ui::GamePage view;
  ui::Action actions[3];
  int what[3], count = 0;

  // Something may have arrived or gone in the meantime: follow the game, not its place.
  bool find() {
    library.refresh();
    if (api().game(uint32_t(index), &game) && !strcmp(game.id, face.id)) return true;
    for (int i = library.first; i < library.first + library.loaded; i++)
      if (api().game(uint32_t(i), &game) && !strcmp(game.id, face.id)) return index = i, true;
    return false;
  }

  void describe() {
    const ArcGame &g = game;
    char size[24];
    snprintf(face.title, sizeof face.title, "%s", g.title);
    face.playable = !*g.missing;
    const bool java = arc_game_runtime(&api(), uint32_t(index)) == ARC_GAME_RUNTIME_JAVA_ME;
    if (*g.missing) {
      snprintf(face.line[0], sizeof face.line[0], "%s: %s", tr("Needs", "Потрібно"), g.missing);
      face.tone[0] = ui::kWarn;
    } else {
      int used = snprintf(face.line[0], sizeof face.line[0], "%s", g.save_bytes ? tr("Progress saved", "Є прогрес") : tr("Ready", "Готова"));
      if (g.version)
        snprintf(face.line[0] + used, sizeof face.line[0] - size_t(used), " / %u.%u.%u", unsigned(g.version >> 16),
                 unsigned(g.version >> 8 & 0xFF), unsigned(g.version & 0xFF));
      face.tone[0] = ui::kGood;
    }
    snprintf(face.line[1], sizeof face.line[1], "%s%s", java ? "Java / " : "", ui::sizeText(g.size, size, sizeof size));
    snprintf(face.line[2], sizeof face.line[2], "%s", g.author);

    count = 0;
    const auto add = [&](int id, const char *label, uint8_t icon, bool enabled = true) {
      what[count] = id, actions[count++] = ui::Action{label, icon, enabled};
    };
    add(PLAY, tr("Play", "Грати"), ui::kPlay, !*g.missing);
    if (g.save_bytes) add(SAVES, tr("Erase saves", "Стерти прогрес"), ui::kCard);
    add(DELETE, tr("Delete game", "Видалити гру"), ui::kReset);
  }

  // True = start the game.
  bool run(int at, const ui::Spot &from) {
    library.load(at);
    index = at;
    if (!api().game(uint32_t(at), &game)) return false;
    snprintf(face.id, sizeof face.id, "%s", game.id);
    face.picture(game.icon);
    view.begin(from);
    int selected = 0;
    while (!ui::closing()) {
      sys().core->next_frame();
      if (!find()) return false;
      describe();
      uint32_t nav = ui::navigation();
      if (nav & ARC_BTN_B) return false;
      view.move(nav, count, selected);
      if ((nav & ARC_BTN_A) && actions[selected].enabled) {
        switch (what[selected]) {
          case PLAY:
            api().launch_after(face.id);
            ui::GamePage::leave(face);
            return true;
          case SAVES:
            if (ui::confirm(face.title, tr("Delete its saves?", "Стерти збереження?"))) api().game_erase_saves(face.id);
            break;
          case DELETE:
            if (!ui::confirm(face.title, tr("Delete this game?", "Видалити цю гру?"))) break;
            if (!api().game_delete(face.id) && !ui::closing())
              ui::notice(face.title, tr("Could not delete it.", "Не вдалося видалити."));
            return false;
        }
        continue;
      }
      view.draw(tr("Game", "Гра"), face, actions, count, selected, ui::GamePage::kNothing, this,
                [](void *p, const ui::Spot &at) { javaBadge(uint32_t(static_cast<Page *>(p)->index), at.x, at.y, at.size); });
    }
    return false;
  }
} page;

// ---------------- the library: covers, the chosen one grows
// Its name, and what there is to know about it.
void caption(const ArcGame &g, int y, uint32_t frame) {
  const ui::Look &look = ui::look();
  const bool lacks = *g.missing != 0;
  char line[kTitle], fitted[kTitle];
  if (look.compact) {
    ui::runningText(g.title, 2, y, look.w - 4, look.fg, frame);
    return;
  }
  char size[24];
  if (lacks) snprintf(line, sizeof line, "%s: %s", tr("Needs", "Потрібно"), g.missing);
  else snprintf(line, sizeof line, "%s%s%s", g.author, *g.author ? " / " : "", ui::sizeText(g.size, size, sizeof size));
  ui::runningText(g.title, look.pad, y, look.w - 2 * look.pad, look.fg, frame);
  const auto &draw = *sys().text;
  draw.use(draw.font(look.small));
  ui::fit(line, look.w - 2 * look.pad, fitted, sizeof fitted);
  draw.use(draw.font(look.font));
  ui::small(fitted, look.w / 2, y + look.font->h + 1, lacks ? look.warn : look.dim, ARC_ALIGN_CENTER);
}

int heading(char *out, size_t size, int selected) {
  return snprintf(out, size, library.count ? "%s  %d/%d" : "%s", gamesTitle(), selected + 1, library.count);
}

void emptyLibrary() {
  ui::frame(gamesTitle());
  sys().text->box(tr("No games yet.\nThe Store has some.", "Ігор ще немає.\nВони є в Магазині."), ui::look().pad,
                  ui::look().h / 2 - ui::look().font->h, ui::look().w - 2 * ui::look().pad, ui::look().dim, ARC_ALIGN_CENTER);
  ui::footer(ui::hints(nullptr));
  sys().gfx->end_frame();
}

void cover(void *, int i, int x, int y, int size) {
  ArcGame g;
  if (api().game(uint32_t(i), &g)) gameTile(uint32_t(i), g, x, y, size);  // not while a long jump still loads
}

// A row of covers on a small screen.
void shelf() {
  const ui::Look &look = ui::look();
  static ui::Shelf row;
  int sel = 0;
  char title[48];
  while (!ui::closing()) {
    sys().core->next_frame();
    library.refresh();
    const int n = library.count, middle = look.bar_h + ui::Shelf::big() / 2;
    uint32_t nav = ui::navigation();
    if (nav & ARC_BTN_B) return;
    if (!n) { emptyLibrary(); continue; }
    if (sel >= n) sel = n - 1;
    const int step = row.move(nav, middle);
    if (step && sel + step >= 0 && sel + step < n) sel += step;
    else if (step) sel = step < 0 ? (sel ? 0 : n - 1) : (sel < n - 1 ? n - 1 : 0);
    library.need(sel > 4 ? sel - 4 : 0, sel + 5);
    if (nav & ARC_BTN_A) {
      if (page.run(sel, {(look.w - ui::Shelf::big()) / 2, look.bar_h, ui::Shelf::big()})) return;
      continue;
    }
    heading(title, sizeof title, sel);
    ui::frame(title);
    row.draw(sel, n, middle, nullptr, cover);
    ArcGame g;
    if (api().game(uint32_t(sel), &g)) caption(g, middle + ui::Shelf::big() / 2, row.still);
    ui::footer(ui::hints(tr("details", "деталі")));
    sys().gfx->end_frame();
  }
}

// Two rows of four where there is room; the rest scrolls.
void grid() {
  const ui::Look &look = ui::look();
  constexpr int kCols = 4, kRows = 2, kTile = 32, kGrown = 40, kPitch = 38, kCaption = 20;
  const int x0 = (look.w - (kCols * kPitch - (kPitch - kTile))) / 2, y0 = look.bar_h + 3;
  const int end = ui::bottom() - kCaption;  // of the covers
  int sel = 0, last = -1;
  float scroll = 0, grown = 0, shrunk = 0;  // in rows; 0..1 of the chosen cover and of the one before
  uint32_t still = 0;
  ui::Spot chosen{look.w / 2, look.h / 2, 0};
  char title[48];
  while (!ui::closing()) {
    sys().core->next_frame();
    library.refresh();
    const int n = library.count, was = sel;
    uint32_t nav = ui::navigation();
    if (nav & ARC_BTN_B) return;
    if (!n) { emptyLibrary(); continue; }
    if (sel >= n) sel = n - 1;
    ui::Touch &finger = ui::touch();
    // The view follows the cursor's row, so a drag moves both.
    const int rows = (n - 1) / kCols + 1;
    int first = sel / kCols >= kRows ? sel / kCols - kRows + 1 : 0, row = sel / kCols;
    if (finger.scroll(kPitch, kRows, rows, first, row)) {
      sel = (first + kRows - 1) * kCols + sel % kCols;
      if (sel >= n) sel = n - 1;
    }
    const int under = finger.row(y0, kPitch, kRows, int(scroll + 0.5f), rows), column = (finger.x - x0 + 3) / kPitch;
    if (finger.tap && under >= 0 && finger.x >= x0 - 3 && column < kCols && under * kCols + column < n) {
      sel = under * kCols + column;
      nav |= ARC_BTN_A;
    }
    if (nav & ARC_BTN_RIGHT) sel = (sel + 1) % n;
    if (nav & ARC_BTN_LEFT) sel = (sel + n - 1) % n;
    if (nav & ARC_BTN_DOWN) sel = sel / kCols < rows - 1 ? (sel + kCols < n ? sel + kCols : n - 1) : sel % kCols;
    if (nav & ARC_BTN_UP) {
      sel = sel >= kCols ? sel - kCols : (rows - 1) * kCols + sel % kCols;
      if (sel >= n) sel = n - 1;
    }
    if (nav & ARC_BTN_A) {
      library.need(sel, sel + 1);
      if (page.run(sel, chosen)) return;
      continue;
    }
    if (sel != was) last = was, shrunk = grown, grown = 0, still = 0;
    row = sel / kCols;
    scroll = ui::approach(scroll, float(row >= kRows ? row - kRows + 1 : 0), 0.2f);
    grown = ui::approach(grown, 1, 0.25f), shrunk = ui::approach(shrunk, 0, 0.25f), still++;
    const int from = int(scroll) * kCols;
    library.need(from, from + kCols * (kRows + 1));

    heading(title, sizeof title, sel);
    ui::frame(title);
    sys().gfx->clip(0, look.bar_h, look.w, end - look.bar_h);
    const auto place = [&](int i, float growth) {
      const int side = kTile + int(float(kGrown - kTile) * growth + 0.5f);
      int x = x0 + i % kCols * kPitch - (side - kTile) / 2;
      int y = y0 + int((float(i / kCols) - scroll) * kPitch + 0.5f) - (side - kTile) / 2;
      if (growth > 0) {  // a large one stays whole at the edges
        if (x < 3) x = 3;
        if (x + side > look.w - 4) x = look.w - 4 - side;
        if (float(i / kCols) >= scroll - 0.5f && y < look.bar_h + 3) y = look.bar_h + 3;
        if (i == sel && y + side > end - 2) y = end - 2 - side;
      }
      if (i == sel) ui::coverRing(x, y, side), chosen = {x, y, side};
      cover(nullptr, i, x, y, side);
    };
    for (int i = from; i < from + kCols * (kRows + 1) && i < n; i++)
      if (i != sel && i != last) place(i, 0);
    if (last >= from && last < n && last != sel) place(last, shrunk);
    place(sel, grown);
    sys().gfx->clip(0, 0, 0, 0);
    if (rows > kRows) {
      const int track = end - look.bar_h, thumb = track * kRows / rows > 4 ? track * kRows / rows : 4;
      ui::box(look.w - 2, look.bar_h + int(scroll * float(track - thumb) / float(rows - kRows)), 2, thumb, 0, look.accent);
    }
    ArcGame g;
    if (api().game(uint32_t(sel), &g)) caption(g, end + 1, still);
    ui::footer(ui::hints(tr("details", "деталі")));
    sys().gfx->end_frame();
  }
}

}  // namespace
}  // namespace games

extern "C" int game_main(const ArcSys *sys) {
  if (!arc::ui::begin(sys)) return -1;
  if (arc::ui::api().hdr.size < sizeof(ArcSystemApi)) return -1;
  if (arc::ui::look().compact) games::shelf();
  else games::grid();
  return 0;
}
