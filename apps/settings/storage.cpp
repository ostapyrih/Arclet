#include "settings.h"

namespace settings {
namespace {

const char *volume(bool card) { return card ? "SD" : "Flash"; }

const char *kindName(int kind) {
  return kind == ARC_FILES_GAMES ? tr("Games", "Ігри") : kind == ARC_FILES_APPS ? tr("Apps", "Застосунки")
                                                                                : tr("Saves", "Збереження");
}
const char *moving() { return tr("Moving...", "Перенесення..."); }

ArcSystemInfo info;

// ---------------- one kind of files, then what to do with one of them
uint32_t files;
ArcFile file;

int fileCount(void *) { return int(files); }
void fileRow(void *, int i, ui::Row &r) {
  ArcFile f;
  if (api().storage_file(uint32_t(i), &f)) r.label = f.title, r.value = volume(f.card), r.more = true;
}

enum { MOVE, DELETE, ACTIONS };
void actionRow(void *, int i, ui::Row &r) {
  if (i == MOVE) r.label = tr("Move to", "Перенести"), r.value = volume(!file.card), r.more = true;
  else r.label = tr("Delete", "Видалити");
}
void fileCard(void *, ui::Card &c) {
  c.title = file.title, c.icon = file.card ? ui::kCard : ui::kStorage;
  c.line1 = volume(file.card);
  c.value = ui::sizeText(file.size, c.text[0], sizeof c.text[0]);
}

void filesScreen(uint32_t kind) {
  const char *title = kindName(int(kind));
  int selected = 0;
  while (!ui::closing()) {
    files = api().storage_list(kind);
    const int pick = ui::list({title, nullptr, fileCount, fileRow, nullptr, nullptr, tr("Empty", "Порожньо")}, selected);
    if (pick == ui::kBack || !api().storage_file(uint32_t(pick), &file)) return;
    int action = MOVE;
    const int choice = ui::list({title, nullptr, [](void *) { return int(ACTIONS); }, actionRow, nullptr, nullptr, "",
                                 nullptr, fileCard}, action);
    if (choice == ui::kBack) continue;
    if (choice == DELETE && !ui::confirm(file.title, tr("Delete file?", "Видалити файл?"))) continue;
    if (choice == MOVE) ui::working(title, moving(), -1);
    const int done = choice == MOVE ? api().storage_move(uint32_t(pick)) : api().storage_delete(uint32_t(pick));
    if (!done && !ui::closing())
      ui::notice(title, tr("Check SD, free space and duplicate files.", "Перевір SD, місце та збіги файлів."));
  }
}

// ---------------- where new files go
int games_policy = -1;
const char *policyLabel(int policy) {
  switch (policy) {
    case ARC_GAME_STORAGE_FLASH: return "Flash";
    case ARC_GAME_STORAGE_SD: return "SD";
    case ARC_GAME_STORAGE_ASK: return tr("Ask", "Питати");
  }
  return "-";
}

void gamePolicyRow(void *, int i, ui::Row &r) {
  r.label = policyLabel(i);
}
void gamePolicyScreen(int policy) {
  const char *title = tr("New games", "Нові ігри");
  int selected = policy & ~ARC_GAME_STORAGE_CONFLICT;
  const int pick = ui::list({title, &policy, [](void *) { return 3; }, gamePolicyRow, nullptr,
                            [](void *ctx) {
                              return *static_cast<int *>(ctx) & ARC_GAME_STORAGE_CONFLICT
                                  ? tr("Choose a default to sync.", "Вибери місце для синхронізації.") : "";
                            }}, selected);
  if (pick == ui::kBack) return;
  if (!api().game_storage_set_policy(uint32_t(pick)) && !ui::closing())
    ui::notice(title, tr("Could not save your choice.", "Не вдалося зберегти вибір."));
}
int defaultsCount(void *) {
  api().system_info(&info);
  games_policy = arc_has_game_storage(&api()) && api().game_storage_policy && api().game_storage_set_policy
      ? api().game_storage_policy() : -1;
  return ARC_FILES_KINDS;
}
void defaultsRow(void *, int i, ui::Row &r) {
  r.label = kindName(i), r.more = true;
  if (i == ARC_FILES_GAMES && games_policy >= 0) {
    r.value = games_policy & ARC_GAME_STORAGE_CONFLICT
        ? tr("Choose again", "Вибери ще раз") : policyLabel(games_policy);
  } else {
    r.value = volume(info.on_card >> i & 1);
  }
}

void defaultsScreen() {
  const char *title = tr("Defaults", "Куди зберігати");
  int selected = 0;
  for (;;) {
    const int i = ui::list({title, nullptr, defaultsCount, defaultsRow}, selected);
    if (i == ui::kBack) return;
    if (i == ARC_FILES_GAMES && games_policy >= 0) {
      gamePolicyScreen(games_policy);
      continue;
    }
    if (!api().storage_default(uint32_t(i), !(info.on_card >> i & 1)) && !ui::closing())
      ui::notice(title, tr("SD unavailable", "SD недоступна"));
  }
}

void format() {
  const char *title = tr("Format SD", "Форматувати SD");
  if (!ui::confirm(title, tr("Erase all SD files?", "Стерти всі файли на SD?"))) return;
  ui::working(title, tr("Formatting...", "Форматуємо..."), -1);
  const int done = api().storage_format();
  if (ui::closing()) return;
  ui::notice(title, done ? tr("SD card is ready.", "SD готова до роботи.")
                         : tr("Check the SD card and try again.", "Перевір SD і повтори спробу."));
}

// ---------------- a volume: how full it is, and what can be done there
void gauge(ui::Card &c, const char *name, uint64_t used, uint64_t total) {
  c.title = name;
  if (!total) {
    c.line1 = info.storage_pending ? "..." : tr("Not connected", "Не підключено");
    return;
  }
  c.level = int8_t(used * 100 / total);
  usedText(used, total, c.text[0], sizeof c.text[0]);
  if (ui::look().compact) {
    c.value = c.text[0];
    return;
  }
  c.line1 = c.text[0], c.tone1 = ui::kAccent;
  snprintf(c.text[1], sizeof c.text[1], "%d%% %s", 100 - c.level, tr("free", "вільно"));
  c.line2 = c.text[1];
}

enum { GAMES, APPS, SAVES, CARD, DEFAULTS, FORMAT };
Rows rows;

void row(void *, int i, ui::Row &r) {
  const int tag = rows.at(i);
  r.more = true;
  switch (tag) {
    case GAMES:
    case APPS:
    case SAVES:
      r.label = kindName(tag - GAMES), r.icon = tag == GAMES ? ui::kGames : tag == APPS ? ui::kSettings : ui::kPlayer;
      break;
    case CARD: r.label = tr("SD card", "Карта SD"), r.icon = ui::kCard; break;
    case DEFAULTS: r.label = tr("New files", "Нові файли"), r.icon = ui::kStorage; break;
    case FORMAT: r.label = tr("Format SD", "Форматувати SD"), r.icon = ui::kReset; break;
  }
}

void cardScreen() {
  int selected = 0;
  for (;;) {
    const int choice = ui::list({tr("SD card", "Карта SD"), nullptr,
                                 [](void *) {
                                   api().system_info(&info);
                                   rows.clear();
                                   rows.add(DEFAULTS);
                                   if (info.can_format) rows.add(FORMAT);
                                   return rows.count;
                                 },
                                 row, nullptr, nullptr, "", nullptr,
                                 [](void *, ui::Card &c) {
                                   c.icon = ui::kCard;
                                   gauge(c, "SD", info.card_used, info.card_total);
                                 }}, selected);
    if (choice == ui::kBack) return;
    if (rows.at(choice) == DEFAULTS) defaultsScreen();
    else format();
    api().storage_measure();
  }
}

}  // namespace

const char *usedText(uint64_t used, uint64_t total, char *out, size_t n) {
  const bool mega = total >= 10 << 20;
  const int shift = mega ? 20 : 10;
  const uint32_t round = mega ? 1 << 19 : 1023;
  snprintf(out, n, "%u/%u %s", unsigned((used + round) >> shift), unsigned((total + round) >> shift), mega ? "MB" : "KB");
  return out;
}

void storageScreen() {
  int selected = GAMES;
  for (;;) {
    api().storage_measure();
    const int choice = ui::list({tr("Storage", "Сховище"), nullptr,
                                 [](void *) {
                                   api().system_info(&info);
                                   rows.clear();
                                   for (int tag = GAMES; tag <= CARD; tag++) rows.add(tag);
                                   return rows.count;
                                 },
                                 row, nullptr, nullptr, "", nullptr,
                                 [](void *, ui::Card &c) {
                                   gauge(c, ui::look().compact ? "Flash" : tr("Internal storage", "Внутрішня пам’ять"),
                                         info.flash_used, info.flash_total);
                                 }}, selected);
    if (choice == ui::kBack) return;
    if (choice == CARD) cardScreen();
    else filesScreen(uint32_t(choice));
  }
}

}  // namespace settings
