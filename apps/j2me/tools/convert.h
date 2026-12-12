// A jar -> a linked image (program.h): the game's classes linked together with the system
// library, and every other file of the jar (images, levels, the manifest) kept as a resource.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "vm/classfile.h"

namespace arclet::j2me {

struct JarInfo {
  std::string name;    // MIDlet-Name
  std::string vendor;  // MIDlet-Vendor
  std::string version; // MIDlet-Version
};

// lib: the parsed library classes (copied, the linker rewrites them).
bool convertJar(const std::vector<ClassFile> &lib, const uint8_t *jar, size_t size, std::vector<uint8_t> &image,
                JarInfo &info, std::string &err);

// "Key: value" lines of a manifest (continuations joined).
std::string manifestValue(const std::string &manifest, const std::string &key);

// Without the padding before the image; shared by the USB and browser converters.
std::vector<uint8_t> preparedGame(const JarInfo &info, const uint8_t *jar, size_t jar_size,
                                  const std::vector<uint8_t> &image);

}  // namespace arclet::j2me
