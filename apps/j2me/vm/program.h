// A linked program as one flat, read-only image (DESIGN.md, "Install-time conversion"): the
// system library and a game resolved into numbers, with no pointers inside, so the console
// can run it straight from memory-mapped flash. The linker (link.cpp) makes it from class
// files; Program is a view over the bytes.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "vm/classfile.h"

namespace arclet::j2me {

constexpr int32_t kNone = -1;
constexpr uint32_t kImageMagic = 0x49324A41;  // "AJ2I"
constexpr uint32_t kImageVersion = 1;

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
  // ldc keeps its cp index operand; the class's ldc table holds the value. ldc / ldc_w /
  // ldc2_w stay for numbers, these mark strings and classes.
  Q_LDC_STRING,        // u1 cp index -> string number
  Q_LDC_W_STRING,      // u2
  Q_LDC_CLASS,         // u1 cp index -> class number
  Q_LDC_W_CLASS,       // u2
  Q_LAST = Q_LDC_W_CLASS,
};

// ---- image records: all 32-bit words, offsets are from the start of their section

struct ImageHeader {
  uint32_t magic, version, size;
  uint32_t n_classes, classes;     // ClassRec[]
  uint32_t n_methods, methods;     // MethodRec[]
  uint32_t n_fields, fields;       // FieldRec[]
  uint32_t code, code_size;        // bytecode of all methods, each 4-byte aligned
  uint32_t n_strings, strings;     // StringRec[] (UTF-16 text in the u16 pool)
  uint32_t n_selectors, selectors; // u32[] name offsets, then u32[] argument slots
  uint32_t statics;                // static slots in all
  uint32_t static_refs;            // u8[statics]: holds a reference
  uint32_t static_owner;           // u32[statics]: owning class
  uint32_t n_natives, natives;     // u32[] name offsets ("java/lang/Object.hashCode()I")
  uint32_t n_resources, resources; // ResourceRec[]
  uint32_t words;                  // u32 pool: vtables, interface lists, ldc, constants, handlers
  uint32_t bytes;                  // u8 pool: per-slot reference maps, resource data
  uint32_t u16pool;                // UTF-16 text of string constants
  uint32_t names;                  // NUL-terminated names
};

struct ClassRec {
  uint32_t name;          // names offset; internal form: java/lang/String, [I
  int32_t super;
  uint32_t flags;
  uint32_t elem;          // arrays: 'I' 'J' 'F' 'D' 'B' 'Z' 'C' 'S' 'L', else 0
  int32_t elem_class;
  uint32_t slots;         // instance size in 32-bit slots
  uint32_t refs;          // bytes pool: u8 per slot, 1 = reference
  uint32_t vtable, n_vtable;      // words pool: method numbers
  uint32_t by_selector, n_by_selector;  // words pool: (selector, method) pairs, sorted
  uint32_t interfaces, n_interfaces;    // words pool: all interfaces, inherited included
  int32_t clinit;
  uint32_t ldc, n_ldc;    // words pool: cp index -> value (Long / Double: high word first)
  uint32_t constants, n_constants;  // words pool: (static slot, CpTag, a, b) per ConstantValue
};

struct MethodRec {
  int32_t cls;
  uint32_t name, desc;    // names offsets
  uint32_t selector;
  uint32_t flags;
  uint32_t args;          // argument slots, `this` included
  uint32_t max_locals, max_stack;
  uint32_t ret;           // V I J F D L (Z B C S fold into I, arrays into L)
  int32_t native;         // index into the natives table, kNone if not native
  int32_t vindex;         // vtable slot for virtual methods, else kNone
  uint32_t code, code_len;  // code is relative to the code section
  uint32_t handlers, n_handlers;  // words pool: (start, end, pc, class or kNone) each
};

struct FieldRec {
  int32_t cls;
  uint32_t name, desc;
  uint32_t slot;          // instance slot, or static slot
  uint32_t is_static;
};

struct StringRec {
  uint32_t text, length;  // u16 pool index (in units), length in UTF-16 units
};

struct ResourceRec {
  uint32_t name;          // names offset, without a leading '/'
  uint32_t data, size;    // bytes pool
};

// The view used by the VM. The image must stay in memory (RAM or mapped flash) while used.
class Program {
 public:
  // False if the bytes are not an image of this version.
  bool open(const uint8_t *image, size_t size);

  const ImageHeader &header() const { return *h_; }
  uint32_t classCount() const { return h_->n_classes; }
  uint32_t methodCount() const { return h_->n_methods; }
  const ClassRec &cls(int32_t i) const { return reinterpret_cast<const ClassRec *>(base_ + h_->classes)[i]; }
  const MethodRec &method(int32_t i) const { return reinterpret_cast<const MethodRec *>(base_ + h_->methods)[i]; }
  const FieldRec &field(uint32_t i) const { return reinterpret_cast<const FieldRec *>(base_ + h_->fields)[i]; }
  const char *name(uint32_t off) const { return reinterpret_cast<const char *>(base_ + h_->names + off); }
  const char *className(int32_t c) const { return name(cls(c).name); }
  const uint32_t *words(uint32_t off) const { return reinterpret_cast<const uint32_t *>(base_ + h_->words) + off; }
  const uint8_t *bytes(uint32_t off) const { return base_ + h_->bytes + off; }
  const uint8_t *code(const MethodRec &m) const { return base_ + h_->code + m.code; }
  const char16_t *string(uint32_t i, uint32_t *len) const;
  const char *selector(uint32_t i) const { return name(reinterpret_cast<const uint32_t *>(base_ + h_->selectors)[i]); }
  uint32_t selectorArgs(uint32_t i) const {
    return reinterpret_cast<const uint32_t *>(base_ + h_->selectors)[h_->n_selectors + i];
  }
  uint32_t statics() const { return h_->statics; }
  bool staticIsRef(uint32_t slot) const { return base_[h_->static_refs + slot]; }
  int32_t staticOwner(uint32_t slot) const {
    return int32_t(reinterpret_cast<const uint32_t *>(base_ + h_->static_owner)[slot]);
  }
  uint32_t nativeCount() const { return h_->n_natives; }
  const char *nativeName(uint32_t i) const {
    return name(reinterpret_cast<const uint32_t *>(base_ + h_->natives)[i]);
  }
  // A resource of the game's jar ("/img/a.png" or "img/a.png"), nullptr if missing.
  const uint8_t *resource(const char *path, uint32_t *size, uint32_t *id = nullptr) const;
  const uint8_t *resource(uint32_t id, uint32_t *size) const;  // 1-based; 0 is no resource

  int32_t findClass(const char *name) const;
  int32_t findMethod(int32_t cls, const char *name, const char *desc) const;  // this class only
  int32_t fieldSlot(const char *cls, const char *name) const;               // kNone if missing
  bool isSubclass(int32_t c, int32_t of) const;  // also interfaces and array covariance

 private:
  const uint8_t *base_ = nullptr;
  const ImageHeader *h_ = nullptr;
};

// A file of the game's jar kept in the image (images, levels, texts).
struct Resource {
  std::string name;
  std::vector<uint8_t> data;
};

// A native method implementation looked up by name: "java/lang/Object.hashCode()I".
struct NativeEntry {
  const char *name;
  void *fn;  // the VM's own signature (vm.h)
};

// Links classes (library and game together) into an image. On failure returns false with
// what is missing in err ("no method java/lang/Foo.bar()V").
bool link(std::vector<ClassFile> &classes, const std::vector<Resource> &resources, std::vector<uint8_t> &image,
          std::string &err);

}  // namespace arclet::j2me
