#include "image/image.h"

#include <array>
#include <format>
#include <string_view>
#include <unordered_map>

namespace kit::image {

namespace {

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
  kTagPrimitiveLast = static_cast<uint8_t>(TypeKind::Ref),
  kTagIntFirst = static_cast<uint8_t>(TypeKind::I8),
  kTagIntLast = static_cast<uint8_t>(TypeKind::Char),
  kTagClass = 16,
  kTagString = 17,
  kTagArray = 18,
  kTagParam = 19,
  kTagFunc = 20,
  kTagImmArray = 21,
  kTagRoArray = 22,
  kTagStruct = 23,
  kTagByref = 24,
  kTagNullable = 0x80,
};

void put_uvarint(Writer& w, uint32_t v) {
  while (v >= 0x80) {
    w.u8(static_cast<uint8_t>((v & 0x7F) | 0x80));
    v >>= 7;
  }
  w.u8(static_cast<uint8_t>(v));
}

void put_svarint(Writer& w, int32_t v) {
  const uint32_t u = static_cast<uint32_t>(v);
  put_uvarint(w, (u << 1) ^ (v < 0 ? 0xFFFFFFFFu : 0u));
}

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

inline constexpr uint32_t kNoBound = 0xFFFFFFFF;
inline constexpr uint8_t kMetaHasText = 0x80;

class Tables {
 public:
  uint32_t str(const std::string& s) {
    auto [it, inserted] = str_index_.try_emplace(s, static_cast<uint32_t>(strings_.size()));
    if (inserted) strings_.push_back(&it->first);
    return it->second;
  }

  uint32_t type(Type t) {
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
      uint32_t elem = type(t.byref_elem());
      w.u8(kTagByref);
      w.u32(elem);
    } else if (!t.is_ref() || t.is_untyped_ref()) {
      w.u8(static_cast<uint8_t>(t.kind) | null_bit);
    } else if (t.is_string()) {
      w.u8(kTagString | null_bit);
    } else if (t.is_array()) {
      uint32_t elem = type(t.element());
      ArrayKind kind = t.array_kind();
      uint8_t tag = kind == ArrayKind::Mutable ? kTagArray : kind == ArrayKind::Immutable ? kTagImmArray : kTagRoArray;
      w.u8(tag | null_bit);
      w.u32(elem);
    } else if (t.is_func()) {
      std::vector<uint32_t> params;
      for (Type p : t.fn_params()) params.push_back(type(p));
      uint32_t ret = type(t.fn_ret());
      w.u8(kTagFunc | null_bit);
      w.u32(ret);
      w.u32(static_cast<uint32_t>(params.size()));
      for (uint32_t p : params) w.u32(p);
    } else {
      std::vector<uint32_t> args;
      for (Type a : t.type_args()) args.push_back(type(a));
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
  std::unordered_map<std::string, uint32_t> str_index_;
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
    w.u32(t.str(g.init));
    write_meta(w, t, g.meta);
  }
  w.u32(t.str(m.entry));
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
      w.u32(static_cast<uint32_t>(b.instrs.size()));
      Writer code;
      for (const Instr& in : b.instrs) write_instr(code, in);
      w.u32(static_cast<uint32_t>(code.size()));
      w.bytes(code.data());
    }
  }
  return std::move(w.data());
}

uint64_t image_checksum(std::span<const uint8_t> bytes) {
  static constexpr std::array<uint8_t, 8> kZero{};
  uint64_t h = fnv1a64(bytes.first(kChecksumOffset));
  h = fnv1a64(kZero, h);
  return fnv1a64(bytes.subspan(kChecksumOffset + 8), h);
}

}  // namespace

std::vector<uint8_t> save(const Module& m, SaveOptions options) {
  Tables tables;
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
  w.u32(options.part ? kFlagPart : 0u);
  w.u32(kNumSections);
  w.u32(0);
  w.u64(0);
  uint64_t offset = kHeaderSize + kNumSections * kSectionEntrySize;
  for (const Part& p : parts) {
    offset = (offset + 7) & ~uint64_t{7};
    w.u32(static_cast<uint32_t>(p.kind));
    w.u32(0);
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

}  // namespace kit::image
