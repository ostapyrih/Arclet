// Local integration fixture for the actual SDK + stock kernel wire.
// The executable rejects any non-loopback origin; do not use real credentials.
#include <arclet/database.h>
#include "kernel/cloud_database_wire.h"
#include <curl/curl.h>
#include <chrono>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <strings.h>

using namespace arclet::cloud_database;
const ArcSys *arc_sys;
Queue queue;
Lease lease;
std::string base, ca, device, paired;
int launchStatus = 0;
const ArcCaps *caps() {
  static ArcCaps c{};
  c.services = queue.active() ? ARC_SERVICE_CLOUD_DATABASE : 0;
  return &c;
}
int32_t dispatch(int32_t op, uint32_t arg, ArcLocal *m) {
  return m ? queue.call(op,arg,*m,true) : ARC_DATABASE_INVALID;
}
struct Reply {
  Response value;
  char *out;
  size_t cap, used;
  bool seenSchema, seenRevision;
};

Response send(void *, const Request &r, char *out, size_t cap) {
  Reply local{{ARC_DATABASE_PROTOCOL},out,cap,0,false,false};
  const auto method = r.method==Method::Launch ? "POST" : r.method==Method::Put ? "PUT" :
                      r.method==Method::Delete ? "DELETE" : "GET";
  auto c = curl_easy_init();
  if (!c) return {ARC_DATABASE_NO_MEMORY};
  const auto url = base+std::string(r.path);
  std::string auth = "Authorization: Bearer "+std::string(r.bearer);
  curl_slist *headers=curl_slist_append(nullptr,auth.c_str());
  if (r.method==Method::Launch || r.method==Method::Put)
    headers=curl_slist_append(headers,"Content-Type: application/json");
  if (r.method==Method::Put || r.method==Method::Delete) {
    headers=curl_slist_append(headers,("Arclet-Schema: "+std::to_string(r.schema)).c_str());
    headers=curl_slist_append(headers,("Arclet-Revision: "+std::to_string(r.revision)).c_str());
  }
  curl_easy_setopt(c,CURLOPT_URL,url.c_str());
  curl_easy_setopt(c,CURLOPT_HTTPHEADER,headers);
  curl_easy_setopt(c,CURLOPT_CUSTOMREQUEST,method);
  if (!r.body.empty()) {
    curl_easy_setopt(c,CURLOPT_POSTFIELDS,r.body.data());
    curl_easy_setopt(c,CURLOPT_POSTFIELDSIZE_LARGE,curl_off_t(r.body.size()));
  }
  curl_easy_setopt(c,CURLOPT_PROTOCOLS_STR,"https");
  curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,0L);
  curl_easy_setopt(c,CURLOPT_NOPROXY,"*");
  curl_easy_setopt(c,CURLOPT_CAINFO,ca.c_str());
  curl_easy_setopt(c,CURLOPT_SSL_VERIFYPEER,1L);
  curl_easy_setopt(c,CURLOPT_SSL_VERIFYHOST,2L);
  curl_easy_setopt(c,CURLOPT_TIMEOUT_MS,2000L);
  curl_easy_setopt(c,CURLOPT_HEADERFUNCTION, (+[](char *ptr,size_t size,size_t n,void *opaque)->size_t {
    const std::string_view h(ptr,size*n);
    auto &dst=*static_cast<Reply *>(opaque);
    if (h.substr(0,5)=="HTTP/") {
      const auto i=h.find(' ');
      uint64_t status=0;
      if (i==std::string_view::npos || !unsignedValue(h.substr(i+1,3),status,599)) return 0;
      dst.value.status=int(status);
      return h.size();
    }
    const auto colon=h.find(':');
    if (colon==std::string_view::npos || (dst.value.status!=200 && dst.value.status!=204)) return h.size();
    auto name=h.substr(0,colon), value=h.substr(colon+1);
    const auto first=value.find_first_not_of(" \t\r\n");
    if (first==std::string_view::npos) return h.size();
    value=value.substr(first,value.find_last_not_of(" \t\r\n")-first+1);
    uint64_t parsed;
    if (name.size()==13 && !strncasecmp(name.data(),"Arclet-Schema",name.size())) {
      if (dst.seenSchema || !unsignedValue(value,parsed,UINT32_MAX)) return 0;
      dst.seenSchema=true; dst.value.schema=uint32_t(parsed);
    }
    if (name.size()==15 && !strncasecmp(name.data(),"Arclet-Revision",name.size())) {
      if (dst.seenRevision || !unsignedValue(value,parsed,INT64_MAX)) return 0;
      dst.seenRevision=true; dst.value.revision=parsed;
    }
    return h.size();
  }));
  curl_easy_setopt(c,CURLOPT_HEADERDATA,&local);
  curl_easy_setopt(c,CURLOPT_WRITEFUNCTION, (+[](char *ptr,size_t size,size_t n,void *opaque)->size_t {
    auto &dst=*static_cast<Reply *>(opaque);
    const auto bytes=size*n;
    if (dst.value.status!=200 && dst.value.status!=204) return bytes;
    if (bytes>dst.cap-dst.used) return 0;
    if (bytes) memcpy(dst.out+dst.used,ptr,bytes);
    dst.used+=bytes;
    return bytes;
  }));
  curl_easy_setopt(c,CURLOPT_WRITEDATA,&local);
  if (curl_easy_perform(c)!=CURLE_OK) local.value={ARC_DATABASE_PROTOCOL};
  local.value.length=uint16_t(local.used);
  if (r.method==Method::Launch) launchStatus=local.value.status;
  curl_slist_free_all(headers);
  curl_easy_cleanup(c);
  volatile char *secret=auth.data();
  for(size_t i=0;i<auth.size();++i)secret[i]=0;
  return local.value;
}

