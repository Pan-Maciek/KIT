#include "image/image.h"
#include "ir/lexer.h"

#include <array>
#include <cstring>
#include <format>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>


namespace kit::image {

namespace {

// --- encoding helpers ----------------------------------------------------------

class Writer {
 public:
  void u8(uint8_t v) { out_.push_back(v); }
  void u16(uint16_t v) { le(v, 2); }
  void u32(uint32_t v) { le(v, 4); }
  void u64(uint64_t v) { le(v, 8); }
  void bytes(std::string_view s) { out_.insert(out_.end(), s.begin(), s.end()); }
  void bytes(std::span<const uint8_t> s) { out_.insert(out_.end(), s.begin(), s.end()); }
  void align(std::size_t a) {
    while (out_.size() % a) out_.push_back(0);
  }
  std::size_t size() const { return out_.size(); }
  std::vector<uint8_t>& data() { return out_; }

  void patch_u64(std::size_t at, uint64_t v) {
    for (int i = 0; i < 8; ++i) out_[at + static_cast<std::size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
  }

 private:
  void le(uint64_t v, int n) {
    for (int i = 0; i < n; ++i) out_.push_back(static_cast<uint8_t>(v >> (8 * i)));
  }
  std::vector<uint8_t> out_;
};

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
  kTagParam = 19,   // u32 name (string index), u32 index into the type-parameter list
  kTagFunc = 20,    // u32 ret type, u32 n params, n × u32 param types (all earlier types)
  kTagImmArray = 21,  // as kTagArray: ref<ImmutableArray<E>>
  kTagRoArray = 22,   // as kTagArray: ref<ReadOnlyArray<E>>
  kTagStruct = 23,    // u32 struct name (string index): struct<Name>
  kTagByref = 24,     // u32 element type (index of an earlier type): byref<E>
  kTagNullable = 0x80,  // or-ed into a ref tag (6, 16, 17, 18, 20, 21, 22) or 19: the value may be null
};

// LEB128 helpers for the compact instruction stream (below).
void put_uvarint(Writer& w, uint32_t v) {
  while (v >= 0x80) {
    w.u8(static_cast<uint8_t>((v & 0x7F) | 0x80));
    v >>= 7;
  }
  w.u8(static_cast<uint8_t>(v));
}

// Zigzag: 0, -1, 1, -2, ... -> 0, 1, 2, 3, ...
void put_svarint(Writer& w, int32_t v) {
  const uint32_t u = static_cast<uint32_t>(v);
  put_uvarint(w, (u << 1) ^ (v < 0 ? 0xFFFFFFFFu : 0u));
}

int32_t unzigzag(uint32_t u) { return static_cast<int32_t>((u >> 1) ^ (0u - (u & 1u))); }

// One instruction of the compact stream (docs/internals/image.md):
//   u8  opcode: base opcode; bit 7 means a modifier byte follows
//   u8  mod:    the TypeKind spelling, only for a parameterized base
//   then the shape's operands: registers as varint(r + 1) (0 = kNoReg), a
//   block as a varint index, a side-table index as an unsigned varint, an
//   inline immediate as a zigzag varint. Operand b is a register (r + 1) or
//   an immediate (0 followed by the immediate), which also carries kImmB.
void write_instr(Writer& w, const Instr& in) {
  w.u8(static_cast<uint8_t>(in.op) | (in.mod != 0 ? 0x80 : 0x00));
  if (in.mod != 0) w.u8(in.mod);
  const OpInfo& info = op_info(in);
  auto reg = [&](uint16_t r) { put_uvarint(w, r == kNoReg ? 0u : static_cast<uint32_t>(r) + 1); };
  auto index = [&](int32_t i) { put_uvarint(w, static_cast<uint32_t>(i)); };
  auto operand_b = [&] {
    if (!in.imm_b()) {
      reg(in.b);
      return;
    }
    put_uvarint(w, 0);
    if (uses_const_pool(in)) index(in.imm);
    else put_svarint(w, in.imm);
  };
  switch (info.shape) {
    case Shape::Const:
      reg(in.dst);
      if (in.op == Op::ConstNull || in.op == Op::Default) break;
      if (uses_const_pool(in)) index(in.imm);
      else put_svarint(w, in.imm);
      break;
    case Shape::Mov:
    case Shape::Unary:
      reg(in.dst);
      reg(in.a);
      break;
    case Shape::Binary:
      reg(in.dst);
      reg(in.a);
      operand_b();
      break;
    case Shape::Store:
      reg(in.a);
      operand_b();
      reg(in.c);
      break;
    case Shape::Call:
    case Shape::ClosureNew:
      reg(in.dst);
      index(in.imm);
      break;
    case Shape::Jmp: put_uvarint(w, in.b); break;
    case Shape::Br:
      reg(in.a);
      put_uvarint(w, in.b);
      put_uvarint(w, in.c);
      break;
    case Shape::Switch:
      reg(in.a);
      index(in.imm);
      break;
    case Shape::Ret: reg(in.a); break;
    case Shape::Trap: index(in.imm); break;
    case Shape::ConstStr:
      reg(in.dst);
      index(in.imm);
      break;
    case Shape::New:
      reg(in.dst);
      index(in.imm);
      break;
    case Shape::FieldLoad:
      reg(in.dst);
      reg(in.a);
      index(in.imm);
      break;
    case Shape::FieldStore:
      reg(in.a);
      index(in.imm);
      reg(in.c);
      break;
    case Shape::GlobalLoad:
      reg(in.dst);
      index(in.imm);
      break;
    case Shape::GlobalStore:
      reg(in.a);
      index(in.imm);
      break;
    case Shape::TypeOp:
      reg(in.dst);
      reg(in.a);
      index(in.imm);
      break;
    case Shape::Effect: reg(in.a); break;
    case Shape::RefStore:
      reg(in.a);
      reg(in.c);
      break;
    case Shape::ClosureCap:
      reg(in.dst);
      reg(in.a);
      index(in.imm);
      break;
    case Shape::ClosureCall:
      reg(in.dst);
      reg(in.a);
      index(in.imm);
      break;
  }
}
inline constexpr uint32_t kNoBound = 0xFFFFFFFF;  // type-parameter bound: none

// DeclMeta byte: bits 0-1 visibility, bits 2-6 generated kind, bit 7: owner and provenance strings follow.
inline constexpr uint8_t kMetaHasText = 0x80;

// Collects the string and type tables while the sections are written.
class Tables {
 public:
  uint32_t str(const std::string& s) {
    auto [it, inserted] = str_index_.try_emplace(s, static_cast<uint32_t>(strings_.size()));
    if (inserted) strings_.push_back(&it->first);
    return it->second;
  }

