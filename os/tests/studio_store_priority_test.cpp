// Regression: the real Studio dispatcher, with network actions as recording
// callbacks and catalog verification boundary represented by a fixture.
#include "../kernel/network.cpp"
#include <cassert>
#include <vector>

int main() {
  using namespace arclet;
  constexpr uint8_t arch = ARC_ARCH_XTENSA_ESP32S3;
  constexpr uint32_t version = 0x000206;
  store::Catalog signedFixture;
  signedFixture.signer = "fixture already verified by catalog parser";
  auto &entry = signedFixture.games.emplace_back();
  entry.id = "store"; entry.system = true; entry.size = 123;
  entry.archs = 1u << arch;
  entry.abi_major = ARC_ABI_MAJOR; entry.abi_minor = ARC_ABI_MINOR;

  auto trace = [&](uint32_t page, std::string wanted, const store::Catalog *catalog, bool online) {
    std::vector<std::string> events;
    auto install = [&](const std::string &id) { events.emplace_back("install:" + id); };
    auto refresh = [&] { events.emplace_back("refresh"); };
    network::runStudioStoreFront(wanted, page, catalog, online, arch, version, install, refresh);
    if (!wanted.empty()) install(wanted); // worker's existing post-refresh path
    return events;
  };

  using Seq = std::vector<std::string>;
  assert(trace(0, "store", &signedFixture, true) == (Seq{"install:store", "refresh"}));
  assert(trace(0, "store", nullptr, true) == (Seq{"refresh", "install:store"}));
  assert(trace(0, "", &signedFixture, true) == Seq{"refresh"});
  assert(trace(1, "store", &signedFixture, true) == (Seq{"refresh", "install:store"}));
  assert(trace(0, "another-game", &signedFixture, true) == (Seq{"refresh", "install:another-game"}));
  assert(trace(0, "store", &signedFixture, false) == (Seq{"refresh", "install:store"}));
  entry.abi_major++;
  assert(trace(0, "store", &signedFixture, true) == (Seq{"refresh", "install:store"}));
  entry.abi_major--;
  signedFixture.signer.clear();
  assert(trace(0, "store", &signedFixture, true) == (Seq{"refresh", "install:store"}));
}
