// Native methods of the system library (apps/j2me/lib). Looked up by the linker by name.
#include <cmath>
#include <stdlib.h>
#include <string.h>

#include <charconv>
#include <string>

#include "vm/vm.h"

namespace arclet::j2me {

namespace {

int64_t argL(const int32_t *a) { return int64_t((uint64_t(uint32_t(a[1])) << 32) | uint32_t(a[0])); }
double argD(const int32_t *a) {
  const int64_t b = argL(a);
  double d;
  memcpy(&d, &b, 8);
  return d;
}
float argF(const int32_t *a) {
  float f;
  memcpy(&f, a, 4);
  return f;
}
void retL(int32_t *r, int64_t v) {
  r[0] = int32_t(uint32_t(uint64_t(v)));
  r[1] = int32_t(uint32_t(uint64_t(v) >> 32));
}
void retD(int32_t *r, double d) {
  int64_t b;
  memcpy(&b, &d, 8);
  retL(r, b);
}
void retF(int32_t *r, float f) { memcpy(r, &f, 4); }

// Java's Double.toString / Float.toString from the shortest round-trip digits.
template <typename T>
std::string javaFloat(T v) {
  if (v != v) return "NaN";
  if (v == T(1) / T(0)) return "Infinity";
  if (v == -T(1) / T(0)) return "-Infinity";
  if (v == 0) return std::signbit(v) ? "-0.0" : "0.0";
  char buf[64];
  const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::scientific);
  const std::string s(buf, r.ptr);  // -d.ddde+XX
  const size_t e = s.find('e');
  std::string mant = s.substr(0, e);
  const int exp = atoi(s.c_str() + e + 1);
  const bool neg = mant[0] == '-';
  if (neg) mant.erase(0, 1);
  std::string digits;
  for (char c : mant)
    if (c != '.') digits += c;
  std::string out = neg ? "-" : "";
  const T a = v < 0 ? -v : v;
  if (a >= T(1e-3) && a < T(1e7)) {
    if (exp >= 0) {
      std::string ip = digits.substr(0, std::min<size_t>(digits.size(), size_t(exp) + 1));
      while (ip.size() < size_t(exp) + 1) ip += '0';
      std::string fp = digits.size() > size_t(exp) + 1 ? digits.substr(size_t(exp) + 1) : "0";
      out += ip + "." + fp;
    } else {
      out += "0." + std::string(size_t(-exp - 1), '0') + digits;
    }
  } else {
    if (digits.size() == 1) {
      // Java always shows a digit after the point: take the closest two-digit value
      // (Double.MIN_VALUE is 4.9E-324, not 5.0E-324)
      const auto r2 = std::to_chars(buf, buf + sizeof buf, a, std::chars_format::scientific, 1);
      digits = std::string(1, buf[0]) + buf[2];
      (void)r2;
    }
    out += digits.substr(0, 1) + "." + digits.substr(1) + "E" + std::to_string(exp);
  }
  return out;
}

#define NATIVE(fn) void fn(Vm &vm, int32_t *a, int32_t *r)
#define UNUSED (void)vm; (void)a; (void)r

NATIVE(objGetClass) { r[0] = vm.classObject(vm.classOf(a[0])); }
NATIVE(objHashCode) { UNUSED; r[0] = a[0]; }
NATIVE(objNotify) { UNUSED; vm.notify(a[0], false); }
NATIVE(objNotifyAll) { UNUSED; vm.notify(a[0], true); }
NATIVE(objWait) {
  UNUSED;
  const int64_t ms = argL(a + 1);
  if (ms < 0) vm.throwNew("java/lang/IllegalArgumentException");
  else vm.monitorWait(a[0], ms);
}
NATIVE(objClone) {
  const int32_t c = vm.classOf(a[0]);
  if (!vm.program().cls(c).elem) {
    vm.throwNew("java/lang/CloneNotSupportedException");
    return;
  }
  const int32_t n = vm.length(a[0]);
  const Ref copy = vm.newArray(c, n);
  if (!copy) return;
  const char e = char(vm.program().cls(c).elem);
  const size_t es = (e == 'Z' || e == 'B') ? 1 : (e == 'C' || e == 'S') ? 2 : (e == 'J' || e == 'D') ? 8 : 4;
  memcpy(vm.data(copy), vm.data(a[0]), es * size_t(n));
  r[0] = copy;
}

int32_t classIdOf(Vm &vm, Ref c) { return vm.field(c, uint32_t(vm.program().fieldSlot("java/lang/Class", "id"))); }
std::string dotted(std::string n) {
  for (char &c : n)
    if (c == '/') c = '.';
  return n;
}
NATIVE(classGetName) { r[0] = vm.newStringUtf8(dotted(vm.program().className(classIdOf(vm, a[0])))); }
NATIVE(classIsInstance) { r[0] = a[1] && vm.program().isSubclass(vm.classOf(a[1]), classIdOf(vm, a[0])); }
NATIVE(classIsArray) { r[0] = vm.program().cls(classIdOf(vm, a[0])).elem != 0; }
NATIVE(classIsInterface) { r[0] = (vm.program().cls(classIdOf(vm, a[0])).flags & ACC_INTERFACE) != 0; }
NATIVE(classIsAssignableFrom) {
  if (!a[1]) {
    vm.throwNew("java/lang/NullPointerException");
    return;
  }
  r[0] = vm.program().isSubclass(classIdOf(vm, a[1]), classIdOf(vm, a[0]));
}
NATIVE(classForName) {
  if (!a[0]) {
    vm.throwNew("java/lang/NullPointerException");
    return;
  }
  std::string n = vm.stringUtf8(a[0]);
  for (char &c : n)
    if (c == '.') c = '/';
  const int32_t c = vm.program().findClass(n.c_str());
  if (c == kNone) {
    vm.throwNew("java/lang/ClassNotFoundException", dotted(n).c_str());
    return;
  }
  r[0] = vm.classObject(c);
}
NATIVE(classNewInstance) {
  const int32_t c = classIdOf(vm, a[0]);
  const ClassRec &k = vm.program().cls(c);
  const int32_t ctor = vm.program().findMethod(c, "<init>", "()V");
  if (k.elem || (k.flags & (ACC_INTERFACE | ACC_ABSTRACT)) || ctor == kNone) {
    vm.throwNew("java/lang/InstantiationException", dotted(vm.program().className(c)).c_str());
    return;
  }
  const Ref o = vm.newObject(c);
  if (!o) return;
  r[0] = o;
  vm.callAfter(ctor, o);
}

NATIVE(strDecodeUtf8) {
  const Ref b = a[0];
  const int32_t off = a[1], n = a[2];
  if (!b) {
    vm.throwNew("java/lang/NullPointerException");
    return;
  }
  if (off < 0 || n < 0 || off > vm.length(b) - n) {
    vm.throwNew("java/lang/StringIndexOutOfBoundsException");
    return;
  }
  const std::string s(reinterpret_cast<const char *>(vm.data(b)) + off, size_t(n));
  const Ref str = vm.newStringUtf8(s);  // reuse its char[]
  if (str) r[0] = vm.field(str, uint32_t(vm.program().fieldSlot("java/lang/String", "value")));
}
NATIVE(strEncodeUtf8) {
  // a[0] is a char[]: wrap it the way String does
  std::u16string u(size_t(vm.length(a[0])), 0);
  if (!u.empty()) memcpy(&u[0], vm.data(a[0]), u.size() * 2);
  std::string out;
  for (char16_t c : u) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 0x3F)); }
    else { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
  }
  const Ref b = vm.newArray(vm.prim_array[4], int32_t(out.size()));
  if (!b) return;
  memcpy(vm.data(b), out.data(), out.size());
  r[0] = b;
}
NATIVE(strIntern) { UNUSED; r[0] = a[0]; }  // equal strings stay distinct objects; == on literals still holds

