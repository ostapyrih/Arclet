// Included by kernel.cpp. Cloud archives are transferred in bounded chunks.
namespace cloud {
constexpr uint32_t chunkSize = identity::kCloudChunkBytes;
using File = std::unique_ptr<FILE, decltype(&fclose)>;

std::string hex(const uint8_t *p, size_t n) {
  const char *alphabet = "0123456789abcdef";
  std::string s(2*n, '0');
  for (size_t i = 0; i < n; ++i) {
    s[2*i] = alphabet[p[i]>>4];
    s[2*i+1] = alphabet[p[i]&15];
  }
  return s;
}

std::string checksum(Sha512 &sha) {
  uint8_t hash[64];
  sha.final(hash);
  return hex(hash, sizeof hash);
}

int digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

struct Save {
  std::string path, stamp, hash, prior;
  uint64_t revision = 0;
  uint32_t size = 0;
  hal::Fs *volume = nullptr;

  // open() finds the archive; step() hashes it piece by piece, so that background work
  // never holds the main task for a whole large save. The file is closed between steps.
  Sha512 sha;
  uint32_t hashed = 0;
  enum class Hash { More, Done, Failed };

  bool open(const std::string &id) {
    path = saves::directory() + "/" + id + ".sav";
    stamp = path + ".cloud";
    volume = &volumes::target(volumes::Saves, path);
    if (!volume->mounted()) return false;
    errno = 0;
    File file(volume->openRead(path.c_str()), fclose);
    if (!file && errno != ENOENT) return false;
    if (file) {
      if (fseek(file.get(), 0, SEEK_END)) return false;
      const long bytes = ftell(file.get());
      if (bytes < 6 || uint64_t(bytes) > UINT32_MAX) return false;
      size = uint32_t(bytes);
    }
    sha.init();
    std::vector<uint8_t> b;
    if (hal::fsStorage().read(stamp.c_str(), b) && b.size() > 129 && b[128] == ' ') {
      prior.assign(b.begin(), b.begin()+128);
      revision = strtoull(std::string(b.begin()+129,b.end()).c_str(), nullptr, 10);
    }
    return true;
  }

  Hash step(uint32_t limit) {
    if (!size || !hash.empty()) return Hash::Done;
    File file(volume->openRead(path.c_str()), fclose);
    if (!file || fseek(file.get(), 0, SEEK_END) || ftell(file.get()) != long(size) ||
        fseek(file.get(), long(hashed), SEEK_SET)) return Hash::Failed;
    uint8_t chunk[hal::kFileStreamChunk];
    for (uint32_t left = std::min(limit, size - hashed); left;) {
      const size_t n = std::min<size_t>(left, sizeof chunk);
      if (fread(chunk, 1, n, file.get()) != n) return Hash::Failed;
      sha.update(chunk, n);
      left -= n;
      hashed += n;
    }
    if (hashed < size) return Hash::More;
    hash = checksum(sha);
    return Hash::Done;
  }

  bool load(const std::string &id) { return open(id) && step(UINT32_MAX) == Hash::Done; }

  void mark(uint64_t version) {
    if (!version || (version == revision && hash == prior)) return;
    const auto s = hash + " " + std::to_string(version);
    hal::fsStorage().writeAtomic(stamp.c_str(), s.data(), s.size());
  }
};

struct Upload {
  Save save;
  std::string id;
  uint64_t token = 0;
  uint32_t offset = 0;

  bool build(identity::Request &q) const {
    q.game = id;
    if (!token) {
      q.action = "cloudBegin";
      q.job = save.revision;
      q.text = save.hash;
      q.cursor = save.size;
    } else if (offset < save.size) {
      q.action = "cloudPush";
      q.job = token;
      q.cursor = offset;
      const auto n = std::min(chunkSize, save.size - offset);
      std::vector<uint8_t> chunk(n);
      if (save.volume->readAt(save.path.c_str(), offset, chunk.data(), n) != int32_t(n)) return false;
      q.operation = hex(chunk.data(), n);
    } else {
      q.action = "cloudCommit";
      q.job = token;
    }
    return true;
  }

