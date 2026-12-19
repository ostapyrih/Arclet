#include <arclet/matchmaking.h>
#include <arclet/runtime_instances.h>
#include <arclet/sessions.h>
#include <arclet/world.h>
#include <stdio.h>
#include <string.h>
struct View { unsigned score, zone; };
enum Screen { Menu, Queue, Match, Opening, Instance, Preparing, Transferring, Leaving };
extern "C" int game_main(const ArcSys *sys) {
  if (sys->gfx_begin(sys->display_class()==ARC_DISPLAY_MONO ? ARC_GFX_MONO : ARC_GFX_COLOR16)) return -1;
  arc::frameRate(30); arc::font(ARC_FONT_SMALL);
  arc::Matchmaking search;
  arc::RuntimeInstances runtime;
  arc::Sessions sessions;
  arc::World<View,unsigned char> game;
  Screen screen=Menu,returnTo=Menu;
  uint32_t next=0;
  unsigned activeZone=0;
  bool cancelling=false;
  char code[13]{},last[32]{};
  while (arc::running()) {
    arc::nextFrame();
    const auto now=sys->core->millis();
    const bool a=arc::pressed(ARC_BTN_A), b=arc::pressed(ARC_BTN_B);
    if (screen==Menu) {
      if (a&&search.join()) {cancelling=false;screen=Queue;last[0]=0;}
      else if (b&&runtime.join("pilot","hangar")) {screen=Opening;activeZone=1;last[0]=0;}
    } else if (screen==Queue) {
      if (b) cancelling=true;
      if (search.busy()) {
        const int status=search.poll();
        if (status==200) {
          const auto &r=search.result;
          if (r.state==ARC_QUEUE_ASSIGNED && r.code[0]) {
            memcpy(code,r.code,sizeof code);game={};screen=Match;
#ifdef ARCLET_SIM
            printf("PILOT_MATCH_ASSIGNED %s\n",code);
#endif
          } else if (r.state!=ARC_QUEUE_WAITING && r.state!=ARC_QUEUE_ASSIGNED) {
            snprintf(last,sizeof last,"Queue state %u",unsigned(r.state));screen=Menu;
          }
          next=now+1500;
        } else if (status) {snprintf(last,sizeof last,"Queue status %d",status);screen=Menu;}
      } else if (cancelling && search.result.state==ARC_QUEUE_WAITING) search.cancel();
      else if (int32_t(now-next)>=0) search.refresh();
    } else if (runtime.busy()) {
      if (screen!=Opening) game.poll(now);
      const int status=runtime.poll();
      if (status==200) {
        if (screen==Preparing) {
          if (runtime.transfer("pilot",activeZone==1?"outpost":"hangar")) screen=Transferring;
          else {screen=Instance;snprintf(last,sizeof last,"Old server retained");}
        } else {
          if (screen==Transferring) activeZone=3-activeZone;
          memcpy(code,runtime.activeCode(),sizeof code);
          game={};screen=Instance;
#ifdef ARCLET_SIM
          printf("PILOT_INSTANCE_ZONE %u\n",activeZone);
#endif
        }
      } else if (status) {
        snprintf(last,sizeof last,"Runtime status %d",status);
        screen=screen==Opening?Menu:Instance;
      }
    } else if (screen==Match || screen==Instance) {
      const auto previous=game.state.score;
      game.poll(now);
#ifdef ARCLET_SIM
      if (screen==Match && previous<2 && game.state.score==2) puts("PILOT_MATCH_COMPLETE");
#endif
      if (a && game.ready()) {
        if (screen==Match && game.state.score<2) game.send(1);
        else if (screen==Instance && runtime.prepare("pilot",activeZone==1?"outpost":"hangar")) screen=Preparing;
      }
      if (b && !runtime.busy() && sessions.leave(code)) {returnTo=screen;screen=Leaving;}
    } else if (screen==Leaving) {
      game.poll(now);
      const int status=sessions.poll();
      if (status==200) {screen=Menu;memset(code,0,sizeof code);}
      else if (status) {screen=returnTo;snprintf(last,sizeof last,"Leave status %d",status);}
    }

    arc::clear(0);arc::text("MULTIPLAYER",2,4,7);
    if (screen==Menu) {arc::text("A Find match",2,17,7);arc::text("B Open runtime",2,30,7);}
    else if (screen==Queue) {arc::text("Searching...",2,18,7);arc::text("B Cancel",2,32,7);}
    else if (screen==Match) {
      char score[32];snprintf(score,sizeof score,"Team score %u/2",game.state.score);
      arc::text(!game.ready()?"Waiting for players":game.state.score>=2?"MATCH COMPLETE":score,2,18,7);
      arc::text(game.state.score>=2?"B Back to menu":"A Score B Leave",2,32,7);
    } else if (screen==Instance || screen==Preparing || screen==Transferring) {
      arc::text(activeZone==1?"HANGAR":"OUTPOST",2,18,7);
      arc::text(screen==Instance?"A Transfer B Exit":"Preparing target...",2,32,7);
    } else arc::text("Connecting...",2,18,7);
    if (last[0]) arc::text(last,2,47,7);
    arc::endFrame();
  }
  return 0;
}
