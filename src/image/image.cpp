#include "image/image.h"
#include "ir/lexer.h"
#include "ir/link.h"
#include "native/bindings.h"
#include "runtime/rapidhash.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <memory>
#include <optional>
#include <print>
#include <string_view>
#include <unordered_map>
#include <unordered_set>


namespace kit::image {

namespace {

// --- decoding helpers ----------------------------------------------------------

// Type tags in the Types section.
enum TypeTag : uint8_t {
  // 0..6: TypeKind values (Void I32 I64 F64 Bool U8 Ref), the last one untyped.
  // 8..13: the TypeKind values I8 I16 U16 U32 U64 Char.
  kTagPrimitiveLast = static_cast<uint8_t>(TypeKind::Ref),
  kTagIntFirst = static_cast<uint8_t>(TypeKind::I8),
  kTagIntLast = static_cast<uint8_t>(TypeKind::Char),
  kTagClass = 16,   // u32 class name (string index), n × u32 type argument (earlier types)
  kTagString = 17,  // ref<String>
  kTagArray = 18,   // u32 element type (index of an earlier type)
  kTagParam = 19,   // u32 index into the type-parameter list
  kTagFunc = 20,    // u32 ret type, u32 n params, n × u32 param types (all earlier types)
  kTagImmArray = 21,  // as kTagArray: ref<ImmutableArray<E>>
  kTagRoArray = 22,   // as kTagArray: ref<ReadOnlyArray<E>>
  kTagStruct = 23,    // u32 struct name (string index); n × u32 type argument (earlier types)
  kTagByref = 24,     // u32 element type (index of an earlier type): byref<E>
  kTagFuncFallible = 25,  // as kTagFunc, for fn<(...) -> !R>
  kTagWidth = 26,         // u8 width, u8 signed: a constrained integer (`i3`, `u33`)
  kTagPtr = 27,           // u32 element type (index of an earlier type, a struct): ptr<E>
  kTagNullable = 0x80,  // or-ed into a ref tag (6, 16, 17, 18, 20, 21, 22) or 19: the value may be null
};

int32_t unzigzag(uint32_t u) { return static_cast<int32_t>((u >> 1) ^ (0u - (u & 1u))); }

inline constexpr uint32_t kNoBound = 0xFFFFFFFF;  // type-parameter bound: none

// DeclMeta byte: bits 0-1 visibility, bits 2-6 generated kind, bit 7: owner and provenance strings follow.
inline constexpr uint8_t kMetaHasText = 0x80;

// --- decoding helpers ----------------------------------------------------------

// Thrown inside load() only; turned into an error result at its boundary.
struct Corrupt {
  std::string msg;
};

[[noreturn]] void corrupt(std::string msg) { throw Corrupt{std::move(msg)}; }

class Reader {
 public:
  Reader(std::span<const uint8_t> data, std::string_view what) : data_(data), what_(what) {}

  std::size_t remaining() const { return data_.size() - pos_; }
  bool at_end() const { return pos_ == data_.size(); }

  uint8_t u8() { return static_cast<uint8_t>(le(1)); }
  uint16_t u16() { return static_cast<uint16_t>(le(2)); }
  uint32_t u32() { return static_cast<uint32_t>(le(4)); }
  uint64_t u64() { return le(8); }

  // Unsigned LEB128, at most 5 bytes and 32 bits (a corrupt value cannot loop).
  uint32_t uvarint() {
    uint32_t v = 0;
    for (int shift = 0; shift < 32; shift += 7) {
      uint8_t b = u8();
      if (shift == 28 && (b & 0xF0)) corrupt(std::format("{}: varint overflow", what_));
      v |= static_cast<uint32_t>(b & 0x7F) << shift;
      if (!(b & 0x80)) return v;
    }
    corrupt(std::format("{}: varint overflow", what_));
  }
  int32_t svarint() { return unzigzag(uvarint()); }

  // A bounded view of the next `n` bytes, for one instruction block.
  Reader sub(std::size_t n, std::string_view what) {
    need(n);
    Reader r(data_.subspan(pos_, n), what);
    pos_ += n;
    return r;
  }

  std::string_view bytes(std::size_t n) {
    need(n);
    std::string_view s(reinterpret_cast<const char*>(data_.data() + pos_), n);
    pos_ += n;
    return s;
  }

  // Reads an element count and checks that `count` elements of at least
  // `min_size` bytes each can still follow, so a corrupt count cannot make
  // us allocate more memory than the image could describe.
  uint32_t count(std::size_t min_size, std::string_view of) {
    uint32_t n = u32();
    if (min_size != 0 && n > remaining() / min_size)
      corrupt(std::format("{}: {} count {} exceeds the section size", what_, of, n));
    return n;
  }

 private:
  void need(std::size_t n) const {
    if (n > remaining()) corrupt(std::format("{}: unexpected end of section", what_));
  }
  uint64_t le(int n) {
    need(static_cast<std::size_t>(n));
    uint64_t v = 0;
    for (int i = 0; i < n; ++i) v |= uint64_t{data_[pos_ + static_cast<std::size_t>(i)]} << (8 * i);
    pos_ += static_cast<std::size_t>(n);
    return v;
  }

