// Included in social. The launcher owns the account session and match ticket.
bool roomRequest(Reply &r, const std::string &action, std::string code = {}, GameEntry game = {}) {
  identity::Request q(identity::Op::Lobby);
  q.action = action;
  q.code = code;
  q.game = game.id;
  q.version = game.version;
  if (action == "ticket") q.operation = game.server ? "wasm" : "relay";
  return idCall(q, r);
}

GameEntry pickGame(const std::string &title, bool world = false) {
  std::vector<std::string> names;
  std::vector<int> indices;
  for (int i = 0; i < H->gameCount(); ++i) {
    auto game = H->game(i);
    if (!game.missing.empty() || !game.multiplayer || game.world != world) continue;
    names.push_back(game.title + " " + versionText(game.version));
    indices.push_back(i);
  }
  if (names.empty()) {
    notice(title, lang() == ARC_LANG_UK ? "Немає онлайн-ігор" : "No online games installed");
    return {};
  }
  int i = choose(title, names);
  return i >= 0 && i < int(names.size()) ? H->game(indices[i]) : GameEntry{};
}

void worlds(const GameEntry &game) {
  const bool ua = lang() == ARC_LANG_UK;
  const char *title = ua ? "Сервери" : "Servers";
  identity::Request q(identity::Op::Lobby);
  q.game = game.id;
  q.version = game.version;
  for (;;) {
    Reply list;
    q.action = "worldList";
    if (!idCall(q, list)) return;
    std::vector<std::string> names;
    for (auto &row : list.items) {
      auto name = row.nick.empty() ? (ua ? "Офіційний" : "Official") : row.text + " @" + row.nick;
      names.push_back(std::to_string(row.online) + "/" + std::to_string(list.capacity) + " " + name);
    }
    const int next = list.next ? int(names.size()) : -1;
    if (list.next) names.push_back(ua ? "Далі" : "Next");
    const int first = q.cursor ? int(names.size()) : -1;
    if (q.cursor) names.push_back(ua ? "На початок" : "First page");
    if (list.canCreate) names.push_back(ua ? "Створити сервер" : "Create server");
    int i = choose(title, names);
    if (i < 0 || i >= int(names.size())) return;
    if (i == next) { q.cursor = list.next; continue; }
    if (i == first) { q.cursor = 0; continue; }
    q.cursor = 0;
    if (i < int(list.items.size())) q.code = std::to_string(list.items[i].id);
    else {
      q.action = "worldCreate";
      if (!keyboard(title, ua ? "Назва" : "Name", q.text, 16)) continue;
      Reply created;
      if (!idCall(q, created)) return;
      q.code = std::to_string(created.next);
      q.text.clear();
    }
    q.action = "worldJoin";
    Reply joined;
    if (idCall(q, joined)) H->launchMatch(game.id, joined.ticket, joined.matchHost);
    return;
  }
}

void lobby(std::string code = {}, const std::string &invitedGame = {}, const std::string &friendNick = {}) {
  const bool ua = lang() == ARC_LANG_UK;
  const char *title = ua ? "Онлайн-лобі" : "Online lobby";
  Reply r;
  if (!roomRequest(r, "current")) return;
  if (!code.empty() && !r.code.empty() && code != r.code)
    return notice(title, ua ? "Спершу вийди з лобі" : "Leave your room first");
  if (r.code.empty()) {
    int mode = 0;
    if (!code.empty()) {
      if (dialog(code, invitedGame + "?", {T(S_NO), T(S_YES)}, 0) != 1) return;
      mode = 1;
    } else if (friendNick.empty()) {
      mode = choose(title, {ua ? "Створити кімнату" : "Private room",
                            ua ? "Ввести код" : "Enter code", ua ? "Знайти гравців" : "Quick match",
                            ua ? "Сервери" : "Servers"});
      if (mode == 3) {
        auto selected = pickGame(title, true);
        if (!selected.id.empty()) worlds(selected);
        return;
      }
      if (mode < 0 || mode > 2) return;
      if (mode == 1 && (!keyboard(title, ua ? "Код" : "Code", code, 8) || code.size() != 8)) return;
    }
    auto game = invitedGame.empty() ? pickGame(title) : H->gameById(invitedGame);
    if (game.world || !game.multiplayer || game.id.empty() || !game.missing.empty()) {
      if (!invitedGame.empty()) notice(title, ua ? "Гра недоступна" : "Game unavailable");
      return;
    }
    if (!roomRequest(r, mode == 0 ? "create" : mode == 1 ? "join" : "quick", code, game)) return;
  }
  if (!friendNick.empty() && !r.code.empty() && !r.started) {
    identity::Request invite(identity::Op::Social);
    invite.action = "invite";
    invite.nick = friendNick;
    invite.text = r.game;
    invite.code = r.code;
    Reply sent;
    if (idCall(invite, sent)) notice(friendNick, ua ? "Надіслано" : "Invite sent");
    return;
  }
  int sel = 0;
  bool offline = false;
  while (!r.code.empty()) {
    auto game = H->gameById(r.game);
    const bool compatible = game.multiplayer && game.id == r.game && game.version == r.version && game.missing.empty();
    if (r.started && compatible) {
      if (roomRequest(r, "ticket", r.code, game)) H->launchMatch(game.id, r.ticket, r.matchHost);
      return;
    }
    bool ready = false, all = r.items.size() >= 2;
    for (auto &p : r.items) {
      if (p.state != "ready") all = false;
      if (p.nick == r.nick) ready = p.state == "ready";
    }
    const bool canStart = r.host && !r.started && compatible && all;
    int pick = list([&] { return offline ? std::string(ua ? "Немає зв’язку" : "Offline") : r.code; }, [&](std::vector<Item> &rows) {
      rows.push_back({r.game, versionText(r.version), false});
      for (auto &p : r.items) rows.push_back({p.nick, p.state == "ready" ? "+" : "-", false});
      if (!compatible) rows.push_back({ua ? "Інша версія гри" : "Check game version", "", false, false, true});
      if (r.started) rows.push_back({ua ? "Усі готові" : "Match ready", "", false, false, true});
      rows.push_back({ready ? (ua ? "Не готовий" : "Unready") : (ua ? "Готовий" : "Ready"), "", compatible && !r.started});
      rows.push_back({ua ? "Почати матч" : "Start match", "", canStart});
      rows.push_back({label("refresh"), ""});
      rows.push_back({r.host || r.started ? (ua ? "Закрити лобі" : "Close room") : (ua ? "Вийти" : "Leave"), ""});
    }, sel, nullptr, nullptr, true, 500, 12000);
    if (pick == -1) return;
    const int choice = pick < 0 ? 2 : pick - int(r.items.size()) - 1 - int(!compatible) - int(r.started);
    if (choice == 3 && dialog(r.code, ua ? "Вийти з лобі?" : "Leave room?", {T(S_NO), T(S_YES)}, 0) != 1) continue;
    if (choice == 2) {
      // Keep the roster on screen while the radio reconnects. A successful
      // current request restores this account's seat, even after a restart.
      identity::Request poll(identity::Op::Lobby);
      poll.action = "current";
      Reply update;
      if (!idCall(poll, update, pick == -2)) {
        if (pick != -2 || (update.status && update.status < 500)) return;
        offline = true;
        continue;
      }
      offline = false;
      if (update.code.empty()) return notice(title, ua ? "Лобі закрито" : "Room closed");
      r = std::move(update);
    } else {
      const char *action = choice == 0 ? (ready ? "unready" : "ready") :
                           choice == 1 ? "start" : "leave";
      if (!roomRequest(r, action, r.code, game)) return;
    }
  }
}
