// Thin browser entry point around the same converter as the USB installer.
#include <stdint.h>

#include "tools/convert.h"
#include "vm/zip.h"

using namespace arclet::j2me;
namespace {
std::vector<uint8_t> result;
std::string error;
}

extern "C" {
int convert_web(const uint8_t *library, size_t library_size, const uint8_t *jar, size_t jar_size) {
  result.clear();
  Zip zip;
  if (!zip.open(library, library_size)) {
    error = "The Java class library could not be opened.";
    return 0;
  }
  std::vector<ClassFile> classes;
  for (const auto &entry : zip.entries()) {
    std::vector<uint8_t> bytes;
    ClassFile c;
    if (!zip.read(entry, bytes) || !parseClass(bytes.data(), bytes.size(), c, &error)) return 0;
    classes.push_back(std::move(c));
  }
  JarInfo info;
  std::vector<uint8_t> image;
  if (!convertJar(classes, jar, jar_size, image, info, error)) return 0;
  result = preparedGame(info, jar, jar_size, image);
  return int(result.size());
}
const uint8_t *converted_web() { return result.data(); }
const char *conversion_error() { return error.c_str(); }
}
