// The simulator's host with players, achievements and a pretend Arclet Network. The launcher
// and the system apps share one --saves directory, as they share the console's storage.
#pragma once
#include "identity.h"
#include "launcher/sim/sim_host.h"

namespace arclet::launcher::sim {

using identity::SocialItem;

// Launcher simulations use the same persistent --saves directory across runs.
struct PlayerHost : SimHost {
  Profiles players;
  std::string savedByPlayer[Profiles::limit] = {"ardubreakout"};

  static std::string read(const std::string &key) {
    char buf[64];
    int n = g_sys->saves->read(key.c_str(), 0, buf, sizeof buf);
    return n > 0 ? std::string(buf, n) : "";
  }
  static bool write(const std::string &key, const std::string &value) {
    return arc_save_write(g_sys, key.c_str(), value.data(), value.size()) == 0;
  }
  PlayerHost() {
    players.load(read);
    if (!getenv("ARCLET_SIM_LAST")) last = read(Profiles::key("last", players.active));
  }

  // ---- a pretend Arclet Network, with synthetic people only. Passwords are never kept.
  // ARCLET_SIM_NETWORK=online: it answers; =guest: it does, and this console is somebody else's.
  // ARCLET_SIM_ID=nick: the first player is signed in from the start.
  struct Message { std::string from, to, text, game; };
  identity::Reply result;
  std::string accounts[Profiles::limit];  // what the server remembers
  uint32_t asked = 0;
  std::vector<SocialItem> people;
  std::vector<Message> messages;

  static std::string nickOf(int slot) {
    const auto stored = read(Profiles::key("sim_id", slot));
    const char *given = slot ? nullptr : getenv("ARCLET_SIM_ID");
    return stored == "-" ? "" : !stored.empty() ? stored : given ? given : "";
  }
  static bool setNick(int slot, const std::string &nick) {
    return write(Profiles::key("sim_id", slot), nick.empty() ? "-" : nick);
  }
  bool playerLinked(int slot) override { return !nickOf(slot).empty(); }
  bool idLinked() override { return playerLinked(players.active); }
  int unread() override {
    int n = 0;
    if (idLinked()) for (auto &p : friends()) n += p.unread;
    return n;
  }
  std::string consoleName() override {
    auto name = read("console_name");
    return name.empty() ? "Arclet 1" : name;
  }

  std::vector<SocialItem> &friends() {
    if (!people.empty()) return people;
    const auto add = [&](const char *nick, const char *state, const char *status, const char *game, int unread) {
      auto &p = people.emplace_back();
      p.id = people.size(), p.nick = nick, p.state = state, p.status = status, p.game = game, p.unread = unread;
      p.avatar = std::to_string(people.size() % 6);
    };
    add("Olena", "friend", "playing", "Snake", 2);
    add("Taras_92", "friend", "offline", "", 0);
    add("Marko", "incoming", "", "", 0);
    add("Ira", "outgoing", "", "", 0);
    add("Spammer", "blocked", "", "", 0);
    add("Danylo", "friend", "away", "", 0);
    add("Stranger", "none", "", "", 0);
    people[1].avatar = std::string(144, '0');
    for (int i = 20; i < 124; i++) people[1].avatar[size_t(i)] = "089a"[i / 12 % 4];
    const auto me = nickOf(players.active);
    for (int i = 1; i <= 4; i++) messages.push_back({i % 2 ? me : "Olena", i % 2 ? "Olena" : me, "Old message " + std::to_string(i), ""});
    messages.push_back({"Olena", me, "\U0001F44B Привіт! This is a longer message that needs more than one screen to read.", ""});
    messages.push_back({"Olena", me, "AB12CD34", "Snake"});
    return people;
  }

