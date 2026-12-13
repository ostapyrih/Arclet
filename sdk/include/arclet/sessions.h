#pragma once
#include <arclet/arclet.h>
#include <string.h>

namespace arc {
struct SessionOptions {
  uint8_t maxPlayers = 4;
  bool isPublic = false, allowLateJoin = false;
  uint8_t mode = ARC_SESSION_RELAY;
  const char *tag = "";
  const char *saveKey = "";
};

class Sessions {
protected:
  bool pending = false;
  template<unsigned N> static bool copy(char (&dst)[N], const char *src) {
    if (!src || strlen(src)>=N) return false;
    strcpy(dst,src);
    return true;
  }
  bool begin(int action, const char *code, const SessionOptions &opt,
             const char *nick="", uint32_t cursor=0) {
    if (pending || !(sys().caps()->flags & ARC_CAP_SESSIONS)) return false;
    ArcSessionRequest r{};
    r.action=action; r.cursor=cursor; r.limit=opt.maxPlayers; r.mode=opt.mode;
    r.flags=opt.isPublic | (opt.allowLateJoin<<1);
    if (!copy(r.code,code)||!copy(r.tag,opt.tag)||!copy(r.save,opt.saveKey)||!copy(r.nick,nick)) return false;
    ArcLocal msg{};
    memcpy(msg.data,&r,sizeof r);
    pending=sys().local(ARC_SESSION_BEGIN,0,&msg)==0;
    return pending;
  }
 public:
  ArcSessionResult result{};
  bool busy() const { return pending; }
  bool create(const SessionOptions &opt) {return begin(ARC_SESSION_CREATE,"",opt);}
  bool find(const char *tag="",uint8_t mode=ARC_SESSION_ANY,uint32_t cursor=0) {
    SessionOptions opt; opt.tag=tag; opt.mode=mode;
    return begin(ARC_SESSION_FIND,"",opt,"",cursor);
  }
  bool join(const char *code) {return begin(ARC_SESSION_JOIN,code,{});}
  bool resume(const char *code) {return begin(ARC_SESSION_RESUME,code,{});}
  bool start(const char *code) {return begin(ARC_SESSION_START,code,{});}
  bool invite(const char *code,const char *nick) {return begin(ARC_SESSION_INVITE,code,{},nick);}
  bool leave(const char *code) {return begin(ARC_SESSION_LEAVE,code,{});}
  // 0 pending, 200 success, HTTP error or -1 offline.
  int poll() {
    if (!pending) return -1;
    ArcLocal msg{};
    int status=sys().local(ARC_SESSION_RESULT,0,&msg);
    if (status) {
      pending=false;
      memcpy(&result,msg.data,sizeof result);
    }
    return status;
  }
};
}
