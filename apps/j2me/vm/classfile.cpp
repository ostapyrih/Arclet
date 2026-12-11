#include "vm/classfile.h"

namespace arclet::j2me {

namespace {

const std::string kEmpty;

struct Reader {
  const uint8_t *p;
  size_t size, pos = 0;
  bool bad = false;

  bool need(size_t n) {
    if (bad || size - pos < n) bad = true;
    return !bad;
  }
  uint8_t u1() { return need(1) ? p[pos++] : 0; }
  uint16_t u2() {
    if (!need(2)) return 0;
    const uint16_t v = uint16_t((p[pos] << 8) | p[pos + 1]);
    pos += 2;
    return v;
  }
  uint32_t u4() {
    if (!need(4)) return 0;
    const uint32_t v = (uint32_t(p[pos]) << 24) | (uint32_t(p[pos + 1]) << 16) | (uint32_t(p[pos + 2]) << 8) | p[pos + 3];
    pos += 4;
    return v;
  }
  void skip(size_t n) {
    if (need(n)) pos += n;
  }
};

bool fail(std::string *err, const char *why) {
  if (err) *err = why;
  return false;
}

bool readMember(Reader &r, const ClassFile &c, Member &m, bool method) {
  m.flags = r.u2();
  m.name = c.utf8(r.u2());
  m.desc = c.utf8(r.u2());
  const uint16_t attrs = r.u2();
  for (uint16_t i = 0; i < attrs && !r.bad; i++) {
    const std::string &an = c.utf8(r.u2());
    const uint32_t len = r.u4();
    const size_t end = r.pos + len;
    if (!r.need(len)) return false;
    if (!method && an == "ConstantValue") {
      m.constant = r.u2();
    } else if (method && an == "Code") {
      m.has_code = true;
      m.max_stack = r.u2();
      m.max_locals = r.u2();
      const uint32_t n = r.u4();
      if (!r.need(n)) return false;
      m.code.assign(r.p + r.pos, r.p + r.pos + n);
      r.pos += n;
      const uint16_t nh = r.u2();
      for (uint16_t k = 0; k < nh; k++) {
        Handler h;
        h.start = r.u2();
        h.end = r.u2();
        h.handler = r.u2();
        h.type = r.u2();
        m.handlers.push_back(h);
      }
      // the Code attribute's own attributes (LineNumberTable, StackMap...) are skipped below
    }
    if (r.bad || r.pos > end) return false;
    r.pos = end;
  }
  return !r.bad && !m.name.empty() && !m.desc.empty();
}

}  // namespace

const std::string &ClassFile::utf8(uint32_t i) const {
  return i < cp.size() && cp[i].tag == CP_UTF8 ? cp[i].utf8 : kEmpty;
}

const std::string &ClassFile::className(uint32_t i) const {
  return i < cp.size() && cp[i].tag == CP_CLASS ? utf8(cp[i].a) : kEmpty;
}

bool parseClass(const uint8_t *data, size_t size, ClassFile &c, std::string *err) {
  Reader r{data, size};
  if (r.u4() != 0xCAFEBABE) return fail(err, "not a class file");
  c.minor = r.u2();
  c.major = r.u2();
  if (c.major < 45 || c.major > 52) return fail(err, "unsupported class version");
  const uint16_t n = r.u2();
  c.cp.assign(n, CpEntry{});
  for (uint16_t i = 1; i < n && !r.bad; i++) {
    CpEntry &e = c.cp[i];
    e.tag = CpTag(r.u1());
    switch (e.tag) {
      case CP_UTF8: {
        const uint16_t len = r.u2();
        if (!r.need(len)) break;
        e.utf8.assign(reinterpret_cast<const char *>(r.p + r.pos), len);
        r.pos += len;
        break;
      }
      case CP_INTEGER: case CP_FLOAT: e.a = r.u4(); break;
      case CP_LONG: case CP_DOUBLE:
        e.a = r.u4();
        e.b = r.u4();
        i++;  // takes two slots
        break;
      case CP_CLASS: case CP_STRING: case CP_METHOD_TYPE: e.a = r.u2(); break;
      case CP_FIELDREF: case CP_METHODREF: case CP_IMETHODREF: case CP_NAME_AND_TYPE: case CP_INVOKE_DYNAMIC:
        e.a = r.u2();
        e.b = r.u2();
        break;
      case CP_METHOD_HANDLE:
        e.a = r.u1();
        e.b = r.u2();
        break;
      default: return fail(err, "bad constant pool tag");
    }
  }
  if (r.bad) return fail(err, "truncated constant pool");
  c.flags = r.u2();
  c.name = c.className(r.u2());
  const uint16_t super = r.u2();
  c.super = super ? c.className(super) : std::string();
  if (c.name.empty() || (super && c.super.empty())) return fail(err, "bad class name");
  const uint16_t ni = r.u2();
  for (uint16_t i = 0; i < ni && !r.bad; i++) c.interfaces.push_back(c.className(r.u2()));
  const uint16_t nf = r.u2();
  c.fields.resize(nf);
  for (auto &f : c.fields)
    if (!readMember(r, c, f, false)) return fail(err, "bad field");
  const uint16_t nm = r.u2();
  c.methods.resize(nm);
  for (auto &m : c.methods)
    if (!readMember(r, c, m, true)) return fail(err, "bad method");
  const uint16_t na = r.u2();  // class attributes (SourceFile, InnerClasses...): not needed
  for (uint16_t i = 0; i < na && !r.bad; i++) {
    r.u2();
    r.skip(r.u4());
  }
  if (r.bad || r.pos != size) return fail(err, "truncated class");
  return true;
}

}  // namespace arclet::j2me