  uint32_t type(Type t) {
    // Types are interned, so (kind, nullability, RefType address) identifies one.
    std::string key = std::format("{}:{}:{}", static_cast<int>(t.kind), t.nullable, static_cast<const void*>(t.ref_type));
    if (auto it = type_index_.find(key); it != type_index_.end()) return it->second;
    Writer w;
    uint8_t null_bit = t.is_nullable() ? kTagNullable : 0;
    if (t.is_param()) {
      uint32_t name = str(t.param_name());
      w.u8(kTagParam | null_bit);
      w.u32(name);
      w.u32(t.param_index());
    } else if (t.is_struct()) {
      uint32_t name = str(t.struct_name());
      w.u8(kTagStruct);
      w.u32(name);
    } else if (t.is_byref()) {
      uint32_t elem = type(t.byref_elem());  // elements first: indices only point backwards
      w.u8(kTagByref);
      w.u32(elem);
    } else if (!t.is_ref() || t.is_untyped_ref()) {
      w.u8(static_cast<uint8_t>(t.kind) | null_bit);
    } else if (t.is_string()) {
      w.u8(kTagString | null_bit);
    } else if (t.is_array()) {
      uint32_t elem = type(t.element());  // elements first: indices only point backwards
      ArrayKind kind = t.array_kind();
      uint8_t tag = kind == ArrayKind::Mutable ? kTagArray : kind == ArrayKind::Immutable ? kTagImmArray : kTagRoArray;
      w.u8(tag | null_bit);
      w.u32(elem);
    } else if (t.is_func()) {
      std::vector<uint32_t> params;
      for (Type p : t.fn_params()) params.push_back(type(p));  // params/ret first: indices only point backwards
      uint32_t ret = type(t.fn_ret());
      w.u8(kTagFunc | null_bit);
      w.u32(ret);
      w.u32(static_cast<uint32_t>(params.size()));
      for (uint32_t p : params) w.u32(p);
    } else {
      std::vector<uint32_t> args;
      for (Type a : t.type_args()) args.push_back(type(a));  // arguments first: indices only point backwards
      uint32_t name = str(t.class_name());
      w.u8(kTagClass | null_bit);
      w.u32(name);
      w.u32(static_cast<uint32_t>(args.size()));
      for (uint32_t a : args) w.u32(a);
    }
    auto idx = static_cast<uint32_t>(types_.size());
    types_.push_back(std::move(w.data()));
    type_index_.emplace(std::move(key), idx);
    return idx;
  }