  std::span<const uint8_t> data_;
  std::size_t pos_ = 0;
  std::string what_;  // owned: messages are formatted on demand
};

// Decodes one instruction written by write_instr(). The block reader bounds
// the bytes, so a corrupt length cannot run into the rest of the section.
Instr read_instr(Reader& r, std::string_view fn_name) {
  Instr in;
  const uint8_t opcode = r.u8();
  const uint8_t code = opcode & 0x7F;
  if (code >= kNumOps || is_internal_op(static_cast<Op>(code)))
    corrupt(std::format("function '{}': invalid opcode {}", fn_name, code));
  in.op = static_cast<Op>(code);
  if (opcode & 0x80) in.mod = r.u8();
  if (!op_mod_valid(in.op, static_cast<TypeKind>(in.mod)))
    corrupt(std::format("function '{}': invalid opcode modifier {}", fn_name, in.mod));
  auto bad_reg = [&] { corrupt(std::format("function '{}': register index out of range", fn_name)); };
  auto reg = [&]() -> uint16_t {
    const uint32_t v = r.uvarint();
    if (v > 0xFFFF) bad_reg();
    return v == 0 ? kNoReg : static_cast<uint16_t>(v - 1);
  };
  auto reg_from = [&](uint32_t v) -> uint16_t {
    if (v == 0 || v > 0xFFFF) bad_reg();
    return static_cast<uint16_t>(v - 1);
  };
  auto index = [&]() -> int32_t {
    const uint32_t v = r.uvarint();
    if (v > static_cast<uint32_t>(INT32_MAX))
      corrupt(std::format("function '{}': side-table index out of range", fn_name));
    return static_cast<int32_t>(v);
  };
  auto block = [&]() -> uint16_t {
    const uint32_t v = r.uvarint();
    if (v > 0xFFFF) corrupt(std::format("function '{}': block index out of range", fn_name));
    return static_cast<uint16_t>(v);
  };
  auto operand_b = [&] {
    const uint32_t v = r.uvarint();
    if (v != 0) {
      in.b = reg_from(v);
      return;
    }
    in.flags |= kImmB;
    in.imm = uses_const_pool(in) ? index() : r.svarint();
  };
  const OpInfo& info = op_info(in);
  switch (info.shape) {
    case Shape::Const:
      in.dst = reg();
      if (in.op == Op::ConstNull || in.op == Op::Default || in.op == Op::OptNone) break;
      in.imm = uses_const_pool(in) ? index() : r.svarint();
      break;
    case Shape::Mov:
    case Shape::Unary:
      in.dst = reg();
      in.a = reg();
      break;
    case Shape::Binary:
      in.dst = reg();
      in.a = reg();
      operand_b();
      break;
    case Shape::Store:
      in.a = reg();
      operand_b();
      in.c = reg();
      break;
    case Shape::Call:
    case Shape::ClosureNew:
      in.dst = reg();
      in.imm = index();
      break;
    case Shape::Jmp: in.b = block(); break;
    case Shape::Br:
      in.a = reg();
      in.b = block();
      in.c = block();
      break;
    case Shape::Switch:
      in.a = reg();
      in.imm = index();
      break;
    case Shape::Ret: in.a = reg(); break;
    case Shape::Trap: in.imm = index(); break;
    case Shape::ConstStr:
      in.dst = reg();
      in.imm = index();
      break;
    case Shape::New:
      in.dst = reg();
      in.imm = index();
      if (in.op == Op::ConstObj) {  // the instance index
        const uint32_t k = r.uvarint();
        if (k >= kMaxImmortal) corrupt(std::format("function '{}': instance index out of range", fn_name));
        in.a = static_cast<uint16_t>(k);
      }
      break;
    case Shape::FieldLoad:
      in.dst = reg();
      in.a = reg();
      in.imm = index();
      break;
    case Shape::FieldStore:
      in.a = reg();
      in.imm = index();
      in.c = reg();
      break;
    case Shape::GlobalLoad:
      in.dst = reg();
      in.imm = index();
      break;
    case Shape::GlobalStore:
      in.a = reg();
      in.imm = index();
      break;
    case Shape::TypeOp:
      in.dst = reg();
      in.a = reg();
      in.imm = index();
      break;
    case Shape::Effect: in.a = reg(); break;
    case Shape::RefStore:
      in.a = reg();
      in.c = reg();
      break;
    case Shape::ClosureCap:
      in.dst = reg();
      in.a = reg();
      in.imm = index();
      break;
    case Shape::ClosureCall:
      in.dst = reg();
      in.a = reg();
      in.imm = index();
      break;
  }
  return in;
}

// Class names inside ref<...>: the identifier syntax of parse_type() and not
// a reserved name. Checked before interning so a corrupt image cannot add a
// misleading entry (say, a *class* called "Array<i32>") to the process-wide
// RefType table.
bool valid_class_name(std::string_view s) { return !is_reserved_type_name(s) && is_ir_identifier(s); }

class Loader {
 public:
  std::vector<std::string_view> strings;  // of the image's bytes
  std::vector<Type> types;
  struct MethodRef {
    uint32_t callee, method, sig;  // strings
  };
  std::vector<MethodRef> refs;

  std::string_view str(uint32_t i) const {
    if (i >= strings.size()) corrupt(std::format("string index {} out of range", i));
    return strings[i];
  }
  Type type(uint32_t i) const {
    if (i >= types.size()) corrupt(std::format("type index {} out of range", i));
    return types[i];
  }

  void read_strings(std::span<const uint8_t> data) {
    Reader r(data, "strings");
    uint32_t n = r.count(4, "string");
    strings.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
      uint32_t len = r.u32();
      strings.emplace_back(r.bytes(len));
    }
    expect_end(r);
  }

  void read_refs(std::span<const uint8_t> data) {
    Reader r(data, "references");
    refs.resize(r.count(12, "reference"));
    for (MethodRef& ref : refs) {
      ref = {r.u32(), r.u32(), r.u32()};
      str(ref.callee), str(ref.method);
      if (const std::string_view sig = str(ref.sig);
          !sig.empty() && !(sig.size() >= 2 && sig.front() == '[' && sig.back() == ']'))
        corrupt(std::format("references: malformed signature '{}'", sig));
    }
    expect_end(r);
  }

