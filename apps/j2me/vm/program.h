// A linked program: the system library and a game, resolved into numbers (DESIGN.md,
// "Install-time conversion"). Everything is indexes, nothing points to RAM, so the same data
// can later be written out as the flash image. The linker (link.cpp) makes it from class files.
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "vm/classfile.h"

namespace arclet::j2me {

constexpr int32_t kNone = -1;

// Quickened opcodes: the linker rewrites these in place of the JVM ones, with resolved
// operands of the same size, so branch offsets and switch padding stay as javac made them.
enum QuickOp : uint8_t {
  Q_GETFIELD = 0xCB,   // u2 slot
  Q_GETFIELD2,         // u2 slot, long / double
  Q_PUTFIELD,
  Q_PUTFIELD2,
  Q_GETSTATIC,         // u2 static slot (the owner class is initialised first)
  Q_GETSTATIC2,
  Q_PUTSTATIC,
  Q_PUTSTATIC2,
  Q_INVOKEVIRTUAL,     // u2 method; the receiver's class vtable[method.vindex] is called
  Q_INVOKEDIRECT,      // u2 method (invokespecial, and final or private virtual methods)
  Q_INVOKESTATIC,      // u2 method
  Q_INVOKEINTERFACE,   // u2 selector, u1 count, u1 0
  Q_NEW,               // u2 class
  Q_ANEWARRAY,         // u2 array class
  Q_CHECKCAST,         // u2 class
  Q_INSTANCEOF,        // u2 class
  Q_MULTIANEWARRAY,    // u2 array class, u1 dims
  Q_INVOKESELECTOR,    // u2 selector: invokevirtual of a method only an interface declares
  // ldc keeps its cp index operand; Class::ldc holds the value. ldc / ldc_w / ldc2_w stay for
  // numbers, these mark strings and classes.
  Q_LDC_STRING,        // u1 cp index -> string number
  Q_LDC_W_STRING,      // u2
  Q_LDC_CLASS,         // u1 cp index -> class number
  Q_LDC_W_CLASS,       // u2
  Q_LAST = Q_LDC_W_CLASS,
};

struct Handler2 {
  uint16_t start, end, pc;
  int32_t cls;  // kNone = any (finally)
};

struct Method {
  int32_t cls = kNone;
  std::string name, desc;
  uint32_t selector = 0;  // number of name + descriptor
  uint16_t flags = 0;
  uint16_t args = 0;      // argument slots, `this` included
  uint16_t max_locals = 0, max_stack = 0;
  char ret = 'V';         // return type: V I J F D L (Z B C S and arrays fold into I and L)
  uint32_t code = 0, code_len = 0;  // in Program::code
  std::vector<Handler2> handlers;
  int32_t native = kNone;           // index into the native table
  int32_t vindex = kNone;           // vtable slot, for virtual methods
};

struct Class {
  std::string name;  // internal form: java/lang/String, [I, [Ljava/lang/Object;
  int32_t super = kNone;
  uint16_t flags = 0;
  std::vector<int32_t> interfaces;      // all of them, inherited ones included
  uint32_t slots = 0;                   // instance size in 32-bit slots
  std::vector<uint8_t> refs;            // per slot: 1 = holds a reference
  std::vector<uint16_t> vtable;         // method numbers
  std::vector<std::pair<uint32_t, uint16_t>> by_selector;  // sorted, for invokeinterface
  int32_t clinit = kNone;
  // Arrays: element type ('I' 'J' 'F' 'D' 'B' 'Z' 'C' 'S' 'L') and class for 'L'.
  char elem = 0;
  int32_t elem_class = kNone;
  // ldc operands for this class's code: cp index -> value (Integer / Float bits, string
  // number, class number; Long and Double take two entries, high word first).
  std::vector<uint32_t> ldc;
  // ConstantValue of static fields, set before <clinit>: (static slot, CpTag, a, b) each.
  std::vector<uint32_t> constants;
};

struct Field {
  int32_t cls;
  std::string name, desc;
  uint32_t slot;  // instance slot, or static slot when static
  bool is_static;
};

struct Program {
  std::vector<Class> classes;
  std::vector<Field> fields;
  std::vector<Method> methods;
  std::vector<uint8_t> code;           // all methods' code, each 4-byte aligned
  std::vector<std::u16string> strings;  // string constants
  std::vector<std::string> selectors;   // name + descriptor of each selector
  uint32_t statics = 0;                 // static slots in all
  std::vector<uint8_t> static_refs;     // per static slot: holds a reference
  std::vector<uint16_t> static_owner;   // per static slot: its class
  std::vector<uint16_t> selector_args;  // per selector: argument slots, `this` included

  int32_t findClass(const std::string &name) const;
  int32_t findMethod(int32_t cls, const std::string &name, const std::string &desc) const;  // this class only
  bool isSubclass(int32_t c, int32_t of) const;  // also interfaces and array covariance
  int32_t fieldSlot(const std::string &cls, const std::string &name) const;  // kNone if missing
};

// A native method implementation looked up by the linker: "java/lang/Object.hashCode()I".
struct NativeEntry {
  const char *name;
  void *fn;  // the VM's own signature (vm.h)
};

// Links classes (library and game together) into a program. On failure returns false with
// what is missing in err ("no method java/lang/Foo.bar()V").
bool link(std::vector<ClassFile> &classes, const std::vector<NativeEntry> &natives, Program &out, std::string &err);

}  // namespace arclet::j2me
