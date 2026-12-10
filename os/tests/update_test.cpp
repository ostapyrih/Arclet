// Host test for the firmware manifest: JSON reader, signature, board / layout /
// version checks, and that the image hash the console computes matches the release tool.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "hal/hal.h"
#include "kernel/json.h"
#include "kernel/loader/sha512.h"
#include "kernel/update/manifest.h"

namespace arclet::hal {  // the loader links against these; the manifest check never calls them
Arch arch() { return kArchXtensaEsp32; }
void *allocExec(size_t n) { return malloc(n); }
void writeExec(void *d, const void *s, size_t n) { memcpy(d, s, n); }
uint32_t readExecWord(const void *at) { return *static_cast<const uint32_t *>(at); }
void freeExec(void *p) { free(p); }
void *allocData(size_t n) { return malloc(n); }
void freeMem(void *p) { free(p); }
MemInfo memInfo() { return MemInfo{200000, 200000, 100000, 0}; }
}  // namespace arclet::hal

using namespace arclet;
static int fails = 0;

static void expect(bool ok, const char *what) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  fails += !ok;
}

static std::vector<uint8_t> readFile(const char *path) {
  std::vector<uint8_t> b;
  FILE *f = fopen(path, "rb");
  if (!f) return b;
  uint8_t buf[4096];
  for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) b.insert(b.end(), buf, buf + n);
  fclose(f);
  return b;
}

static void jsonTests() {
  json::Value v;
  expect(json::parse(R"({"a": [1, 2.5, -3e2], "s": "x\"ї😀", "t": true, "n": null, "o": {}})", v) &&
             v["a"][1].asNumber() == 2.5 && v["a"][2].asNumber() == -300 && v["s"].asString() == "x\"ї\xF0\x9F\x98\x80" &&
             v["t"].b && v["n"].isNull() && v["o"].kind == json::Value::Object,
         "json: values, escapes, surrogate pairs");
  expect(v["missing"]["deeper"][3].isNull(), "json: missing fields read as null");
  std::string err;
  expect(!json::parse("{\"a\": 1,}", v, &err) && !err.empty(), "json: trailing comma refused");
  expect(!json::parse("[1] x", v), "json: trailing text refused");
  expect(!json::parse("\"abc", v), "json: unterminated string refused");
  expect(!json::parse(std::string(40, '[') + std::string(40, ']'), v), "json: deep nesting refused");
  expect(update::parseVersion("1.2.3") == 0x010203 && !update::parseVersion("1.2") && !update::parseVersion("1.2.3x") &&
             update::versionText(0x000a01) == "0.10.1",
         "versions");
  expect(update::resolveUrl("https://h/r/download/v1/firmware.json", "fw.bin") == "https://h/r/download/v1/fw.bin" &&
             update::resolveUrl("http://a/b.json", "https://c/d.bin") == "https://c/d.bin",
         "relative image urls");
}

// usage: update_test <name> <firmware.json> <sig> <board> <partitions> <current version> <expected Check> [image.bin] ...
int main(int argc, char **argv) {
  jsonTests();
  for (int i = 1; i + 7 < argc; i += 8) {
    const char *name = argv[i];
    const std::vector<uint8_t> js = readFile(argv[i + 1]), sig = readFile(argv[i + 2]);
    update::Release r;
    const update::Check c = update::checkManifest(std::string(js.begin(), js.end()), sig,
                                                  "http://host/rel/firmware.json", argv[i + 3], argv[i + 4],
                                                  update::parseVersion(argv[i + 5]), r);
    bool ok = int(c) == atoi(argv[i + 6]);
    if (ok && c == update::Check::Ok && strcmp(argv[i + 7], "-")) {
      const std::vector<uint8_t> img = readFile(argv[i + 7]);
      Sha512 h;
      uint8_t d[64];
      h.init();
      for (size_t off = 0; off < img.size(); off += 1000) h.update(img.data() + off, img.size() - off < 1000 ? img.size() - off : 1000);
      h.final(d);
      ok = img.size() == r.size && !memcmp(d, r.sha512, 64) && r.url.rfind("http://host/rel/", 0) == 0;
    }
    char what[200];
    snprintf(what, sizeof what, "manifest %s: %s%s%s", name, update::checkName(c), r.signer.empty() ? "" : ", signer ",
             r.signer.c_str());
    expect(ok, what);
  }
  return fails ? 1 : 0;
}