  DeclMeta read_meta(Reader& r) const {
    const uint8_t b = r.u8();
    const unsigned visibility = b & 3u, generated = (b >> 2) & 31u;
    if (visibility > static_cast<unsigned>(Visibility::Private))
      corrupt(std::format("invalid visibility {}", visibility));
    if (generated >= kGeneratedKinds) corrupt(std::format("invalid generated kind {}", generated));
    DeclMeta meta{static_cast<Visibility>(visibility), static_cast<GeneratedKind>(generated)};
    if (b & kMetaHasText) {
      meta.owner = str(r.u32());
      meta.provenance = str(r.u32());
    }
    return meta;
  }

  std::vector<ModuleDef> read_modules(std::span<const uint8_t> data) {
    Reader r(data, "modules");
    std::vector<ModuleDef> modules(r.count(13, "module"));
    std::unordered_set<std::string_view> seen;
    for (ModuleDef& d : modules) {
      d.name = str(r.u32());
      d.version = str(r.u32());
      const uint8_t implicit = r.u8();
      if (implicit > 1) corrupt(std::format("module '{}': invalid flags", d.name));
      d.implicit = implicit != 0;
      d.dependencies.resize(r.count(4, "dependency"));
      for (std::string& dep : d.dependencies) dep = str(r.u32());
      if (d.name.empty() || !seen.insert(d.name).second) corrupt(std::format("duplicate or empty module '{}'", d.name));
    }
    expect_end(r);
    return modules;
  }

  // The type arguments of class or struct type `i`: a count, then earlier types.
  std::vector<Type> type_args(Reader& r, uint32_t i) {
    std::vector<Type> args(r.count(4, "type argument"));
    for (Type& a : args) {
      uint32_t ai = r.u32();
      if (ai >= types.size()) corrupt(std::format("types: argument of type {} is not an earlier type", i));
      a = types[ai];
      if (!a.is_register_type() || mentions_width(a))
        corrupt(std::format("types: invalid type argument in type {}", i));
    }
    return args;
  }

  void read_types(std::span<const uint8_t> data) {
    Reader r(data, "types");
    uint32_t n = r.count(1, "type");
    types.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
      uint8_t tag = r.u8();
      bool nullable = (tag & kTagNullable) != 0;
      tag &= static_cast<uint8_t>(~kTagNullable);
      if (nullable && (tag == static_cast<uint8_t>(TypeKind::Void) || tag == kTagByref))
        corrupt(std::format("types: type {} cannot be nullable", i));
      if (tag == kTagStruct) {
        const std::string_view name = str(r.u32());
        if (!valid_class_name(name)) corrupt(std::format("types: invalid struct name in type {}", i));
        const auto args = type_args(r, i);
        types.push_back(Type::struct_(name, args).with_nullable(nullable));
        continue;
      }
      if (tag == kTagPtr) {
        uint32_t elem = r.u32();
        if (elem >= types.size() || !(types[elem].is_struct() || types[elem].is_array()) || types[elem].nullable)
          corrupt(std::format("types: target of type {} is not an earlier struct or array type", i));
        types.push_back(Type::ptr(types[elem]).with_nullable(nullable));
        continue;
      }
      if (tag == kTagByref) {
        uint32_t elem = r.u32();
        if (elem >= types.size()) corrupt(std::format("types: target of type {} is not an earlier type", i));
        const Type e = types[elem];
        if (e.is_void() || e.is_byref())
          corrupt(std::format("types: invalid byref target in type {}", i));
        types.push_back(Type::byref(e));
        continue;
      }
      if (tag == kTagParam) {
        uint32_t index = r.u32();
        if (index > 0xFFFF) corrupt(std::format("types: invalid type parameter in type {}", i));
        types.push_back(Type::param(index));
      } else if (tag <= kTagPrimitiveLast || (tag >= kTagIntFirst && tag <= kTagIntLast)) {
        types.push_back(Type(static_cast<TypeKind>(tag)));
      } else if (tag == kTagWidth) {
        const uint8_t width = r.u8();
        const uint8_t is_signed = r.u8();
        if (!is_constrained_width(width)) corrupt(std::format("types: invalid integer width {} in type {}", width, i));
        if (is_signed > 1) corrupt(std::format("types: invalid signedness {} in type {}", is_signed, i));
        types.push_back(Type::constrained(width, is_signed != 0));
      } else if (tag == kTagString) {
        types.push_back(Type::ref_string());
      } else if (tag == kTagClass) {
        const std::string_view name = str(r.u32());
        if (!valid_class_name(name)) corrupt(std::format("types: invalid class name in type {}", i));
        types.push_back(Type::ref_class(name, type_args(r, i)));
      } else if (tag == kTagArray || tag == kTagImmArray || tag == kTagRoArray) {
        uint32_t elem = r.u32();
        if (elem >= types.size()) corrupt(std::format("types: element of type {} is not an earlier type", i));
        Type e = types[elem];
        if (e.is_void() || mentions_width(e))
          corrupt(std::format("types: invalid array element type in type {}", i));
        ArrayKind kind = tag == kTagArray ? ArrayKind::Mutable
                         : tag == kTagImmArray ? ArrayKind::Immutable
                                               : ArrayKind::ReadOnly;
        types.push_back(Type::ref_array(e, kind));
      } else if (tag == kTagFunc || tag == kTagFuncFallible) {
        uint32_t ri = r.u32();
        if (ri >= types.size()) corrupt(std::format("types: return type of type {} is not an earlier type", i));
        Type ret = types[ri];
        if (!ret.is_void() && !ret.is_register_type())
          corrupt(std::format("types: invalid return type in function type {}", i));
        std::vector<Type> params(r.count(4, "function parameter"));
        for (Type& p : params) {
          uint32_t pi = r.u32();
          if (pi >= types.size()) corrupt(std::format("types: parameter of type {} is not an earlier type", i));
          p = types[pi];
          if (!p.is_register_type())
            corrupt(std::format("types: invalid parameter type in function type {}", i));
        }
        types.push_back(Type::ref_func(params, ret, tag == kTagFuncFallible));
      } else {
        corrupt(std::format("types: unknown type tag {}", tag));
      }
      types.back() = types.back().with_nullable(nullable);  // every other branch pushed or threw
    }
    expect_end(r);
  }

