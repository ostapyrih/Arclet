// Runs a MIDP jar on our VM on the computer, as the console would:
//   j2me_midp <library classes dir> <game.jar> [options]
//     --size WxH      screen (default 128x64, the mono console)
//     --color         a colour display (default mono)
//     --ms N          stop after N ms (HOME), default 3000
//     --keys SCRIPT   "ms:+B,ms:-B,..." press (+) / release (-) button B (U D L R A B X Y S=START E=SELECT)
//     --shot FILE     the last frame as PNG, 4x: mono dithered, or colour
//     --image FILE    also write the linked image
//     --save FILE     keep MIDP RecordStore data here across invocations
//     --heap KB       Java heap size (default 96 KB)
//     --profile       report method time, allocations and Java heap statistics
// Prints what the game prints; the exit code is the VM's.
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>

#include "engine/fonts.h"
#include "midp/midp.h"
#include "tools/convert.h"
#include "vm/inflate.h"
#include "vm/vm.h"

using namespace arclet::j2me;

namespace {

void profileLog(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vfprintf(stderr, format, args);
  va_end(args);
}

std::vector<uint8_t> readFile(const std::string &p) {
  std::ifstream f(p, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}

uint32_t t0;
uint32_t now() {
  using namespace std::chrono;
  return uint32_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count()) - t0;
}

struct KeyEvent {
  uint32_t at;
  int bit;
  bool down;
};
std::deque<KeyEvent> g_script;
uint32_t g_held = 0, g_stop_ms = 3000;
std::deque<int> g_events;
std::vector<uint8_t> g_frame;
int g_fw = 0, g_fh = 0, g_frames = 0;
bool g_color = false;
std::string g_save;
std::vector<uint8_t> g_rms;

void pump() {
  while (!g_script.empty() && g_script.front().at <= now()) {
    const KeyEvent e = g_script.front();
    g_script.pop_front();
    if (e.down) g_held |= 1u << e.bit;
    else g_held &= ~(1u << e.bit);
    g_events.push_back((e.down ? 1 : 2) << 16 | e.bit);
  }
}

void writePng(const std::string &path, const std::vector<uint8_t> &rgb, int w, int h) {
  std::vector<uint8_t> raw;
  for (int y = 0; y < h; y++) {
    raw.push_back(0);
    raw.insert(raw.end(), rgb.begin() + size_t(y) * w * 3, rgb.begin() + size_t(y + 1) * w * 3);
  }
  std::vector<uint8_t> z = {0x78, 0x01};
  for (size_t i = 0; i < raw.size(); i += 65535) {  // stored deflate blocks
    const size_t n = std::min<size_t>(65535, raw.size() - i);
    z.push_back(i + n == raw.size());
    z.push_back(uint8_t(n));
    z.push_back(uint8_t(n >> 8));
    z.push_back(uint8_t(~n));
    z.push_back(uint8_t(~n >> 8));
    z.insert(z.end(), raw.begin() + i, raw.begin() + i + n);
  }
  uint32_t a = 1, b = 0;
  for (uint8_t c : raw) a = (a + c) % 65521, b = (b + a) % 65521;
  const uint32_t ad = b << 16 | a;
  for (int s = 24; s >= 0; s -= 8) z.push_back(uint8_t(ad >> s));
  std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
  auto chunk = [&](const char *type, const std::vector<uint8_t> &d) {
    const uint32_t n = uint32_t(d.size());
    for (int s = 24; s >= 0; s -= 8) out.push_back(uint8_t(n >> s));
    std::vector<uint8_t> td(type, type + 4);
    td.insert(td.end(), d.begin(), d.end());
    out.insert(out.end(), td.begin(), td.end());
    const uint32_t c = crc32(td.data(), td.size());
    for (int s = 24; s >= 0; s -= 8) out.push_back(uint8_t(c >> s));
  };
  std::vector<uint8_t> ihdr;
  for (uint32_t v : {uint32_t(w), uint32_t(h)})
    for (int s = 24; s >= 0; s -= 8) ihdr.push_back(uint8_t(v >> s));
  ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
  chunk("IHDR", ihdr);
  chunk("IDAT", z);
  chunk("IEND", {});
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(out.data()), std::streamsize(out.size()));
}

}  // namespace