NATIVE(floatToString) { r[0] = vm.newStringUtf8(javaFloat(argF(a))); }
NATIVE(doubleToString) { r[0] = vm.newStringUtf8(javaFloat(argD(a))); }
NATIVE(floatToBits) {
  UNUSED;
  float f = argF(a);
  if (f != f) f = NAN;
  memcpy(r, &f, 4);
  if (argF(a) != argF(a)) r[0] = 0x7fc00000;
}
NATIVE(intBitsToFloat) { UNUSED; r[0] = a[0]; }
NATIVE(doubleToBits) {
  UNUSED;
  const double d = argD(a);
  if (d != d) retL(r, 0x7ff8000000000000LL);
  else retL(r, argL(a));
}
NATIVE(longBitsToDouble) { UNUSED; r[0] = a[0]; r[1] = a[1]; }
NATIVE(parseDouble) {
  if (!a[0]) {
    vm.throwNew("java/lang/NullPointerException");
    return;
  }
  std::string s = vm.stringUtf8(a[0]);
  while (!s.empty() && uint8_t(s.back()) <= ' ') s.pop_back();
  size_t b = 0;
  while (b < s.size() && uint8_t(s[b]) <= ' ') b++;
  s = s.substr(b);
  if (!s.empty() && strchr("fFdD", s.back()) && s != "NaN" && s.find("Infinity") == std::string::npos) s.pop_back();
  double v = 0;
  bool ok = !s.empty();
  if (s == "NaN" || s == "+NaN" || s == "-NaN") v = NAN;
  else if (s == "Infinity" || s == "+Infinity") v = INFINITY;
  else if (s == "-Infinity") v = -INFINITY;
  else if (ok) {
    for (char c : s)
      if (!strchr("0123456789+-.eE", c)) ok = false;
    char *end = nullptr;
    if (ok) v = strtod(s.c_str(), &end);
    ok = ok && end && *end == 0;
  }
  if (!ok) {
    vm.throwNew("java/lang/NumberFormatException", vm.stringUtf8(a[0]).c_str());
    return;
  }
  retD(r, v);
}

