// Storage: two tanks, the console's own memory and the SD card, filled in the colours of
// what is there; next to them each kind of files, and where the new ones go.
#include "settings.h"

namespace settings {
namespace {

const char *volume(bool card) { return card ? "SD" : tr("Console", "Консоль"); }

const char *kindName(int kind) {
  return kind == ARC_FILES_GAMES ? tr("Games", "Ігри") : kind == ARC_FILES_APPS ? tr("Apps", ui::look().compact ? "Програми" : "Застосунки")
                                                                                : tr("Saves", "Прогрес");
}
constexpr uint8_t kInks[ARC_FILES_KINDS] = {12, 9, 11};

ArcSystemInfo info;
uint32_t sizes[ARC_FILES_KINDS][2];  // by kind, in the console and on the card
int policy;                          // ARC_GAME_STORAGE_*, of games sent from the website

void measure() {
  api().storage_measure();
  for (uint32_t kind = 0; kind < ARC_FILES_KINDS; kind++) {
    sizes[kind][0] = sizes[kind][1] = 0;
    ArcFile f;
    for (uint32_t i = 0, n = api().storage_list(kind); i < n; i++)
      if (api().storage_file(i, &f)) sizes[kind][f.card != 0] += f.size;
  }
}

// ---------------- one kind of files, then what to do with one of them
uint32_t files;
ArcFile file;
int kind;

int fileCount(void *) { return int(files); }
void fileRow(void *, int i, ui::Row &r) {
  ArcFile f;
  if (!api().storage_file(uint32_t(i), &f)) return;
  char size[24];
  snprintf(r.text, sizeof r.text, "%s%s", f.card ? "SD  " : "", ui::sizeText(f.size, size, sizeof size));
  r.label = f.title, r.value = r.text, r.icon = f.card ? ui::kCard : ui::kStorage, r.more = true;
}

enum { MOVE, DELETE, ACTIONS };
void actionRow(void *, int i, ui::Row &r) {
  if (i == DELETE) {
    r.label = kind == ARC_FILES_SAVES ? tr("Erase progress", "Стерти прогрес") : tr("Delete", "Видалити"), r.icon = ui::kReset;
    return;
  }
  r.label = file.card ? tr("Move to console", "На консоль") : tr("Move to SD", "Перенести на SD");
  r.icon = file.card ? ui::kStorage : ui::kCard;
  r.enabled = info.card_total != 0;
  if (!r.enabled) r.value = tr("No card", "Немає");
}
void fileCard(void *, ui::Card &c) {
  c.title = file.title, c.icon = file.card ? ui::kCard : ui::kStorage;
  c.line1 = file.card ? tr("On the SD card", "На карті SD") : tr("In the console", "У консолі");
  c.value = ui::sizeText(file.size, c.text[0], sizeof c.text[0]);
}

void filesScreen() {
  const char *title = kindName(kind);
  int selected = 0;
  while (!ui::closing()) {
    files = api().storage_list(uint32_t(kind));
    const int pick = ui::list({title, nullptr, fileCount, fileRow, nullptr, nullptr, tr("Empty", "Порожньо")}, selected);
    if (pick == ui::kBack || !api().storage_file(uint32_t(pick), &file)) return;
    int action = info.card_total ? MOVE : DELETE;
    const int choice = ui::list({title, nullptr, [](void *) { return int(ACTIONS); }, actionRow, nullptr, nullptr, "",
                                 nullptr, fileCard}, action);
    if (choice == ui::kBack) continue;
    if (choice == DELETE && !ui::confirm(file.title, kind == ARC_FILES_SAVES ? tr("Erase this progress?", "Стерти цей прогрес?")
                                                                             : tr("Delete it? Progress stays.", "Видалити? Прогрес лишиться.")))
      continue;
    if (choice == MOVE) ui::working(title, tr("Moving...", "Переношу..."), -1);
    const int done = choice == MOVE ? api().storage_move(uint32_t(pick)) : api().storage_delete(uint32_t(pick));
    if (!done && !ui::closing())
      ui::notice(title, tr("Check SD, free space and duplicate files.", "Перевір SD, місце та збіги файлів."));
  }
}

void format() {
  const char *title = tr("Format SD", "Очистити SD");
  if (!ui::confirm(title, tr("Erase all SD files?", "Стерти всі файли на SD?"))) return;
  ui::working(title, tr("Formatting...", "Форматую..."), -1);
  const int done = api().storage_format();
  if (ui::closing()) return;
  ui::notice(title, done ? tr("SD card is ready.", "SD готова до роботи.")
                         : tr("Check the SD card and try again.", "Перевір SD і повтори спробу."));
}

// ---------------- the screen itself
enum { NEW = ARC_FILES_KINDS, FORMAT, SAVES_TO, SITE_TO };  // after ARC_FILES_*
Rows rows;

int count(void *) {
  api().system_info(&info);
  policy = api().game_storage_policy();
  if (policy < 0) policy = 0;
  rows.clear();
  for (int tag = 0; tag < ARC_FILES_KINDS; tag++) rows.add(tag);
  // Without a card there is nothing to choose, unless something still points at it.
  if (info.card_total || policy || info.on_card >> ARC_FILES_SAVES & 1) rows.add(NEW);
  if (info.can_format) rows.add(FORMAT);
  return rows.count;
}

void row(void *, int i, ui::Row &r) {
  const int tag = rows.at(i);
  switch (tag) {
    case SAVES_TO:
      r.label = kindName(ARC_FILES_SAVES), r.adjustable = true;
      r.value = volume(info.on_card >> ARC_FILES_SAVES & 1);
      break;
    case SITE_TO:
      r.label = tr("From the site", "З сайту"), r.adjustable = true;
      if (policy & ARC_GAME_STORAGE_CONFLICT) r.value = tr("Choose", "Вибери"), r.tone = ui::kWarn;
      else r.value = policy == ARC_GAME_STORAGE_ASK ? tr("Ask", "Питати") : volume(policy == ARC_GAME_STORAGE_SD);
      break;
    case NEW:
      r.label = tr("New files", "Нові файли"), r.more = true;
      if (policy & ARC_GAME_STORAGE_CONFLICT) r.value = "!", r.tone = ui::kWarn;
      break;
    case FORMAT: r.label = tr("Format SD", "Очистити SD"), r.more = true; break;
    default:
      r.label = kindName(tag), r.dot = kInks[tag];
      r.value = ui::sizeText(sizes[tag][0] + sizes[tag][1], r.text, sizeof r.text);
  }
}

void adjust(void *, int i, int direction) {
  const int tag = rows.at(i);
  bool done = true;
  if (tag == SAVES_TO) {
    done = api().storage_default(ARC_FILES_SAVES, !(info.on_card >> ARC_FILES_SAVES & 1)) != 0;
  } else if (tag == SITE_TO) {
    // The website chose something else meanwhile: the first press confirms what is set here.
    const int next = policy & ARC_GAME_STORAGE_CONFLICT ? policy & ~ARC_GAME_STORAGE_CONFLICT : (policy + direction + 3) % 3;
    done = api().game_storage_set_policy(uint32_t(next)) != 0;
  }
  if (!done && !ui::closing()) ui::notice(tr("Storage", "Сховище"), tr("SD unavailable", "SD недоступна"));
}

void newFiles() {
  int selected = 0;
  ui::list({tr("New files", "Нові файли"), nullptr,
            [](void *) {
              count(nullptr);
              rows.clear();
              rows.add(SAVES_TO), rows.add(SITE_TO);
              return rows.count;
            },
            row, adjust,
            [](void *) {
              return tr("The Store fills the SD card first.", "Магазин ставить на SD, поки є місце.");
            }}, selected);
}

int sideWidth() { return ui::look().compact ? 37 : 57; }

void tank(int x, int y, int w, int h, bool card) {
  const ui::Look &l = ui::look();
  const auto &gfx = *ui::system().gfx;
  const uint64_t used = card ? info.card_used : info.flash_used, total = card ? info.card_total : info.flash_total;
  const int middle = x + w / 2, label = y + h + 3;
  char text[16];
  gfx.rect(x, y, w, h, total ? l.dim : l.mono ? l.fg : 13);
  if (!total) {
    ui::small(info.storage_pending ? "..." : "-", middle, y + h / 2 - 2, l.dim, ARC_ALIGN_CENTER);
  } else {
    const int room = h - 4;
    int bottom = y + h - 2, all = int(used * uint64_t(room) / total);
    if (used && !all) all = 1;
    for (int k = 0; k < ARC_FILES_KINDS && !l.mono; k++) {  // what is not ours to show stays grey
      int part = int(uint64_t(sizes[k][card]) * uint64_t(room) / total);
      if (sizes[k][card] && !part) part = 1;
      if (part > all) part = all;
      gfx.fill_rect(x + 2, bottom - part, w - 4, part, kInks[k]);
      bottom -= part, all -= part;
    }
    gfx.fill_rect(x + 2, bottom - all, w - 4, all, l.mono ? l.fg : 13);
  }
  ui::small(card ? "SD" : l.compact ? tr("CON", "КОН") : volume(false), middle, label, total ? l.fg : l.dim, ARC_ALIGN_CENTER);
  if (l.compact) return;
  if (total) snprintf(text, sizeof text, "%d%%", int(used * 100 / total));
  else snprintf(text, sizeof text, "%s", info.storage_pending ? "..." : tr("None", "Немає"));
  ui::small(text, middle, label + 8, total ? l.accent : l.dim, ARC_ALIGN_CENTER);
}

void tanks(void *, int) {
  const ui::Look &l = ui::look();
  const int w = sideWidth(), y = l.bar_h + (l.compact ? 1 : 4), h = ui::bottom() - y - (l.compact ? 1 : 4);
  if (!l.mono) ui::box(l.pad, y, w - 4, h, 1, l.panel);
  if (l.compact) {
    tank(4, y, 13, h - 9, false), tank(20, y, 13, h - 9, true);
  } else {
    tank(l.pad + 10, y + 5, 15, h - 24, false), tank(l.pad + 33, y + 5, 15, h - 24, true);
  }
}

}  // namespace

void storageScreen() {
  int selected = 0;
  measure();
  ui::List list{tr("Storage", "Сховище"), nullptr, count, row, adjust};
  list.left = ui::look().pad + sideWidth(), list.side = tanks;
  for (;;) {
    const int choice = ui::list(list, selected);
    if (choice == ui::kBack) return;
    const int tag = rows.at(choice);
    if (tag == NEW) newFiles();
    else if (tag == FORMAT) format();
    else kind = tag, filesScreen();
    measure();
  }
}

}  // namespace settings