  std::vector<GlobalInfo> read_globals(std::span<const uint8_t> data, std::string& entry) {
    Reader r(data, "globals");
    std::vector<GlobalInfo> globals(r.count(12, "global"));
    for (GlobalInfo& g : globals) {
      g.name = str(r.u32());
      g.type = type(r.u32());
      g.init = str(r.u32());
      g.meta = read_meta(r);
    }
    entry = str(r.u32());
    expect_end(r);
    return globals;
  }

  std::vector<ClassInfo> read_classes(std::span<const uint8_t> data) {
    Reader r(data, "classes");
    std::vector<ClassInfo> classes(r.count(30, "class"));
    for (ClassInfo& c : classes) {
      c.name = str(r.u32());
      uint8_t flags = r.u8();
      if (flags & ~7u) corrupt(std::format("class '{}': invalid class flags", c.name));
      c.is_interface = (flags & 1u) != 0;
      c.super_interfaces.resize(r.count(4, "super-interface"));
      for (std::string& si : c.super_interfaces) si = str(r.u32());
      c.fields.resize(r.count(9, "field"));
      for (FieldInfo& f : c.fields) {
        f.name = str(r.u32());
        f.type = type(r.u32());
        const uint8_t field_flags = r.u8();
        if (field_flags & ~3u) corrupt(std::format("class '{}': invalid field flags", c.name));
        f.readonly = (field_flags & 1u) != 0;
        f.inline_array = (field_flags & 2u) != 0;
        f.meta = read_meta(r);
      }
      c.vdecls.resize(r.count(16, "virtual method"));
      for (VMethodInfo& vm : c.vdecls) {
        vm.name = str(r.u32());
        vm.impl = str(r.u32());
        vm.ret = type(r.u32());
        vm.params.resize(r.count(4, "virtual method param"));
        for (Type& pt : vm.params) pt = type(r.u32());
        vm.type_params = read_type_params(r);
        vm.meta = read_meta(r);
        const uint8_t vm_flags = r.u8();
        if (vm_flags & ~7u) corrupt(std::format("class '{}': invalid virtual method flags", c.name));
        vm.fallible = (vm_flags & 1u) != 0;
        if (vm_flags & 2u) r.u32();  // the `scoped` parameters matter to the Kit verifier only
        if (vm_flags & 4u) vm.context_params = r.u32() >> 1;  // bit 0 is the receiver, which `params` leaves out
      }
      c.iface_impls.resize(r.count(12, "iface impl"));
      for (IfaceImplInfo& ii : c.iface_impls) {
        ii.iface = str(r.u32());
        ii.iface_args = read_types(r);
        ii.entries.resize(r.count(12, "iface entry"));
        for (IfaceEntryInfo& e : ii.entries) {
          e.name = str(r.u32());
          e.sig = str(r.u32());
          e.impl = str(r.u32());
        }
      }
      c.type_params = read_type_params(r);
      c.super_interface_args.resize(r.count(4, "super-interface argument list"));
      for (std::vector<Type>& sa : c.super_interface_args) sa = read_types(r);
      c.meta = read_meta(r);
      if (flags & 2u) {  // a box: the value type it holds and the field holding it
        c.box_of = type(r.u32());
        c.box_field = str(r.u32());
        if (c.box_of.is_void() || c.box_of.width != 0 || c.box_of.nullable || c.box_of.is_ref() || c.box_of.is_param() || c.box_of.is_byref())
          corrupt(std::format("class '{}': a box must hold a struct or primitive", c.name));
      }
      if (flags & 4u) {  // immortal: the number of instances and the initializer ("" for none)
        c.immortal_count = r.u32();
        c.immortal_init = str(r.u32());
        if (c.immortal_count == 0 || c.immortal_count > kMaxImmortal)
          corrupt(std::format("class '{}': invalid immortal instance count", c.name));
      }
    }
    expect_end(r);
    return classes;
  }

  std::optional<PackedLayout> read_packed_layout(Reader& r, std::string_view name) {
    const auto flags = r.u8();
    if (flags == 0) return std::nullopt;
    if (flags != 1 && flags != 3)
      corrupt(std::format("struct '{}': invalid packed flags", name));
    PackedLayout layout;
    layout.big_endian = flags == 3;
    layout.backing_bits = r.u16();
    layout.fields.resize(r.count(15, "packed field"));
    for (auto& f : layout.fields) {
      f.name = str(r.u32());
      f.type = type(r.u32());
      f.bit_offset = r.u32();
      f.bit_width = r.u16();
      const auto writable = r.u8();
      if (writable > 1) corrupt(std::format("struct '{}': invalid packed field writable flag", name));
      f.writable = writable == 1;
    }
    return layout;
  }

