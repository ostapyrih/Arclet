// The linker: class files -> a flat image (program.h), and the Program view over it.
#include <string.h>

#include <algorithm>
#include <map>
#include <string>
#include <tuple>

#include "vm/program.h"

namespace arclet::j2me {

namespace {

// What the linker builds before writing the image (program.h has the flat form).
struct BHandler {
  uint16_t start, end, pc;
  int32_t cls;
};
struct BMethod {
  int32_t cls = kNone;
  std::string name, desc;
  uint32_t selector = 0;
  uint16_t flags = 0, args = 0, max_locals = 0, max_stack = 0;
  char ret = 'V';
  uint32_t code = 0, code_len = 0;
  std::vector<BHandler> handlers;
  int32_t native = kNone;  // index into Built::natives
  int32_t vindex = kNone;
};
struct BClass {
  std::string name;
  int32_t super = kNone;
  uint16_t flags = 0;
  std::vector<int32_t> interfaces;
  uint32_t slots = 0;
  std::vector<uint8_t> refs;
  std::vector<uint16_t> vtable;
  std::vector<std::pair<uint32_t, uint16_t>> by_selector;
  int32_t clinit = kNone;
  char elem = 0;
  int32_t elem_class = kNone;
  std::vector<uint32_t> ldc;
  std::vector<uint32_t> constants;
};
struct BField {
  int32_t cls;
  std::string name, desc;
  uint32_t slot;
  bool is_static;
};
struct Built {
  std::vector<BClass> classes;
  std::vector<BMethod> methods;
  std::vector<BField> fields;
  std::vector<uint8_t> code;
  std::vector<std::u16string> strings;
  std::vector<std::string> selectors;
  std::vector<uint16_t> selector_args;
  uint32_t statics = 0;
  std::vector<uint8_t> static_refs;
  std::vector<uint16_t> static_owner;
  std::vector<std::string> natives;

  int32_t findMethod(int32_t cls, const std::string &name, const std::string &desc) const {
    for (size_t i = 0; i < methods.size(); i++)
      if (methods[i].cls == cls && methods[i].name == name && methods[i].desc == desc) return int32_t(i);
    return kNone;
  }
};

struct FieldRef {
  int32_t owner = kNone;
  uint32_t slot = 0;
  bool wide = false, is_static = false;
};

// Argument slots of a method descriptor, and its return type folded to V I J F D L.
uint16_t argSlots(const std::string &d, char *ret) {
  uint16_t n = 0;
  size_t i = 1;
  while (i < d.size() && d[i] != ')') {
    const char c = d[i];
    if (c == 'J' || c == 'D') n += 2;
    else n += 1;
    while (d[i] == '[') i++;
    if (d[i] == 'L') i = d.find(';', i);
    i++;
  }
  if (ret) {
    const char r = i + 1 < d.size() ? d[i + 1] : 'V';
    *ret = (r == 'Z' || r == 'B' || r == 'C' || r == 'S') ? 'I' : (r == '[' ? 'L' : r);
  }
  return n;
}

std::u16string fromMutf8(const std::string &s) {
  std::u16string out;
  for (size_t i = 0; i < s.size();) {
    const uint8_t c = uint8_t(s[i]);
    if (c < 0x80) {
      out += char16_t(c);
      i++;
    } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
      out += char16_t(((c & 0x1F) << 6) | (s[i + 1] & 0x3F));
      i += 2;
    } else if (i + 2 < s.size()) {
      out += char16_t(((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F));
      i += 3;
    } else {
      break;
    }
  }
  return out;
}

// Length of the instruction at pc (method-relative), or 0 if unknown.
size_t insnLength(const std::vector<uint8_t> &c, size_t pc) {
  static const uint8_t kLen[256] = {
      // 0x00
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 3, 2, 3, 3, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1,
      // 0x20
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1,
      // 0x40
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      // 0x60
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
      // 0x80
      1, 1, 1, 1, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 3, 3, 3, 3, 3, 3,
      // 0xA0
      3, 3, 3, 3, 3, 3, 3, 3, 3, 2, 0, 0, 1, 1, 1, 1, 1, 1, 3, 3, 3, 3, 3, 3, 3, 5, 5, 3, 2, 3, 1, 1,
      // 0xC0
      3, 3, 1, 1, 0, 4, 3, 3, 5, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  };
  const uint8_t op = c[pc];
  if (op == 0xAA || op == 0xAB) {  // tableswitch, lookupswitch
    size_t p = (pc + 4) & ~size_t(3);
    if (p + 12 > c.size()) return 0;
    auto i32 = [&](size_t at) { return int32_t((c[at] << 24) | (c[at + 1] << 16) | (c[at + 2] << 8) | c[at + 3]); };
    if (op == 0xAA) {
      const int32_t lo = i32(p + 4), hi = i32(p + 8);
      if (hi < lo) return 0;
      return p + 12 + size_t(hi - lo + 1) * 4 - pc;
    }
    const int32_t n = i32(p + 4);
    if (n < 0) return 0;
    return p + 8 + size_t(n) * 8 - pc;
  }
  if (op == 0xC4) return pc + 1 < c.size() && c[pc + 1] == 0x84 ? 6 : 4;  // wide
  return kLen[op];
}

class Linker {
 public:
  Linker(std::vector<ClassFile> &files, Built &p, std::string &err) : files_(files), p_(p), err_(err) {}

