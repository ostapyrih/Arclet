// Included by kernel.cpp. Only the OS handles whole saves and account credentials.
namespace cloud {
std::string hex(const uint8_t *p,size_t n) {
  const char *alphabet="0123456789abcdef";
  std::string s(2*n,'0');
  for(size_t i=0;i<n;++i) {
    s[2*i]=alphabet[p[i]>>4];
    s[2*i+1]=alphabet[p[i]&15];
  }
  return s;
}
std::string checksum(const std::vector<uint8_t> &data) {
  Sha512 sha;
  uint8_t hash[64];
  sha.init();
  sha.update(data.data(),data.size());
  sha.final(hash);
  return hex(hash,sizeof hash);
}

struct Save {
  std::string path, stamp, hash, prior;
  uint64_t revision=0;
  std::vector<uint8_t> data;
  bool load(const std::string &id) {
    path=saves::directory()+"/"+id+".sav";
    stamp=path+".cloud";
    auto &fs=volumes::target(volumes::Saves,path);
    if (!fs.mounted()) return false;
    if (fs.exists(path.c_str())) {
      if (!fs.read(path.c_str(),data) || data.size()<6 || data.size()>13027) return false;
      hash=checksum(data);
    }
    std::vector<uint8_t> b;
    if (hal::fsStorage().read(stamp.c_str(),b) && b.size()>129 && b[128]==' ') {
      prior.assign(b.begin(),b.begin()+128);
      revision=strtoull(std::string(b.begin()+129,b.end()).c_str(),nullptr,10);
    }
    return true;
  }
  void mark(uint64_t version) {
    if (!version || (version==revision && hash==prior)) return;
    auto s=hash+" "+std::to_string(version);
    hal::fsStorage().writeAtomic(stamp.c_str(),s.data(),s.size());
  }
  identity::Request upload(const std::string &id) const {
    identity::Request q(identity::Op::Lobby);
    q.action="cloudPut"; q.game=id; q.text=hash; q.job=revision;
    q.operation=hex(data.data(),data.size());
    return q;
  }
};

uint32_t retry=0;
std::vector<std::string> pending;
int player=-1;
Save sent;
void complete(uint64_t version) {sent.mark(version);}

// Use the companion queue so retries never block input or consume game replies.
bool enqueue(int slot) {
  if (player!=slot) { pending.clear(); player=slot; retry=0; }
  if (pending.empty()) {
    if (int32_t(hal::millis()-retry)<0) return false;
    retry=hal::millis()+60000;
    for (bool card:{false,true}) {
      auto &fs=volumes::disk(card);
      if (!fs.mounted()) continue;
      for (const auto &e:fs.list(saves::directory().c_str())) {
        if (e.name.size()>4 && e.name.substr(e.name.size()-4)==".sav")
          pending.push_back(e.name.substr(0,e.name.size()-4));
      }
    }
  }
  if (pending.empty()) return false;
  auto id=pending.back();
  pending.pop_back();
  sent={};
  if (!sent.load(id) || sent.hash.empty() || sent.hash==sent.prior) {
    sent={};
    return false;
  }
  auto q=sent.upload(id);
  std::vector<uint8_t>().swap(sent.data);
  return network::submitSync(slot,std::move(q));
}

bool request(const identity::Request &q,identity::Reply &r) {
  if (!g_host.idSubmit(q)) return false;
  while (!g_host.idTake(r)) hal::delayMs(10);
  return r.status==200;
}
bool before(const std::string &id) {
  retry=0;
  pending.clear();
  if (!g_host.idLinked() || !network::serviceAvailable()) return true;
  Save local;
  if (!local.load(id)) return true;
  identity::Request q(identity::Op::Lobby);
  q.action="cloudHead"; q.game=id;
  identity::Reply head;
  if (!request(q,head) || !head.next || head.value.size()!=128) return true;
  if (head.value==local.hash) {local.mark(head.next);return true;}
  if (!local.hash.empty()) {
    if (head.next==local.revision) return true;
    if (local.hash!=local.prior) {
      engine::beginGame();
      int choice=launcher::chooseCloud(&engine::api(),g_host,id,head.code);
      engine::endGame();
      if (choice==1) {
        local.revision=head.next;
        identity::Reply put;
        if (!request(local.upload(id),put)) return false;
        local.mark(put.next);
        return true;
      }
      if (choice!=2) return false;
    }
  }
  q.action="cloudPart"; q.job=head.next;
  local.data.clear();
  for (;;) {
    q.cursor=local.data.size();
    identity::Reply part;
    if (!request(q,part) || part.value.size()>1024 || part.value.size()%2) return false;
    for (size_t i=0;i<part.value.size();i+=2)
      local.data.push_back(strtoul(part.value.substr(i,2).c_str(),nullptr,16));
    if (local.data.size()>13027) return false;
    if (part.value.size()<1024) break;
  }
  if (local.data.size()<6 || checksum(local.data)!=head.value) return false;
  auto &fs=volumes::target(volumes::Saves,local.path);
  fs.mkdir(saves::directory().c_str());
  auto &flash=hal::fsStorage();
  if (&fs==&hal::fsCard() && !flash.writeAtomic((local.path+".sd").c_str(),"1",1)) return false;
  if (!fs.writeAtomic(local.path.c_str(),local.data.data(),local.data.size())) return false;
  local.hash=head.value;
  local.mark(head.next);
  return true;
}
}