  std::vector<StructInfo> read_structs(std::span<const uint8_t> data) {
    Reader r(data, "structs");
    std::vector<StructInfo> structs(r.count(30, "struct"));
    for (StructInfo& st : structs) {
      st.name = str(r.u32());
      st.size = r.u32();
      st.align = r.u32();
      st.equals_fn = str(r.u32());
      st.hash_fn = str(r.u32());
      st.fields.resize(r.count(12, "struct field"));
      for (StructField& f : st.fields) {
        f.name = str(r.u32());
        f.type = type(r.u32());
        f.offset = r.u32();
        f.meta = read_meta(r);
      }
      st.meta = read_meta(r);
      st.type_params = read_type_params(r);
      st.packed = read_packed_layout(r, st.name);
      // Scoped and view structs matter to the Kit verifier only.
      if (r.u8() > 4) corrupt(std::format("struct '{}': invalid struct kind", st.name));
    }
    expect_end(r);
    return structs;
  }

  // `offsets` receives where in the section each one starts.
  std::vector<Function> read_functions(std::span<const uint8_t> data, std::vector<uint32_t>* offsets) {
    Reader r(data, "functions");
    std::vector<Function> fns(r.count(55, "function"));  // 13 u32 + 1 u16 + 1 u8 fields at minimum
    for (Function& fn : fns) {
      if (offsets) offsets->push_back(static_cast<uint32_t>(data.size() - r.remaining()));
      read_function(r, fn);
    }
    expect_end(r);
    return fns;
  }

  void read_function(Reader& r, Function& fn) const {
    fn.name = str(r.u32());
    fn.ret = type(r.u32());
    uint32_t num_params = r.u32();
    uint8_t fn_flags = r.u8();
    // bit 3: HasRegions, bit 4: a mask of `scoped` parameters follows
    if (fn_flags & ~63u) corrupt(std::format("function '{}': invalid function flags", fn.name));
    fn.binding_kind = static_cast<BindingKind>(fn_flags & 5u);
    fn.fallible = (fn_flags & 2u) != 0;
    if (fn_flags & 16u) r.u32();  // only the Kit verifier reads the mask
    if (fn_flags & 32u) fn.context_params = r.u32();
    fn.num_this_tparams = r.u16();
    fn.type_params = read_type_params(r);
    fn.captures = read_types(r);
    fn.regs.resize(r.count(8, "register"));
    if (fn.regs.size() > kMaxRegs) corrupt(std::format("function '{}': too many registers", fn.name));
    if (num_params > fn.regs.size())
      corrupt(std::format("function '{}': more parameters than registers", fn.name));
    fn.num_params = static_cast<uint16_t>(num_params);
    for (RegInfo& reg : fn.regs) {
      reg.name = str(r.u32());
      reg.type = type(r.u32());
    }
    fn.strings.resize(r.count(4, "string literal"));
    for (std::string& s : fn.strings) s = str(r.u32());
    fn.binding_name = str(r.u32());
    if (!fn.binding_name.empty() && (!fn.is_extern() || !is_ir_identifier(fn.binding_name)))
      corrupt(std::format("function '{}': invalid native binding", fn.name));
    fn.meta = read_meta(r);
    fn.calls.resize(r.count(12, "call"));
    for (CallInfo& ci : fn.calls) {
      const uint32_t ref = r.u32();
      if (ref >= refs.size()) corrupt(std::format("function '{}': reference index {} out of range", fn.name, ref));
      ci.callee = str(refs[ref].callee);
      ci.method = str(refs[ref].method);
      ci.sig = str(refs[ref].sig);
      ci.args.resize(r.count(2, "argument"));
      for (Reg& a : ci.args) a = r.u16();
      ci.type_args = read_types(r);
      ci.err_reg = r.u16();
      if (ci.err_reg != kNoReg) {
        ci.ok_block = r.u16();
        ci.err_block = r.u16();
      }
    }
    fn.members.resize(r.count(12, "member"));
    for (MemberRef& mr : fn.members) {
      mr.cls = str(r.u32());
      mr.field = str(r.u32());
      mr.type_args = read_types(r);
    }
    fn.globals.resize(r.count(4, "global ref"));
    for (GlobalRef& gr : fn.globals) gr.name = str(r.u32());
    fn.type_ops.resize(r.count(4, "type op"));
    for (Type& to : fn.type_ops) to = type(r.u32());
    fn.consts.resize(r.count(8, "constant"));
    for (int64_t& c : fn.consts) c = static_cast<int64_t>(r.u64());
    fn.switches.resize(r.count(6, "switch"));
    for (SwitchInfo& sw : fn.switches) {
      sw.default_block = r.u16();
      sw.cases.resize(r.count(6, "switch case"));
      for (SwitchCase& c : sw.cases) {
        c.value = static_cast<int32_t>(r.u32());
        c.target = r.u16();
      }
    }
    fn.handlers.resize(r.count(12, "exception handler"));
    for (ExceptionHandler& h : fn.handlers) {
      h.start_block = r.u16();
      h.end_block = r.u16();
      h.catch_class = str(r.u32());
      h.handler_block = r.u16();
      h.ex_reg = r.u16();
    }
    fn.blocks.resize(r.count(8, "block"));
    if (fn.blocks.size() > kMaxBlocks) corrupt(std::format("function '{}': too many blocks", fn.name));
    for (Block& b : fn.blocks) {
      b.label = str(r.u32());
      const uint32_t n = r.count(1, "instruction");
      Reader code = r.sub(r.u32(), std::format("function '{}': instruction stream", fn.name));
      b.instrs.resize(n);
      for (Instr& in : b.instrs) {
        in = read_instr(code, fn.name);
      }
      expect_end(code);
    }
    read_source_positions(r, fn);
    if (fn.is_extern()) {
      if (fn.is_generic() || fn.fallible || !fn.captures.empty() || !fn.blocks.empty() ||
          fn.num_params != fn.regs.size() || fn.num_this_tparams != 0)
        corrupt("invalid extern declaration '" + fn.name + "'");
    }
  }