  // Returns false when the transfer is finished or should be retried later.
  bool advance(const identity::Reply &reply) {
    if (reply.status != 200 || !reply.next) return false;
    if (!token) {
      token = reply.next;
    } else if (offset < save.size) {
      const auto next = offset + std::min(chunkSize, save.size - offset);
      if (reply.next != next) return false;
      offset = next;
    } else {
      if (reply.next == token) save.mark(token);
      return false;
    }
    return true;
  }
};

uint32_t retry = 0;
std::vector<std::string> pending;
int player = -1;
Upload sent;
bool uploading() { return !sent.id.empty(); }
void complete(const identity::Reply &result, bool samePlayer) {
  if (uploading() && (!samePlayer || !sent.advance(result))) sent = {};
}

// Called by the background service. Its queue keeps these requests apart from game replies.
background::Cloud enqueue(int slot) {
  using background::Cloud;
  if (player != slot) { pending.clear(); player = slot; retry = 0; sent = {}; }
  if (!uploading()) {
    if (pending.empty()) {
      if (int32_t(hal::millis()-retry) < 0) return Cloud::Idle;
      retry = hal::millis()+60000;
      for (bool card : {false, true}) {
        auto &fs = volumes::disk(card);
        if (!fs.mounted()) continue;
        for (const auto &e : fs.list(saves::directory().c_str()))
          if (e.name.size() > 4 && e.name.substr(e.name.size()-4) == ".sav")
            pending.push_back(e.name.substr(0, e.name.size()-4));
      }
    }
    if (pending.empty()) return Cloud::Idle;
    sent.id = pending.back();
    pending.pop_back();
    if (!sent.save.open(sent.id) || !sent.save.size) {
      sent = {};
      return Cloud::Idle;
    }
  }
  if (sent.save.hash.empty()) {
    constexpr uint32_t kStepBytes = 4096;
    const auto step = sent.save.step(kStepBytes);
    if (step == Save::Hash::More) return Cloud::Preparing;
    if (step == Save::Hash::Failed || sent.save.hash == sent.save.prior) {
      sent = {};
      return Cloud::Idle;
    }
  }
  identity::Request q(identity::Op::Lobby);
  if (sent.build(q) && network::submitSync(slot, std::move(q))) return Cloud::Sent;
  sent = {};
  return Cloud::Idle;
}

bool request(const identity::Request &q, identity::Reply &r) {
  return g_host.identityCall(q, r) && r.status == 200;
}

bool uploadNow(Upload upload) {
  for (;;) {
    identity::Request q(identity::Op::Lobby);
    identity::Reply reply;
    if (!upload.build(q) || !request(q, reply)) return false;
    if (q.action == "cloudCommit") {
      if (reply.next != upload.token) return false;
      upload.save.mark(reply.next);
      return true;
    }
    if (!upload.advance(reply)) return false;
  }
}

bool download(const std::string &id, Save &local, const identity::Reply &head) {
  auto &fs = *local.volume;
  fs.mkdir(saves::directory().c_str());
  const auto temp = local.path + ".tmp";
  File stage(fs.openStage(temp.c_str()), fclose);
  if (!stage) return false;
  auto fetch = [&]() {
    identity::Request q(identity::Op::Lobby);
    q.game = id;
    q.action = "cloudPart";
    q.job = head.next;
    Sha512 sha;
    sha.init();
    for (;;) {
      identity::Reply part;
      if (!request(q, part) || part.value.size() > 2*chunkSize || part.value.size()%2) return false;
      const size_t n = part.value.size()/2;
      if (q.cursor + n > UINT32_MAX) return false;
      // Decode in place to keep only one network chunk in memory.
      for (size_t i = 0; i < n; ++i) {
        const int hi = digit(part.value[2*i]), lo = digit(part.value[2*i+1]);
        if (hi < 0 || lo < 0) return false;
        part.value[i] = char((hi<<4) | lo);
      }
      if (n && fwrite(part.value.data(), 1, n, stage.get()) != n) return false;
      sha.update(reinterpret_cast<const uint8_t *>(part.value.data()), n);
      q.cursor += n;
      if (n < chunkSize) break;
    }
    return q.cursor >= 6 && checksum(sha) == head.value;
  };
  const bool received = fetch();
  const bool closed = fclose(stage.release()) == 0;
  auto &flash = hal::fsStorage();
  const auto tag = local.path + ".sd";
  if (!received || !closed ||
      (&fs == &hal::fsCard() && !flash.exists(tag.c_str()) && !flash.writeAtomic(tag.c_str(), "1", 1)) ||
      !fs.renameFile(temp.c_str(), local.path.c_str())) {
    fs.remove(temp.c_str());
    return false;
  }
  local.hash = head.value;
  local.mark(head.next);
  return true;
}

bool before(const std::string &id) {
  retry = 0;
  pending.clear();
  sent = {};
  if (!g_host.idLinked() || !network::serviceAvailable()) return true;
  identity::Request q(identity::Op::Lobby);
  q.action = "cloudHead";
  q.game = id;
  identity::Reply head;
  if (!request(q, head) || !head.next || head.value.size() != 128) return true;
  Save local;
  if (!local.load(id)) return true;
  if (head.value == local.hash) { local.mark(head.next); return true; }
  if (!local.hash.empty()) {
    if (head.next == local.revision) return true;
    if (local.hash != local.prior) {
      g_host.hideWait();
      engine::beginGame();
      const int choice = launcher::chooseCloud(&engine::api(), g_host, id, head.code);
      engine::endGame();
      if (choice == 1) {
        local.revision = head.next;
        return uploadNow({std::move(local), id});
      }
      if (choice != 2) return false;
    }
  }
  return download(id, local, head);
}
}  // namespace cloud