  void social(const identity::Request &q) {
    printf("[launcher] social %s %s %s\n", q.action.c_str(), q.nick.c_str(), q.text.c_str());
    const auto me = nickOf(players.active);
    auto &all = friends();
    SocialItem *who = nullptr;
    for (auto &p : all) if (p.nick == q.nick) who = &p;
    const auto page = [&](std::vector<SocialItem> items) {  // five at a time, as the server does
      for (auto &item : items) {
        if (item.id <= q.cursor) continue;
        if (result.items.size() == 5) { result.next = result.items.back().id; break; }
        result.items.push_back(item);
      }
    };
    const auto refuse = [&] { result.status = 409; };
    if (!q.nick.empty() && q.nick != me && !who) return refuse();
    if (q.action == "contacts") {
      std::vector<SocialItem> known;
      for (auto &p : all) if (p.state != "none" && (!who || (p.state == "friend" && &p != who))) known.push_back(p);
      page(known);
    } else if (q.action == "profile") {
      if (who) result.items.push_back(*who);
      else {
        auto &p = result.items.emplace_back();
        p.nick = me, p.state = "self", p.avatar = "2", p.status = "online";
      }
    } else if (q.action == "activity") {
      std::vector<SocialItem> games(7);
      for (size_t i = 0; i < games.size(); i++)
        games[i].id = i + 1, games[i].game = "Game " + std::to_string(i + 1), games[i].at = "2026-12-1" + std::to_string(i) + "T10:00:00Z";
      page(games);
    } else if (q.action == "history") {
      for (size_t i = messages.size(); i-- > 0;) {
        const auto &m = messages[i];
        if (!(m.from == q.nick || m.to == q.nick) || (q.cursor && i + 1 >= q.cursor)) continue;
        if (result.items.size() == 5) { result.next = result.items.back().id; break; }
        auto &item = result.items.emplace_back();
        item.id = i + 1, item.nick = m.from, item.text = m.text, item.game = m.game;
      }
      result.unread = who->unread;
    } else if (q.action == "read") who->unread = 0;
    else if (q.action == "send") messages.push_back({me, q.nick, q.text, ""});
    else if (q.action == "request") who->state = "outgoing";
    else if (q.action == "accept") who->state = "friend", who->status = "online";
    else if (q.action == "block") who->state = "blocked";
    else if (q.action == "reject" || q.action == "cancel" || q.action == "remove" || q.action == "unblock") who->state = "none";
    else if (q.action != "status" && q.action != "avatar" && q.action != "report") refuse();
  }

