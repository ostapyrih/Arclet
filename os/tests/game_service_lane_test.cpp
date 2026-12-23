// Exercise the actual single-worker queue and lifecycle with no Wi-Fi, device or account.
#include "kernel/network.cpp"
#include <cassert>
#include <cstdio>

using namespace arclet;
static uint64_t clockUs=1000000;
static std::string wireBody, response="{}";
static int wireStatus=200;
static bool interruptWire=false;
static uint64_t connectUs=0;
namespace arclet::hal {
struct Sem {};
bool semTake(Sem *,uint32_t){return true;}
void semGive(Sem *){}
uint64_t micros64(){return clockUs;}
namespace kv {
std::string getStr(const char *key,const char *) {
  return !strcmp(key,"aid_device") ? std::string(64,'a') :
         !strcmp(key,"aid_token2") ? std::string(64,'b') : std::string{};
}
}
namespace net {
cloud_database::Response cloudDatabaseHttp(const cloud_database::Request &q,char *dst,size_t cap,
                                            bool (*active)(void *),void *ctx) {
  assert(q.method==cloud_database::Method::GameService && q.path=="/api/v1/id/game-services" && q.bearer.empty());
  assert(active(ctx));wireBody=q.body;
  clockUs+=connectUs;if(!active(ctx))return {ARC_DATABASE_CANCELLED};
  if(interruptWire) { network::revokeGameServices();assert(!active(ctx));return {-1}; }
  assert(response.size()<=cap);memcpy(dst,response.data(),response.size());
  return {wireStatus,0,0,uint16_t(response.size())};
}
}
}
int main() {
  using namespace network;
  using A=game_service::Action;
  hal::Sem mutex, stepMutex;g_lock=&mutex;g_step_lock=&stepMutex;
  cloud_database::Scope s;strcpy(s.game,"pilot");s.version=0;s.slot=1;s.digest[0]=255;
  game_service::Command q;q.action=A::QueueJoin;game_service::Answer got;
  assert(!submitGameService(1,q));
  assert(startGameServices(s));assert(!submitGameService(0,q));
  q.action=A::Renew;assert(!submitGameService(1,q));
  q.action=A::QueuePoll;assert(!submitGameService(1,q));
  q.action=A::QueueJoin;
  response="{\"queue\":{\"state\":\"waiting\",\"ticket\":\""+std::string(64,'c')+"\"}}";
  // The check for a new system gives way to a waiting game, and only while it waits. The
  // first request also opens the connection, which takes seconds.
  assert(!backgroundMustYield());
  assert(submitGameService(1,q));assert(!submitGameService(1,q));assert(backgroundMustYield());
  connectUs=13000000;assert(stepGameService());connectUs=0;assert(!backgroundMustYield());
  assert(takeGameService(got) && got.status==200 && !strcmp(got.state,"waiting"));
  q.action=A::QueuePoll;strcpy(q.code,got.queue);
  assert(submitGameService(1,q)&&stepGameService()&&takeGameService(got)&&got.status==200);
  q.action=A::QueueCancel;response="{\"queue\":{\"state\":\"cancelled\"}}";
  assert(submitGameService(1,q)&&stepGameService()&&takeGameService(got)&&!strcmp(got.state,"cancelled"));
  q={};q.action=A::QueueJoin;response="{\"queue\":{\"state\":\"disabled\"}}";
  assert(submitGameService(1,q)&&stepGameService()&&takeGameService(got)&&got.status==200);
  json::Value fields;assert(json::parse(wireBody,fields) && fields.fields.size()==7);
  assert(fields["buildSHA512"].str=="ff"+std::string(126,'0') && fields["slot"].num==1 && fields["version"].num==0);
  assert(fields["token"].str==std::string(64,'b') && fields["device"].str==std::string(64,'a'));
  assert(fields["launchID"].isNull() && fields["developer"].isNull());
  assert(!gameSeatValid());stopGameServices();
  s.developer=true;assert(startGameServices(s));q.action=A::Join;strcpy(q.text,"arena");strcpy(q.detail,"sector/-128,-128");
  response="{\"instance\":{\"id\":42},\"code\":\"012345abcdef\",\"ticket\":\""+std::string(64,'d')+"\",\"matchHost\":\"game.example\",\"matchPort\":8789}";
  assert(submitGameService(1,q)&&stepGameService()&&takeGameService(got)&&got.status==200&&got.port==8789);
  assert(wireBody.find("\"developer\":true")!=wireBody.npos && gameSeatValid());
  q.action=A::Transfer;strcpy(q.code,"012345abcdef");wireStatus=403;
  assert(submitGameService(1,q)&&stepGameService()&&takeGameService(got)&&got.status==403);
  assert(gameSeatValid()); // rejected transfer leaves existing UDP seat and lease alone
  wireStatus=200;response="{}";clockUs+=4999999;assert(!stepGameService());
  ++clockUs;assert(stepGameService() && wireBody.find("\"renew\"")!=wireBody.npos && gameSeatValid());
  clockUs+=5000000;wireStatus=503;assert(stepGameService() && gameSeatValid());
  clockUs+=10000001;assert(!gameSeatValid() && !stepGameService());
  q={};q.action=A::Leave;strcpy(q.code,"012345abcdef");wireStatus=200;
  assert(submitGameService(1,q)&&stepGameService()&&takeGameService(got)&&got.status==200&&!gameSeatValid());
  stopGameServices();wireStatus=200;
  s.job=38;s.deadlineUs=clockUs+9000000;assert(!startGameServices(s));
  s.developer=false;assert(startGameServices(s)&&lane.privateOnly);
  q={};q.action=A::Prepare;strcpy(q.text,"sim");strcpy(q.detail,"quoted \"key\"");
  response="{\"instance\":{\"id\":1}}";
  assert(submitGameService(1,q)&&stepGameService()&&takeGameService(got)&&got.instance==1);
  assert(json::parse(wireBody,fields)&&fields["launchID"].num==38 && fields["developer"].isNull() && fields["detail"].str==q.detail);
  response="{\"instance\":{\"id\":1.5}}";assert(submitGameService(1,q)&&stepGameService()&&takeGameService(got)&&got.status!=200);
  interruptWire=true;assert(submitGameService(1,q)&&stepGameService());
  assert(takeGameService(got)&&got.status==403 && lane.privateOnly && !gameSeatValid());
  stopGameServices();assert(!lane.privateOnly);assert(startGameServices(s));clockUs=s.deadlineUs;
  assert(!submitGameService(1,q)&&!gameSeatValid());
  stopGameServices();
  puts("PASS native game services: build-origin payloads, slot binding, bounded replies, private barrier, scoped actions, renewal/expiry, stale completion and HOME");
}