  // MethodRef: one entry per distinct (callee, method, signature); call sites share it.
  uint32_t ref(const CallInfo& ci) {
    auto [it, inserted] = ref_index_.try_emplace(ci.callee + '\0' + ci.method + '\0' + ci.sig,
                                                 static_cast<uint32_t>(ref_index_.size()));
    if (inserted) {
      refs_.u32(str(ci.callee));
      refs_.u32(str(ci.method));
      refs_.u32(str(ci.sig));
    }
    return it->second;
  }

  std::vector<uint8_t> refs_section() {
    Writer w;
    w.u32(static_cast<uint32_t>(ref_index_.size()));
    w.bytes(refs_.data());
    return std::move(w.data());
  }

  std::vector<uint8_t> strings_section() const {
    Writer w;
    w.u32(static_cast<uint32_t>(strings_.size()));
    for (const std::string* s : strings_) {
      w.u32(static_cast<uint32_t>(s->size()));
      w.bytes(*s);
    }
    return std::move(w.data());
  }

  std::vector<uint8_t> types_section() const {
    Writer w;
    w.u32(static_cast<uint32_t>(types_.size()));
    for (const auto& t : types_) w.bytes(t);
    return std::move(w.data());
  }

 private:
  std::unordered_map<std::string, uint32_t> str_index_;  // node-based: keys are stable
  std::vector<const std::string*> strings_;
  std::unordered_map<std::string, uint32_t> type_index_;
  std::vector<std::vector<uint8_t>> types_;
  std::unordered_map<std::string, uint32_t> ref_index_;
  Writer refs_;
};

void write_meta(Writer& w, Tables& t, const DeclMeta& meta) {
  const bool text = !meta.owner.empty() || !meta.provenance.empty();
  w.u8(static_cast<uint8_t>(static_cast<unsigned>(meta.visibility) | (static_cast<unsigned>(meta.generated) << 2) |
                            (text ? kMetaHasText : 0u)));
  if (!text) return;
  w.u32(t.str(meta.owner));
  w.u32(t.str(meta.provenance));
}

std::vector<uint8_t> modules_section(const Module& m, Tables& t) {
  Writer w;
  w.u32(static_cast<uint32_t>(m.modules.size()));
  for (const ModuleDef& d : m.modules) {
    w.u32(t.str(d.name));
    w.u32(t.str(d.version));
    w.u8(d.implicit ? 1 : 0);
    w.u32(static_cast<uint32_t>(d.dependencies.size()));
    for (const std::string& dep : d.dependencies) w.u32(t.str(dep));
  }
  return std::move(w.data());
}

std::vector<uint8_t> globals_section(const Module& m, Tables& t) {
  Writer w;
  w.u32(static_cast<uint32_t>(m.globals.size()));
  for (const GlobalInfo& g : m.globals) {
    w.u32(t.str(g.name));
    w.u32(t.type(g.type));
    w.u32(t.str(g.init));  // v9: lazy initializer ("" = none)
    write_meta(w, t, g.meta);
  }
  w.u32(t.str(m.entry));  // v8: the entry function ("" = main)
  return std::move(w.data());
}

void write_type_params(Writer& w, Tables& t, const std::vector<TypeParam>& tps) {
  w.u32(static_cast<uint32_t>(tps.size()));
  for (const TypeParam& tp : tps) {
    w.u32(t.str(tp.name));
    w.u32(tp.bound.is_void() ? kNoBound : t.type(tp.bound));
  }
}

void write_types(Writer& w, Tables& t, const std::vector<Type>& types) {
  w.u32(static_cast<uint32_t>(types.size()));
  for (Type x : types) w.u32(t.type(x));
}

std::vector<uint8_t> classes_section(const Module& m, Tables& t) {
  Writer w;
  w.u32(static_cast<uint32_t>(m.classes.size()));
  for (const ClassInfo& c : m.classes) {
    w.u32(t.str(c.name));
    uint8_t flags = (c.is_interface ? 1u : 0u) | (c.is_abstract ? 2u : 0u);
    w.u8(flags);
    w.u32(t.str(c.parent));
    w.u32(static_cast<uint32_t>(c.super_interfaces.size()));
    for (const std::string& si : c.super_interfaces) w.u32(t.str(si));
    w.u32(static_cast<uint32_t>(c.fields.size()));
    for (const FieldInfo& f : c.fields) {
      w.u32(t.str(f.name));
      w.u32(t.type(f.type));
      w.u8(f.readonly ? 1 : 0);
      write_meta(w, t, f.meta);
    }
    w.u32(static_cast<uint32_t>(c.vdecls.size()));
    for (const VMethodInfo& vm : c.vdecls) {
      w.u32(t.str(vm.name));
      w.u32(t.str(vm.impl));
      w.u32(t.type(vm.ret));
      w.u32(static_cast<uint32_t>(vm.params.size()));
      for (Type pt : vm.params) w.u32(t.type(pt));
      write_meta(w, t, vm.meta);
    }
    w.u32(static_cast<uint32_t>(c.overrides.size()));
    for (const OverrideInfo& ov : c.overrides) {
      w.u32(t.str(ov.cls));
      w.u32(t.str(ov.name));
      w.u32(t.str(ov.sig));
      w.u32(t.str(ov.impl));
    }
    w.u32(static_cast<uint32_t>(c.iface_impls.size()));
    for (const IfaceImplInfo& ii : c.iface_impls) {
      w.u32(t.str(ii.iface));
      write_types(w, t, ii.iface_args);
      w.u32(static_cast<uint32_t>(ii.entries.size()));
      for (const IfaceEntryInfo& e : ii.entries) {
        w.u32(t.str(e.name));
        w.u32(t.str(e.sig));
        w.u32(t.str(e.impl));
      }
    }
    write_type_params(w, t, c.type_params);
    write_types(w, t, c.parent_args);
    w.u32(static_cast<uint32_t>(c.super_interface_args.size()));
    for (const std::vector<Type>& sa : c.super_interface_args) write_types(w, t, sa);
    write_meta(w, t, c.meta);
  }
  return std::move(w.data());
}

std::vector<uint8_t> structs_section(const Module& m, Tables& t) {
  Writer w;
  w.u32(static_cast<uint32_t>(m.structs.size()));
  for (const StructInfo& st : m.structs) {
    w.u32(t.str(st.name));
    w.u32(st.size);
    w.u32(st.align);
    w.u32(t.str(st.equals_fn));
    w.u32(t.str(st.hash_fn));
    w.u32(static_cast<uint32_t>(st.fields.size()));
    for (const StructField& f : st.fields) {
      w.u32(t.str(f.name));
      w.u32(t.type(f.type));
      w.u32(f.offset);
      write_meta(w, t, f.meta);
    }
    write_meta(w, t, st.meta);
  }
  return std::move(w.data());
}

std::vector<uint8_t> functions_section(const Module& m, Tables& t) {
  Writer w;
  w.u32(static_cast<uint32_t>(m.functions.size()));
  for (const Function& fn : m.functions) {
    w.u32(t.str(fn.name));
    w.u32(t.type(fn.ret));
    w.u32(fn.num_params);
    w.u8(fn.is_extern ? 1 : 0);
    w.u16(fn.num_this_tparams);
    write_type_params(w, t, fn.type_params);
    write_types(w, t, fn.captures);
    w.u32(static_cast<uint32_t>(fn.regs.size()));
    for (const RegInfo& r : fn.regs) {
      w.u32(t.str(r.name));
      w.u32(t.type(r.type));
    }
    w.u32(static_cast<uint32_t>(fn.strings.size()));
    for (const std::string& s : fn.strings) w.u32(t.str(s));
    w.u32(t.str(fn.native_name));
    write_meta(w, t, fn.meta);
    w.u32(static_cast<uint32_t>(fn.calls.size()));
    for (const CallInfo& ci : fn.calls) {
      w.u32(t.ref(ci));
      w.u32(static_cast<uint32_t>(ci.args.size()));
      for (Reg r : ci.args) w.u16(r);
      write_types(w, t, ci.type_args);
    }
    w.u32(static_cast<uint32_t>(fn.members.size()));
    for (const MemberRef& mr : fn.members) {
      w.u32(t.str(mr.cls));
      w.u32(t.str(mr.field));
      write_types(w, t, mr.type_args);
    }
    w.u32(static_cast<uint32_t>(fn.globals.size()));
    for (const GlobalRef& gr : fn.globals) w.u32(t.str(gr.name));
    w.u32(static_cast<uint32_t>(fn.type_ops.size()));
    for (Type to : fn.type_ops) w.u32(t.type(to));
    w.u32(static_cast<uint32_t>(fn.consts.size()));
    for (int64_t c : fn.consts) w.u64(static_cast<uint64_t>(c));
    w.u32(static_cast<uint32_t>(fn.switches.size()));
    for (const SwitchInfo& sw : fn.switches) {
      w.u16(sw.default_block);
      w.u32(static_cast<uint32_t>(sw.cases.size()));
      for (const SwitchCase& c : sw.cases) {
        w.u32(static_cast<uint32_t>(c.value));
        w.u16(c.target);
      }
    }
    w.u32(static_cast<uint32_t>(fn.blocks.size()));
    for (const Block& b : fn.blocks) {
      w.u32(t.str(b.label));
      // The instruction count, then the compact stream's byte length and bytes.
      w.u32(static_cast<uint32_t>(b.instrs.size()));
      Writer code;
      for (const Instr& in : b.instrs) write_instr(code, in);
      w.u32(static_cast<uint32_t>(code.size()));
      w.bytes(code.data());
    }
  }
  return std::move(w.data());
}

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
      if (in.op == Op::ConstNull || in.op == Op::Default) break;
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
  std::vector<std::string> strings;
  std::vector<Type> types;
  std::vector<CallInfo> refs;  // MethodRef table: callee, method and signature only