  bool idSubmit(const identity::Request &q) override {
    using identity::Op;
    const char *mode = getenv("ARCLET_SIM_NETWORK");
    if (!mode || (strcmp(mode, "online") && strcmp(mode, "guest"))) return false;
    result = {};
    asked = frame;
    result.status = 200;
    result.owner = players.active == 0 && strcmp(mode, "guest");
    const auto sign = [&](const std::string &nick) {  // the profile takes the account's name
      // Like the server: a player keeps the account after signing out.
      for (int i = 0; i < Profiles::limit; ++i)
        if (accounts[i] == nick && i != players.active) result.code = "slot:" + std::to_string(i);
      if (result.code.empty() && !accounts[players.active].empty() && accounts[players.active] != nick) result.code = "account";
      if (!result.code.empty()) {
        result.status = 409, result.recovery.clear();
        printf("[launcher] Arclet ID refused: %s\n", result.code.c_str());
        return;
      }
      accounts[players.active] = nick;
      result.nick = nick;
      setNick(players.active, nick);
      if (saveName(players.active, nick)) players.names[players.active] = nick;
      printf("[launcher] Arclet ID %s linked to player %d\n", nick.c_str(), players.active + 1);
    };
    switch (q.op) {
      case Op::Links:
        result.nick = nickOf(players.active);
        if (result.owner) for (int i = 1; i < Profiles::limit; ++i)
          if (auto name = nickOf(i); !name.empty()) result.items.emplace_back().nick = name;
        break;
      case Op::Detach:
        printf("[launcher] detach, new owner '%s'\n", q.nick.c_str());
        break;
      case Op::ConsoleName:
        if (q.action == "rename") {
          if (!result.owner) result.status = 401;
          else if (q.text.empty() || q.text.size() > 48) result.status = 409;
          else if (!write("console_name", q.text)) result.status = 507;
          else printf("[launcher] console renamed to '%s'\n", q.text.c_str());
        }
        result.value = consoleName();
        break;
      case Op::Start: result.code = "0123-ABCD", result.ticket = "test"; break;
      case Op::Poll: result.nick = "Studio"; break;
      case Op::Me: result.nick = nickOf(players.active); break;
      case Op::AwardArt:
        printf("[launcher] award-art %s %s %s\n",q.game.c_str(),q.code.c_str(),q.operation.c_str());
        result.operation = q.code == "apples" ? "hidden" : "visible";
        if (result.operation == "visible")
          result.code.assign(q.operation == "mono" ? 64 : 1024, 'f');
        break;
      case Op::Social: social(q); break;
      case Op::Pending:
        result.job = 7, result.operation = "install", result.game = "snake", result.requester = "Olena";
        break;
      case Op::Accept:
      case Op::Reject:
        printf("[launcher] store request %d %s\n", int(q.job), q.op == Op::Accept ? "accepted" : "rejected");
        break;
      case Op::Logout:
        accounts[players.active] = nickOf(players.active);
        setNick(players.active, "");
        printf("[launcher] signed out\n");
        break;
      case Op::Finish: sign(q.nick); break;
      case Op::Login:
      case Op::Register:
      case Op::Recover:
        if (q.password == "wrongwrong") { result.status = 401; break; }
        if (q.op != Op::Login) result.recovery = "0123456789abcdef0123456789ABCDEF";
        sign(q.nick);
        break;
      default: return false;
    }
    return true;
  }
  bool idTake(identity::Reply &reply) override {
    if (frame - asked < 10) return false;
    reply = result;
    return true;
  }
  // ARCLET_SIM_ICONS: every game has a picture.
  // ARCLET_SIM_ICONS=<folder>: the 256 bytes in <folder>/<id> instead.
  std::vector<uint8_t> gameIcon(const std::string &id) override {
    const char *icons = getenv("ARCLET_SIM_ICONS");
    if (!icons) return {};
    std::vector<uint8_t> own(256);
    if (FILE *f = fopen((std::string(icons) + "/" + id).c_str(), "rb")) {
      const bool whole = fread(own.data(), 1, own.size(), f) == own.size();
      fclose(f);
      if (whole) return own;
    }
    std::vector<uint8_t> icon(256);
    for (int i = 0; i < 256; i++) icon[size_t(i)] = i % 16 < 8 ? 0xFC : i / 16 < 8 ? 0x03 : 0;
    return icon;
  }
  std::vector<Achievement> achievements() override {
    if (!getenv("ARCLET_SIM_AWARDS")) return {};
    Achievement a, b;
    a.game = "snake", a.code = "apples", a.title = "Ten apples", a.goal = 10, a.progress = 4;
    b.game = "ardubreakout", b.code = "all_bricks", b.title = "All bricks", b.goal = 1, b.progress = 1;
    return {a, b};
  }

  Profiles *profiles() override { return &players; }
  bool saveName(int slot, const std::string &name) override {
    return write(Profiles::key("player", slot), name);
  }
  void selectPlayer(int slot) override {
    savedByPlayer[players.active] = saved;
    saved = savedByPlayer[slot];
    players.active = slot;
    last = read(Profiles::key("last", slot));
    printf("[launcher] player %d %s\n", slot + 1, players.names[slot].c_str());
  }
  bool erasePlayer() override {
    int slot = players.active;
    if (!setNick(slot, "") || !write(Profiles::key("last", slot), "") || !saveName(slot, "\x02")) return false;
    saved.clear();
    savedByPlayer[slot].clear();
    printf("[launcher] player %d erased\n", slot + 1);
    players.load(read);
    saved = savedByPlayer[players.active];
    last = read(Profiles::key("last", players.active));
    return true;
  }
  void factoryReset() override {
    SimHost::factoryReset();
    write("console_name", "");
    for (int i = 0; i < Profiles::limit; ++i) {
      write(Profiles::key("player", i), "");
      write(Profiles::key("last", i), "");
      write(Profiles::key("sim_id", i), "");
      savedByPlayer[i].clear();
    }
    players = Profiles{};
    saved.clear();
  }
};

}  // namespace arclet::launcher::sim