  bool run() {
    for (size_t i = 0; i < files_.size(); i++) by_name_[files_[i].name] = int32_t(i);
    for (size_t i = 0; i < files_.size(); i++)
      if (defineClass(files_[i].name) == kNone) return false;
    for (const char *n : {"[Z", "[C", "[F", "[D", "[B", "[S", "[I", "[J"})
      if (arrayClass(n) == kNone) return false;
    for (size_t i = 0; i < files_.size(); i++)
      if (!linkCode(int32_t(i))) return false;
    p_.selector_args.resize(p_.selectors.size());
    for (size_t i = 0; i < p_.selectors.size(); i++) {
      const std::string &s = p_.selectors[i];
      p_.selector_args[i] = uint16_t(argSlots(s.substr(s.find('(')), nullptr) + 1);
    }
    return true;
  }

 private:
  std::vector<ClassFile> &files_;
  Built &p_;
  std::string &err_;
  std::map<std::string, int32_t> by_name_;       // class file number
  std::map<std::string, int32_t> classes_;       // linked class number
  std::map<std::string, uint32_t> selectors_;
  std::map<std::tuple<int32_t, std::string, std::string>, FieldRef> fields_;  // (class, name, descriptor)
  std::vector<std::string> defining_;            // cycle check

  bool fail(const std::string &why) {
    err_ = why;
    return false;
  }
  int32_t failN(const std::string &why) {
    err_ = why;
    return kNone;
  }

  uint32_t selector(const std::string &name, const std::string &desc) {
    const std::string key = name + desc;
    auto it = selectors_.find(key);
    if (it != selectors_.end()) return it->second;
    const uint32_t n = uint32_t(p_.selectors.size());
    p_.selectors.push_back(key);
    selectors_[key] = n;
    return n;
  }

  int32_t classByName(const std::string &name) {
    if (!name.empty() && name[0] == '[') return arrayClass(name);
    auto it = classes_.find(name);
    if (it != classes_.end()) return it->second;
    return defineClass(name);
  }

  int32_t arrayClass(const std::string &name) {
    auto it = classes_.find(name);
    if (it != classes_.end()) return it->second;
    const int32_t object = classByName("java/lang/Object");
    if (object == kNone) return kNone;
    BClass a;
    a.name = name;
    a.super = object;
    a.flags = ACC_PUBLIC | ACC_FINAL;
    a.vtable = p_.classes[object].vtable;
    a.by_selector = p_.classes[object].by_selector;
    const char e = name.size() > 1 ? name[1] : 0;
    if (e == 'L' || e == '[') {
      a.elem = 'L';
      const std::string inner = e == 'L' ? name.substr(2, name.size() - 3) : name.substr(1);
      a.elem_class = classByName(inner);
      if (a.elem_class == kNone) return kNone;
    } else if (strchr("ZBCSIJFD", e) && e) {
      a.elem = e;
    } else {
      return failN("bad array type " + name);
    }
    const int32_t n = int32_t(p_.classes.size());
    p_.classes.push_back(std::move(a));
    classes_[name] = n;
    return n;
  }

