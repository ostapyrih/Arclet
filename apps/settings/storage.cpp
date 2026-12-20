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

int fileCount(void *) { return files ? int(files) + 1 : 2; }
void fileRow(void *, int i, ui::Row &r) {
  ArcFile f;
  if (!files && i == 0) r.label = tr("Empty", "Порожньо"), r.info = true;
  else if (api().storage_file(uint32_t(i), &f)) r.label = f.title, r.value = volume(f.card);
  else r.label = kBackLabel();
}

enum { DETAILS, MOVE, DELETE, ACTIONS_BACK, ACTIONS };
void actionRow(void *, int i, ui::Row &r) {
  switch (i) {
    case DETAILS:
      r.label = volume(file.card), r.value = ui::sizeText(file.size, r.text, sizeof r.text), r.info = true;
      break;
    case MOVE: r.label = tr("Move to", "Перенести"), r.value = volume(!file.card); break;
    case DELETE: r.label = tr("Delete", "Видалити"); break;
    case ACTIONS_BACK: r.label = kBackLabel(); break;
  }
}

void filesScreen(uint32_t kind) {
  const char *title = kindName(int(kind));
  int selected = 0;
  while (!ui::closing()) {
    files = api().storage_list(kind);
    const int pick = ui::list({title, nullptr, fileCount, fileRow}, selected);
    if (pick == ui::kBack || !api().storage_file(uint32_t(pick), &file)) return;
    int action = MOVE;
    const int choice = ui::list({file.title, nullptr, [](void *) { return int(ACTIONS); }, actionRow}, action);
    if (choice != MOVE && choice != DELETE) continue;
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
  r.label = i < 3 ? policyLabel(i) : kBackLabel();
}
void gamePolicyScreen(int policy) {
  const char *title = tr("New games", "Нові ігри");
  int selected = policy & ~ARC_GAME_STORAGE_CONFLICT;
  const int pick = ui::list({title, &policy, [](void *) { return 4; }, gamePolicyRow, nullptr,
                            [](void *ctx) {
                              return *static_cast<int *>(ctx) & ARC_GAME_STORAGE_CONFLICT
                                  ? tr("Choose a default to sync.", "Вибери місце для синхронізації.") : "";
                            }}, selected);
  if (pick < 0 || pick > ARC_GAME_STORAGE_ASK) return;
  if (!api().game_storage_set_policy(uint32_t(pick)) && !ui::closing())
    ui::notice(title, tr("Could not save your choice.", "Не вдалося зберегти вибір."));
}
int defaultsCount(void *) {
  api().system_info(&info);
  games_policy = arc_has_game_storage(&api()) && api().game_storage_policy && api().game_storage_set_policy
      ? api().game_storage_policy() : -1;
  return ARC_FILES_KINDS + 1;
}
void defaultsRow(void *, int i, ui::Row &r) {
  if (i == ARC_FILES_KINDS) r.label = kBackLabel();
  else if (i == ARC_FILES_GAMES && games_policy >= 0) {
    r.label = kindName(i);
    r.value = games_policy & ARC_GAME_STORAGE_CONFLICT
        ? tr("Choose again", "Вибери ще раз") : policyLabel(games_policy);
  } else r.label = kindName(i), r.value = volume(info.on_card >> i & 1);
}

void defaultsScreen() {
  const char *title = tr("Defaults", "Куди зберігати");
  int selected = 0;
  for (;;) {
    const int i = ui::list({title, nullptr, defaultsCount, defaultsRow}, selected);
    if (i == ui::kBack || i == ARC_FILES_KINDS) return;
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

// ---------------- the first screen
enum { FLASH, CARD, GAMES, APPS, SAVES, DEFAULTS, FORMAT, BACK };
Rows rows;

int count(void *) {
  api().system_info(&info);
  rows.clear();
  for (int tag = FLASH; tag <= BACK; tag++)
    if (tag != FORMAT || info.can_format) rows.add(tag);
  return rows.count;
}
void row(void *, int i, ui::Row &r) {
  const int tag = rows.at(i);
  const uint64_t total = tag == FLASH ? info.flash_total : info.card_total;
  switch (tag) {
    case FLASH:
    case CARD:
      r.label = volume(tag == CARD), r.info = true;
      r.value = total ? usedText(tag == FLASH ? info.flash_used : info.card_used, total, r.text, sizeof r.text)
                      : info.storage_pending ? "..." : "-";
      break;
    case GAMES:
    case APPS:
    case SAVES: r.label = kindName(tag - GAMES), r.value = ">"; break;
    case DEFAULTS: r.label = tr("Defaults", "Куди зберігати"), r.value = ">"; break;
    case FORMAT: r.label = tr("Format SD", "Форматувати SD"); break;
    case BACK: r.label = kBackLabel(); break;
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
    const int choice = ui::list({tr("Storage", "Сховище"), nullptr, count, row}, selected);
    if (choice == ui::kBack) return;
    const int tag = rows.at(choice);
    if (tag == BACK) return;
    if (tag >= GAMES && tag <= SAVES) filesScreen(uint32_t(tag - GAMES));
    if (tag == DEFAULTS) defaultsScreen();
    if (tag == FORMAT) format();
  }
}

}  // namespace settings
