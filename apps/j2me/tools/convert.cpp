#include "tools/convert.h"

#include <string.h>

#include "cache.h"
#include "kernel/loader/sha512.h"
#include "midp/midp.h"
#include "vm/inflate.h"
#include "vm/program.h"
#include "vm/zip.h"

namespace arclet::j2me {

std::string manifestValue(const std::string &m, const std::string &key) {
  size_t pos = 0;
  while (pos < m.size()) {
    size_t e = m.find('\n', pos);
    if (e == std::string::npos) e = m.size();
    std::string line = m.substr(pos, e - pos);
    pos = e + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.compare(0, key.size() + 1, key + ":") != 0) continue;
    std::string v = line.substr(key.size() + 1);
    while (pos < m.size() && m[pos] == ' ') {  // continuation lines
      size_t e2 = m.find('\n', pos);
      if (e2 == std::string::npos) e2 = m.size();
      std::string more = m.substr(pos + 1, e2 - pos - 1);
      if (!more.empty() && more.back() == '\r') more.pop_back();
      v += more;
      pos = e2 + 1;
    }
    const size_t a = v.find_first_not_of(" \t"), b = v.find_last_not_of(" \t");
    return a == std::string::npos ? "" : v.substr(a, b - a + 1);
  }
  return "";
}

bool convertJar(const std::vector<ClassFile> &lib, const uint8_t *jar, size_t size, std::vector<uint8_t> &image,
                JarInfo &info, std::string &err) {
  Zip z;
  if (!z.open(jar, size)) {
    err = "not a jar (zip) file";
    return false;
  }
  std::vector<ClassFile> classes = lib;
  std::vector<Resource> resources;
  for (const ZipEntry &e : z.entries()) {
    if (e.name.empty() || e.name.back() == '/') continue;
    std::vector<uint8_t> data;
    if (!z.read(e, data)) {
      err = "damaged jar entry " + e.name;
      return false;
    }
    if (e.name.size() > 6 && e.name.compare(e.name.size() - 6, 6, ".class") == 0) {
      ClassFile c;
      std::string why;
      if (!parseClass(data.data(), data.size(), c, &why)) {
        err = e.name + ": " + why;
        return false;
      }
      bool dup = false;  // a game may carry its own copy of a library class: ours wins
      for (const ClassFile &l : lib)
        if (l.name == c.name) dup = true;
      if (!dup) classes.push_back(std::move(c));
    } else {
      if (e.name == "META-INF/MANIFEST.MF") {
        const std::string m(data.begin(), data.end());
        info.name = manifestValue(m, "MIDlet-Name");
        info.vendor = manifestValue(m, "MIDlet-Vendor");
        info.version = manifestValue(m, "MIDlet-Version");
      }
      int width, height;
      bool alpha;
      if (pngInfo(data.data(), uint32_t(data.size()), &width, &height, &alpha) && width * height <= 128 * 1024) {
        const size_t pixels = size_t(width) * height;
        std::vector<uint8_t> cooked(kPngResourceHeader + pixels * (alpha ? 2 : 1));
        cooked[0] = uint8_t(width);
        cooked[1] = uint8_t(width >> 8);
        cooked[2] = uint8_t(height);
        cooked[3] = uint8_t(height >> 8);
        cooked[4] = alpha;
        uint8_t *px = cooked.data() + kPngResourceHeader;
        if (pngDecode(data.data(), uint32_t(data.size()), px, alpha ? px + pixels : nullptr))
          resources.push_back({kPngResourcePrefix + e.name, std::move(cooked)});
      }
      resources.push_back({e.name, std::move(data)});
    }
  }
  return link(classes, resources, image, err);
}

std::vector<uint8_t> preparedGame(const JarInfo &info, const uint8_t *jar, size_t jar_size,
                                  const std::vector<uint8_t> &image) {
  CacheHeader header{};
  header.magic = kCacheMagic;
  header.version = kCacheVersion;
  header.image_size = uint32_t(image.size());
  header.image_crc = crc32(image.data(), image.size());
  header.jar_crc = crc32(jar, jar_size);
  if (!info.vendor.empty() && !info.name.empty()) {
    Sha512 hash;
    hash.init();
    hash.update(reinterpret_cast<const uint8_t *>(info.vendor.c_str()), info.vendor.size() + 1);
    hash.update(reinterpret_cast<const uint8_t *>(info.name.data()), info.name.size());
    uint8_t digest[64];
    hash.final(digest);
    memcpy(header.suite_id, digest, sizeof header.suite_id);
    header.has_suite_id = 1;
  }
  strncpy(header.name, info.name.c_str(), sizeof header.name - 1);
  strncpy(header.vendor, info.vendor.c_str(), sizeof header.vendor - 1);
  strncpy(header.version_str, info.version.c_str(), sizeof header.version_str - 1);
  std::vector<uint8_t> result(sizeof header + image.size());
  memcpy(result.data(), &header, sizeof header);
  memcpy(result.data() + sizeof header, image.data(), image.size());
  return result;
}

}  // namespace arclet::j2me