  // Lays out one class (after its super and interfaces) and registers its methods.
  int32_t defineClass(const std::string &name) {
    auto done = classes_.find(name);
    if (done != classes_.end()) return done->second;
    auto f = by_name_.find(name);
    if (f == by_name_.end()) return failN("no class " + name);
    if (std::find(defining_.begin(), defining_.end(), name) != defining_.end()) return failN("class cycle at " + name);
    defining_.push_back(name);
    const ClassFile &cf = files_[f->second];

    BClass c;
    c.name = name;
    c.flags = cf.flags;
    if (!cf.super.empty()) {
      c.super = classByName(cf.super);
      if (c.super == kNone) return kNone;
      const BClass &s = p_.classes[c.super];
      c.slots = s.slots;
      c.refs = s.refs;
      c.vtable = s.vtable;
      c.interfaces = s.interfaces;
    }
    for (const std::string &in : cf.interfaces) {
      const int32_t i = classByName(in);
      if (i == kNone) return kNone;
      std::vector<int32_t> add = p_.classes[i].interfaces;
      add.push_back(i);
      for (int32_t k : add)
        if (std::find(c.interfaces.begin(), c.interfaces.end(), k) == c.interfaces.end()) c.interfaces.push_back(k);
    }
    const int32_t id = int32_t(p_.classes.size());
    p_.classes.push_back(std::move(c));
    classes_[name] = id;
    defining_.pop_back();

    // Fields
    for (const Member &m : cf.fields) {
      FieldRef r;
      r.owner = id;
      r.wide = m.desc == "J" || m.desc == "D";
      r.is_static = m.flags & ACC_STATIC;
      const bool ref = m.desc[0] == 'L' || m.desc[0] == '[';
      BClass &cl = p_.classes[id];
      if (r.is_static) {
        r.slot = p_.statics;
        for (int k = 0; k < (r.wide ? 2 : 1); k++) {
          p_.static_refs.push_back(ref);
          p_.static_owner.push_back(uint16_t(id));
        }
        p_.statics += r.wide ? 2 : 1;
        if (m.constant && m.constant < cf.cp.size()) {
          const CpEntry &e = cf.cp[m.constant];
          uint32_t a = e.a, b = e.b;
          if (e.tag == CP_STRING) a = stringNumber(cf.utf8(e.a));
          cl.constants.insert(cl.constants.end(), {r.slot, uint32_t(e.tag), a, b});
        }
      } else {
        r.slot = cl.slots;
        for (int k = 0; k < (r.wide ? 2 : 1); k++) cl.refs.push_back(ref);
        cl.slots += r.wide ? 2 : 1;
      }
      fields_[{id, m.name, m.desc}] = r;
      p_.fields.push_back({id, m.name, m.desc, r.slot, r.is_static});
    }

    // Methods and the vtable
    for (const Member &m : cf.methods) {
      BMethod me;
      me.cls = id;
      me.name = m.name;
      me.desc = m.desc;
      me.selector = selector(m.name, m.desc);
      me.flags = m.flags;
      me.args = uint16_t(argSlots(m.desc, &me.ret) + ((m.flags & ACC_STATIC) ? 0 : 1));
      me.max_locals = m.max_locals;
      me.max_stack = m.max_stack;
      if (m.flags & ACC_NATIVE) {  // resolved by name when the VM starts
        me.native = int32_t(p_.natives.size());
        p_.natives.push_back(name + "." + m.name + m.desc);
      }
      const int32_t mid = int32_t(p_.methods.size());
      BClass &cl = p_.classes[id];
      if (m.name == "<clinit>") cl.clinit = mid;
      const bool is_virtual = !(m.flags & (ACC_STATIC | ACC_PRIVATE)) && m.name[0] != '<';
      if (is_virtual && !(cf.flags & ACC_INTERFACE)) {
        int32_t slot = kNone;
        for (size_t v = 0; v < cl.vtable.size(); v++)
          if (p_.methods[cl.vtable[v]].selector == me.selector) slot = int32_t(v);
        if (slot == kNone) {
          slot = int32_t(cl.vtable.size());
          cl.vtable.push_back(0);
        }
        cl.vtable[slot] = uint16_t(mid);
        me.vindex = slot;
      }
      p_.methods.push_back(std::move(me));
    }
    BClass &cl = p_.classes[id];
    for (uint16_t m : cl.vtable) cl.by_selector.push_back({p_.methods[m].selector, m});
    std::sort(cl.by_selector.begin(), cl.by_selector.end());
    return id;
  }

