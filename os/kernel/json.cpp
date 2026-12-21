#include "kernel/json.h"

#include <stdlib.h>

namespace arclet::json {

namespace {
const Value kNull;

struct Parser {
  const char *p, *end, *start;
  std::string err;
  bool reject_duplicate_keys;

  bool fail(const char *what) {
    if (err.empty()) err = std::string(what) + " at offset " + std::to_string(p - start);
    return false;
  }
  void ws() {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
  }
  bool lit(const char *s) {
    const char *q = p;
    for (; *s; s++, q++)
      if (q >= end || *q != *s) return false;
    p = q;
    return true;
  }
  static void utf8(std::string &out, uint32_t c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += char(0xC0 | c >> 6), out += char(0x80 | (c & 0x3F));
    else if (c < 0x10000) out += char(0xE0 | c >> 12), out += char(0x80 | (c >> 6 & 0x3F)), out += char(0x80 | (c & 0x3F));
    else
      out += char(0xF0 | c >> 18), out += char(0x80 | (c >> 12 & 0x3F)), out += char(0x80 | (c >> 6 & 0x3F)),
          out += char(0x80 | (c & 0x3F));
  }
  bool hex4(uint32_t &v) {
    if (end - p < 4) return false;
    v = 0;
    for (int i = 0; i < 4; i++, p++) {
      const char c = *p;
      v <<= 4;
      if (c >= '0' && c <= '9') v |= uint32_t(c - '0');
      else if (c >= 'a' && c <= 'f') v |= uint32_t(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= uint32_t(c - 'A' + 10);
      else return false;
    }
    return true;
  }
  bool string(std::string &out) {
    p++;  // opening quote
    while (p < end && *p != '"') {
      const unsigned char c = static_cast<unsigned char>(*p);
      if (c < 0x20) return fail("control character in string");
      if (c != '\\') {
        out += char(c);
        p++;
        continue;
      }
      if (++p >= end) break;
      const char e = *p++;
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          uint32_t c1;
          if (!hex4(c1)) return fail("bad \\u escape");
          if (c1 >= 0xD800 && c1 < 0xDC00) {  // surrogate pair
            uint32_t c2;
            if (!lit("\\u") || !hex4(c2) || c2 < 0xDC00 || c2 > 0xDFFF) return fail("bad surrogate pair");
            c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
          }
          utf8(out, c1);
          break;
        }
        default: return fail("bad escape");
      }
    }
    if (p >= end) return fail("unterminated string");
    p++;
    return true;
  }
  bool number(Value &v) {
    const char *q = p;
    if (q < end && *q == '-') q++;
    if (q >= end || *q < '0' || *q > '9') return fail("bad number");
    while (q < end && ((*q >= '0' && *q <= '9') || *q == '.' || *q == 'e' || *q == 'E' || *q == '+' || *q == '-')) q++;
    const std::string s(p, q);
    char *stop = nullptr;
    v.unsigned_integer = s.find_first_not_of("0123456789") == std::string::npos && (s.size() == 1 || s[0] != '0');
    v.kind = Value::Number;
    v.num = strtod(s.c_str(), &stop);
    if (!stop || *stop) return fail("bad number");
    p = q;
    return true;
  }
  bool value(Value &v, int depth) {
    if (depth > 16) return fail("nested too deep");
    ws();
    if (p >= end) return fail("unexpected end");
    switch (*p) {
      case '{': {
        v.kind = Value::Object;
        p++;
        ws();
        if (p < end && *p == '}') return p++, true;
        for (;;) {
          ws();
          if (p >= end || *p != '"') return fail("expected a key");
          std::string key;
          if (!string(key)) return false;
          ws();
          if (p >= end || *p != ':') return fail("expected ':'");
          p++;
          if (reject_duplicate_keys && v.fields.count(key)) return fail("duplicate key");
          if (!value(v.fields[key], depth + 1)) return false;
          ws();
          if (p < end && *p == ',') { p++; continue; }
          if (p < end && *p == '}') return p++, true;
          return fail("expected ',' or '}'");
        }
      }
      case '[': {
        v.kind = Value::Array;
        p++;
        ws();
        if (p < end && *p == ']') return p++, true;
        for (;;) {
          v.items.emplace_back();
          if (!value(v.items.back(), depth + 1)) return false;
          ws();
          if (p < end && *p == ',') { p++; continue; }
          if (p < end && *p == ']') return p++, true;
          return fail("expected ',' or ']'");
        }
      }
      case '"': v.kind = Value::String; return string(v.str);
      case 't': if (lit("true")) return v.kind = Value::Bool, v.b = true, true; return fail("bad literal");
      case 'f': if (lit("false")) return v.kind = Value::Bool, v.b = false, true; return fail("bad literal");
      case 'n': if (lit("null")) return v.kind = Value::Null, true; return fail("bad literal");
      default: return number(v);
    }
  }
};
}  // namespace

const Value &Value::operator[](const char *key) const {
  if (kind != Object) return kNull;
  auto it = fields.find(key);
  return it == fields.end() ? kNull : it->second;
}

const Value &Value::operator[](size_t i) const { return kind == Array && i < items.size() ? items[i] : kNull; }

bool parse(const std::string &text, Value &out, std::string *err, bool reject_duplicate_keys) {
  Parser ps{text.data(), text.data() + text.size(), text.data(), {}, reject_duplicate_keys};
  out = Value{};
  bool ok = ps.value(out, 0);
  if (ok) {
    ps.ws();
    if (ps.p != ps.end) ok = ps.fail("trailing characters");
  }
  if (!ok && err) *err = ps.err;
  return ok;
}

}  // namespace arclet::json
