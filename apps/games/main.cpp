// Games (spec 6.5): the library. A grid of tiles, a game's page, deleting a game or its saves.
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
void text(const char *s, int x, int y, uint32_t c, uint32_t align = ARC_ALIGN_LEFT) { sys().text->draw(s, x, y, c, align); }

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

void gameTile(uint32_t index, const ArcGame &g, int x, int y, int size, bool selected) {
  ui::tile(g.id, g.title, g.icon, !*g.missing, x, y, size, selected);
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

// Big tile, title, details, actions. True = start the game.
bool gamePage(int index) {
  enum { PLAY, SAVES, DELETE, BACK };
  const auto &look = ui::look();
  ArcGame g;
  char id[64], title[kTitle], fitted[kTitle], line[kTitle];
  library.load(index);
  if (!api().game(uint32_t(index), &g)) return false;
  snprintf(id, sizeof id, "%s", g.id);
  int sel = 0;
  for (;;) {
    sys().core->next_frame();
    if (ui::closing()) return false;
    library.refresh();
    // Something may have arrived or gone in the meantime: follow the game, not its place.
    if (!api().game(uint32_t(index), &g) || strcmp(g.id, id)) {
      int found = -1;
      for (int i = library.first; i < library.first + library.loaded; i++)
        if (api().game(uint32_t(i), &g) && !strcmp(g.id, id)) { found = i; break; }
      if (found < 0) return false;
      index = found;
    }
    int actions[4], n = 0;
    for (int a = PLAY; a <= BACK; a++)
      if (a != SAVES || g.save_bytes) actions[n++] = a;
    if (sel >= n) sel = n - 1;

    const bool compact = look.compact;
    const int ts = compact ? 30 : 52, tx = compact ? 2 : 8, ty = look.bar_h + (compact ? 1 : 6);
    const int ay = compact ? ty + 11 : ty + ts + (*g.missing ? 16 : 8);
    ui::Touch &finger = ui::touch();
    int rh = look.font->h + (compact ? 1 : 3);
    if (finger.present) rh = (look.h - ay) / n < rh + 4 ? (look.h - ay) / n : rh + 4;  // all of them, for a finger
    const int rows = (look.h - ay) / rh, top = sel >= rows ? sel - rows + 1 : 0;

    uint32_t nav = ui::navigation();
    const int row = finger.row(ay, rh, rows, top, n);
    if (row >= 0) {
      sel = row;
      if (finger.tap) nav |= ARC_BTN_A;
    }
    if (nav & ARC_BTN_UP) sel = (sel + n - 1) % n;
    if (nav & ARC_BTN_DOWN) sel = (sel + 1) % n;
    if (nav & ARC_BTN_B) return false;
    if (nav & ARC_BTN_A) {
      snprintf(title, sizeof title, "%s", g.title);
      switch (actions[sel]) {
        case PLAY:
          if (!*g.missing) {
            api().launch_after(id);
            return true;
          }
          break;
        case SAVES:
          if (ui::confirm(title, tr("Delete its saves?", "Стерти збереження?"))) api().game_erase_saves(id);
          continue;
        case DELETE:
          if (!ui::confirm(title, tr("Delete this game?", "Видалити цю гру?"))) continue;
          if (!api().game_delete(id) && !ui::closing())
            ui::notice(title, tr("Could not delete it.", "Не вдалося видалити."));
          return false;
        case BACK: return false;
      }
    }

    ui::frame(gamesTitle());
    gameTile(uint32_t(index), g, tx, ty, ts, !look.mono);
    const int rx = tx + ts + (compact ? 5 : 8), rw = look.w - rx - 3;
    text(ui::fit(g.title, rw, fitted, sizeof fitted), rx, ty, 7);
    sys().text->use(sys().text->font(look.small));
    if (!compact) {
      int used = 0;
      if (g.version)
        used = snprintf(line, sizeof line, "%u.%u.%u ", unsigned(g.version >> 16), unsigned(g.version >> 8 & 0xFF),
                        unsigned(g.version & 0xFF));
      line[used] = 0;
      if (*g.author) snprintf(line + used, sizeof line - size_t(used), "%s %s", tr("by", "від"), g.author);
      text(ui::fit(line, rw, fitted, sizeof fitted), rx, ty + look.font->h + 2, 6);
      char a[24], b[24];
      ui::sizeText(g.size, a, sizeof a);
      ui::sizeText(g.save_bytes, b, sizeof b);
      snprintf(line, sizeof line, g.save_bytes ? "%s, %s %s" : "%s", a, tr("saves", "збереження"), b);
      text(ui::fit(line, rw, fitted, sizeof fitted), rx, ty + look.font->h + 2 + look.small->h + 2, 6);
    }
    if (*g.missing) {
      const int mx = tx, my = compact ? look.h - look.small->h : ty + ts + 6;
      snprintf(line, sizeof line, "%s: %s", tr("Needs", "Потрібно"), g.missing);
      text(ui::fit(line, look.w - mx - 3, fitted, sizeof fitted), mx, my, look.mono ? 7 : 8);
    }
    sys().text->use(sys().text->font(look.font));
    const int ax = compact ? rx : tx, aw = compact ? rw : look.w - 2 * tx, inset = (rh - look.font->h - 1) / 2;
    const int from = sel >= rows ? sel - rows + 1 : 0;
    for (int i = from; i < n && i - from < rows; i++) {
      const char *const labels[] = {tr("Play", "Грати"), tr("Erase saves", "Стерти прогрес"),
                                    tr("Delete game", "Видалити гру"), tr("Back", "Назад")};
      const int y = ay + (i - from) * rh;
      const bool on = i == sel, enabled = actions[i] != PLAY || !*g.missing;
      if (on) ui::box(ax - 2, y - 1, aw + 2, rh, look.mono ? 2 : 4, look.sel_bg);
      text(ui::fit(labels[actions[i]], aw - 4, fitted, sizeof fitted), ax + 2, y + inset,
           on && look.mono ? 0 : enabled ? 7 : 13);
    }
    sys().gfx->end_frame();
  }
}

float approach(float now, float target, float k) {
  const float next = now + (target - now) * k;
  return next - target < 0.5f && target - next < 0.5f ? target : next;
}

void grid() {
  const auto &look = ui::look();
  const bool compact = look.compact;
  const int cols = compact ? 4 : 3, visible = compact ? 1 : 2;
  const int ts = compact ? 26 : 40, gap = compact ? 5 : 8, pitch = ts + gap;
  const int x0 = (look.w - (cols * ts + (cols - 1) * gap)) / 2, y0 = look.bar_h + (compact ? 1 : 2);
  const int bottom = y0 + visible * pitch - gap + 3;
  int sel = 0;
  float cx = -1, cy = -1, scroll = 0;  // pixels
  char fitted[kTitle], line[kTitle];
  for (;;) {
    sys().core->next_frame();
    if (ui::closing()) return;
    library.refresh();
    const int n = library.count;
    if (sel >= n) sel = n - 1;
    if (sel < 0) sel = 0;
    uint32_t nav = ui::navigation();
    if (nav & ARC_BTN_B) return;
    if (n) {
      ui::Touch &finger = ui::touch();
      // The view follows the cursor's row, so a drag moves both.
      int first = sel / cols >= visible ? sel / cols - visible + 1 : 0, row = sel / cols;
      if (finger.scroll(pitch, visible, (n - 1) / cols + 1, first, row)) {
        sel = (first + visible - 1) * cols + sel % cols;
        if (sel >= n) sel = n - 1;
      }
      const int column = (finger.x - x0 + gap / 2) / pitch;
      const int under = finger.row(y0, pitch, visible, int(scroll + 0.5f) / pitch, (n - 1) / cols + 1);
      if (finger.tap && under >= 0 && finger.x >= x0 - gap / 2 && column < cols && under * cols + column < n) {
        sel = under * cols + column;
        nav |= ARC_BTN_A;
      }
      if ((nav & ARC_BTN_RIGHT) && sel < n - 1) sel++;
      if ((nav & ARC_BTN_LEFT) && sel > 0) sel--;
      if ((nav & ARC_BTN_DOWN) && sel / cols < (n - 1) / cols) sel = sel + cols < n ? sel + cols : n - 1;
      if ((nav & ARC_BTN_UP) && sel >= cols) sel -= cols;
      if (nav & ARC_BTN_A) {
        if (gamePage(sel)) return;
        continue;
      }
    }
    const int row = sel / cols;
    scroll = approach(scroll, float((row >= visible ? row - visible + 1 : 0) * pitch), 0.2f);
    const int shift = int(scroll + 0.5f);
    const float tx = float(x0 + sel % cols * pitch), ty = float(y0 + row * pitch - shift);
    cx = cx < 0 ? tx : approach(cx, tx, 0.23f);
    cy = cy < 0 ? ty : approach(cy, ty, 0.23f);
    const int from = shift / pitch * cols, to = from + cols * (visible + 1);
    library.need(from, to);

    if (n) snprintf(line, sizeof line, "%s  %d/%d", gamesTitle(), sel + 1, n);
    ui::frame(n ? line : gamesTitle());
    if (!n) {
      text(tr("No games", "Немає ігор"), look.w / 2, look.h / 2 - look.font->h / 2, 7, ARC_ALIGN_CENTER);
      sys().gfx->end_frame();
      continue;
    }
    sys().gfx->clip(0, look.bar_h, look.w, bottom - look.bar_h);
    const int ring = look.mono ? 2 : 3;  // the cursor glides from tile to tile
    ui::box(int(cx) - ring, int(cy) - ring - (look.mono ? 0 : 2), ts + 2 * ring, ts + 2 * ring, ts / 6 + ring, 7);
    ArcGame g;
    for (int i = from; i < to && i < n; i++) {
      const int x = x0 + i % cols * pitch, y = y0 + i / cols * pitch - shift;
      if (y > bottom || !api().game(uint32_t(i), &g)) continue;
      const bool on = i == sel;
      if (look.mono && on) ui::box(x - 1, y - 1, ts + 2, ts + 2, ts / 6, 0);  // gap inside the ring
      gameTile(uint32_t(i), g, x, y - (on && !look.mono ? 2 : 0), ts, on);
    }
    sys().gfx->clip(0, 0, 0, 0);
    if (api().game(uint32_t(sel), &g)) {  // not while a long jump still scrolls
      const int ny = compact ? look.h - look.font->h - 1 : bottom + 1;
      text(ui::fit(g.title, look.w - 8, fitted, sizeof fitted), look.w / 2, ny, 7, ARC_ALIGN_CENTER);
      if (!compact) {
        sys().text->use(sys().text->font(look.small));
        snprintf(line, sizeof line, *g.missing ? "%s: %s" : "%s%s", *g.missing ? tr("Needs", "Потрібно") : "",
                 *g.missing ? g.missing : g.author);
        text(ui::fit(line, look.w - 8, fitted, sizeof fitted), look.w / 2, ny + look.font->h + 1, *g.missing ? 8 : 6,
             ARC_ALIGN_CENTER);
        sys().text->use(sys().text->font(look.font));
      }
    }
    sys().gfx->end_frame();
  }
}

}  // namespace
}  // namespace games

extern "C" int game_main(const ArcSys *sys) {
  if (!arc::ui::begin(sys)) return -1;
  if (arc::ui::api().hdr.size < sizeof(ArcSystemApi)) return -1;
  games::grid();
  return 0;
}
