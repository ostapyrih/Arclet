// Device-wide preference for new games, not Apps/Saves. Old sd_games is the
// migration source until the first durable preference record. A single record
// contains the choice and its sync cursor, so a power cut cannot acknowledge
// a remote revision without its effective choice.
#pragma once
#include "storage_types.h"
#include "hal/storage.h"
#include <mutex>

namespace arclet::volumes {
struct GamePreference {
  GamePolicy policy = GamePolicy::Internal;
  uint64_t revision = 0, ack = 0, edit = 0;
  bool dirty = false, conflict = false;
  std::string owner;
};
struct RemotePreference {
  GamePolicy policy = GamePolicy::Internal, pendingPolicy = GamePolicy::Internal;
  uint64_t revision = 0, pending = 0;
  bool conflict = false;
};
inline const char *policyName(GamePolicy p) { return p == GamePolicy::SD ? "sd" : p == GamePolicy::Ask ? "ask" : "internal"; }
inline bool parsePolicy(const std::string &name, GamePolicy &p) {
  if (name=="internal") p=GamePolicy::Internal;
  else if (name=="sd") p=GamePolicy::SD;
  else if (name=="ask") p=GamePolicy::Ask;
  else return false;
  return true;
}
namespace game_pref {
inline constexpr uint64_t maxRevision = 9007199254740991ull;
inline constexpr const char *key = "game_pref_v1";
inline std::mutex lock;
inline bool repair = false;
inline std::string rollback;
// HAL reads can be expensive in emulation. Settings polling should not read
// flash on every frame; this cache is never a substitute for a durable ACK.
inline bool loaded = false;
inline GamePreference current;
inline bool cache(const GamePreference &s) { current=s; loaded=true; return true; }
inline bool ownerName(const std::string &s) {
  return s.size()>=3 && s.size()<=20 && s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")==std::string::npos;
}
inline std::string encode(const GamePreference &s){
  return std::string(policyName(s.policy))+"|"+std::to_string(s.revision)+"|"+std::to_string(s.ack)+"|"+
         std::to_string(s.edit)+"|"+(s.dirty?"1":"0")+"|"+(s.conflict?"1":"0")+"|"+s.owner;
}
inline bool number(const std::string &s, uint64_t &n) {
  if(s.empty()) return false;
  n=0; for(char c:s){ if(c<'0'||c>'9'||n>(maxRevision-uint64_t(c-'0'))/10) return false; n=n*10+unsigned(c-'0'); } return true;
}
inline bool read(GamePreference &s) {
  if(loaded){s=current;return true;}
  s={}; s.policy=hal::kv::getInt("sd_games",0)==1 ? GamePolicy::SD : GamePolicy::Internal;
  const std::string raw=repair ? rollback : hal::kv::getStr(key,"");
  if(raw.empty()) return cache(s);
  if(raw.size()>128) return false;
  std::string fields[6]; size_t pos=0;
  for (auto &f:fields){ auto end=raw.find('|',pos); if(end==std::string::npos) return false; f=raw.substr(pos,end-pos); pos=end+1; }
  GamePreference parsed; parsed.owner=raw.substr(pos);
  if(!parsePolicy(fields[0],parsed.policy) || !number(fields[1],parsed.revision) || !number(fields[2],parsed.ack) ||
     !number(fields[3],parsed.edit) || (fields[4]!="0"&&fields[4]!="1") || (fields[5]!="0"&&fields[5]!="1") ||
     (!parsed.owner.empty()&&!ownerName(parsed.owner))) return false;
  parsed.dirty=fields[4]=="1"; parsed.conflict=fields[5]=="1"; s=parsed; return cache(s);
}
// A failed commit may have made bytes visible to this process but not durable.
// No snapshot (especially no ACK) may leave until we repair the old state.
inline bool durable() {
  if(!repair) return true;
  if(!hal::kv::setStrConfirmed(key,rollback.c_str())) return false;
  rollback.clear();repair=false;return true;
}
inline bool write(const GamePreference &old, const GamePreference &next) {
  if(!durable()) return false;
  const auto was=encode(old), now=encode(next);
  if(was==now || hal::kv::setStrConfirmed(key,now.c_str())) return cache(next);
  rollback=was;repair=true;cache(old);return false;
}
}
inline GamePolicy gamePolicy(){
  std::lock_guard<std::mutex> g(game_pref::lock); GamePreference s;
  if(game_pref::loaded) return game_pref::current.policy;
  if (!game_pref::read(s)) return GamePolicy::Ask; // unreadable record is never an implicit Flash selection
  return s.policy;
}
inline bool gamePolicyConflict(){
  std::lock_guard<std::mutex> g(game_pref::lock); GamePreference s; return game_pref::loaded ? game_pref::current.conflict : !game_pref::read(s)||s.conflict;
}
inline bool setGamePolicy(GamePolicy p){
  if(p!=GamePolicy::Internal&&p!=GamePolicy::SD&&p!=GamePolicy::Ask)return false;
  std::lock_guard<std::mutex> g(game_pref::lock); GamePreference old;
  if(!game_pref::read(old))return false;
  if(old.policy==p&&!old.conflict)return game_pref::durable();
  auto s=old;s.policy=p;s.ack=0;s.conflict=false;s.dirty=!s.owner.empty();
  s.edit=(s.edit+1)&game_pref::maxRevision;
  return game_pref::write(old,s);
}
inline bool gamePolicyForOwner(const std::string &owner,GamePreference &sent) {
  std::lock_guard<std::mutex> g(game_pref::lock);GamePreference s;
  if(!game_pref::ownerName(owner)||!game_pref::durable()||!game_pref::read(s))return false;
  if(s.owner!=owner){
    const auto old=s;s.owner=owner;s.revision=s.ack=0;s.dirty=s.conflict=false;
    if(!game_pref::write(old,s))return false;
  }
  if(s.conflict)return false; // explicitly reselect on device before retrying a stale local edit
  sent=s;return true;
}
inline bool resetGamePolicyCursor(const GamePreference &sent) {
  std::lock_guard<std::mutex> g(game_pref::lock);GamePreference old;
  if(!game_pref::durable()||!game_pref::read(old)||game_pref::encode(old)!=game_pref::encode(sent))return false;
  auto s=old;s.revision=s.ack=0;s.dirty=s.conflict=false;
  return game_pref::write(old,s);
}
inline bool reconcileGamePolicy(const GamePreference &sent,const RemotePreference &r){
  if(!r.revision || r.revision<sent.revision || r.revision>game_pref::maxRevision ||
     (r.pending && (r.pending<=r.revision || r.pending>game_pref::maxRevision)))return false;
  std::lock_guard<std::mutex> g(game_pref::lock);GamePreference old;
  if(!game_pref::durable()||!game_pref::read(old)||game_pref::encode(old)!=game_pref::encode(sent))return false;
  auto s=old;s.revision=r.revision;
  if(old.dirty && r.policy!=old.policy) {
    // The local edit was not accepted: leave the effective policy untouched.
    // New canonical revision is recorded only as the base for an explicit re-selection.
    s.conflict=true;s.ack=0;
  } else {
    s.dirty=false;s.conflict=false;
    s.policy=r.pending?r.pendingPolicy:r.policy;
    s.ack=r.pending; // next sync ACKs only once this record has been committed
  }
  return game_pref::write(old,s);
}
} // namespace arclet::volumes