  uint32_t stringNumber(const std::string &mutf8) {
    const std::u16string s = fromMutf8(mutf8);
    for (size_t i = 0; i < p_.strings.size(); i++)
      if (p_.strings[i] == s) return uint32_t(i);
    p_.strings.push_back(s);
    return uint32_t(p_.strings.size() - 1);
  }

  bool findField(int32_t cls, const std::string &name, const std::string &desc, FieldRef &out) {
    for (int32_t c = cls; c != kNone; c = p_.classes[c].super) {
      auto it = fields_.find({c, name, desc});
      if (it != fields_.end()) {
        out = it->second;
        return true;
      }
      for (int32_t i : p_.classes[c].interfaces) {  // interface constants
        auto f = fields_.find({i, name, desc});
        if (f != fields_.end()) {
          out = f->second;
          return true;
        }
      }
    }
    return false;
  }

  int32_t findMethod(int32_t cls, const std::string &name, const std::string &desc) {
    for (int32_t c = cls; c != kNone; c = p_.classes[c].super) {
      const int32_t m = p_.findMethod(c, name, desc);
      if (m != kNone) return m;
    }
    for (int32_t i : p_.classes[cls].interfaces) {
      const int32_t m = p_.findMethod(i, name, desc);
      if (m != kNone) return m;
    }
    return kNone;
  }

  bool linkCode(int32_t file) {
    const ClassFile &cf = files_[file];
    const int32_t cls = classes_[cf.name];
    p_.classes[cls].ldc.assign(cf.cp.size(), 0);
    for (const Member &m : cf.methods) {
      const int32_t mid = p_.findMethod(cls, m.name, m.desc);
      for (const Handler &h : m.handlers) {
        BHandler h2{h.start, h.end, h.handler, kNone};
        if (h.type) {
          h2.cls = classByName(cf.className(h.type));
          if (h2.cls == kNone) return false;
        }
        p_.methods[mid].handlers.push_back(h2);
      }
      if (!m.has_code) continue;
      std::vector<uint8_t> code = m.code;
      if (!rewrite(cf, cls, code, cf.name + "." + m.name)) return false;
      while (p_.code.size() % 4) p_.code.push_back(0);
      BMethod &me = p_.methods[mid];
      me.code = uint32_t(p_.code.size());
      me.code_len = uint32_t(code.size());
      p_.code.insert(p_.code.end(), code.begin(), code.end());
    }
    return true;
  }