NATIVE(mathMaxF) {
  UNUSED;
  const float x = argF(a), y = argF(a + 1);
  retF(r, x != x ? x : y != y ? y : (x == 0 && y == 0) ? (std::signbit(x) ? y : x) : (x > y ? x : y));
}
NATIVE(mathMinF) {
  UNUSED;
  const float x = argF(a), y = argF(a + 1);
  retF(r, x != x ? x : y != y ? y : (x == 0 && y == 0) ? (std::signbit(x) ? x : y) : (x < y ? x : y));
}
NATIVE(mathMaxD) {
  UNUSED;
  const double x = argD(a), y = argD(a + 2);
  retD(r, x != x ? x : y != y ? y : (x == 0 && y == 0) ? (std::signbit(x) ? y : x) : (x > y ? x : y));
}
NATIVE(mathMinD) {
  UNUSED;
  const double x = argD(a), y = argD(a + 2);
  retD(r, x != x ? x : y != y ? y : (x == 0 && y == 0) ? (std::signbit(x) ? x : y) : (x < y ? x : y));
}
#define MATH1(name, f) NATIVE(name) { UNUSED; retD(r, f(argD(a))); }
MATH1(mathSin, sin)
MATH1(mathCos, cos)
MATH1(mathTan, tan)
MATH1(mathSqrt, sqrt)
MATH1(mathCeil, ceil)
MATH1(mathFloor, floor)
MATH1(mathAtan, atan)
MATH1(mathExp, exp)
MATH1(mathLog, log)
NATIVE(mathAtan2) { UNUSED; retD(r, atan2(argD(a), argD(a + 2))); }
NATIVE(mathPow) { UNUSED; retD(r, pow(argD(a), argD(a + 2))); }

