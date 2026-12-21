// A small JSON reader (RFC 8259) for system files: the firmware manifest, later the
// game catalog. Builds a tree; numbers are doubles; strings are UTF-8 (\uXXXX decoded).
// Portable, no exceptions.
#pragma once
#include <stdint.h>

#include <map>
#include <string>
#include <vector>

namespace arclet::json {

struct Value {
  enum Kind : uint8_t { Null, Bool, Number, String, Array, Object } kind = Null;
  bool b = false;
  bool unsigned_integer = false;  // unsigned decimal JSON token, not a coerced float
  double num = 0;
  std::string str;
  std::vector<Value> items;               // Array
  std::map<std::string, Value> fields;    // Object

  // Lookups that never fail: a missing field reads as Null.
  const Value &operator[](const char *key) const;
  const Value &operator[](size_t i) const;
  bool isNull() const { return kind == Null; }
  std::string asString(const char *fallback = "") const { return kind == String ? str : fallback; }
  double asNumber(double fallback = 0) const { return kind == Number ? num : fallback; }
};

// false on a syntax error (err says where). Nesting is limited to 16 levels.
bool parse(const std::string &text, Value &out, std::string *err = nullptr, bool reject_duplicate_keys = false);

}  // namespace arclet::json