 private:
  std::vector<Type> read_types(Reader& r) const {
    std::vector<Type> out(r.count(4, "type"));
    for (Type& t : out) t = type(r.u32());
    return out;
  }

  std::vector<TypeParam> read_type_params(Reader& r) const {
    std::vector<TypeParam> out(r.count(8, "type parameter"));
    for (TypeParam& tp : out) {
      tp.name = str(r.u32());
      uint32_t b = r.u32();
      tp.bound = b == kNoBound ? Type::void_() : type(b);
    }
    return out;
  }

  // The function's source files, then its position table: per mark the instruction (counted through the blocks, as
  // the distance from the previous mark, shifted left once; bit 0: a file follows), the file if it changes, the line
  // (as the difference) and the column.
  void read_source_positions(Reader& r, Function& fn) const {
    fn.sources.resize(r.count(4, "source file"));
    for (std::string& s : fn.sources) s = str(r.u32());
    if (fn.sources.size() > 0x10000) corrupt(std::format("function '{}': too many source files", fn.name));
    Reader table = r.sub(r.u32(), std::format("function '{}': source positions", fn.name));
    auto bad = [&](std::string_view what) { corrupt(std::format("function '{}': source positions: {}", fn.name, what)); };
    std::size_t block = 0, start = 0;  // the block the last mark is in, and its first instruction's number
    uint64_t at = 0;
    uint32_t file = 0;
    int64_t line = 0;
    for (bool first = true; !table.at_end(); first = false) {
      const uint32_t head = table.uvarint();
      const uint32_t step = head >> 1;
      if (!first && step == 0) bad("marks out of order");
      at += step;
      while (block < fn.blocks.size() && at >= start + fn.blocks[block].instrs.size())
        start += fn.blocks[block++].instrs.size();
      if (block == fn.blocks.size()) bad("instruction out of range");
      if (head & 1) file = table.uvarint();
      line += table.svarint();
      const uint32_t column = table.uvarint();
      if (file >= fn.sources.size()) bad("file out of range");
      if (line < 0 || line > INT32_MAX) bad("line out of range");
      if (column > 0xFFFF) bad("column out of range");
      fn.blocks[block].marks.push_back({static_cast<uint32_t>(at - start), static_cast<uint32_t>(line),
                                        static_cast<uint16_t>(column), static_cast<uint16_t>(file)});
    }
  }

  static void expect_end(const Reader& r) {
    if (!r.at_end()) corrupt("trailing bytes in a section");
  }
};

uint32_t packed_integer_width(Type type, bool unsigned_only) {
  if (type.nullable) return 0;
  uint32_t width = 0;
  switch (type.kind) {
    case TypeKind::U8: width = 8; break;
    case TypeKind::U16: width = 16; break;
    case TypeKind::U32: width = 32; break;
    case TypeKind::U64: width = 64; break;
    case TypeKind::I8: width = unsigned_only ? 0 : 8; break;
    case TypeKind::I16: width = unsigned_only ? 0 : 16; break;
    case TypeKind::I32: width = unsigned_only ? 0 : 32; break;
    case TypeKind::I64: width = unsigned_only ? 0 : 64; break;
    default: break;
  }
  return width && type.width ? type.width : width;
}

using StructsByName = std::unordered_map<std::string_view, const StructInfo*>;

bool packed_field_type_matches(const PackedField& field, const StructsByName& structs, bool part) {
  const auto type = field.type;
  const auto width = field.bit_width;
  if (width == 0 || width > 64 || type.nullable) return false;
  if (type == Type::bool_()) return width == 1;
  if (!type.is_struct()) return packed_integer_width(type, false) == width;
  if (!type.type_args().empty()) return false;
  const std::string_view name = type.struct_name();
  const auto suffix = name.find("$enum.");
  if (suffix == std::string_view::npos || suffix == 0) return false;
  const auto tag = name.substr(suffix, name.find('_', suffix) - suffix);
  const bool is_unsigned = tag == std::format("$enum.u{}", width);
  if (!is_unsigned && tag != std::format("$enum.i{}", width)) return false;
  const auto found = structs.find(name);
  if (found == structs.end()) return part;  // a complete image must also define the enum
  const auto& st = *found->second;
  if (st.packed || st.is_generic() || st.fields.size() != 1) return false;
  const auto& raw = st.fields.front();
  return raw.name == "raw" && raw.offset == 0 && packed_integer_width(raw.type, false) == width &&
         (packed_integer_width(raw.type, true) != 0) == is_unsigned;
}

