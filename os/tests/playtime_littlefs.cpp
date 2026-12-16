// Runs the actual OS journal against LittleFS 2.11 on a simulated NOR device.
// See run_playtime_littlefs.py. Benchmarks operations, not hardware timings.
#include "kernel/playtime.cpp"
#include "lfs.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <map>
#include <vector>

namespace {
constexpr int blocks = 960/4, page=4096, progSize=128;
struct Cost {
  unsigned read=0, prog=0, erase=0, progBytes=0, sync=0;
};
Cost cost;
std::vector<uint8_t> nor(blocks*page,0xff);
std::vector<unsigned> wear(blocks,0);
std::map<std::string,std::string> nvs;
int cutAction=0;  // cut just before, during or after n-th mutation
int tear=0, calls=0;
bool failed=false;
lfs_t fs{};
lfs_config cfg{};
int readBlock(const lfs_config *,lfs_block_t b,lfs_off_t o,void *buf,lfs_size_t n) {
  ++cost.read;
  assert(b < blocks && o+n <= page);
  if (failed) return LFS_ERR_IO;
  memcpy(buf,nor.data()+b*page+o,n);
  return 0;
}
int program(const lfs_config *,lfs_block_t b,lfs_off_t o,const void *buf,lfs_size_t n) {
  ++cost.prog;
  cost.progBytes+=n;
  assert(b < blocks && o+n <= page && o % progSize == 0 && n % progSize == 0);
  if (failed) return LFS_ERR_IO;
  const bool cut = cutAction && ++calls == cutAction;
  if (cut) n = tear==0 ? 0 : tear==1 ? n/2 : n;
  auto *dst=nor.data()+b*page+o;
  auto *src=static_cast<const uint8_t *>(buf);
  for(unsigned i=0;i<n;++i) {
    assert(dst[i] == 0xff || (src[i]&dst[i])==src[i]);
    dst[i] &= src[i];
  }
  failed=cut;
  return cut ? LFS_ERR_IO : 0;
}
int eraseBlock(const lfs_config *,lfs_block_t b) {
  assert(b < blocks);
  ++cost.erase;
  if (failed) return LFS_ERR_IO;
  ++wear[b];
  const bool cut = cutAction && ++calls == cutAction;
  memset(nor.data()+b*page, 0xff, !cut ? page : tear==0 ? 0 : tear==1 ? page/2 : page);
  failed=cut;
  return cut ? LFS_ERR_IO : 0;
}
int syncBlocks(const lfs_config *) {
  ++cost.sync;
  return failed ? LFS_ERR_IO : 0;
}
void init() {
  cfg.read=readBlock;cfg.prog=program;cfg.erase=eraseBlock;cfg.sync=syncBlocks;
  cfg.read_size=128;cfg.prog_size=progSize;cfg.block_size=page;cfg.block_count=blocks;
  cfg.cache_size=512;cfg.lookahead_size=128;cfg.block_cycles=512;
  assert(lfs_format(&fs,&cfg)==0);
  assert(lfs_mount(&fs,&cfg)==0);
}
bool mkdir(const char *path) {
  const int e=lfs_mkdir(&fs,path);
  return e==0 || e==LFS_ERR_EXIST;
}
bool write(const char *path,int flags,const void *data,size_t bytes) {
  lfs_file_t f{};
  if (lfs_file_open(&fs,&f,path,LFS_O_WRONLY|flags)<0) return false;
  const bool saved=lfs_file_write(&fs,&f,data,bytes)==int(bytes)&&lfs_file_sync(&fs,&f)==0;
  return lfs_file_close(&fs,&f)==0&&saved;
}
int read(const char *path,void *out,size_t bytes) {
  lfs_file_t f{};
  int e=lfs_file_open(&fs,&f,path,LFS_O_RDONLY);
  if(e<0)return e;
  e=lfs_file_read(&fs,&f,out,bytes);
  return lfs_file_close(&fs,&f)==0?e:LFS_ERR_IO;
}
void path(char (&out)[24],int p,unsigned i) { snprintf(out,sizeof out,"/playtime/p%u/%02u",unsigned(p),i); }
bool unlinkFs(const char *name) {
  int rc=lfs_remove(&fs,name);
  return rc==0||rc==LFS_ERR_NOENT;
}
}
namespace arclet::hal {
void log(const char *, ...) {}
uint32_t random32() { static uint32_t i=0; return ++i; }
namespace kv {
std::string getStr(const char *k,const char *fallback) {return nvs.count(k)?nvs[k]:fallback;}
}
namespace playlog {
// These operations are identical to the ESP wrapper, without VFS/fd/mtime.
bool available() { return !failed; }
bool admit(int p) {
  auto occupied=lfs_fs_size(&fs);
  if(occupied<0||blocks-occupied<8||!::mkdir("/playtime"))return false;
  char dir[20]; snprintf(dir,sizeof dir,"/playtime/p%u",unsigned(p)); return ::mkdir(dir);
}
int read(int p,uint8_t i,void *out,size_t cap) {
  char name[24];path(name,p,i);const int n=::read(name,out,cap);return n==LFS_ERR_NOENT?missing:n;
}
bool replace(int p,uint8_t i,const void *data,size_t len) {
  char name[24];path(name,p,i);
  return ::write(name,LFS_O_CREAT|LFS_O_TRUNC,data,len);
}
bool append(int p,uint8_t i,uint8_t marker) {
  char name[24];path(name,p,i);return ::write(name,LFS_O_APPEND,&marker,1);
}
bool remove(int p,uint8_t i) {
  char name[24];path(name,p,i);return ::unlinkFs(name);
}
}
}
namespace arclet::playtime {
void reset() {
  assert(lfs_unmount(&fs)==0);
  cutAction=0;failed=false;calls=0;
  timer={}; fallback={}; pendingRam=false;
  for (int i=0;i<Profiles::limit;++i) { checked[i]=false;dirty[i]=true; }
  assert(lfs_mount(&fs,&cfg)==0); // real FS mount at reboot/after an OTA image update
}
std::shared_ptr<const identity::PlayReport> home(int slot=0) {
  identity::Request q(identity::Op::Sync);
  q.action="home";
  prepare(slot,q);
  return q.play;
}
void confirm(int slot=0,const std::string &ack={},const std::string &sent={}) {
  identity::Reply r;r.status=200;r.playScope=scopeFor(slot);r.playAck=ack;
  complete(slot,r,sent);
}
void start(int slot=0) {begin(slot,"metro",384);tick(0,false);}
void completeMinutes(unsigned m) { for (unsigned i=1;i<=m;++i)tick(i*60000,false); }
void saveSurvives() {
  char out[10]{};
  assert(::read("/saves/metro.sav",out,sizeof out)==8);
  assert(!memcmp(out,"KEEPTHIS",8));
}
template <class F, class Check> unsigned cuts(F operation, Check verify) {
  const auto saved=nor;
  const auto t=timer;
  reset();
  unsigned variants=0;
  // Include first, middle and last bit-level outcomes within each program or erase.
  for (int n=1;n<80;++n) {
    for(int stage=0;stage<3;++stage) {
      assert(lfs_unmount(&fs)==0);nor=saved;assert(lfs_mount(&fs,&cfg)==0);
      timer=t;cutAction=n;tear=stage;calls=0;
      operation();
      if(calls<n) { reset(); return variants; }
      ++variants;
      reset();verify();saveSurvives();
    }
  }
  assert(false); return 0;
}
void run() {
  init();
  assert(mkdir("/saves") && ::write("/saves/metro.sav",LFS_O_CREAT,"KEEPTHIS",8));
  nvs["aid_token"]="linked";nvs["aid_token2"]="linked2";
  nvs["aid_clock"]=std::string(32,'a');nvs["aid_clock2"]=std::string(32,'b');
  start();completeMinutes(65);reset();confirm();
  auto r=home();assert(r&&r->minutes==65);
  const auto exact=r->session;
  // When reboot interrupts ACK cleanup, either the same session retries, or it is gone.
  const unsigned cutUnlink=cuts([&]{confirm(0);confirm(0,exact,exact);},[&]{
    confirm();r=home();assert(!r||(r->session==exact&&r->minutes==65));
  });
  assert(cutUnlink>0);
  confirm();confirm(0,exact,exact);assert(!home());
  start();completeMinutes(63);
  const unsigned cutAppend=cuts([]{tick(64*60000,false);},[]{
    confirm();auto r=home();assert(r&&(r->minutes==63||r->minutes==64));
  });
  assert(cutAppend>0);
  confirm();r=home();confirm(0,r->session,r->session);
  start();completeMinutes(64);
  const unsigned cutRoll=cuts([]{tick(65*60000,false);},[]{
    confirm();auto r=home();assert(r&&(r->minutes==64||r->minutes==65));
  });
  assert(cutRoll>0);
  confirm();r=home();confirm(0,r->session,r->session);
  start();completeMinutes(128);
  const unsigned cutReuse=cuts([]{tick(129*60000,false);},[]{
    confirm();auto r=home();assert(r&&(r->minutes==128||r->minutes==129));
  });
  assert(cutReuse>0);
  confirm();r=home();confirm(0,r->session,r->session);
  // Fill queue with 15 short games before a 48h session, then reboot.
  for(int i=0;i<15;++i){start();completeMinutes(1);finish();}
  start();
  const auto oldUse=lfs_fs_size(&fs);
  cost={};std::fill(wear.begin(),wear.end(),0);
  unsigned worstErase=0,worstProgram=0,eraseCheckpoints=0;
  std::vector<double> samples;
  for(unsigned i=1;i<=2880;++i){
    const auto t=std::chrono::steady_clock::now();const auto old=cost;
    tick(i*60000,false);
    samples.push_back(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-t).count());
    worstErase=std::max(worstErase,cost.erase-old.erase);
    worstProgram=std::max(worstProgram,cost.progBytes-old.progBytes);
    eraseCheckpoints+=cost.erase!=old.erase;
  }
  assert(!timer.stalled);
  std::sort(samples.begin(),samples.end());
  printf("48h/2880 checkpoints (15 older pending): %u program ops, %u bytes programmed, %u sector erases at %u checkpoints, max erase count per block %u; worst tick %u erase(s), %u bytes programmed. Host RAM flash p50 %.1f us / p99 %.1f us / max %.1f us. Not device timing.\n",
         cost.prog,cost.progBytes,cost.erase,eraseCheckpoints,*std::max_element(wear.begin(),wear.end()),
         worstErase,worstProgram,samples[1440],samples[2851],samples.back());
  printf("Filesystem live blocks: %d at start; %d after 48h.\n",oldUse,lfs_fs_size(&fs));
  reset();confirm();
  for(int i=0;i<16;++i){
    r=home();assert(r&&r->minutes==(i==15?2880:1));confirm(0,r->session,r->session);
  }
  assert(!home());saveSurvives();
  // Fill real filesystem beyond floor. Play remains possible with RAM only.
  std::vector<uint8_t> fill(912*1024,0xc0);
  assert(::write("/saves/fill",LFS_O_CREAT|LFS_O_TRUNC,fill.data(),fill.size()));
  start();assert(timer.active.file==none);completeMinutes(1);finish();
  confirm();r=home();assert(r&&r->minutes==1);
  reset();confirm();assert(!home());saveSurvives();
  assert(lfs_unmount(&fs)==0);
  printf("ok   real LittleFS 2.11: %u unlink + %u append + %u rollover power-cut cases, OTA remount, filling user volume, preserved save\n",cutUnlink,cutAppend,cutRoll+cutReuse);
}
}
int main(){arclet::playtime::run();}
