// Launcher-only social screens. Page contents die when the profile menu closes.
namespace social {
using identity::Reply;
using identity::SocialItem;

bool call(Reply &r, const std::string &action, const std::string &nick = {},
          const std::string &text = {}, uint64_t cursor = 0) {
  identity::Request q(identity::Op::Social);
  q.action = action;
  q.nick = nick;
  q.text = text;
  q.cursor = cursor;
  return idCall(q, r);
}

int choose(const std::string &title, const std::vector<std::string> &choices) {
  int sel = 0;
  return list([&] { return title; }, [&](std::vector<Item> &rows) {
    for (const auto &s : choices) rows.push_back({s, ""});
    rows.push_back({T(S_BACK), ""});
  }, sel, nullptr, nullptr, true, 500);
}

std::string label(const std::string &key) {
  static const struct { const char *key, *en, *uk; } words[] = {
    {"online","Online","Онлайн"}, {"playing","Playing","У грі"}, {"away","Away","Відійшов"},
    {"offline","Offline","Офлайн"}, {"invisible","Invisible","Невидимий"}, {"dnd","Do not disturb","Не турбувати"},
    {"incoming","Request","Запит"}, {"outgoing","Sent","Надіслано"}, {"blocked","Blocked","Заблоковано"},
    {"request","Add friend","Додати в друзі"}, {"accept","Accept","Прийняти"}, {"reject","Reject","Відхилити"},
    {"cancel","Cancel request","Скасувати запит"}, {"remove","Unfriend","Видалити з друзів"},
    {"block","Block","Заблокувати"}, {"unblock","Unblock","Розблокувати"}, {"report","Report","Скарга"},
    {"invite","Invite to game","Запросити до гри"}, {"history","Chat","Чат"}, {"contacts","Friends","Друзі"},
    {"activity","Recent games","Історія ігор"}, {"profile","Profile","Профіль"}, {"status","Status","Статус"},
    {"avatar","Avatar","Аватар"}, {"next","More","Далі"}, {"refresh","Refresh","Оновити"}
  };
  for (auto &w : words) if (key == w.key) return lang() == ARC_LANG_UK ? w.uk : w.en;
  return key;
}

void portrait(const SocialItem &p) {
  int seed = p.avatar.size() == 1 ? p.avatar[0] - '0' : 0;
  int scale = L.compact ? 3 : 7;
  for (;;) {
    S->next_frame();
    if (H->navigation() & (ARC_BTN_A | ARC_BTN_B) || !H->launchRequest().empty()) return;
    S->gfx_clear(L.bg);
    statusBar(p.nick);
    for (int y = 0; y < 12; y++) for (int x = 0; x < 12; x++) {
      int color = 1;
      if (p.avatar.size() == 144) {
        char c = p.avatar[y * 12 + x];
        color = c <= '9' ? c - '0' : c - 'a' + 10;
      } else if (x && x < 11 && y && y < 11 && ((std::min(x,11-x)+1)*13+(y+1)*7+seed*3)%11 < 6)
        color = 8 + seed;
      if (L.mono) color = color >= 6 ? 7 : 0;
      S->gfx_fill_rect((L.w - 12*scale)/2 + x*scale, L.bar_h + y*scale, scale, scale, color);
    }
    S->text_font(L.small);
    auto info = label(p.status) + " " + p.game;
    S->text_draw(fit(info,L.w-4).c_str(),L.w/2,L.h-L.small->h-1,L.fg,ARC_ALIGN_CENTER);
    S->gfx_end_frame();
  }
}

const char *const icons[] = {"👋","👍","❤️","😂","🎮","🔥"};
const char *const shortcuts[] = {"[Hi]","[OK]","<3",":D","[Game]","[Fire]"};
std::string readable(std::string text) {
  for (int i=0;i<6;i++) {
    size_t pos;
    while ((pos=text.find(icons[i])) != std::string::npos) text.replace(pos,strlen(icons[i]),shortcuts[i]);
  }
  return text;
}

// The compact screen has room for two lines above the dialog button.
void readMessage(const SocialItem &m) {
  auto text = m.game.empty() ? readable(m.text) : label("invite") + " " + m.game;
  if (!m.game.empty() && m.text.size()==12) text=m.text+" "+text;
  for (size_t pos=0; pos<text.size();) {
    auto start = pos;
    for (int i=0; i<(L.compact ? 16 : 32) && pos<text.size(); ++i) {
      ++pos;
      while (pos<text.size() && (uint8_t(text[pos])&0xc0)==0x80) ++pos;
    }
    if (dialog(m.nick, text.substr(start,pos-start), {pos<text.size()?label("next"):T(S_OK)},0)<0) break;
  }
}

#include "lobby.inc"

void chat(const std::string &nick) {
  const bool ua = lang()==ARC_LANG_UK;
  uint64_t cursor=0;
  for (;;) {
    Reply r;
    if (!call(r,"history",nick,{},cursor)) return;
    if (!cursor && !r.items.empty() && r.unread) {
      Reply ack;
      if (!call(ack,"read",nick,{},r.items.front().id)) return;
    }
    std::vector<std::string> rows;
    for (const auto &m:r.items) rows.push_back((m.nick==nick ? "> " : "< ") +
        (m.game.empty()?readable(m.text):"[Game] "+m.game));
    const int base=int(rows.size());
    rows.push_back(ua?"Написати":"Write");
    rows.push_back(ua?"Швидкі відповіді":"Quick replies");
    rows.push_back(ua?"Емодзі":"Emoji");
    rows.push_back(label("refresh"));
    rows.push_back(label("invite"));
    if (r.next) rows.push_back(label("next"));
    int pick=choose(nick,rows);
    if (pick<0 || pick>=int(rows.size())) return;
    if (pick<base) {
      auto &m = r.items[pick];
      if (!m.game.empty() && m.text.size() == 8) lobby(m.text, m.game);
      else readMessage(m);
      continue;
    }
    std::string text;
    switch (pick-base) {
      case 0:
        if (!keyboard(nick,ua?"Текст":"Text",text,144) || text.empty()) continue;
        break;
      case 1: {
        const std::vector<std::string> quick = ua ? std::vector<std::string>{"Привіт!","Граємо?","Так","Пізніше","Дякую!"}
                                                 : std::vector<std::string>{"Hey!","Play?","Yes","Later","Thanks!"};
        int i=choose(nick,quick);
        if (i<0 || i>=int(quick.size())) continue;
        text=quick[i];
        break;
      }
      case 2: {
        int i=choose(nick,std::vector<std::string>(shortcuts,shortcuts+6));
        if (i<0 || i>=6) continue;
        text=icons[i];
        break;
      }
      case 3: cursor=0; continue;
      case 4: lobby({}, {}, nick); cursor=0; continue;
      default: cursor=r.next; continue;
    }
    if (!call(r,"send",nick,text)) return;
    cursor=0;
  }
}

void inspect(const std::string &nick,const std::string &kind) {
  uint64_t cursor=0;
  for (;;) {
    Reply r;
    if (!call(r,kind,nick,{},cursor)) return;
    std::vector<std::string> rows;
    for (const auto &i:r.items) rows.push_back(kind=="activity" ? i.at.substr(5,5)+" "+i.game : i.nick);
    if (r.next) rows.push_back(label("next"));
    int pick=choose(label(kind),rows);
    if (pick<0 || pick>=int(rows.size())) return;
    if (pick<int(r.items.size())) notice(nick,rows[pick]);
    else cursor=r.next;
  }
}

void profile(const std::string &nick) {
  Reply r;
  if (!call(r,"profile",nick) || r.items.empty()) return;
  auto p=r.items.front();
  portrait(p);
  for (;;) {
    std::vector<std::string> keys;
    if (p.state=="self") keys={"status","avatar","activity"};
    if (p.state=="friend") keys={"history","invite","activity","contacts","remove"};
    if (p.state=="none") keys={"request"};
    if (p.state=="incoming") keys={"accept","reject"};
    if (p.state=="outgoing") keys={"cancel"};
    if (p.state!="self") {
      keys.push_back(p.state=="blocked"?"unblock":"block");
      keys.push_back("report");
    }
    std::vector<std::string> rows;
    for (auto &key:keys) rows.push_back(label(key));
    int pick=choose(p.nick,rows);
    if (pick<0 || pick>=int(keys.size())) return;
    auto op=keys[pick];
    if (op=="history") { chat(nick); continue; }
    if (op=="contacts" || op=="activity") { inspect(nick,op); continue; }
    std::string value;
    if (op=="status") {
      const char *modes[]={"online","away","dnd","invisible","offline"};
      std::vector<std::string> options;
      for (auto mode:modes) options.push_back(label(mode));
      int i=choose(label(op),options);
      if (i<0 || i>=5) continue;
      value=modes[i];
    } else if (op=="avatar") {
      int i=choose(label(op),{"1","2","3","4","5","6"});
      if (i<0 || i>=6) continue;
      value=std::to_string(i);
    } else if (op=="invite") {
      return lobby({}, {}, nick);
    } else if (op=="report") {
      if (!keyboard(p.nick,label(op),value,144) || value.empty()) continue;
    } else if (dialog(p.nick,label(op)+"?",{T(S_YES),T(S_NO)},1)!=0) continue;
    if (call(r,op,nick,value)) notice(p.nick,T(S_OK));
    return;
  }
}

void menu() {
  uint64_t cursor=0;
  for (;;) {
    Reply r;
    if (!call(r,"contacts",{},{},cursor)) return;
    std::vector<std::string> rows={label("profile"),lang()==ARC_LANG_UK?"Пошук за ніком":"Find by nick"};
    for (const auto &i:r.items) {
      std::string state=i.unread ? std::to_string(i.unread)+"!" : label(i.status.empty()?i.state:i.status);
      rows.push_back(state+" "+i.nick);
    }
    if (r.next) rows.push_back(label("next"));
    if (cursor) rows.push_back("<<");
    auto pick=choose(label("contacts")+" "+std::to_string(r.unread),rows);
    if (pick<0 || pick>=int(rows.size())) return;
    if (pick==0) profile("");
    else if (pick==1) {
      std::string name;
      if (keyboard("Arclet ID","Nick",name,20) && !name.empty()) profile(name);
    } else if (pick-2<int(r.items.size())) profile(r.items[pick-2].nick);
    else cursor=rows[pick]=="<<"?0:r.next;
  }
}
}  // namespace social
