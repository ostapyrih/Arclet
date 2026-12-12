#include "kernel/volumes.h"
#include "kernel/dashboard.h"

#include <stdio.h>
#include <string.h>

#include <algorithm>

#include "hal/hal.h"
#include "hal/net.h"
#include "hal/storage.h"
#include "kernel/dashboard_page.h"
#include "kernel/j2me.h"
#include "kernel/library.h"

namespace arclet::dashboard {
namespace {
using hal::net::LocalRequest;
using Install = j2me_host::Install;
struct Format {
  const char *id, *label, *extension;
  bool (*matches)(const library::Game &);
  Install (*install)(uint32_t, hal::Fs::Source, void *);
};
const Format kFormats[] = {
    {"j2me", "Java ME", ".j2p,.jar", [](const library::Game &g) { return g.java; }, j2me_host::installPackage},
};

std::string origin, session;

extern const char converterJs[] asm("_binary_j2me_js_start");
extern const char converterJsEnd[] asm("_binary_j2me_js_end");
extern const char converterWasm[] asm("_binary_j2me_wasm_start");
extern const char converterWasmEnd[] asm("_binary_j2me_wasm_end");

void text(const LocalRequest &r, const char *status, const char *message) {
  r.reply(r.ctx, status, "text/plain; charset=utf-8", message, strlen(message));
}

void quoted(std::string &out, const char *s) {
  out += '"';
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') out += '\\';
    out += uint8_t(*s) < 32 ? ' ' : *s;
  }
  out += '"';
}

void list(const LocalRequest &r) {
  auto &fs = volumes::disk(volumes::prefersCard(volumes::Games));
  const auto total = fs.totalBytes();
  std::string json = "{\"total\":" + std::to_string(total) + ",\"free\":" +
                     std::to_string(total - std::min(total, fs.usedBytes())) + ",\"formats\":[";
  const char *sep = "";
  for (const auto &f : kFormats) {
    json += sep;
    json += "{\"id\":";
    quoted(json, f.id);
    json += ",\"name\":";
    quoted(json, f.label);
    json += ",\"extension\":";
    quoted(json, f.extension);
    json += '}';
    sep = ",";
  }
  json += "],\"games\":[";
  sep = "";
  for (const auto &g : library::games()) {
    for (const auto &f : kFormats) {
      if (!f.matches(g)) continue;
      json += sep;
      json += "{\"id\":";
      quoted(json, g.id.c_str());
      json += ",\"title\":";
      quoted(json, g.manifest.title_en);
      json += ",\"emulator\":";
      quoted(json, f.id);
      json += ",\"size\":" + std::to_string(g.size) + '}';
      sep = ",";
    }
  }
  json += "]}";
  r.reply(r.ctx, "200 OK", "application/json; charset=utf-8", json.data(), json.size());
}

void install(const LocalRequest &r, const char *id) {
  for (const auto &f : kFormats) {
    if (strcmp(id, f.id) != 0) continue;
    switch (f.install(r.size, r.read, r.ctx)) {
      case Install::Ok:
        library::scan();
        return text(r, "200 OK", "Installed");
      case Install::NoRoom: return text(r, "507 Insufficient Storage", "Not enough games space.");
      case Install::Invalid: return text(r, "400 Bad Request", "Invalid or incompatible game package.");
      case Install::Interrupted: return text(r, "408 Request Timeout", "Transfer interrupted.");
      case Install::WriteFailed: return text(r, "500 Internal Server Error", "Could not write the game.");
    }
  }
  text(r, "404 Not Found", "Unknown emulator.");
}

void handle(const LocalRequest &r) {
  if (strcmp(r.path, "/") == 0 && !r.post)
    return text(r, "403 Forbidden", "Scan the QR on the console or add its pairing code to the address.");
  if (strncmp(r.path, session.c_str(), session.size()) != 0)
    return text(r, "403 Forbidden", "Incorrect or expired pairing code.");
  const char *path = r.path + session.size();
  if (!r.post) {
    if (!*path || strcmp(path, "/") == 0)
      return r.reply(r.ctx, "200 OK", "text/html; charset=utf-8", kPage, sizeof kPage - 1);
    if (strcmp(path, "/api") == 0) return list(r);
    if (strcmp(path, "/j2me.js") == 0)
      return r.reply(r.ctx, "200 OK", "text/javascript", converterJs, converterJsEnd - converterJs);
    if (strcmp(path, "/j2me.wasm") == 0)
      return r.reply(r.ctx, "200 OK", "application/wasm", converterWasm, converterWasmEnd - converterWasm);
  } else if (!*r.origin || origin == r.origin) {
    if (strncmp(path, "/install/", 9) == 0) return install(r, path + 9);
    if (strncmp(path, "/remove/", 8) == 0 && r.size == 0) {
      const char *id = path + 8;
      const auto *g = library::find(id);
      if (g) {
        for (const auto &f : kFormats) {
          if (!f.matches(*g)) continue;
          const std::string stable = g->id;
          if (library::remove(stable.c_str())) return text(r, "200 OK", "Removed");
          return text(r, "409 Conflict", "This installation cannot be removed here.");
        }
      }
    }
  }
  text(r, "404 Not Found", "Not found.");
}
}  // namespace

std::string start(const std::string &ip) {
  if (ip.empty() || !hal::net::localStart(ip.c_str())) return "";
  char token[12];
  snprintf(token, sizeof token, "/%07u", unsigned(hal::random32() % 10000000u));
  origin = "http://" + ip;
  session = token;
  hal::log("[dashboard] listening at %s\n", origin.c_str());
#if ARCLET_DEV_MODE
  hal::log("[dashboard] test URL %s%s\n", origin.c_str(), session.c_str());
#endif
  return origin + session;
}

void poll() { hal::net::localPoll(handle); }

void stop() {
  hal::net::localStop();
  session.clear();
  origin.clear();
}
}  // namespace arclet::dashboard