NATIVE(sysMillis) { UNUSED; retL(r, int64_t(vm.host().millis ? vm.host().millis() : 0)); }
NATIVE(sysIdentityHash) { UNUSED; r[0] = a[0]; }
NATIVE(sysArraycopy) {
  (void)r;
  const Ref src = a[0], dst = a[2];
  const int32_t sp = a[1], dp = a[3], n = a[4];
  if (!src || !dst) {
    vm.throwNew("java/lang/NullPointerException");
    return;
  }
  const ClassRec &sc = vm.program().cls(vm.classOf(src)), &dc = vm.program().cls(vm.classOf(dst));
  if (!sc.elem || !dc.elem || (sc.elem != dc.elem)) {
    vm.throwNew("java/lang/ArrayStoreException");
    return;
  }
  if (sp < 0 || dp < 0 || n < 0 || sp > vm.length(src) - n || dp > vm.length(dst) - n) {
    vm.throwNew("java/lang/ArrayIndexOutOfBoundsException");
    return;
  }
  const char e = char(sc.elem);
  const size_t es = (e == 'Z' || e == 'B') ? 1 : (e == 'C' || e == 'S') ? 2 : (e == 'J' || e == 'D') ? 8 : 4;
  if (e == 'L' && src != dst && !vm.program().isSubclass(sc.elem_class, dc.elem_class)) {
    for (int32_t i = 0; i < n; i++) {  // element by element, stopping at the first wrong one
      const Ref v = reinterpret_cast<int32_t *>(vm.data(src))[sp + i];
      if (v && !vm.program().isSubclass(vm.classOf(v), dc.elem_class)) {
        vm.throwNew("java/lang/ArrayStoreException");
        return;
      }
      reinterpret_cast<int32_t *>(vm.data(dst))[dp + i] = v;
    }
    return;
  }
  memmove(vm.data(dst) + size_t(dp) * es, vm.data(src) + size_t(sp) * es, size_t(n) * es);
}
NATIVE(sysGetProperty) {
  if (!a[0]) {
    vm.throwNew("java/lang/NullPointerException");
    return;
  }
  const std::string k = vm.stringUtf8(a[0]);
  const char *v = k == "microedition.platform" ? "Arclet"
                  : k == "microedition.encoding" ? "UTF-8"
                  : k == "microedition.configuration" ? "CLDC-1.1"
                  : k == "microedition.profiles" ? "MIDP-2.0"
                  : k == "arclet.midp.imageCompression" ? "1"
                  : k == "microedition.locale" ? "en-US" : nullptr;
  r[0] = v ? vm.newStringUtf8(v) : 0;
}
NATIVE(consoleWrite) {
  UNUSED;
  if (vm.host().out) vm.host().out(a[0], uint8_t(a[1]));
}
NATIVE(rtExit) { UNUSED; vm.exit(a[1]); }
NATIVE(rtFree) { UNUSED; retL(r, vm.heap().freeBytes()); }
NATIVE(rtTotal) { UNUSED; retL(r, vm.heap().size()); }
NATIVE(rtGc) { UNUSED; vm.collect(); }

NATIVE(threadStart) { UNUSED; vm.startThread(a[0]); }
NATIVE(threadCurrent) { UNUSED; r[0] = vm.threadObject(vm.currentThread()); }
NATIVE(threadYield) { UNUSED; vm.yieldNow(); }
NATIVE(threadSleep) {
  UNUSED;
  const int64_t ms = argL(a);
  if (ms < 0) vm.throwNew("java/lang/IllegalArgumentException");
  else vm.sleep(uint32_t(ms));
}


NATIVE(classResource) {
  r[0] = 0;
  if (!a[0]) return;
  const std::string path = vm.stringUtf8(a[0]);
  uint32_t size = 0;
  const uint8_t *d = vm.program().resource(path.c_str(), &size);
  if (!d) return;
  const Ref b = vm.newArray(vm.prim_array[8 - 4], int32_t(size));  // [B
  if (b) memcpy(vm.data(b), d, size);
  r[0] = b;
}

NATIVE(findResource) {
  r[0] = 0;
  if (!a[0] || !a[1] || vm.length(a[1]) < 1) return;
  uint32_t size = 0, id = 0;
  const std::string path = vm.stringUtf8(a[0]);
  if (vm.program().resource(path.c_str(), &size, &id)) {
    memcpy(vm.data(a[1]), &size, sizeof size);
    r[0] = int32_t(id);
  } else if (vm.host().profileLog && !path.empty() && path[0] != '\001') {
    vm.host().profileLog("[java] resource missing: %.120s\n", path.c_str());
  }
}

NATIVE(resourceRead) {
  r[0] = -1;
  uint32_t size = 0;
  const uint8_t *data = vm.program().resource(uint32_t(a[0]), &size);
  if (!data || uint32_t(a[1]) >= size || a[4] < 0 || uint32_t(a[4]) > size - uint32_t(a[1])) return;
  if (!a[2]) {
    r[0] = data[a[1]];
  } else if (a[3] >= 0 && a[3] <= vm.length(a[2]) - a[4]) {
    memcpy(vm.data(a[2]) + a[3], data + a[1], size_t(a[4]));
    r[0] = a[4];
  }
}

}  // namespace

const std::vector<NativeEntry> &midpNatives();