void validate_packed_structs(const std::vector<StructInfo>& structs, bool part) {
  if (std::ranges::none_of(structs, [](const auto& st) { return st.packed.has_value(); })) return;
  StructsByName by_name;
  for (const auto& st : structs) by_name.emplace(st.name, &st);
  for (const auto& st : structs) {
    if (!st.packed) continue;
    const auto& layout = *st.packed;
    const auto bad = [&](std::string_view why) { corrupt(std::format("packed struct '{}': {}", st.name, why)); };
    if (st.align != 1 || st.size == 0 || st.size > kMaxStructSize || st.is_generic())
      bad("requires alignment 1, size 1 to 4096 and no type parameters");
    if (st.fields.size() != st.size) bad("must have one physical u8 field per byte");
    for (uint32_t i = 0; i < st.size; ++i) {
      const auto& f = st.fields[i];
      if (f.offset != i || f.type != Type::u8() || f.name != std::format("__b{}", i))
        bad(std::format("invalid physical byte field at offset {}", i));
    }
    const auto bits = st.size * 8;
    const auto backing = layout.backing_bits;
    if (backing != 0 && ((backing != 8 && backing != 16 && backing != 32 && backing != 64) || backing != bits))
      bad("invalid backing width");
    if (layout.fields.empty()) bad("has no packed fields");
    std::unordered_set<std::string_view> names;
    // Bit state: 0 is unused, 1 is immutable and 2 is writable.
    std::vector<uint8_t> access(bits);
    uint32_t extent = 0;
    for (const auto& f : layout.fields) {
      if (f.name.empty() || !names.insert(f.name).second) bad("empty or duplicate packed field name");
      if (!packed_field_type_matches(f, by_name, part))
        bad(std::format("field '{}': invalid bit width for type", f.name));
      if (f.bit_width > bits || f.bit_offset > bits - f.bit_width)
        bad(std::format("field '{}': outside the packed storage", f.name));
      const auto end = f.bit_offset + f.bit_width;
      extent = std::max(extent, end);
      const uint8_t mode = f.writable ? 2 : 1;
      for (auto bit = f.bit_offset; bit < end; ++bit) {
        if (access[bit] != 0 && access[bit] != mode)
          bad(std::format("field '{}': overlaps bits with conflicting mutability", f.name));
        access[bit] = mode;
      }
    }
    if (backing == 0 && (extent + 7) / 8 != st.size) bad("size inconsistent with its packed field extent");
  }
}

// Hashes function references for FunctionIndex::names: the top half marks an entry, the bottom half says where it is.
uint64_t name_hash(std::string_view ref, uint64_t seed) { return rapidhash_withSeed(ref.data(), ref.size(), seed); }

inline constexpr uint32_t kNoFunction = 0xFFFFFFFF;  // in an entry: none, or ambiguous

// The functions of an image, decoded and linked when they are first asked for.
class LazyFunctions final : public FunctionSource {
 public:
  LazyFunctions(Loader loader, std::span<const uint8_t> section, FunctionIndex index)
      : loader_(std::move(loader)), section_(section), index_(index), made_(index.offsets.size()) {}

  std::size_t size() const override { return made_.size(); }

  const Function& get(const Module& m, uint32_t index) const override {
    std::unique_ptr<Function>& fn = made_.at(index);
    if (fn) return *fn;
    if (!names_) names_ = std::make_unique<LinkNames>(m);
    auto made = std::make_unique<Function>();
    // An image is checked when it is built. One that has changed since cannot run on.
    auto fail = [&](std::string_view why) {
      std::println(stderr, "corrupt image: {}", why);
      std::abort();
    };
    try {
      Reader r(section_.subspan(std::min<std::size_t>(index_.offsets[index], section_.size())), "functions");
      loader_.read_function(r, *made);
    } catch (const Corrupt& c) {
      fail(c.msg);
    }
    if (auto error = binding_error(*made); !error.empty()) fail(error);
    if (auto linked = link_function(m, *names_, *made); !linked) fail(linked.error());
    fn = std::move(made);
    return *fn;
  }

  uint32_t linked_index(std::string_view ref) const override {
    const uint64_t seed = index_.names[0], mask = index_.names.size() - 2;
    const uint64_t h = name_hash(ref, seed);
    for (uint64_t at = h & mask;; at = (at + 1) & mask) {
      const uint64_t entry = index_.names[1 + at];
      if (entry == 0) return kUnresolved;
      if (entry >> 32 == (h >> 32 | 1)) return static_cast<uint32_t>(entry) == kNoFunction ? kUnresolved : static_cast<uint32_t>(entry);
    }
  }

  uint32_t index_of(const Module& m, std::string_view ref) const override {
    const uint32_t i = linked_index(ref);
    if (i == kUnresolved) return i;
    // Any name may be asked for, and another could have the same hash.
    const auto [name, sig] = split_fn_ref(ref);
    const Function& fn = get(m, i);
    return fn.name == name && (sig.empty() || fn.sig() == sig) ? i : kUnresolved;
  }

 private:
  Loader loader_;
  std::span<const uint8_t> section_;
  FunctionIndex index_;
  mutable std::vector<std::unique_ptr<Function>> made_;
  mutable std::unique_ptr<LinkNames> names_;
};

struct Section {
  uint32_t kind;
  uint64_t offset;
  uint64_t size;
};

uint64_t image_checksum(std::span<const uint8_t> bytes) {
  static constexpr std::array<uint8_t, 8> kZero{};
  uint64_t h = fnv1a64(bytes.first(kChecksumOffset));
  h = fnv1a64(kZero, h);
  return fnv1a64(bytes.subspan(kChecksumOffset + 8), h);
}

