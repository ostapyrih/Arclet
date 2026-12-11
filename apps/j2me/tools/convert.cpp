#include "tools/convert.h"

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
      resources.push_back({e.name, std::move(data)});
    }
  }
  return link(classes, resources, image, err);
}

}  // namespace arclet::j2me
