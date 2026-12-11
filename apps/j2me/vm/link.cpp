// The linker: class files -> Program (program.h).
#include <string.h>

#include <algorithm>
#include <map>
#include <string>

#include "vm/program.h"

namespace arclet::j2me {

int32_t Program::findClass(const std::string &name) const {
  for (size_t i = 0; i < classes.size(); i++)
    if (classes[i].name == name) return int32_t(i);
  return kNone;
}

int32_t Program::findMethod(int32_t cls, const std::string &name, const std::string &desc) const {
  for (size_t i = 0; i < methods.size(); i++)
    if (methods[i].cls == cls && methods[i].name == name && methods[i].desc == desc) return int32_t(i);
  return kNone;
}

int32_t Program::fieldSlot(const std::string &cls, const std::string &name) const {
  const int32_t c = findClass(cls);
  for (const Field &f : fields)
    if (f.cls == c && f.name == name) return int32_t(f.slot);
  return kNone;
}

bool Program::isSubclass(int32_t c, int32_t of) const {
  if (c == of) return true;
  const Class &t = classes[of];
  const Class &s = classes[c];
  if (t.flags & ACC_INTERFACE) return std::find(s.interfaces.begin(), s.interfaces.end(), of) != s.interfaces.end();
  if (t.elem) {
    if (!s.elem) return false;
    if (t.elem != 'L' || s.elem != 'L') return false;  // primitive arrays only equal themselves
    return isSubclass(s.elem_class, t.elem_class);
  }
  for (int32_t k = s.super; k != kNone; k = classes[k].super)
    if (k == of) return true;
  return false;
}

namespace {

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
  Linker(std::vector<ClassFile> &files, const std::vector<NativeEntry> &natives, Program &p, std::string &err)
      : files_(files), natives_(natives), p_(p), err_(err) {}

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
  const std::vector<NativeEntry> &natives_;
  Program &p_;
  std::string &err_;
  std::map<std::string, int32_t> by_name_;       // class file number
  std::map<std::string, int32_t> classes_;       // linked class number
  std::map<std::string, uint32_t> selectors_;
  std::map<std::pair<int32_t, std::string>, FieldRef> fields_;  // (class, name)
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
    Class a;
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

    Class c;
    c.name = name;
    c.flags = cf.flags;
    if (!cf.super.empty()) {
      c.super = classByName(cf.super);
      if (c.super == kNone) return kNone;
      const Class &s = p_.classes[c.super];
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
      Class &cl = p_.classes[id];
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
      fields_[{id, m.name}] = r;
      p_.fields.push_back({id, m.name, m.desc, r.slot, r.is_static});
    }

    // Methods and the vtable
    for (const Member &m : cf.methods) {
      Method me;
      me.cls = id;
      me.name = m.name;
      me.desc = m.desc;
      me.selector = selector(m.name, m.desc);
      me.flags = m.flags;
      me.args = uint16_t(argSlots(m.desc, &me.ret) + ((m.flags & ACC_STATIC) ? 0 : 1));
      me.max_locals = m.max_locals;
      me.max_stack = m.max_stack;
      if (m.flags & ACC_NATIVE) {
        const std::string key = name + "." + m.name + m.desc;
        for (size_t k = 0; k < natives_.size(); k++)
          if (key == natives_[k].name) me.native = int32_t(k);
      }
      const int32_t mid = int32_t(p_.methods.size());
      Class &cl = p_.classes[id];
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
    Class &cl = p_.classes[id];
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

  bool findField(int32_t cls, const std::string &name, FieldRef &out) {
    for (int32_t c = cls; c != kNone; c = p_.classes[c].super) {
      auto it = fields_.find({c, name});
      if (it != fields_.end()) {
        out = it->second;
        return true;
      }
      for (int32_t i : p_.classes[c].interfaces) {  // interface constants
        auto f = fields_.find({i, name});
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
      Method &me = p_.methods[mid];
      for (const Handler &h : m.handlers) {
        Handler2 h2{h.start, h.end, h.handler, kNone};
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
    std::vector<uint32_t> &ldc = p_.classes[cls].ldc;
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
            ldc[i] = e.a;
          } else if (e.tag == CP_LONG || e.tag == CP_DOUBLE) {
            ldc[i] = e.a;
            ldc[i + 1] = e.b;
          } else if (e.tag == CP_STRING) {
            ldc[i] = stringNumber(cf.utf8(e.a));
            c[pc] = op == 0x12 ? Q_LDC_STRING : Q_LDC_W_STRING;
          } else if (e.tag == CP_CLASS) {
            const int32_t k = classByName(cf.utf8(e.a));
            if (k == kNone) return false;
            ldc[i] = uint32_t(k);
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
          if (!findField(oc, cf.utf8(nat.a), f)) return fail("no field " + owner + "." + cf.utf8(nat.a) + " (" + where + ")");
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
          const Method &mm = p_.methods[m];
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

bool link(std::vector<ClassFile> &classes, const std::vector<NativeEntry> &natives, Program &out, std::string &err) {
  out = Program{};
  Linker l(classes, natives, out, err);
  return l.run();
}

}  // namespace arclet::j2me