std::expected<Module, std::string> load_impl(std::span<const uint8_t> bytes, LoadOptions options) {
  if (bytes.size() < kHeaderSize) return std::unexpected("corrupt image: truncated header");
  if (std::memcmp(bytes.data(), kMagic, sizeof kMagic) != 0) return std::unexpected("not a kit image (bad magic)");
  Reader h(bytes.subspan(8, kHeaderSize - 8), "header");
  uint32_t version = h.u32();
  uint32_t flags = h.u32();
  uint32_t section_count = h.u32();
  uint32_t reserved = h.u32();
  uint64_t checksum = h.u64();
  if (!is_readable_version(version))
    return std::unexpected(std::format("unsupported image format version {} (this kit reads version {})",
                                       version, kFormatVersion));
  if (options.verify_checksum && checksum != image_checksum(bytes))
    return std::unexpected("corrupt image: checksum mismatch");
  if ((flags & ~kFlagPart) != 0 || reserved != 0) return std::unexpected("corrupt image: unknown header flags");
  bool is_part = (flags & kFlagPart) != 0;
  if (is_part && options.link)
    return std::unexpected("this image is a module part (a library); link it with the modules it uses first");
  if (section_count > (bytes.size() - kHeaderSize) / kSectionEntrySize)
    return std::unexpected("corrupt image: section table out of bounds");

  Reader table(bytes.subspan(kHeaderSize, section_count * kSectionEntrySize), "section table");
  std::optional<std::span<const uint8_t>> known[kLastSection + 1];
  for (uint32_t i = 0; i < section_count; ++i) {
    Section s{table.u32(), 0, 0};
    if (table.u32() != 0) return std::unexpected("corrupt image: unknown section flags");
    s.offset = table.u64();
    s.size = table.u64();
    if (s.offset > bytes.size() || s.size > bytes.size() - s.offset)
      return std::unexpected(std::format("corrupt image: section {} out of bounds", i));
    if (s.kind == 0 || s.kind > kLastSection || s.kind == static_cast<uint32_t>(SectionKind::Code)) continue;  // unknown kind: added by a later minor revision
    if (known[s.kind]) return std::unexpected(std::format("corrupt image: duplicate section kind {}", s.kind));
    known[s.kind] = bytes.subspan(s.offset, s.size);
  }
  for (uint32_t k = 1; k <= kLastSection; ++k)
    if (k != static_cast<uint32_t>(SectionKind::Code) && !known[k]) return std::unexpected(std::format("corrupt image: missing section kind {}", k));

  Module m;
  try {
    Loader l;
    l.read_strings(*known[static_cast<uint32_t>(SectionKind::Strings)]);
    l.read_types(*known[static_cast<uint32_t>(SectionKind::Types)]);
    l.read_refs(*known[static_cast<uint32_t>(SectionKind::Refs)]);
    m.modules = l.read_modules(*known[static_cast<uint32_t>(SectionKind::Modules)]);
    m.structs = l.read_structs(*known[static_cast<uint32_t>(SectionKind::Structs)]);
    validate_packed_structs(m.structs, is_part);
    m.globals = l.read_globals(*known[static_cast<uint32_t>(SectionKind::Globals)], m.entry);
    m.classes = l.read_classes(*known[static_cast<uint32_t>(SectionKind::Classes)]);
    const std::span<const uint8_t> functions = *known[static_cast<uint32_t>(SectionKind::Functions)];
    const FunctionIndex& index = options.functions;
    if (options.link && !index.offsets.empty() && index.names.size() > 2 && std::has_single_bit(index.names.size() - 1) &&
        Reader(functions, "functions").u32() == index.offsets.size())
      m.source = std::make_shared<LazyFunctions>(std::move(l), functions, index);
    else
      m.functions = l.read_functions(functions, options.function_offsets);
  } catch (const Corrupt& c) {
    return std::unexpected("corrupt image: " + c.msg);
  }
  if (!options.link) return m;  // linked together with the other parts
  for (const auto& fn : m.functions) {
    if (auto error = binding_error(fn); !error.empty()) return std::unexpected(error);
  }
  if (auto linked = link_module(m); !linked) return std::unexpected("corrupt image: " + linked.error());
  return m;
}

}  // namespace

std::vector<uint64_t> index_names(const Module& m) {
  std::unordered_map<std::string, uint32_t> keys;  // name[sig]: its first function; name: its only one
  for (uint32_t i = 0; i < m.function_count(); ++i) {
    const Function& fn = m.function(i);
    keys.try_emplace(fn.name + fn.sig(), i);
    if (auto [it, added] = keys.try_emplace(fn.name, i); !added) it->second = kNoFunction;
  }
  const std::size_t slots = std::bit_ceil(keys.size() * 3 / 2 + 1);
  for (uint64_t seed = 1;; ++seed) {
    std::vector<uint64_t> names(1 + slots);
    names[0] = seed;
    bool distinct = true;
    for (const auto& [key, index] : keys) {
      const uint64_t h = name_hash(key, seed);
      uint64_t at = h & (slots - 1);
      for (; names[1 + at] != 0; at = (at + 1) & (slots - 1)) distinct &= names[1 + at] >> 32 != (h >> 32 | 1);
      names[1 + at] = (h >> 32 | 1) << 32 | index;
    }
    if (distinct) return names;
  }
}

uint64_t fnv1a64(std::span<const uint8_t> bytes, uint64_t seed) {
  uint64_t h = seed;
  for (uint8_t b : bytes) {
    h ^= b;
    h *= 0x100000001b3ull;
  }
  return h;
}

std::span<const uint8_t> code_section(std::span<const uint8_t> bytes) {
  if (bytes.size() < kHeaderSize) return {};
  Reader h(bytes.subspan(16, 4), "header");
  const uint32_t count = h.u32();
  if (count > (bytes.size() - kHeaderSize) / kSectionEntrySize) return {};
  Reader table(bytes.subspan(kHeaderSize, count * kSectionEntrySize), "section table");
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t kind = table.u32();
    table.u32();  // flags
    const uint64_t offset = table.u64(), size = table.u64();
    if (kind != static_cast<uint32_t>(SectionKind::Code)) continue;
    if (offset > bytes.size() || size > bytes.size() - offset) return {};
    return bytes.subspan(offset, size);
  }
  return {};
}

std::expected<Module, std::string> load(std::span<const uint8_t> bytes, LoadOptions options) {
  try {
    return load_impl(bytes, options);
  } catch (const std::bad_alloc&) {
    return std::unexpected("corrupt image: out of memory while loading");
  }
}

}  // namespace kit::image
