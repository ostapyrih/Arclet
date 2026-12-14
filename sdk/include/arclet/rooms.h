#pragma once
#include <arclet/sessions.h>
#include <stdio.h>

namespace arc {
// For classic 2–4 player matches and persistent worlds. The game owns the UI.
// The host binds the game and version and never exposes the UDP ticket.
class Rooms : public Sessions {
 public:
  bool request(uint8_t action,const char *code="",const char *name="",uint32_t cursor=0) {
    if (action<ARC_ROOM_CURRENT || action>ARC_WORLD_JOIN) return false;
    SessionOptions opt;
    opt.tag=name;
    opt.maxPlayers=0;
    return begin(action,code,opt,"",cursor);
  }
  bool host() const { return result.next & ARC_ROOM_HOST; }
  bool started() const { return result.next & ARC_ROOM_STARTED; }
  bool ready() const {
    if(result.count<2)return false;
    for(unsigned i=0;i<result.count;i++)if(!result.entries[i].count)return false;
    return true;
  }
};

// Optional compact game screens. Call after gfx_begin, before the match loop.
namespace rooms {
inline void label(const char *s,int y) {
  text(s,width()/2,(height()-64)/2+y,7,ARC_ALIGN_CENTER);
}
inline int call(Rooms &client,uint8_t action,const char *code="",const char *name="",uint32_t cursor=0) {
  if(!client.request(action,code,name,cursor))return -1;
  while(running()){
    nextFrame();
    clear(0);
    label("Connecting...",26);
    endFrame();
    int status=client.poll();
    if(status)return status;
  }
  return -1;
}
inline bool input(char *value,int length,const char *alphabet,const char *title) {
  int pos=0,n=strlen(alphabet);
  while(running()){
    nextFrame();
    if(pressed(ARC_BTN_B))return false;
    if(pressed(ARC_BTN_A))return true;
    if(repeat(ARC_BTN_RIGHT))pos=(pos+1)%length;
    if(repeat(ARC_BTN_LEFT))pos=(pos+length-1)%length;
    int step=repeat(ARC_BTN_UP)?1:repeat(ARC_BTN_DOWN)?-1:0;
    if(step){
      int i=0;
      while(i<n && alphabet[i]!=value[pos])++i;
      value[pos]=alphabet[(i+step+n)%n];
    }
    clear(0);
    label(title,3);
    for(int i=0;i<length;++i){
      char ch[2]={value[i],0};
      int x=width()/2-length*5+i*10;
      if(i==pos)rect(x,20,10,15,7);
      text(ch,x+5,23,7,ARC_ALIGN_CENTER);
    }
    label("D-pad  A OK  B Back",49);
    endFrame();
  }
  return false;
}

inline bool race(){
  Rooms client;
  int status=call(client,ARC_ROOM_CURRENT);
  while(running()){
    if(status!=200 || !client.result.code[0]){
      nextFrame();
      clear(0);
      label(status==200?"ONLINE RACE":status==409?"Check room/version":"Sign in / check Wi-Fi",2);
      label("A  Quick match",16);
      label("Up  Private room",27);
      label("Down  Join by code",38);
      label("B  Back",52);
      endFrame();
      if(pressed(ARC_BTN_B))return false;
      if(pressed(ARC_BTN_DOWN)){
        char code[]="00000000";
        if(!input(code,8,"0123456789abcdef","ROOM CODE"))continue;
        status=call(client,ARC_ROOM_JOIN,code);
      }else if(pressed(ARC_BTN_A)||pressed(ARC_BTN_UP)){
        status=call(client,pressed(ARC_BTN_UP)?ARC_ROOM_CREATE:ARC_ROOM_QUICK);
      }else continue;
      if(status!=200)continue;
    }
    char code[13];
    memcpy(code,client.result.code,sizeof code);
    if(client.started())return call(client,ARC_ROOM_TICKET,code)==200;
    status=call(client,ARC_ROOM_READY,code);
    uint32_t last=sys().millis();
    while(status==200 && client.result.code[0] && running()){
      if(client.started())return call(client,ARC_ROOM_TICKET,code)==200;
      nextFrame();
      clear(0);
      label(code,1);
      for(int i=0;i<client.result.count;++i){
        auto &seat=client.result.entries[i];
        text(seat.count?"+":"-",1,(height()-64)/2+12+10*i,7);
        text(seat.tag,10,(height()-64)/2+12+10*i,7);
      }
      bool start=client.host()&&client.ready();
      label(start?"A Start  B Leave":"Waiting  B Leave",54);
      endFrame();
      if(pressed(ARC_BTN_B)){call(client,ARC_ROOM_LEAVE,code);return false;}
      if(start&&pressed(ARC_BTN_A))status=call(client,ARC_ROOM_START,code);
      else if(sys().millis()-last>=2500){
        status=call(client,ARC_ROOM_CURRENT);
        last=sys().millis();
      }
    }
  }
  return false;
}

inline bool yard(){
  Rooms client;
  uint32_t cursor=0;
  while(running()){
    int status=call(client,ARC_WORLD_LIST,"","",cursor);
    auto &list=client.result;
    int count=status==200?list.count:0;
    int create=status==200&&list.canCreate?count:-1;
    int pages=count+(create>=0);
    int total=pages+1;
    int pick=0;
    while(running()){
      nextFrame();
      if(pressed(ARC_BTN_B))return false;
      if(repeat(ARC_BTN_DOWN))pick=(pick+1)%total;
      if(repeat(ARC_BTN_UP))pick=(pick+total-1)%total;
      clear(0);
      label(status==200?"PIXEL YARD":"Check ID / network",2);
      char line[40];
      if(pick<count){
        auto &e=list.entries[pick];
        label(e.tag,19);
        snprintf(line,sizeof line,"%u/%u online",unsigned(e.count),unsigned(e.limit));
        label(line,32);
      }else label(pick==create?"Create server":status==200&&list.next?"Next page":"Refresh",22);
      label("Up/Down  A OK  B Exit",51);
      endFrame();
      if(!pressed(ARC_BTN_A))continue;
      if(pick==pages){cursor=status==200?list.next:0;break;}
      char id[13];
      if(pick==create){
        char name[]="My Yard ";
        if(!input(name,8," ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789","SERVER NAME"))continue;
        if(call(client,ARC_WORLD_CREATE,"",name)!=200)break;
        snprintf(id,sizeof id,"%u",unsigned(client.result.next));
      }else memcpy(id,list.entries[pick].code,sizeof id);
      if(call(client,ARC_WORLD_JOIN,id)==200)return true;
      break;
    }
  }
  return false;
}
}
}
