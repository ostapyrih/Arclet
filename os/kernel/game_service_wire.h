#pragma once
#include "kernel/cloud_database.h"
#include "kernel/json.h"
#include <cstring>
#include <string>

namespace arclet::game_service {
enum class Action : uint8_t { None, QueueJoin, QueuePoll, QueueCancel, Prepare, Join, Transfer, Leave, Renew };
struct Command {
  Action action = Action::None;
  char code[65]{}, text[25]{}, detail[65]{};
};
struct Answer {
  uint64_t instance = 0;
  int status = -1;
  uint16_t port = 0;
  char state[12]{}, code[13]{}, queue[65]{}, ticket[65]{}, host[128]{};
};
inline bool label(std::string_view s, size_t max) {
  if(s.empty() || s.size()>max) return false;
  for(unsigned char c:s) if(!cloud_database::labelChar(c)) return false;
  return true;
}
inline bool valid(const Command &q) {
  if(q.code[64] || q.text[24] || q.detail[64]) return false;
  const std::string_view c(q.code), t(q.text), d(q.detail);
  const bool room=c.size()==12 && label(c,12);
  switch(q.action) {
    case Action::QueueJoin: case Action::Renew: return c.empty() && t.empty() && d.empty();
    case Action::QueuePoll: case Action::QueueCancel: return cloud_database::hex(c,64) && t.empty() && d.empty();
    case Action::Leave: return room && t.empty() && d.empty();
    case Action::Join: case Action::Prepare: case Action::Transfer:
      if (!label(t,24) || d.empty() || d.front()==' ' || d.back()==' ') return false;
      for(unsigned char b:d) if (b<32 || b==127) return false;
      return q.action==Action::Transfer ? room : c.empty();
    default: return false;
  }
}
inline void quote(std::string &out,std::string_view s) {
  out += '"'; for(char c:s) {if(c=='"' || c=='\\') out+='\\'; out+=c;} out+='"';
}
inline bool payload(std::string &out,const cloud_database::Scope &s,const Command &q,
                    std::string_view device,std::string_view token) {
  if (s.slot<0 || s.slot>=4 || s.game[27] || !label(s.game,27) || !valid(q) || s.version>0xffffff ||
      (s.job && s.developer) || !cloud_database::hex(device,64) || !cloud_database::hex(token,64)) return false;
  static constexpr const char *names[]={"","queueJoin","queuePoll","queueCancel","instancePrepare","instanceJoin","instanceTransfer","sessionLeave","renew"};
  out="{\"game\":"; quote(out,s.game); out+=",\"version\":"+std::to_string(s.version)+",\"buildSHA512\":\"";
  constexpr char hex[]="0123456789abcdef";
  for(auto b:s.digest){out+=hex[b>>4];out+=hex[b&15];}
  out+="\",\"slot\":"+std::to_string(s.slot)+",\"device\":"; quote(out,device); out+=",\"token\":"; quote(out,token);
  if(s.job)out+=",\"launchID\":"+std::to_string(s.job);
  if(s.developer)out+=",\"developer\":true";
  out+=",\"action\":"; quote(out,names[int(q.action)]);
  if(q.code[0]){out+=",\"code\":";quote(out,q.code);}
  if(q.text[0]){out+=",\"text\":";quote(out,q.text);}
  if(q.detail[0]){out+=",\"detail\":";quote(out,q.detail);}
  out+='}';return true;
}
template<size_t N> inline bool copy(char (&dst)[N],const std::string &s) {
  if (s.size()>=N || s.find('\0')!=s.npos) return false;
  memcpy(dst,s.c_str(),s.size()+1);return true;
}
inline bool decode(const std::string &body, Action action, Answer &a) {
  if (body.size()>2048) return false;
  // Bound JSON tree allocations, not just network bytes. Only the projected
  // response (one queue/instance/room and scalar metadata) is accepted.
  unsigned punctuation=0;
  bool quoted=false,escaped=false;
  for(char c:body) {
    if(escaped){escaped=false;continue;}
    if(quoted && c=='\\'){escaped=true;continue;}
    if(c=='"'){quoted=!quoted;continue;}
    if(!quoted && (c=='{'||c=='['||c==','||c==':') && ++punctuation>32)return false;
  }
  json::Value r; if (!json::parse(body,r) || r.kind!=json::Value::Object) return false;
  if (action==Action::Leave || action==Action::Renew) return true;
  if (action==Action::Prepare || action==Action::Join || action==Action::Transfer) {
    const double n=r["instance"]["id"].asNumber();
    if (!(n>=1 && n<=9007199254740991.) || double(uint64_t(n))!=n) return false;
    a.instance=uint64_t(n);
    if (action==Action::Prepare) return true;
  } else {
    auto state=r["queue"]["state"].asString(), ticket=r["queue"]["ticket"].asString();
    if(state!="waiting" && state!="assigned" && state!="cancelled" && state!="disabled" && state!="expired" && state!="ended")return false;
    if((!ticket.empty() || state=="waiting" || state=="assigned") && !cloud_database::hex(ticket,64)) return false;
    if(!copy(a.queue,ticket)||!copy(a.state,state))return false;
    if(state!="assigned" || action==Action::QueueCancel)return true;
  }
  auto code=r["code"].asString(); if(code.empty()) code=r["lobby"]["code"].asString();
  auto ticket=r["ticket"].asString(),host=r["matchHost"].asString();
  const double port=r["matchPort"].asNumber();
  if (code.size()!=12 || !label(code,12) || !cloud_database::hex(ticket,64) || host.empty() ||
      !(port>=1 && port<=65535) || double(uint16_t(port))!=port) return false;
  for (unsigned char c:host) if (!(cloud_database::labelChar(c)||c=='.')) return false;
  a.port=uint16_t(port);
  return copy(a.code,code)&&copy(a.ticket,ticket)&&copy(a.host,host);
}
}
