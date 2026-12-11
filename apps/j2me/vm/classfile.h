// Java class file parser (JVM spec chapter 4), the input of the install-time converter.
// Keeps what the converter needs; StackMap, debug and annotation attributes are skipped.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace arclet::j2me {

enum CpTag : uint8_t {
  CP_NONE = 0, CP_UTF8 = 1, CP_INTEGER = 3, CP_FLOAT = 4, CP_LONG = 5, CP_DOUBLE = 6, CP_CLASS = 7,
  CP_STRING = 8, CP_FIELDREF = 9, CP_METHODREF = 10, CP_IMETHODREF = 11, CP_NAME_AND_TYPE = 12,
  CP_METHOD_HANDLE = 15, CP_METHOD_TYPE = 16, CP_INVOKE_DYNAMIC = 18,
};

enum AccessFlag : uint16_t {
  ACC_PUBLIC = 0x0001, ACC_PRIVATE = 0x0002, ACC_PROTECTED = 0x0004, ACC_STATIC = 0x0008,
  ACC_FINAL = 0x0010, ACC_SYNCHRONIZED = 0x0020, ACC_NATIVE = 0x0100, ACC_INTERFACE = 0x0200,
  ACC_ABSTRACT = 0x0400,
};

struct CpEntry {
  CpTag tag = CP_NONE;
  // Integer, Float: a = bits. Long, Double: a = high, b = low word.
  // Class, String: a = name / text (Utf8 index). Field/Method/InterfaceMethodref: a = class, b = NameAndType.
  // NameAndType: a = name, b = descriptor.
  uint32_t a = 0, b = 0;
  std::string utf8;  // modified UTF-8, as stored
};

struct Handler {
  uint16_t start, end, handler, type;  // type 0 = any (finally)
};

struct Member {
  uint16_t flags = 0;
  std::string name, desc;
  uint16_t constant = 0;  // fields: ConstantValue index, 0 = none
  // methods with code
  bool has_code = false;
  uint16_t max_stack = 0, max_locals = 0;
  std::vector<uint8_t> code;
  std::vector<Handler> handlers;
};

struct ClassFile {
  uint16_t minor = 0, major = 0, flags = 0;
  std::string name, super;  // internal form, e.g. "java/lang/Object"; super empty for Object
  std::vector<std::string> interfaces;
  std::vector<CpEntry> cp;  // index 0 unused; the slot after a Long or Double is CP_NONE
  std::vector<Member> fields, methods;

  const std::string &utf8(uint32_t i) const;   // empty if not a Utf8 entry
  const std::string &className(uint32_t i) const;  // a Class entry's name
};

// False with a reason in err on a malformed or unsupported class (major version above 52).
bool parseClass(const uint8_t *data, size_t size, ClassFile &out, std::string *err = nullptr);

}  // namespace arclet::j2me
