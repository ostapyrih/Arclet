// Runs a Java program on our VM: j2me_run <library classes dir> <program classes dir> <main class>
// (host tool for the tests; prints what the program prints).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>

#include "vm/classfile.h"
#include "vm/vm.h"

using namespace arclet::j2me;

static bool loadDir(const std::string &dir, std::vector<ClassFile> &out) {
  for (const auto &e : std::filesystem::recursive_directory_iterator(dir)) {
    if (e.path().extension() != ".class") continue;
    std::ifstream f(e.path(), std::ios::binary);
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    ClassFile c;
    std::string err;
    if (!parseClass(b.data(), b.size(), c, &err)) {
      fprintf(stderr, "%s: %s\n", e.path().c_str(), err.c_str());
      return false;
    }
    out.push_back(std::move(c));
  }
  return true;
}

static uint32_t millis() {
  using namespace std::chrono;
  return uint32_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

int main(int argc, char **argv) {
  if (argc < 4) return 2;
  std::vector<ClassFile> classes;
  if (!loadDir(argv[1], classes) || !loadDir(argv[2], classes)) return 2;
  std::vector<uint8_t> image;
  std::string err;
  if (!link(classes, {}, image, err)) {
    fprintf(stderr, "link: %s\n", err.c_str());
    return 2;
  }
  // The VM reads the image in place, as it would from flash: keep it in its own buffer.
  std::vector<uint32_t> aligned((image.size() + 3) / 4);
  memcpy(aligned.data(), image.data(), image.size());
  Program p;
  if (!p.open(reinterpret_cast<const uint8_t *>(aligned.data()), image.size())) {
    fprintf(stderr, "bad image\n");
    return 2;
  }
  if (getenv("J2ME_IMAGE_SIZE")) fprintf(stderr, "image %zu bytes\n", image.size());
  Host h;
  h.millis = millis;
  h.unix_time_ms = [] {
    using namespace std::chrono;
    return int64_t(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
  };
  h.idle = [](uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
  h.out = [](int fd, uint8_t b) { fputc(b, fd == 2 ? stderr : stdout); };
  Vm::Options o;
  if (argc > 4) o.heap_bytes = uint32_t(atoi(argv[4])) * 1024;
  if (argc > 5) {  // the heap in N unequal pieces, as on a chip with split RAM
    const int n = atoi(argv[5]);
    uint32_t left = o.heap_bytes;
    for (int i = 0; i < n; i++) {
      const uint32_t size = i == n - 1 ? left : left / uint32_t(n - i) + uint32_t(i * 1000);
      o.chunks.push_back({static_cast<uint8_t *>(malloc(size)), size});
      left -= size;
    }
  }
  Vm vm(p, h, o);
  if (!vm.ready()) {
    fprintf(stderr, "vm: not ready\n");
    return 2;
  }
  std::string main_class = argv[3];
  for (char &c : main_class)
    if (c == '.') c = '/';
  const int code = vm.runMain(main_class);
  fflush(stdout);
  return code;
}