int main(int argc, char **argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: j2me_midp <lib classes dir> <game.jar> [options]\n");
    return 2;
  }
  int sw = 0, sh = 0;
  uint32_t heap = 96;
  bool profile = false;
  std::string shot, image_out;
  for (int i = 3; i < argc; i++) {
    const std::string o = argv[i];
    const char *v = i + 1 < argc ? argv[i + 1] : "";
    if (o == "--size") sscanf(v, "%dx%d", &sw, &sh), i++;
    else if (o == "--color") g_color = true;
    else if (o == "--profile") profile = true;
    else if (o == "--ms") g_stop_ms = uint32_t(atoi(v)), i++;
    else if (o == "--shot") shot = v, i++;
    else if (o == "--image") image_out = v, i++;
    else if (o == "--save") g_save = v, i++;
    else if (o == "--heap") heap = uint32_t(atoi(v)), i++;
    else if (o == "--keys") {
      i++;
      const char *names = "UDLRABXY";
      for (const char *p = v; *p;) {
        KeyEvent e;
        e.at = uint32_t(strtoul(p, const_cast<char **>(&p), 10));
        if (*p++ != ':') break;
        e.down = *p++ == '+';
        const char k = *p++;
        e.bit = k == 'S' ? 12 : k == 'E' ? 13 : int(strchr(names, k) ? strchr(names, k) - names : 0);
        g_script.push_back(e);
        if (*p == ',') p++;
      }
    }
  }
  std::vector<ClassFile> lib;
  for (const auto &e : std::filesystem::recursive_directory_iterator(argv[1])) {
    if (e.path().extension() != ".class") continue;
    const std::vector<uint8_t> b = readFile(e.path().string());
    ClassFile c;
    std::string err;
    if (!parseClass(b.data(), b.size(), c, &err)) {
      fprintf(stderr, "%s: %s\n", e.path().c_str(), err.c_str());
      return 2;
    }
    lib.push_back(std::move(c));
  }
  const std::vector<uint8_t> jar = readFile(argv[2]);
  std::vector<uint8_t> image;
  JarInfo info;
  std::string err;
  if (!convertJar(lib, jar.data(), jar.size(), image, info, err)) {
    fprintf(stderr, "convert: %s\n", err.c_str());
    return 2;
  }
  fprintf(stderr, "'%s' by %s: image %zu bytes\n", info.name.c_str(), info.vendor.c_str(), image.size());
  if (!image_out.empty())
    std::ofstream(image_out, std::ios::binary).write(reinterpret_cast<const char *>(image.data()), std::streamsize(image.size()));
  std::vector<uint32_t> aligned((image.size() + 3) / 4);
  memcpy(aligned.data(), image.data(), image.size());
  Program p;
  if (!p.open(reinterpret_cast<const uint8_t *>(aligned.data()), image.size())) return 2;

  MidpHost mh;
  mh.color = g_color;
  if (g_color) mh.width = mh.height = 240;
  mh.configureDisplay(p);
  if (sw > 0 && sh > 0) {  // explicit logical size for simulator tests
    mh.width = sw;
    mh.height = sh;
  }
  fprintf(stderr, "Java canvas %dx%d\n", mh.width, mh.height);
  mh.font = [](int s) -> const ArcFont * {
    return s == 0 ? &arclet::engine::kFontSmall : s == 2 ? &arclet::engine::kFontLarge : &arclet::engine::kFontMain;
  };
  mh.next_event = [] {
    pump();
    if (g_events.empty()) return 0;
    const int e = g_events.front();
    g_events.pop_front();
    return e;
  };
  mh.buttons = [] {
    pump();
    return g_held;
  };
  mh.should_exit = [] { return now() >= g_stop_ms; };
  mh.present = [](const uint8_t *px, int w, int h) {
    g_frame.assign(px, px + size_t(w) * h);
    g_fw = w;
    g_fh = h;
    g_frames++;
  };
  if (!g_save.empty()) g_rms = readFile(g_save);
  mh.rms_capacity = ARC_SAVE_QUOTA;
  mh.rms_load = [](void *data, uint32_t size) -> int32_t {
    if (g_rms.size() > size) return -1;
    if (!g_rms.empty()) memcpy(data, g_rms.data(), g_rms.size());
    return int32_t(g_rms.size());
  };
  mh.rms_store = [](const void *data, uint32_t size) -> int32_t {
    const auto *bytes = static_cast<const uint8_t *>(data);
    g_rms.assign(bytes, bytes + size);
    return int32_t(size);
  };
  Host h;
  if (profile) {
    h.profileSession = [] { return 1u; };
    h.micros = [] { return uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count()); };
    h.profileLog = profileLog;
  }
  h.millis = now;
  h.idle = [](uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
  h.out = [](int fd, uint8_t b) { fputc(b, fd == 2 ? stderr : stdout); };
  Vm::Options o;
  o.heap_bytes = heap * 1024;
  o.stack_slots = 1024;
  t0 = 0;
  t0 = now();
  Vm vm(p, h, o);
  vm.user = &mh;
  if (!vm.ready()) return 2;
  const int code = vm.runMain("com/arclet/midp/Main");
  if (!g_save.empty() && !g_rms.empty()) {
    std::ofstream save(g_save, std::ios::binary);
    if (!save.write(reinterpret_cast<const char *>(g_rms.data()), std::streamsize(g_rms.size()))) return 2;
  }
  fflush(stdout);
  fprintf(stderr, "%d frames in %u ms, heap %u of %u bytes free\n", g_frames, now(), vm.heap().freeBytes(),
          vm.heap().size());
  if (!shot.empty() && g_fw) {
    const int s = 4;
    const int width = g_color ? g_fw : 128, height = g_color ? g_fh : 64;
    std::vector<uint8_t> rgb(size_t(width) * s * height * s * 3);
    uint8_t mono[1024];
    if (!g_color) rgb332ToMono(g_frame.data(), g_fw, g_fh, mono);
    for (int y = 0; y < height * s; y++)
      for (int x = 0; x < width * s; x++) {
        const int px = x / s, py = y / s;
        uint32_t c;
        if (g_color) c = rgb332ToRgb(g_frame[size_t(py) * g_fw + px]);
        else c = (px < 128 && py < 64 && (mono[(py >> 3) * 128 + px] >> (py & 7) & 1)) ? 0xE8F0FF : 0x101418;
        uint8_t *o2 = &rgb[(size_t(y) * width * s + x) * 3];
        o2[0] = uint8_t(c >> 16), o2[1] = uint8_t(c >> 8), o2[2] = uint8_t(c);
      }
    writePng(shot, rgb, width * s, height * s);
  }
  return code;
}