const std::vector<NativeEntry> &nativeTable() {
#define E(name, fn) {name, reinterpret_cast<void *>(static_cast<NativeFn>(fn))}
  static std::vector<NativeEntry> t = {
      E("java/lang/Class.resource(Ljava/lang/String;)[B", classResource),
      E("java/lang/Class.findResource(Ljava/lang/String;[I)I", findResource),
      E("java/lang/Class.resourceRead(II[BII)I", resourceRead),
      E("java/lang/Object.getClass()Ljava/lang/Class;", objGetClass),
      E("java/lang/Object.hashCode()I", objHashCode),
      E("java/lang/Object.notify()V", objNotify),
      E("java/lang/Object.notifyAll()V", objNotifyAll),
      E("java/lang/Object.wait(J)V", objWait),
      E("java/lang/Object.clone()Ljava/lang/Object;", objClone),
      E("java/lang/Class.getName()Ljava/lang/String;", classGetName),
      E("java/lang/Class.isInstance(Ljava/lang/Object;)Z", classIsInstance),
      E("java/lang/Class.isArray()Z", classIsArray),
      E("java/lang/Class.isInterface()Z", classIsInterface),
      E("java/lang/Class.isAssignableFrom(Ljava/lang/Class;)Z", classIsAssignableFrom),
      E("java/lang/Class.forName(Ljava/lang/String;)Ljava/lang/Class;", classForName),
      E("java/lang/Class.newInstance()Ljava/lang/Object;", classNewInstance),
      E("java/lang/String.decodeUtf8([BII)[C", strDecodeUtf8),
      E("java/lang/String.encodeUtf8([C)[B", strEncodeUtf8),
      E("java/lang/String.intern()Ljava/lang/String;", strIntern),
      E("java/lang/Float.toString(F)Ljava/lang/String;", floatToString),
      E("java/lang/Float.floatToIntBits(F)I", floatToBits),
      E("java/lang/Float.intBitsToFloat(I)F", intBitsToFloat),
      E("java/lang/Double.toString(D)Ljava/lang/String;", doubleToString),
      E("java/lang/Double.parseDouble(Ljava/lang/String;)D", parseDouble),
      E("java/lang/Double.doubleToLongBits(D)J", doubleToBits),
      E("java/lang/Double.longBitsToDouble(J)D", longBitsToDouble),
      E("java/lang/Math.max(FF)F", mathMaxF),
      E("java/lang/Math.min(FF)F", mathMinF),
      E("java/lang/Math.max(DD)D", mathMaxD),
      E("java/lang/Math.min(DD)D", mathMinD),
      E("java/lang/Math.sin(D)D", mathSin),
      E("java/lang/Math.cos(D)D", mathCos),
      E("java/lang/Math.tan(D)D", mathTan),
      E("java/lang/Math.sqrt(D)D", mathSqrt),
      E("java/lang/Math.ceil(D)D", mathCeil),
      E("java/lang/Math.floor(D)D", mathFloor),
      E("java/lang/Math.atan(D)D", mathAtan),
      E("java/lang/Math.atan2(DD)D", mathAtan2),
      E("java/lang/Math.pow(DD)D", mathPow),
      E("java/lang/Math.exp(D)D", mathExp),
      E("java/lang/Math.log(D)D", mathLog),
      E("java/lang/System.currentTimeMillis()J", sysMillis),
      E("java/lang/System.arraycopy(Ljava/lang/Object;ILjava/lang/Object;II)V", sysArraycopy),
      E("java/lang/System.identityHashCode(Ljava/lang/Object;)I", sysIdentityHash),
      E("java/lang/System.getProperty(Ljava/lang/String;)Ljava/lang/String;", sysGetProperty),
      E("java/lang/System$Console.write(II)V", consoleWrite),
      E("java/lang/Runtime.exit(I)V", rtExit),
      E("java/lang/Runtime.freeMemory()J", rtFree),
      E("java/lang/Runtime.totalMemory()J", rtTotal),
      E("java/lang/Runtime.gc()V", rtGc),
      E("java/lang/Thread.start0()V", threadStart),
      E("java/lang/Thread.currentThread()Ljava/lang/Thread;", threadCurrent),
      E("java/lang/Thread.yield()V", threadYield),
      E("java/lang/Thread.sleep(J)V", threadSleep),
  };
  static const bool with_midp = [] {
    t.insert(t.end(), midpNatives().begin(), midpNatives().end());
    return true;
  }();
  (void)with_midp;
  return t;
}

}  // namespace arclet::j2me