  bool rewrite(const ClassFile &cf, int32_t cls, std::vector<uint8_t> &c, const std::string &where) {
    auto u2 = [&](size_t at) { return uint16_t((c[at] << 8) | c[at + 1]); };
    auto put2 = [&](size_t at, uint32_t v) {
      c[at] = uint8_t(v >> 8);
      c[at + 1] = uint8_t(v);
    };
    for (size_t pc = 0; pc < c.size();) {
      const size_t len = insnLength(c, pc);
      if (!len || pc + len > c.size()) return fail("bad bytecode in " + where);
      const uint8_t op = c[pc];
      switch (op) {
        case 0x12: case 0x13: case 0x14: {  // ldc, ldc_w, ldc2_w
          const uint16_t i = op == 0x12 ? c[pc + 1] : u2(pc + 1);
          if (i >= cf.cp.size()) return fail("bad ldc in " + where);
          const CpEntry &e = cf.cp[i];
          if (e.tag == CP_INTEGER || e.tag == CP_FLOAT) {
            p_.classes[cls].ldc[i] = e.a;
          } else if (e.tag == CP_LONG || e.tag == CP_DOUBLE) {
            p_.classes[cls].ldc[i] = e.a;
            p_.classes[cls].ldc[i + 1] = e.b;
          } else if (e.tag == CP_STRING) {
            p_.classes[cls].ldc[i] = stringNumber(cf.utf8(e.a));
            c[pc] = op == 0x12 ? Q_LDC_STRING : Q_LDC_W_STRING;
          } else if (e.tag == CP_CLASS) {
            const int32_t k = classByName(cf.utf8(e.a));
            if (k == kNone) return false;
            p_.classes[cls].ldc[i] = uint32_t(k);
            c[pc] = op == 0x12 ? Q_LDC_CLASS : Q_LDC_W_CLASS;
          } else {
            return fail("unsupported ldc in " + where);
          }
          break;
        }
        case 0xB2: case 0xB3: case 0xB4: case 0xB5: {  // get/putstatic, get/putfield
          const CpEntry &ref = cf.cp[u2(pc + 1)];
          const std::string &owner = cf.className(ref.a);
          const CpEntry &nat = cf.cp[ref.b];
          const int32_t oc = classByName(owner);
          if (oc == kNone) return false;
          FieldRef f;
          if (!findField(oc, cf.utf8(nat.a), cf.utf8(nat.b), f))
            return fail("no field " + owner + "." + cf.utf8(nat.a) + " " + cf.utf8(nat.b) + " (" + where + ")");
          const bool st = op <= 0xB3;
          if (st != f.is_static) return fail("static mismatch for " + owner + "." + cf.utf8(nat.a));
          static const uint8_t kQ[4] = {Q_GETSTATIC, Q_PUTSTATIC, Q_GETFIELD, Q_PUTFIELD};
          static const uint8_t kQ2[4] = {Q_GETSTATIC2, Q_PUTSTATIC2, Q_GETFIELD2, Q_PUTFIELD2};
          c[pc] = (f.wide ? kQ2 : kQ)[op - 0xB2];
          put2(pc + 1, f.slot);
          break;
        }
        case 0xB6: case 0xB7: case 0xB8: case 0xB9: {  // invokevirtual, special, static, interface
          const CpEntry &ref = cf.cp[u2(pc + 1)];
          const std::string &owner = cf.className(ref.a);
          const CpEntry &nat = cf.cp[ref.b];
          const std::string &name = cf.utf8(nat.a), &desc = cf.utf8(nat.b);
          if (op == 0xB9) {
            c[pc] = Q_INVOKEINTERFACE;
            put2(pc + 1, selector(name, desc));
            break;
          }
          int32_t oc = classByName(owner);
          if (oc == kNone) return false;
          if (p_.classes[oc].elem) oc = classByName("java/lang/Object");  // arrays: clone() etc.
          const int32_t m = findMethod(oc, name, desc);
          if (m == kNone) return fail("no method " + owner + "." + name + desc + " (" + where + ")");
          const BMethod &mm = p_.methods[m];
          if (op == 0xB8) {
            if (!(mm.flags & ACC_STATIC)) return fail("not static: " + owner + "." + name);
            c[pc] = Q_INVOKESTATIC;
            put2(pc + 1, uint32_t(m));
          } else if (op == 0xB7) {
            c[pc] = Q_INVOKEDIRECT;
            put2(pc + 1, uint32_t(m));
          } else if ((mm.flags & (ACC_PRIVATE | ACC_FINAL)) || (p_.classes[mm.cls].flags & ACC_FINAL)) {
            c[pc] = Q_INVOKEDIRECT;
            put2(pc + 1, uint32_t(m));
          } else if (mm.vindex != kNone) {
            c[pc] = Q_INVOKEVIRTUAL;
            put2(pc + 1, uint32_t(m));
          } else {
            c[pc] = Q_INVOKESELECTOR;
            put2(pc + 1, mm.selector);
          }
          break;
        }
        case 0xBB: case 0xBD: case 0xC0: case 0xC1: case 0xC5: {  // new, anewarray, checkcast, instanceof, multianewarray
          std::string n = cf.className(u2(pc + 1));
          if (op == 0xBD) n = n[0] == '[' ? "[" + n : "[L" + n + ";";
          const int32_t k = classByName(n);
          if (k == kNone) return false;
          static const std::map<uint8_t, uint8_t> kQ = {
              {0xBB, Q_NEW}, {0xBD, Q_ANEWARRAY}, {0xC0, Q_CHECKCAST}, {0xC1, Q_INSTANCEOF}, {0xC5, Q_MULTIANEWARRAY}};
          c[pc] = kQ.at(op);
          put2(pc + 1, uint32_t(k));
          break;
        }
        case 0xBA: return fail("invokedynamic is not supported (" + where + ")");
        default:
          if (op >= 0xCA) return fail("bad opcode in " + where);
      }
      pc += len;
    }
    return true;
  }
};

}  // namespace

// ---- writing the image

namespace {

class Writer {
 public:
  std::vector<uint32_t> words;
  std::vector<uint8_t> bytes;
  std::vector<char16_t> u16;
  std::string names;
  std::map<std::string, uint32_t> name_at;

