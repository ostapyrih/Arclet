#pragma once
#include <arclet/sessions.h>
namespace arc {
// Shares the single pending request with Sessions. Keep one instance per game.
class Services : public Sessions {
  bool request(int action,const char *collection,const char *key,uint32_t version,
               const void *data=nullptr,unsigned size=0,bool publish=false,
               const char *owner="",const char *nonce="") {
    if (busy() || !(sys().caps()->flags & ARC_CAP_SESSIONS) || size>128 || (size&&!data)) return false;
    ArcSessionRequest r{};
    r.action=action; r.cursor=version; r.limit=size; r.flags=publish;
    if (!copy(r.code,nonce)||!copy(r.tag,collection)||!copy(r.save,key)||!copy(r.nick,owner)) return false;
    ArcLocal msg{};
    memcpy(msg.data,&r,sizeof r);
    if (size) memcpy(msg.data+sizeof r,data,size);
    pending=sys().local(ARC_SESSION_BEGIN,0,&msg)==0;
    return pending;
  }
 public:
  bool read(const char *collection,const char *key,const char *owner="") {
    return request(ARC_DATA_READ,collection,key,0,nullptr,0,false,owner);
  }
  bool write(const char *collection,const char *key,uint32_t version,const void *data,unsigned size,bool publish=false) {
    return request(ARC_DATA_WRITE,collection,key,version,data,size,publish);
  }
  bool erase(const char *collection,const char *key,uint32_t version) {
    return request(ARC_DATA_DELETE,collection,key,version);
  }
  bool list(const char *collection,uint32_t cursor=0,const char *owner="") {
    return request(ARC_DATA_LIST,collection,"",cursor,nullptr,0,false,owner);
  }
  bool rpc(const char *function,const char *nonce,const void *data,unsigned size) {
    return size<=64 && request(ARC_GAME_RPC,function,"",0,data,size,false,"",nonce);
  }
  const unsigned char *value() const { return (const unsigned char *)result.entries; }
};
}
