// Host test for the J2ME jar reader and class parser (apps/j2me/vm).
// Arguments: a deflated jar, the same jar stored, and a folder of raw DEFLATE vectors
// (<name>.deflate + <name>.raw) made by run_j2me.py.
#include <stdio.h>

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "vm/classfile.h"
#include "vm/inflate.h"
#include "vm/zip.h"

using namespace arclet::j2me;

static int g_fail = 0;
#define CHECK(c)                                              \
  do {                                                        \
    if (c) printf("ok   %s\n", #c);                           \
    else { printf("FAIL %s (line %d)\n", #c, __LINE__); g_fail++; } \
  } while (0)

static std::vector<uint8_t> load(const std::string &path) {
  std::ifstream f(path, std::ios::binary);
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

static const Member *method(const ClassFile &c, const char *name) {
  for (const auto &m : c.methods)
    if (m.name == name) return &m;
  return nullptr;
}

static void testJar(const std::string &path, bool expect_deflated) {
  printf("-- %s\n", path.c_str());
  const std::vector<uint8_t> data = load(path);
  Zip z;
  CHECK(z.open(data.data(), data.size()));
  bool deflated = false;
  int classes = 0;
  for (const auto &e : z.entries()) {
    std::vector<uint8_t> out;
    if (!z.read(e, out)) {
      printf("FAIL read %s\n", e.name.c_str());
      g_fail++;
      continue;
    }
    if (e.method == 8) deflated = true;
    if (e.name.size() > 6 && e.name.compare(e.name.size() - 6, 6, ".class") == 0) {
      ClassFile c;
      std::string err;
      if (!parseClass(out.data(), out.size(), c, &err)) {
        printf("FAIL parse %s: %s\n", e.name.c_str(), err.c_str());
        g_fail++;
      }
      classes++;
    }
  }
  CHECK(deflated == expect_deflated);
  CHECK(classes == 2);
  CHECK(z.find("META-INF/MANIFEST.MF") != nullptr);

  std::vector<uint8_t> bytes;
  const ZipEntry *e = z.find("demo/Hello.class");
  CHECK(e && z.read(*e, bytes));
  ClassFile c;
  CHECK(parseClass(bytes.data(), bytes.size(), c));
  CHECK(c.name == "demo/Hello");
  CHECK(c.super == "java/lang/Object");
  CHECK(c.interfaces.size() == 1 && c.interfaces[0] == "java/lang/Runnable");
  CHECK(c.fields.size() == 7);
  const Member *run = method(c, "run");
  CHECK(run && run->has_code && run->handlers.size() >= 2);
  CHECK(method(c, "<clinit>") != nullptr);
  const Member *sum = method(c, "sum");
  CHECK(sum && (sum->flags & ACC_STATIC) && sum->desc == "(I)I");
  bool answer = false, big = false;
  for (const auto &f : c.fields) {
    if (f.name == "ANSWER") answer = f.constant && c.cp[f.constant].tag == CP_INTEGER && c.cp[f.constant].a == 42;
    if (f.name == "BIG")
      big = f.constant && c.cp[f.constant].tag == CP_LONG &&
            ((uint64_t(c.cp[f.constant].a) << 32) | c.cp[f.constant].b) == 1234567890123ull;
  }
  CHECK(answer);
  CHECK(big);

  // A cut class must be refused, not read past its end.
  bool all_refused = true;
  for (size_t n = 0; n + 1 < bytes.size(); n += 7) {
    ClassFile t;
    if (parseClass(bytes.data(), n, t)) all_refused = false;
  }
  CHECK(all_refused);
}

static void testVectors(const std::string &dir) {
  const char *names[] = {"empty", "short", "text", "random", "repeat", "stored"};
  for (const char *n : names) {
    const std::vector<uint8_t> in = load(dir + "/" + n + ".deflate"), raw = load(dir + "/" + n + ".raw");
    std::vector<uint8_t> out(raw.size());
    const bool ok = inflate(in.data(), in.size(), out.data(), out.size()) && out == raw;
    printf("%s inflate %s (%zu -> %zu bytes)\n", ok ? "ok  " : "FAIL", n, in.size(), raw.size());
    if (!ok) g_fail++;
    // a wrong expected size or a cut stream must fail
    if (!raw.empty()) {
      std::vector<uint8_t> big(raw.size() + 1);
      if (inflate(in.data(), in.size(), big.data(), big.size())) { printf("FAIL size check %s\n", n); g_fail++; }
      if (inflate(in.data(), in.size() / 2, out.data(), out.size())) { printf("FAIL cut check %s\n", n); g_fail++; }
    }
  }
  const uint8_t abc[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  CHECK(crc32(abc, 9) == 0xCBF43926u);
}

int main(int argc, char **argv) {
  if (argc < 4) return 2;
  testJar(argv[1], true);
  testJar(argv[2], false);
  testVectors(argv[3]);
  printf(g_fail ? "%d FAILED\n" : "all ok\n", g_fail);
  return g_fail ? 1 : 0;
}