  uint32_t name(const std::string &n) {
    auto it = name_at.find(n);
    if (it != name_at.end()) return it->second;
    const uint32_t at = uint32_t(names.size());
    names += n;
    names += '\0';
    name_at[n] = at;
    return at;
  }
  uint32_t addWords(const uint32_t *w, size_t n) {
    const uint32_t at = uint32_t(words.size());
    words.insert(words.end(), w, w + n);
    return at;
  }
};

void put(std::vector<uint8_t> &out, const void *p, size_t n) {
  const uint8_t *b = static_cast<const uint8_t *>(p);
  out.insert(out.end(), b, b + n);
  while (out.size() % 4) out.push_back(0);
}

void serialize(const Built &b, const std::vector<Resource> &resources, std::vector<uint8_t> &out) {
  Writer w;
  std::vector<ClassRec> classes;
  for (const BClass &c : b.classes) {
    ClassRec r{};
    r.name = w.name(c.name);
    r.super = c.super;
    r.flags = c.flags;
    r.elem = uint32_t(uint8_t(c.elem));
    r.elem_class = c.elem_class;
    r.slots = c.slots;
    r.refs = uint32_t(w.bytes.size());
    w.bytes.insert(w.bytes.end(), c.refs.begin(), c.refs.end());
    std::vector<uint32_t> v(c.vtable.begin(), c.vtable.end());
    r.vtable = w.addWords(v.data(), v.size());
    r.n_vtable = uint32_t(v.size());
    v.clear();
    for (const auto &p : c.by_selector) {
      v.push_back(p.first);
      v.push_back(p.second);
    }
    r.by_selector = w.addWords(v.data(), v.size());
    r.n_by_selector = uint32_t(c.by_selector.size());
    v.assign(c.interfaces.begin(), c.interfaces.end());
    r.interfaces = w.addWords(v.data(), v.size());
    r.n_interfaces = uint32_t(v.size());
    r.clinit = c.clinit;
    r.ldc = w.addWords(c.ldc.data(), c.ldc.size());
    r.n_ldc = uint32_t(c.ldc.size());
    r.constants = w.addWords(c.constants.data(), c.constants.size());
    r.n_constants = uint32_t(c.constants.size() / 4);
    classes.push_back(r);
  }
  std::vector<MethodRec> methods;
  for (const BMethod &m : b.methods) {
    MethodRec r{};
    r.cls = m.cls;
    r.name = w.name(m.name);
    r.desc = w.name(m.desc);
    r.selector = m.selector;
    r.flags = m.flags;
    r.args = m.args;
    r.max_locals = m.max_locals;
    r.max_stack = m.max_stack;
    r.ret = uint32_t(uint8_t(m.ret));
    r.native = m.native;
    r.vindex = m.vindex;
    r.code = m.code;
    r.code_len = m.code_len;
    std::vector<uint32_t> h;
    for (const BHandler &x : m.handlers) h.insert(h.end(), {x.start, x.end, x.pc, uint32_t(x.cls)});
    r.handlers = w.addWords(h.data(), h.size());
    r.n_handlers = uint32_t(m.handlers.size());
    methods.push_back(r);
  }
  std::vector<FieldRec> fields;
  for (const BField &f : b.fields) fields.push_back({f.cls, w.name(f.name), w.name(f.desc), f.slot, f.is_static ? 1u : 0u});
  std::vector<StringRec> strings;
  for (const std::u16string &s : b.strings) {
    strings.push_back({uint32_t(w.u16.size()), uint32_t(s.size())});
    w.u16.insert(w.u16.end(), s.begin(), s.end());
  }
  std::vector<uint32_t> selectors;
  for (const std::string &s : b.selectors) selectors.push_back(w.name(s));
  for (uint16_t a : b.selector_args) selectors.push_back(a);
  std::vector<uint32_t> owners(b.static_owner.begin(), b.static_owner.end());
  std::vector<uint32_t> natives;
  for (const std::string &n : b.natives) natives.push_back(w.name(n));
  std::vector<ResourceRec> res;
  for (const Resource &r : resources) {
    std::string n = r.name;
    while (!n.empty() && n[0] == '/') n.erase(0, 1);
    res.push_back({w.name(n), uint32_t(w.bytes.size()), uint32_t(r.data.size())});
    w.bytes.insert(w.bytes.end(), r.data.begin(), r.data.end());
    while (w.bytes.size() % 4) w.bytes.push_back(0);  // resources start aligned
  }

  ImageHeader h{};
  out.assign(sizeof h, 0);
  h.magic = kImageMagic;
  h.version = kImageVersion;
  h.n_classes = uint32_t(classes.size());
  h.classes = uint32_t(out.size());
  put(out, classes.data(), classes.size() * sizeof(ClassRec));
  h.n_methods = uint32_t(methods.size());
  h.methods = uint32_t(out.size());
  put(out, methods.data(), methods.size() * sizeof(MethodRec));
  h.n_fields = uint32_t(fields.size());
  h.fields = uint32_t(out.size());
  put(out, fields.data(), fields.size() * sizeof(FieldRec));
  h.code = uint32_t(out.size());
  h.code_size = uint32_t(b.code.size());
  put(out, b.code.data(), b.code.size());
  h.n_strings = uint32_t(strings.size());
  h.strings = uint32_t(out.size());
  put(out, strings.data(), strings.size() * sizeof(StringRec));
  h.n_selectors = uint32_t(b.selectors.size());
  h.selectors = uint32_t(out.size());
  put(out, selectors.data(), selectors.size() * 4);
  h.statics = b.statics;
  h.static_refs = uint32_t(out.size());
  put(out, b.static_refs.data(), b.static_refs.size());
  h.static_owner = uint32_t(out.size());
  put(out, owners.data(), owners.size() * 4);
  h.n_natives = uint32_t(natives.size());
  h.natives = uint32_t(out.size());
  put(out, natives.data(), natives.size() * 4);
  h.n_resources = uint32_t(res.size());
  h.resources = uint32_t(out.size());
  put(out, res.data(), res.size() * sizeof(ResourceRec));
  h.words = uint32_t(out.size());
  put(out, w.words.data(), w.words.size() * 4);
  h.bytes = uint32_t(out.size());
  put(out, w.bytes.data(), w.bytes.size());
  h.u16pool = uint32_t(out.size());
  put(out, w.u16.data(), w.u16.size() * 2);
  h.names = uint32_t(out.size());
  put(out, w.names.data(), w.names.size());
  h.size = uint32_t(out.size());
  memcpy(out.data(), &h, sizeof h);
}

}  // namespace

bool link(std::vector<ClassFile> &classes, const std::vector<Resource> &resources, std::vector<uint8_t> &image,
          std::string &err) {
  Built b;
  Linker l(classes, b, err);
  if (!l.run()) return false;
  serialize(b, resources, image);
  return true;
}

// ---- the view

bool Program::open(const uint8_t *image, size_t size) {
  if (size < sizeof(ImageHeader) || (reinterpret_cast<uintptr_t>(image) & 3)) return false;
  const ImageHeader *h = reinterpret_cast<const ImageHeader *>(image);
  if (h->magic != kImageMagic || h->version != kImageVersion || h->size > size) return false;
  base_ = image;
  h_ = h;
  return true;
}

const char16_t *Program::string(uint32_t i, uint32_t *len) const {
  const StringRec &s = reinterpret_cast<const StringRec *>(base_ + h_->strings)[i];
  *len = s.length;
  return reinterpret_cast<const char16_t *>(base_ + h_->u16pool) + s.text;
}

const uint8_t *Program::resource(const char *path, uint32_t *size, uint32_t *id) const {
  while (*path == '/') path++;
  const ResourceRec *r = reinterpret_cast<const ResourceRec *>(base_ + h_->resources);
  for (uint32_t i = 0; i < h_->n_resources; i++) {
    if (strcmp(name(r[i].name), path) == 0) {
      if (id) *id = i + 1;
      *size = r[i].size;
      return bytes(r[i].data);
    }
  }
  return nullptr;
}

const uint8_t *Program::resource(uint32_t id, uint32_t *size) const {
  if (!id || id > h_->n_resources) return nullptr;
  const auto &r = reinterpret_cast<const ResourceRec *>(base_ + h_->resources)[id - 1];
  *size = r.size;
  return bytes(r.data);
}

int32_t Program::findClass(const char *n) const {
  for (uint32_t i = 0; i < h_->n_classes; i++)
    if (strcmp(className(int32_t(i)), n) == 0) return int32_t(i);
  return kNone;
}

int32_t Program::findMethod(int32_t c, const char *n, const char *desc) const {
  for (uint32_t i = 0; i < h_->n_methods; i++) {
    const MethodRec &m = method(int32_t(i));
    if (m.cls == c && strcmp(name(m.name), n) == 0 && strcmp(name(m.desc), desc) == 0) return int32_t(i);
  }
  return kNone;
}

int32_t Program::fieldSlot(const char *c, const char *n) const {
  const int32_t k = findClass(c);
  for (uint32_t i = 0; i < h_->n_fields; i++) {
    const FieldRec &f = field(i);
    if (f.cls == k && strcmp(name(f.name), n) == 0) return int32_t(f.slot);
  }
  return kNone;
}

bool Program::isSubclass(int32_t c, int32_t of) const {
  if (c == of) return true;
  const ClassRec &t = cls(of);
  const ClassRec &s = cls(c);
  if (t.flags & ACC_INTERFACE) {
    const uint32_t *in = words(s.interfaces);
    for (uint32_t i = 0; i < s.n_interfaces; i++)
      if (int32_t(in[i]) == of) return true;
    return false;
  }
  if (t.elem) {
    if (!s.elem || t.elem != 'L' || s.elem != 'L') return false;  // primitive arrays only equal themselves
    return isSubclass(s.elem_class, t.elem_class);
  }
  for (int32_t k = s.super; k != kNone; k = cls(k).super)
    if (k == of) return true;
  return false;
}

}  // namespace arclet::j2me
