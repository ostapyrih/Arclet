#include <arclet/services.h>
#include <arclet/world.h>
#include <stdio.h>
extern "C" int game_main(const SystemApi *sys) {
  if (sys->gfx_begin(sys->display_class()==ARC_DISPLAY_MONO?ARC_GFX_MONO:ARC_GFX_COLOR16)) return -1;
  arc::frameRate(30);
  arc::font(ARC_FONT_SMALL);
  arc::Services sessions;
  arc::World<unsigned,unsigned char> game;
  enum {Menu,Creating,Starting,Finding,Joining,Playing,Leaving} step=Menu;
  char code[13]{}, text[40]{};
  while (arc::running()) {
    arc::nextFrame();
    arc::clear(0);
    if (sessions.busy()) {
      int status=sessions.poll();
      if (status==200) {
        auto &r=sessions.result;
        if (step==Creating || step==Joining) {
          strcpy(code,r.code);
          if (step==Creating && sessions.start(code)) step=Starting;
          else step=Playing;
        } else if (step==Starting) step=Playing;
        else if (step==Finding && r.count && sessions.join(r.entries[0].code)) step=Joining;
        else {strcpy(text,step==Finding?"No open game":"Left");step=Menu;}
      } else if (status) {snprintf(text,sizeof text,"Session error %d",status);step=Menu;}
    }
    if (step==Menu) {
      arc::text("A Create   B Join",2,4,7);
      arc::text("UP Saved game",2,18,7);
      arc::text(text,2,38,7);
      if (arc::pressed(ARC_BTN_A)||arc::pressed(ARC_BTN_UP)) {
        arc::SessionOptions opt;
        opt.mode=ARC_SESSION_WASM; opt.maxPlayers=8; opt.allowLateJoin=opt.isPublic=true;
        opt.tag="count";
        if (arc::pressed(ARC_BTN_UP)) opt.saveKey="counter";
        if (sessions.create(opt)) step=Creating;
        else strcpy(text,"Sign in online");
      } else if (arc::pressed(ARC_BTN_B) && sessions.find("count",ARC_SESSION_WASM)) step=Finding;
    } else if (step==Playing) {
      game.poll(sys->millis());
      arc::text(code,2,2,7);
      snprintf(text,sizeof text,"Total %u",game.state);
      arc::text(game.lost()?"Disconnected":text,2,20,7);
      arc::text("A Add   B Leave",2,40,7);
      if (arc::pressed(ARC_BTN_A)) game.send(1);
      if (arc::pressed(ARC_BTN_B) && sessions.leave(code)) {step=Leaving;game={};}
    } else arc::text("Connecting...",2,22,7);
    arc::endFrame();
  }
  return 0;
}