  const std::string& str(uint32_t i) const {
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
    for (CallInfo& ci : refs) {
      ci.callee = str(r.u32());
      ci.method = str(r.u32());
      ci.sig = str(r.u32());
      if (!ci.sig.empty() && !(ci.sig.size() >= 2 && ci.sig.front() == '[' && ci.sig.back() == ']'))
        corrupt(std::format("references: malformed signature '{}'", ci.sig));
    }
    expect_end(r);
  }

  DeclMeta read_meta(Reader& r) {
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

  void read_types(std::span<const uint8_t> data) {
    Reader r(data, "types");
    uint32_t n = r.count(1, "type");
    types.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
      uint8_t tag = r.u8();
      bool nullable = (tag & kTagNullable) != 0;
      tag &= static_cast<uint8_t>(~kTagNullable);
      if (nullable && tag != static_cast<uint8_t>(TypeKind::Ref) && tag < kTagClass)
        corrupt(std::format("types: non-ref type {} marked nullable", i));
      if (tag == kTagStruct) {
        const std::string& name = str(r.u32());
        if (!valid_class_name(name)) corrupt(std::format("types: invalid struct name in type {}", i));
        types.push_back(Type::struct_(name));
        continue;
      }
      if (tag == kTagByref) {
        uint32_t elem = r.u32();
        if (elem >= types.size()) corrupt(std::format("types: target of type {} is not an earlier type", i));
        const Type e = types[elem];
        if (e.is_void() || e.is_byref() || e.is_ref() || e.is_param())
          corrupt(std::format("types: invalid byref target in type {}", i));
        types.push_back(Type::byref(e));
        continue;
      }
      if (tag == kTagParam) {
        const std::string& name = str(r.u32());
        uint32_t index = r.u32();
        if (!valid_class_name(name) || index > 0xFFFF) corrupt(std::format("types: invalid type parameter in type {}", i));
        types.push_back(Type::param(name, index));
      } else if (tag <= kTagPrimitiveLast || (tag >= kTagIntFirst && tag <= kTagIntLast)) {
        types.push_back(Type(static_cast<TypeKind>(tag)));
      } else if (tag == kTagString) {
        types.push_back(Type::ref_string());
      } else if (tag == kTagClass) {
        const std::string& name = str(r.u32());
        if (!valid_class_name(name)) corrupt(std::format("types: invalid class name in type {}", i));
        std::vector<Type> args(r.count(4, "type argument"));
        for (Type& a : args) {
          uint32_t ai = r.u32();
          if (ai >= types.size()) corrupt(std::format("types: argument of type {} is not an earlier type", i));
          a = types[ai];
          if (!a.is_register_type()) corrupt(std::format("types: invalid type argument in type {}", i));
        }
        types.push_back(Type::ref_class(name, args));
      } else if (tag == kTagArray || tag == kTagImmArray || tag == kTagRoArray) {
        uint32_t elem = r.u32();
        if (elem >= types.size()) corrupt(std::format("types: element of type {} is not an earlier type", i));
        Type e = types[elem];
        if (e.is_void())
          corrupt(std::format("types: invalid array element type in type {}", i));
        ArrayKind kind = tag == kTagArray ? ArrayKind::Mutable
                         : tag == kTagImmArray ? ArrayKind::Immutable
                                               : ArrayKind::ReadOnly;
        types.push_back(Type::ref_array(e, kind));
      } else if (tag == kTagFunc) {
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
        types.push_back(Type::ref_func(params, ret));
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
    std::vector<ClassInfo> classes(r.count(42, "class"));
    for (ClassInfo& c : classes) {
      c.name = str(r.u32());
      uint8_t flags = r.u8();
      if (flags & ~3u) corrupt(std::format("class '{}': invalid class flags", c.name));
      c.is_interface = (flags & 1u) != 0;
      c.is_abstract = (flags & 2u) != 0;
      c.parent = str(r.u32());
      c.super_interfaces.resize(r.count(4, "super-interface"));
      for (std::string& si : c.super_interfaces) si = str(r.u32());
      c.fields.resize(r.count(9, "field"));
      for (FieldInfo& f : c.fields) {
        f.name = str(r.u32());
        f.type = type(r.u32());
        f.readonly = r.u8() != 0;
        f.meta = read_meta(r);
      }
      c.vdecls.resize(r.count(16, "virtual method"));
      for (VMethodInfo& vm : c.vdecls) {
        vm.name = str(r.u32());
        vm.impl = str(r.u32());
        vm.ret = type(r.u32());
        vm.params.resize(r.count(4, "virtual method param"));
        for (Type& pt : vm.params) pt = type(r.u32());
        vm.meta = read_meta(r);
      }
      c.overrides.resize(r.count(16, "override"));
      for (OverrideInfo& ov : c.overrides) {
        ov.cls = str(r.u32());
        ov.name = str(r.u32());
        ov.sig = str(r.u32());
        ov.impl = str(r.u32());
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
      c.parent_args = read_types(r);
      c.super_interface_args.resize(r.count(4, "super-interface argument list"));
      for (std::vector<Type>& sa : c.super_interface_args) sa = read_types(r);
      c.meta = read_meta(r);
    }
    expect_end(r);
    return classes;
  }

  std::vector<StructInfo> read_structs(std::span<const uint8_t> data) {
    Reader r(data, "structs");
    std::vector<StructInfo> structs(r.count(24, "struct"));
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
    }
    expect_end(r);
    return structs;
  }

  std::vector<Function> read_functions(std::span<const uint8_t> data) {
    Reader r(data, "functions");
    std::vector<Function> fns(r.count(55, "function"));  // 13 u32 + 1 u16 + 1 u8 fields at minimum
    for (Function& fn : fns) {
      fn.name = str(r.u32());
      fn.ret = type(r.u32());
      uint32_t num_params = r.u32();
      uint8_t fn_flags = r.u8();
      if (fn_flags & ~1u) corrupt(std::format("function '{}': invalid function flags", fn.name));
      fn.is_extern = (fn_flags & 1u) != 0;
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
      fn.native_name = str(r.u32());
      if (!fn.native_name.empty() && (!fn.is_extern || !is_ir_identifier(fn.native_name)))
        corrupt(std::format("function '{}': invalid native binding", fn.name));
      fn.meta = read_meta(r);
      fn.calls.resize(r.count(12, "call"));
      for (CallInfo& ci : fn.calls) {
        const uint32_t ref = r.u32();
        if (ref >= refs.size()) corrupt(std::format("function '{}': reference index {} out of range", fn.name, ref));
        ci = refs[ref];
        ci.args.resize(r.count(2, "argument"));
        for (Reg& a : ci.args) a = r.u16();
        ci.type_args = read_types(r);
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
      fn.blocks.resize(r.count(8, "block"));
      if (fn.blocks.size() > kMaxBlocks) corrupt(std::format("function '{}': too many blocks", fn.name));
      for (Block& b : fn.blocks) {
        b.label = str(r.u32());
        const uint32_t n = r.count(1, "instruction");
        Reader code = r.sub(r.u32(), std::format("function '{}': instruction stream", fn.name));
        b.instrs.resize(n);
        for (Instr& in : b.instrs) in = read_instr(code, fn.name);
        expect_end(code);
      }
    }
    expect_end(r);
    return fns;
  }

 private:
  std::vector<Type> read_types(Reader& r) {
    std::vector<Type> out(r.count(4, "type"));
    for (Type& t : out) t = type(r.u32());
    return out;
  }

  std::vector<TypeParam> read_type_params(Reader& r) {
    std::vector<TypeParam> out(r.count(8, "type parameter"));
    for (TypeParam& tp : out) {
      tp.name = str(r.u32());
      uint32_t b = r.u32();
      tp.bound = b == kNoBound ? Type::void_() : type(b);
    }
    return out;
  }

  static void expect_end(const Reader& r) {
    if (!r.at_end()) corrupt("trailing bytes in a section");
  }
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
  if (version != kFormatVersion)
    return std::unexpected(std::format("unsupported image format version {} (this kit reads version {})", version,
                                       kFormatVersion));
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
    m.globals = l.read_globals(*known[static_cast<uint32_t>(SectionKind::Globals)], m.entry);
    m.classes = l.read_classes(*known[static_cast<uint32_t>(SectionKind::Classes)]);
    m.functions = l.read_functions(*known[static_cast<uint32_t>(SectionKind::Functions)]);
  } catch (const Corrupt& c) {
    return std::unexpected("corrupt image: " + c.msg);
  }
  if (!options.link) return m;  // linked together with the other parts
  if (auto linked = m.link(); !linked) return std::unexpected("corrupt image: " + linked.error());
  return m;
}

}  // namespace

uint64_t fnv1a64(std::span<const uint8_t> bytes, uint64_t seed) {
  uint64_t h = seed;
  for (uint8_t b : bytes) {
    h ^= b;
    h *= 0x100000001b3ull;
  }
  return h;
}

std::vector<uint8_t> save(const Module& m, SaveOptions options) {
  Tables tables;
  // Globals, classes and functions first: they fill the string and type tables.
  std::vector<uint8_t> globals = globals_section(m, tables);
  std::vector<uint8_t> classes = classes_section(m, tables);
  std::vector<uint8_t> functions = functions_section(m, tables);
  std::vector<uint8_t> structs = structs_section(m, tables);
  std::vector<uint8_t> modules = modules_section(m, tables);
  std::vector<uint8_t> refs = tables.refs_section();
  std::vector<uint8_t> types = tables.types_section();
  std::vector<uint8_t> strings = tables.strings_section();

  struct Part {
    SectionKind kind;
    const std::vector<uint8_t>* data;
  };
  std::vector<uint8_t> machine_code(options.code.begin(), options.code.end());
  std::vector<Part> parts = {{SectionKind::Strings, &strings},
                             {SectionKind::Types, &types},
                             {SectionKind::Classes, &classes},
                             {SectionKind::Functions, &functions},
                             {SectionKind::Globals, &globals},
                             {SectionKind::Structs, &structs},
                             {SectionKind::Modules, &modules},
                             {SectionKind::Refs, &refs}};
  if (!machine_code.empty()) parts.push_back({SectionKind::Code, &machine_code});
  const auto kNumSections = static_cast<uint32_t>(parts.size());

  Writer w;
  w.bytes(std::string_view(kMagic, sizeof kMagic));
  w.u32(kFormatVersion);
  w.u32(options.part ? kFlagPart : 0u);  // flags
  w.u32(kNumSections);
  w.u32(0);  // reserved
  w.u64(0);  // checksum, patched below
  uint64_t offset = kHeaderSize + kNumSections * kSectionEntrySize;
  for (const Part& p : parts) {
    offset = (offset + 7) & ~uint64_t{7};
    w.u32(static_cast<uint32_t>(p.kind));
    w.u32(0);  // section flags
    w.u64(offset);
    w.u64(p.data->size());
    offset += p.data->size();
  }
  for (const Part& p : parts) {
    w.align(8);
    w.bytes(*p.data);
  }
  w.patch_u64(kChecksumOffset, image_checksum(w.data()));
  return std::move(w.data());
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