bool pump() {
  Work work;
  if (!queue.take(work)) return false;
  const Transport wire{send,+[](void *ctx){return queue.current(*static_cast<Work *>(ctx));},
     +[](void *)->uint64_t{
       using namespace std::chrono;
       return uint64_t(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
     },&work};
  const auto r=transact(work,device,paired,lease,wire);
  queue.finish(work,r.status,{r.revision,r.schema,r.length,0});
  return true;
}

int main(int argc,char **argv) {
  if(argc!=10 && !(argc==11 && std::string_view(argv[10])=="developer"))return 2;
  base=argv[1]; ca=argv[2];
  std::string_view prefix="https://127.0.0.1:";
  if(base.compare(0,prefix.size(),prefix) || base.size()==prefix.size() ||
     base.find_first_not_of("0123456789",prefix.size())!=std::string::npos) return 3;
  Scope scope;
  scope.allowDatabase = true;
  scope.developer = argc == 11;
  const std::string_view game=argv[3], digest=argv[5], collection=argv[8], key=argv[9];
  uint64_t version, slot;
  if (game.size()>=sizeof scope.game || !label(game)|| !hex(digest,128) ||
      !unsignedValue(argv[4],version,0xffffff) || !version ||
      !unsignedValue(argv[6],slot,3) || !unsignedValue(argv[7],scope.job,INT64_MAX) ||
      !label(collection) || !label(key)) return 4;
  if (!std::getline(std::cin,device)||!std::getline(std::cin,paired)||!hex(device,64)||!hex(paired,64)) return 5;
  memcpy(scope.game,game.data(),game.size());
  for (size_t i=0;i<sizeof scope.digest;++i) {
    const auto nibble=[](char c){return c<='9'?c-'0':c-'a'+10;};
    scope.digest[i]=uint8_t(nibble(digest[2*i])*16+nibble(digest[2*i+1]));
  }
  scope.version=uint32_t(version); scope.slot=int(slot);
  if (curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK) return 6;
  ArcSys api{};
  api.caps=caps; api.local=dispatch; arc_sys=&api;
  queue.start(scope);
  arc::Database db;
  auto body="{\"value\": \""+std::string(4083,'c')+"\"}";
  if(body.size()<=ARC_LOCAL_MAX||body.size()>ARC_DATABASE_MAX_JSON)return 7;
  int p=db.put(argv[8],argv[9],1,0,body.data(),body.size()), g=0, e=0;
  bool matches=false;
  if (p==0 && pump() && (p=db.poll())==204) {
    const auto revision=db.result.revision;
    if ((g=db.get(argv[8],argv[9]))==0 && pump() && (g=db.poll())==200) {
      std::string result;
      while(db.busy()) {
        char buf[128];
        const auto n=db.read(buf,sizeof buf);
        if(n<=0) break;
        result.append(buf,size_t(n));
      }
      matches = body==result && db.result.revision==revision;
      if (matches && (e=db.erase(argv[8],argv[9],1,revision))==0 && pump()) e=db.poll();
    }
  }
  lease.clear();
  curl_global_cleanup();
  std::cout<<"launch="<<launchStatus<<" put="<<p<<" get="<<g<<" delete="<<e
           <<" matched="<<(matches?1:0)<<" bytes="<<body.size()<<'\n';
  return p==204 && g==200 && e==204 && matches ? 0 : 8;
}
