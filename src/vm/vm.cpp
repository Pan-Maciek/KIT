#include "vm/vm.h"
#include "ir/successors.h"
#include "native/bindings.h"

#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <format>
#include <limits>
#include <type_traits>
#include <unistd.h>

#include "ir/printer.h"
#include "runtime/log.h"

namespace kit {

namespace {

// Two's complement wrapping arithmetic without signed-overflow UB.
template <typename S>
S wrap_add(S x, S y) {
  using U = std::make_unsigned_t<S>;
  return static_cast<S>(static_cast<U>(x) + static_cast<U>(y));
}
template <typename S>
S wrap_sub(S x, S y) {
  using U = std::make_unsigned_t<S>;
  return static_cast<S>(static_cast<U>(x) - static_cast<U>(y));
}
template <typename S>
S wrap_mul(S x, S y) {
  using U = std::make_unsigned_t<S>;
  return static_cast<S>(static_cast<U>(x) * static_cast<U>(y));
}
template <typename S>
S wrap_neg(S x) {
  using U = std::make_unsigned_t<S>;
  return static_cast<S>(U{0} - static_cast<U>(x));
}
template <typename S>
S shift_left(S x, S y) {
  using U = std::make_unsigned_t<S>;
  constexpr S mask = sizeof(S) * 8 - 1;
  return static_cast<S>(static_cast<U>(x) << (y & mask));
}
template <typename S>
S shift_right(S x, S y) {  // arithmetic
  constexpr S mask = sizeof(S) * 8 - 1;
  return static_cast<S>(x >> (y & mask));
}
template <typename S>
S shift_right_unsigned(S x, S y) {
  using U = std::make_unsigned_t<S>;
  constexpr S mask = sizeof(S) * 8 - 1;
  return static_cast<S>(static_cast<U>(x) >> (y & mask));
}

// Truncating, saturating float -> int (NaN -> 0), like the JVM.
template <typename S>
S f64_to_int(double d) {
  constexpr S lo = std::numeric_limits<S>::min();
  constexpr S hi = std::numeric_limits<S>::max();
  if (std::isnan(d)) return 0;
  if (d <= static_cast<double>(lo)) return lo;
  if (d >= static_cast<double>(hi)) return hi;  // hi rounds up to 2^N for i64: still safe
  return static_cast<S>(d);
}

inline Object* as_obj(uint64_t s) { return reinterpret_cast<Object*>(s); }
inline uint64_t from_obj(const Object* o) { return reinterpret_cast<uint64_t>(o); }

// Host and native boundary. Null is accepted only for a nullable target, even
// when the supplied type claims to be non-null. A non-null reference must have
// a compatible declared type and an object whose MethodTable is the expected
// one (or a subtype): a pointer is not a reason to narrow `String?` or to
// relabel `List<String?>` as `List<String>`.
std::expected<void, std::string> check_boundary(const TypeTable& types, std::string_view what, Type expected,
                                               const Value& got) {
  if (!expected.is_ref()) {
    if (got.type != expected)
      return std::unexpected(std::format("{} should be {}, got {}", what, to_string(expected), to_string(got.type)));
    return {};
  }
  if (!got.type.is_ref())
    return std::unexpected(std::format("{} should be {}, got {}", what, to_string(expected), to_string(got.type)));
  if (got.bits == 0) {
    if (!expected.is_nullable())
      return std::unexpected(std::format("{}: null is not a {}", what, to_string(expected)));
    // No object to check. An untyped null is the host's null literal; any
    // other label must still be assignable (so `List<String>` is not a null
    // `List<String?>`).
    if (got.type.is_untyped_ref() || is_assignable(got.type, expected)) return {};
    return std::unexpected(std::format("{} should be {}, got {}", what, to_string(expected), to_string(got.type)));
  }
  if (!is_assignable(got.type, expected))
    return std::unexpected(std::format("{} should be {}, got {}", what, to_string(expected), to_string(got.type)));
  if (expected.is_untyped_ref()) return {};
  const MethodTable* want = types.mt_for(expected);
  if (!want)
    return std::unexpected(types.error().empty() ? std::format("{}: no runtime type for {}", what, to_string(expected))
                                                 : types.error());
  const MethodTable* got_mt = as_obj(got.bits)->mt(types.mt_base());
  if (!got_mt->is_subtype_of(want, types.mt_base()))
    return std::unexpected(std::format("{}: {} is not a {}", what, got_mt->name_view(types.mt_base()), want->name_view(types.mt_base())));
  return {};
}

// Cache key of one instantiation. `ref_type` already distinguishes nested
// nullability; `nullable` distinguishes `String` from `String?`, which share
// a RefType.
std::string instantiation_key(uint32_t fn_index, std::span<const Type> inst) {
  std::string key = std::to_string(fn_index);
  for (Type t : inst)
    key += std::format(":{}/{}/{}", static_cast<int>(t.kind), static_cast<int>(t.nullable),
                       static_cast<const void*>(t.ref_type));
  return key;
}

}  // namespace

namespace {

// The saved state these options let a Vm start from.
std::unique_ptr<Saved> open_saved(const Module& m, const HeapOptions& heap, const JitOptions& jit) {
  // GC stress and dumps need code of their own.
  if (jit.precompiled.empty() || Heap::stresses(heap) || !jit.dump.empty()) return nullptr;
  auto saved = Saved::open(jit.precompiled, jit.precompiled_in_place);
  if (saved) {
    const auto counts = (*saved)->part<uint32_t>(SavedPart::Counts);
    if (counts.size() == 2 && counts[0] == m.function_count() && counts[1] == m.classes.size()) return std::move(*saved);
    saved = std::unexpected("the code section is of another module");
  }
  if (jit.log) log::write("jit", "not using the precompiled code: {}", saved.error());
  return nullptr;
}

std::vector<Type> read_saved_types(const Saved* saved) {
  if (!saved) return {};
  return read_types(saved->part<uint32_t>(SavedPart::Types), saved->part<char>(SavedPart::Names));
}

TypeTable make_types(const Module& m, const Saved* saved, std::span<const Type> types) {
  if (!saved) return TypeTable(m);
  const SavedTypes from{types,
                        saved->part<std::byte>(SavedPart::Arena),
                        saved->part<SavedTable>(SavedPart::Tables),
                        saved->part<SavedTypeArg>(SavedPart::TypeArgs),
                        saved->part<uint32_t>(SavedPart::Values),
                        saved->part<SavedGvmBody>(SavedPart::GvmBodies)};
  return TypeTable(m, &from);
}

}  // namespace

Vm::Vm(const Module& m, HeapOptions heap_options, JitOptions jit_options)
    : module_(m),
      saved_(open_saved(m, heap_options, jit_options)),
      saved_types_(read_saved_types(saved_.get())),
      types_(make_types(m, saved_.get(), saved_types_)),
      heap_(types_.mt_base(), heap_options),
      globals_(m.globals.size(), 0),
      globals_ref_map_(RefMap::for_globals(m.globals)) {
  log::startup("make the types");
  main_task_roots_ = heap_.roots().add_source(main_task_);
  global_roots_ = heap_.roots().add_block(globals_.data(), globals_ref_map_);
  global_ready_.assign(m.globals.size(), 1);
  global_init_fn_.assign(m.globals.size(), kUnresolved);
  init_started_.assign(m.function_count(), 0);
  for (std::size_t i = 0; i < m.globals.size(); ++i)
    if (!m.globals[i].init.empty()) global_init_fn_[i] = m.index_of(m.globals[i].init);
  load_immortals();
  mark_uninitialized();
  register_builtin_natives(natives_);
  plain_.resize(m.function_count());
  if (saved_) {
    bodies_.resize(saved_->part<SavedBody>(SavedPart::Bodies).size());
    heap_.add_image(saved_->part<const std::byte>(SavedPart::Literals));
    for (const SavedGvmKey& k : saved_->part<SavedGvmKey>(SavedPart::GvmKeys))
      gvm_keys_.push_back({meta_at<MethodTable>(types_.mt_base(), k.iface_off), k.decl_class, k.slot,
                           saved_list(k.args, k.arg_count)});
  }
  log::startup("make the globals and natives");
  restartable_ = jit_options.restartable;
  jit_ = std::make_unique<Jit>(*this, std::move(jit_options));
}

Vm::~Vm() {
  jit_.reset();
  for (const FnBody* b : bodies_)
    if (b) b->~FnBody();
}

std::vector<Type> Vm::saved_list(uint32_t first, uint32_t count) const {
  std::vector<Type> out;
  for (uint32_t type : saved_->part<uint32_t>(SavedPart::InstTypes).subspan(first, count)) out.push_back(saved_types_[type]);
  return out;
}

uint32_t Vm::saved_body(uint32_t fn_index, std::span<const Type> inst) const {
  if (!saved_) return kNoBodyId;
  const auto bodies = saved_->part<SavedBody>(SavedPart::Bodies);
  const auto types = saved_->part<uint32_t>(SavedPart::InstTypes);
  for (uint32_t id = saved_->part<uint32_t>(SavedPart::FirstBody)[fn_index]; id != kNoIndex; id = bodies[id].next) {
    const auto args = types.subspan(bodies[id].inst, bodies[id].inst_count);
    if (std::ranges::equal(args, inst, {}, [&](uint32_t type) { return saved_types_[type]; })) return id;
  }
  return kNoBodyId;
}

const FnBody& Vm::body(uint32_t id) {
  if (!bodies_[id]) {
    const SavedBody& b = saved_->part<SavedBody>(SavedPart::Bodies)[id];
    if (auto made = body_for(b.fn_index, saved_list(b.inst, b.inst_count)); !made) jit_fatal(made.error());
  }
  return *bodies_[id];
}

const std::vector<StringObject*>& Vm::literals(uint32_t fn_index) {
  auto [it, added] = strings_.try_emplace(fn_index);
  if (!added) return it->second;
  if (saved_) {
    const SavedStrings& s = saved_->part<SavedStrings>(SavedPart::Strings)[fn_index];
    std::byte* objects = saved_->part<std::byte>(SavedPart::Literals).data();
    for (uint32_t at : saved_->part<uint32_t>(SavedPart::LiteralAt).subspan(s.first, s.count))
      it->second.push_back(reinterpret_cast<StringObject*>(objects + at));
    if (s.count != 0) return it->second;
  }
  for (const std::string& str : module_.function(fn_index).strings)
    it->second.push_back(heap_.alloc_image_string(types_.string_mt(), str));
  return it->second;
}

uint32_t FnBody::site_of(const Instr* in) const {
  std::size_t before = 1;
  for (std::size_t i = 0; i < block_start.size(); ++i) {
    const std::size_t n = fn->blocks[i].instrs.size();
    if (std::greater_equal<>{}(in, block_start[i]) && std::less<>{}(in, block_start[i] + n))
      return static_cast<uint32_t>(before + static_cast<std::size_t>(in - block_start[i]));
    before += n;
  }
  return 0;
}

FnBody::SitePosition FnBody::locate(uint32_t site) const {
  if (site == 0) return {block_start.size(), 0};
  std::size_t index = site - 1, block = 0;
  while (block < block_start.size() && index >= fn->blocks[block].instrs.size()) index -= fn->blocks[block++].instrs.size();
  return {block, index};
}

const Instr* FnBody::instr_at(uint32_t site) const {
  const SitePosition at = locate(site);
  return at.block < block_start.size() ? block_start[at.block] + at.index : nullptr;
}

std::expected<const FnBody*, std::string> Vm::body_for(uint32_t fn_index, std::span<const Type> inst_in) {
  const Function& fn = module_.function(fn_index);
  // Exact arguments: the first call must not choose the body, cached targets
  // or noncapturing closure singleton of an instantiation that differs only
  // in nullability.
  std::vector<Type> inst(inst_in.begin(), inst_in.end());
  const FnBody** slot;
  if (inst.empty()) {
    slot = &plain_[fn_index];
  } else {
    slot = &instantiations_[instantiation_key(fn_index, inst)];
  }
  if (*slot) return *slot;
  std::string what = fn.name;
  if (!inst.empty()) {
    what += '<';
    for (std::size_t i = 0; i < inst.size(); ++i) what += (i ? ", " : "") + element_spelling(inst[i]);
    what += '>';
  }
  auto fail = [&](std::string msg) { return std::unexpected(std::format("invalid instantiation {}: {}", what, msg)); };
  if (inst.size() != fn.type_params.size()) return fail("wrong number of type arguments");

  const uint32_t saved = saved_body(fn_index, inst);
  if (saved == kNoBodyId && bodies_.size() >= kMaxBodies) jit_fatal(std::format("more than {} function bodies", kMaxBodies));
  const uint32_t id = saved != kNoBodyId ? saved : static_cast<uint32_t>(bodies_.size());
  struct Unmake {
    void operator()(FnBody* body) const { body->~FnBody(); }
  };
  std::unique_ptr<FnBody, Unmake> b(new (body_room_.as<FnBody>() + id) FnBody());
  b->fn = &fn;
  b->fn_index = fn_index;
  b->inst = inst;
  b->strings = &literals(fn_index);
  b->frame_slots = static_cast<uint32_t>(fn.regs.size());
  auto publish = [&]() -> const FnBody* {
    b->id = id;
    if (saved == kNoBodyId) {
      bodies_.push_back(b.get());
    } else {
      bodies_[id] = b.get();
      if (const uint32_t at = saved_->part<SavedBody>(SavedPart::Bodies)[id].singleton; at != kNoIndex)
        b->singleton = reinterpret_cast<ClosureObject*>(saved_->part<std::byte>(SavedPart::Literals).data() + at);
    }
    jit_->add_body(*b);
    return *slot = b.release();
  };
  if (fn.is_extern()) {
    if (auto error = binding_error(fn); !error.empty()) return fail(error);
    return publish();
  }
  auto closed = [&](Type t) { return t.subst(inst); };
  auto mt_of = [&](Type t) -> std::expected<const MethodTable*, std::string> {
    auto c = closed(t);
    if (!c) return fail(std::format("type {} is invalid here", to_string(t)));
    const MethodTable* mt = types_.mt_for(*c);
    if (!mt && !types_.error().empty()) return std::unexpected(types_.error());
    return mt;
  };

  // Registers: the frame layout, the RefMap and array MethodTables under this instantiation.
  std::vector<Type> reg_types;
  std::vector<uint32_t> byref_bases;  // storage slots holding references: byref bases, and refs inside struct registers
  for (std::size_t i = 0; i < fn.regs.size(); ++i) {
    auto t = closed(fn.regs[i].type);
    if (!t) return fail(std::format("register %{} has type {}", fn.regs[i].name, to_string(fn.regs[i].type)));
    reg_types.push_back(*t);
    // Array registers (array.new), and the registers of classes with an inline array (new.inline, field.array.*;
    // a String has one when its bytes are inline).
    const MethodTable* reg_table = nullptr;
    if (t->is_array()) {
      reg_table = types_.mt_for(*t);
    } else if (t->is_ref() && !t->is_untyped_ref() && (t->is_class() || t->is_string()) && t->type_args().empty()) {
      const MethodTable* m = types_.mt_for(*t);
      if (m && m->component_size != 0) reg_table = m;
    }
    b->reg_mt.push_back(reg_table);
    if (!t->is_wide()) continue;
    if (b->wide_offset.empty()) b->wide_offset.assign(fn.regs.size(), 0);
    b->wide_offset[i] = b->frame_slots;
    if (t->is_byref()) {
      byref_bases.push_back(b->frame_slots);
      b->frame_slots += 2;  // base object (or null), then byte offset from it (an address if null)
    } else {
      if (const ValueLayout* v = types_.value_layout(*t))  // references inside the struct (8-aligned)
        for (const GcRun& run : v->ref_runs)
          for (uint32_t k = 0; k < run.count; ++k) byref_bases.push_back(b->frame_slots + run.offset / 8 + k);
      b->frame_slots += (types_.struct_size(*t) + 7) / 8;  // ValueLayout::frame_slots for a struct
    }
    if (b->frame_slots > kMaxRegs) return fail("frame is too large");
  }
  b->ref_map.words.assign((b->frame_slots + 63) / 64, 0);
  auto set_ref = [&](std::size_t slot) { b->ref_map.words[slot / 64] |= uint64_t{1} << (slot % 64); };
  for (std::size_t i = 0; i < fn.regs.size(); ++i)
    if (reg_types[i].is_ref()) set_ref(i);
  for (uint32_t slot : byref_bases) set_ref(slot);
  b->capture_is_ref.reserve(fn.captures.size());
  for (std::size_t i = 0; i < fn.captures.size(); ++i) {
    auto ct = closed(fn.captures[i]);
    if (!ct) return fail(std::format("capture {} has type {}", i, to_string(fn.captures[i])));
    b->capture_is_ref.push_back(ct->is_ref() ? 1 : 0);
    b->capture_slot.push_back(b->capture_slots);
    b->capture_slots += ct->is_wide() ? (types_.struct_size(*ct) + 7) / 8 : 1;
    if (ct->is_wide()) b->copies_structs = true;
  }
  b->closure_sites.resize(fn.calls.size());
  // Classes and fields named by the body.
  std::vector<Type> field_types;  // per member: the field's closed type (void for `new`)
  for (const MemberRef& mr : fn.members) {
    if (mr.struct_index != kUnresolved) {
      const StructInfo& st = module_.structs[mr.struct_index];
      auto t = closed(Type::struct_(st.name, mr.type_args));
      const ValueLayout* v = t ? types_.value_layout(*t) : nullptr;
      if (!v) return fail(types_.error().empty() ? std::format("struct {} has no layout", st.name) : types_.error());
      b->member_mt.push_back(nullptr);
      b->member_offset.push_back(v->field_offsets[mr.field_index]);
      field_types.push_back(v->field_types[mr.field_index]);
      continue;
    }
    const ClassInfo& c = module_.classes[mr.class_index];
    auto mt = mt_of(Type::ref_class(c.name, mr.type_args));
    if (!mt) return std::unexpected(mt.error());
    b->member_mt.push_back(*mt);
    b->member_offset.push_back(mr.field.empty() ? 0 : (*mt)->field_offsets.span(types_.mt_base())[mr.field_index]);
    Type ft = Type::void_();
    if (!mr.field.empty()) {
      auto f = c.fields[mr.field_index].type.subst(mr.type_args);
      if (f) f = closed(*f);
      if (!f) return fail(std::format("field {}.{} has an invalid type", c.name, mr.field));
      ft = *f;
    }
    field_types.push_back(ft);
  }
  for (const GlobalRef& gr : fn.globals) b->global_index.push_back(gr.global_index);
  for (const CallInfo& ci : fn.calls) {
    const MethodTable* imt = nullptr;
    if (!ci.method.empty()) {
      // A generic method's call also names the method's type arguments, after the class's.
      std::span<const Type> class_args = ci.type_args;
      if (ci.callee_index < module_.classes.size())
        class_args = class_args.first(std::min(class_args.size(), module_.classes[ci.callee_index].type_params.size()));
      auto mt = mt_of(Type::ref_class(ci.callee, std::vector<Type>(class_args.begin(), class_args.end())));
      if (!mt) return std::unexpected(mt.error());
      imt = *mt;
    }
    b->call_iface_mt.push_back(imt);
    uint32_t gvm = kNoGvm;
    // A call of a generic virtual method: the type arguments after the class's own are the method's.
    if (!ci.method.empty() && ci.slot_index != kUnresolved) {
      const ClassInfo& owner = module_.classes[ci.callee_index];
      const VMethodInfo& slot = owner.vtable[ci.slot_index];
      if (!slot.type_params.empty()) {
        GvmKey key{imt, slot.decl_class, ci.slot_index, {}};
        for (std::size_t i = owner.type_params.size(); i < ci.type_args.size(); ++i) {
          auto t = ci.type_args[i].subst(b->inst);
          if (!t) return std::unexpected(std::format("invalid type argument of generic method '{}'", ci.method));
          key.args.push_back(*t);
        }
        gvm = gvm_id(std::move(key));
      }
    }
    b->call_gvm.push_back(gvm);
  }
  b->call_target.assign(fn.calls.size(), nullptr);
  for (Type to : fn.type_ops) {
    auto mt = mt_of(to);
    if (!mt) return std::unexpected(mt.error());
    b->type_op_mt.push_back(*mt);
  }
  for (const ExceptionHandler& h : fn.handlers) {
    auto mt = mt_of(Type::ref_class(h.catch_class));
    if (!mt) return std::unexpected(mt.error());
    b->handler_mt.push_back(*mt);
  }
  // Code: generic functions get a quickened copy with concrete `.t` ops, and
  // so does any function with a `call.t` on concrete values.
  const bool quicken = fn.is_generic() || std::ranges::any_of(fn.blocks, [](const Block& blk) {
    return std::ranges::any_of(blk.instrs, [](const Instr& in) { return in.op == Op::CallT; });
  });
  if (!quicken) {
    for (const Block& blk : fn.blocks) b->block_start.push_back(blk.instrs.data());
  } else {
    b->code.reserve(fn.blocks.size());
    for (const Block& blk : fn.blocks) {
      std::vector<Instr>& out = b->code.emplace_back(blk.instrs);
      for (Instr& in : out) {
        if (in.op == Op::CallT) {
          quicken_call_t(in, fn.calls[static_cast<std::size_t>(in.imm)], reg_types);
          continue;
        }
        if (!is_t_op(in)) continue;
        Type storage;
        if (op_family(in.op) == Family::RefLoad || op_family(in.op) == Family::RefStore)
          storage = reg_types[in.a].byref_elem();  // `byref<#T>` in a generic body
        else if (op_family(in.op) == Family::FieldLoad || op_family(in.op) == Family::FieldStore)
          storage = field_types[static_cast<std::size_t>(in.imm)];
        else if (op_family(in.op) == Family::ArrayNew) storage = reg_types[in.dst].element();
        else storage = reg_types[in.a].element();
        const TypeKind kind = storage.kind;
        if (kind == TypeKind::Struct || storage.is_opt_value()) {  // a whole value copy stays `.t`
          b->copies_structs = true;
          continue;
        }
        in.mod = static_cast<uint8_t>(kind == TypeKind::Param || kind == TypeKind::Void ? TypeKind::Ref
                                                                                       : access_kind(kind));
      }
      b->block_start.push_back(out.data());
    }
  }
  if (!quicken) {
    for (const Block& blk : fn.blocks)
      for (const Instr& in : blk.instrs)
        if (is_t_op(in)) b->copies_structs = true;
  }
  // So do the optional ops, which only the baseline templates know.
  for (const Block& blk : fn.blocks)
    for (const Instr& in : blk.instrs)
      if (in.op == Op::OptNone || in.op == Op::OptLift || in.op == Op::OptIsNone || in.op == Op::OptUnwrap)
        b->copies_structs = true;
  // Struct copies keep a body out of the optimizing tiers even without a struct register.
  if (b->copies_structs && b->wide_offset.empty()) b->wide_offset.assign(fn.regs.size(), 0);
  b->reg_types = std::move(reg_types);
  b->has_loops = has_cycle(fn);
  return publish();
}

// call.t on values of a closed type: primitives compare / hash by value (NaN
// equals NaN here), references call the object's method.
void Vm::quicken_call_t(Instr& in, const CallInfo& ci, std::span<const Type> reg_types) {
  bool eq = ci.method == "equals";
  Op op;
  TypeKind mod = TypeKind::Void;
  if (const Type t = reg_types[ci.args[0]]; t.is_opt_value() && !t.is_struct()) {  // imm is -1 - the payload's kind
    in.op = eq ? Op::EqStruct : Op::HashStruct;
    in.a = ci.args[0];
    in.b = eq ? ci.args[1] : in.b;
    in.imm = -1 - static_cast<int32_t>(t.kind);
    return;
  }
  switch (reg_types[ci.args[0]].kind) {
    case TypeKind::I8:
    case TypeKind::U8:
    case TypeKind::I16:
    case TypeKind::U16:
    case TypeKind::U32:
    case TypeKind::Char:
    case TypeKind::I32: op = eq ? Op::Eq : Op::Hash; mod = TypeKind::I32; break;
    case TypeKind::U64:
    case TypeKind::I64: op = eq ? Op::Eq : Op::Hash; mod = TypeKind::I64; break;
    case TypeKind::F64:
      op = eq ? Op::EqF64Same : Op::Hash;
      mod = eq ? TypeKind::Void : TypeKind::F64;
      break;
    case TypeKind::Bool: op = eq ? Op::Eq : Op::Hash; mod = TypeKind::Bool; break;
    case TypeKind::Struct: {
      const ValueLayout& v = *types_.value_layout(reg_types[ci.args[0]]);
      if (!(eq ? v.info->equals_fn : v.info->hash_fn).empty()) {  // a direct call; imm stays the call index
        in.op = Op::Call;
        return;
      }
      in.op = eq ? Op::EqStruct : Op::HashStruct;  // field by field; imm is the struct
      in.a = ci.args[0];
      in.b = eq ? ci.args[1] : in.b;
      in.imm = static_cast<int32_t>(v.id);
      return;
    }
    default: in.op = eq ? Op::EqVirt : Op::HashVirt; return;  // imm stays the call index
  }
  in.op = op;
  in.mod = static_cast<uint8_t>(mod);
  in.a = ci.args[0];
  in.b = eq ? ci.args[1] : in.b;
  in.imm = 0;
}

std::expected<const FnBody*, std::string> Vm::body_for_receiver(uint32_t fn_index, const MethodTable* recv,
                                                                const MethodTable* matched_iface,
                                                                std::span<const Type> method_args) {
  const Function& fn = module_.function(fn_index);
  if (!fn.is_generic()) return body_for(fn_index, {});
  // Verified: an implementation's type parameters are its `this` parameters and then the method's own.
  if (fn.num_this_tparams == 0) return body_for(fn_index, method_args);
  auto with = [&](std::span<const Type> class_args) {
    std::vector<Type> args(class_args.begin(), class_args.end());
    args.insert(args.end(), method_args.begin(), method_args.end());
    return body_for(fn_index, args);
  };
  const auto [known, added] = receiver_class_.try_emplace(fn_index, kUnresolved);
  if (added) known->second = module_.class_index(fn.regs[0].type.class_name());
  const uint32_t cls = known->second;
  const std::byte* const base = types_.mt_base();
  if (recv->class_index == cls) return with(recv->type_args.span(base));
  // A default method of a generic interface: `this` parameters are the interface's.
  // Two entries can share a definition (`I<String>` and `I<String?>`); the call's
  // matched entry is the instantiation. A class index alone cannot choose.
  if (matched_iface && matched_iface->class_index == cls) return with(matched_iface->type_args.span(base));
  const MethodTable* found = nullptr;
  for (const InterfaceEntry& ie : recv->itables.span(base)) {
    const MethodTable* iface = ie.iface(base);
    if (iface->class_index != cls) continue;
    if (found && found != iface)
      return std::unexpected(std::format("ambiguous instantiation of '{}' on {}", fn.name, recv->name_view(base)));
    found = iface;
  }
  if (found) return with(found->type_args.span(base));
  return std::unexpected(
      std::format("internal error: no generic context for '{}' on {}", fn.name, recv->name_view(base)));
}

uint32_t Vm::gvm_id(GvmKey key) {
  for (std::size_t i = 0; i < gvm_keys_.size(); ++i)
    if (gvm_keys_[i] == key) return static_cast<uint32_t>(i);
  gvm_keys_.push_back(std::move(key));
  return static_cast<uint32_t>(gvm_keys_.size() - 1);
}

uint32_t Vm::gvm_impl(uint32_t id, const MethodTable* mt, const MethodTable** matched) const {
  const GvmKey& key = gvm_keys_[id];
  const std::byte* const base = types_.mt_base();
  for (const InterfaceEntry& ie : mt->itables.span(base))
    if (ie.iface_off == key.iface->mt_off) {
      if (matched) *matched = key.iface;
      return ie.methods.span(base)[key.slot];
    }
  return kUnresolved;
}

std::expected<const FnBody*, std::string> Vm::dispatch_generic(uint32_t id, const MethodTable* mt) {
  if (id < mt->gvm_count && mt->gvm_ids[id] != kNoBodyId) return &body(mt->gvm_ids[id]);
  const MethodTable* matched = nullptr;
  const uint32_t impl = gvm_impl(id, mt, &matched);
  if (impl == kUnresolved) return std::unexpected("generic method dispatch failed");
  const std::vector<Type> args = gvm_keys_[id].args;  // body_for may number more
  auto res = body_for_receiver(impl, mt, matched, args);
  if (res) types_.set_gvm(mt, id, (*res)->id);
  return res;
}

std::expected<const FnBody*, std::string> Vm::resolve_call(const FnBody& caller, std::size_t call_index) {
  const CallInfo& ci = caller.fn->calls[call_index];
  std::vector<Type> args;
  for (Type t : ci.type_args) {
    auto c = t.subst(caller.inst);
    if (!c) return std::unexpected(std::format("invalid instantiation of '{}': type argument {} is invalid",
                                               ci.callee, to_string(t)));
    args.push_back(*c);
  }
  uint32_t callee = ci.callee_index;
  if (!ci.method.empty()) {  // `call.t` quickened to a struct's own equals / hash, instantiated with its arguments
    const ValueLayout& v = *types_.value_layout(caller.reg_types[ci.args[0]]);
    callee = ci.method == "equals" ? v.info->equals_index : v.info->hash_index;
    args.assign(v.type.type_args().begin(), v.type.type_args().end());
  }
  auto r = body_for(callee, args);
  if (r) caller.call_target[call_index] = *r;
  return r;
}

std::expected<const FnBody::ClosureSite*, std::string> Vm::resolve_closure(const FnBody& caller,
                                                                                      std::size_t call_index) {
  FnBody::ClosureSite& site = caller.closure_sites[call_index];
  if (site.body) return &site;
  const CallInfo& ci = caller.fn->calls[call_index];
  std::vector<Type> args;
  for (Type t : ci.type_args) {
    auto c = t.subst(caller.inst);
    if (!c)
      return std::unexpected(std::format("invalid instantiation of '{}': type argument {} is invalid",
                                         ci.callee, to_string(t)));
    args.push_back(*c);
  }
  auto target = body_for(ci.callee_index, args);
  if (!target) return std::unexpected(target.error());
  const FnBody* cb = *target;
  const Function* callee = cb->fn;
  std::vector<Type> params;
  params.reserve(callee->num_params - 1);
  for (std::size_t i = 1; i < callee->num_params; ++i) {
    auto pt = callee->regs[i].type.subst(args);
    if (!pt) return std::unexpected(std::format("invalid closure instantiation of '{}'", callee->name));
    params.push_back(*pt);
  }
  auto ret = callee->ret.subst(args);
  if (!ret) return std::unexpected(std::format("invalid closure instantiation of '{}'", callee->name));
  std::vector<Type> cap_types;
  cap_types.reserve(callee->captures.size());
  for (Type ct : callee->captures) {
    auto s = ct.subst(args);
    if (!s) return std::unexpected(std::format("invalid closure instantiation of '{}'", callee->name));
    cap_types.push_back(*s);
  }
  Type fn_ty = Type::ref_func(params, *ret, callee->fallible);
  const MethodTable* fn_mt = types_.mt_for(fn_ty);
  if (!fn_mt) return std::unexpected(types_.error().empty() ? "invalid closure function type" : types_.error());
  ClosureObject* singleton = nullptr;
  const MethodTable* cmt = nullptr;
  if (cap_types.empty() && cb->singleton) {
    singleton = cb->singleton;
    cmt = singleton->mt(types_.mt_base());
  } else {
    cmt = types_.make_closure_mt(fn_mt, cap_types, fn_mt->name_view(types_.mt_base()));
    if (cap_types.empty()) {
      singleton = heap_.alloc_image_closure(cmt, cb->id);
      cb->singleton = singleton;
    }
  }
  site = {cb, cmt, singleton};
  return &site;
}

std::expected<const FnBody*, std::string> Vm::dispatch(const FnBody& caller, std::size_t call_index, Op op,
                                                                const MethodTable* mt) {
  const CallInfo& ci = caller.fn->calls[call_index];
  if (call_index < caller.call_gvm.size() && caller.call_gvm[call_index] != kNoGvm)
    return dispatch_generic(caller.call_gvm[call_index], mt);
  (void)op;  // call.iface, or the virtual forms of call.t (on `Any`)
  uint32_t* cache = nullptr;
  uint32_t impl = kUnresolved;
  const MethodTable* matched = nullptr;
  const std::byte* const base = types_.mt_base();
  const MethodTable* iface_mt = caller.call_iface_mt[call_index];
  for (const InterfaceEntry& ie : mt->itables.span(base)) {
    if (iface_mt && ie.iface_off == iface_mt->mt_off) {
      cache = &ie.body_ids.span(base)[ci.slot_index];
      impl = ie.methods.span(base)[ci.slot_index];
      matched = iface_mt;
      break;
    }
  }
  if (!cache) return std::unexpected("interface method dispatch failed");
  // The receiver's table of interface slots by color is what JIT code reads first (CallInfo::color).
  auto remember = [&](const FnBody* body) {
    if (ci.color == kNoColor) return;
    const std::span<uint32_t> ids = mt->dispatch_ids_span(base);
    if (ci.color < ids.size()) ids[ci.color] = body->id;
  };
  if (*cache != kNoBodyId) {
    const FnBody& known = body(*cache);
    remember(&known);
    return &known;
  }
  auto res = body_for_receiver(impl, mt, matched);
  if (res) {
    *cache = (*res)->id;
    remember(*res);
  }
  return res;
}

namespace {

// How deeply type arguments nest: Box<Array<i32>> is 2.
int type_depth(Type t) {
  if (!t.is_ref() || !t.ref_type) return 0;
  int inner = 0;
  if (t.is_array()) {
    inner = type_depth(t.element()) + 1;
  } else if (t.is_func()) {
    for (Type p : t.fn_params()) inner = std::max(inner, type_depth(p) + 1);
    inner = std::max(inner, type_depth(t.fn_ret()) + 1);
  } else if (!t.is_untyped_ref() && t != Type::ref_string()) {
    for (Type a : t.type_args()) inner = std::max(inner, type_depth(a) + 1);
  }
  return inner;
}

}  // namespace

std::vector<uint8_t> Vm::load_reachable() {
  constexpr int kMaxDepth = 8;
  // Failures are left for run time, which reports them where they happen.
  for (std::string_view root : {std::string_view("__kit_init"), module_.entry_name()}) {
    uint32_t fn = module_.index_of(root);
    if (fn != kUnresolved && !module_.function(fn).is_generic()) (void)body_for(fn, {});
  }
  std::vector<uint8_t> scanned;
  std::size_t next_mt = 0;
  // Per MethodTable: how many generic methods it has been given.
  std::vector<uint32_t> gvm_done;
  auto gvm_pending = [&] {
    gvm_done.resize(types_.size());
    return std::ranges::any_of(gvm_done, [&](uint32_t n) { return n < gvm_keys_.size(); });
  };
  while (scanned.size() < bodies_.size() || next_mt < types_.size() || gvm_pending()) {
    while (scanned.size() < bodies_.size()) {
      const FnBody& b = *bodies_[scanned.size()];
      const bool deep = std::ranges::any_of(b.inst, [](Type t) { return type_depth(t) >= kMaxDepth; });
      scanned.push_back(!deep && !b.fn->is_extern());
      if (!scanned.back()) continue;
      for (std::size_t bi = 0; bi < b.fn->blocks.size(); ++bi) {
        const Instr* code = b.block_start[bi];
        for (std::size_t i = 0; i < b.fn->blocks[bi].instrs.size(); ++i) {
          const Instr& in = code[i];
          const Shape shape = op_info(in).shape;
          if (plain_call(in.op) == Op::Call) {
            (void)resolve_call(b, static_cast<std::size_t>(in.imm));
          } else if (in.op == Op::ClosureNew) {
            (void)resolve_closure(b, static_cast<std::size_t>(in.imm));
          } else if (in.op == Op::ConstObj || in.op == Op::ConstEntries) {
            const ClassInfo& c = module_.classes[b.fn->members[static_cast<std::size_t>(in.imm)].class_index];
            if (c.immortal_init_index != kUnresolved) (void)body_for(c.immortal_init_index, {});
          } else if (shape == Shape::GlobalLoad || shape == Shape::GlobalStore) {
            const uint32_t init = global_init_fn_[b.global_index[static_cast<std::size_t>(in.imm)]];
            if (init != kUnresolved) (void)body_for(init, {});
          }
        }
      }
    }
    // Any interface method of a type that can have instances may be called.
    for (; next_mt < types_.size(); ++next_mt) {
      const MethodTable* mt = types_.at(next_mt);
      if (mt->is_interface || mt->has_no_instances) continue;
      const std::byte* const base = types_.mt_base();
      const bool deep =
          std::ranges::any_of(mt->type_args.span(base), [](Type t) { return type_depth(t) >= kMaxDepth; });
      if (deep) continue;
      // Generic methods need type arguments: see below.
      auto plain = [&](uint32_t impl) {
        return impl < module_.function_count() && !module_.function(impl).blocks.empty() &&
               module_.function(impl).type_params.size() == module_.function(impl).num_this_tparams;
      };
      for (const InterfaceEntry& ie : mt->itables.span(base))
        for (uint32_t impl : ie.methods.span(base))
          if (plain(impl)) (void)body_for_receiver(impl, mt, ie.iface(base));
    }
    // Every numbered generic method on every type that can have instances and implements it.
    gvm_done.resize(types_.size());
    for (std::size_t i = 0; i < gvm_done.size(); ++i) {
      const MethodTable* mt = types_.at(i);
      auto deep = [](std::span<const Type> ts) {
        return std::ranges::any_of(ts, [](Type t) { return type_depth(t) >= kMaxDepth; });
      };
      while (gvm_done[i] < gvm_keys_.size()) {
        const uint32_t id = gvm_done[i]++;
        if (mt->is_interface || mt->has_no_instances || deep(mt->type_args.span(types_.mt_base())) || deep(gvm_keys_[id].args))
          continue;
        const uint32_t impl = gvm_impl(id, mt, nullptr);
        if (impl < module_.function_count() && !module_.function(impl).blocks.empty())
          (void)dispatch_generic(id, mt);
      }
    }
  }
  return scanned;
}

LeafFn Vm::leaf_native(const Function& fn) const {
  auto it = natives_.find(fn.binding());
  if (it == natives_.end() || !it->second.leaf) return nullptr;
  const NativeEntry& entry = it->second;
  if (entry.params.size() != fn.num_params || entry.ret != fn.ret) return nullptr;
  for (std::size_t i = 0; i < entry.params.size(); ++i)
    if (entry.params[i] != fn.regs[i].type) return nullptr;
  return entry.leaf;
}

void Vm::register_native(std::string name, NativeEntry entry) {
  natives_[std::move(name)] = std::move(entry);
}

void Vm::write_stdout(std::string_view text) {
  if (capture_output) {
    *capture_output += text;
  } else if (capture_stdout_enabled) {
    captured_stdout.append(text);
  } else if (!text.empty()) {
    std::fwrite(text.data(), 1, text.size(), stdout);
  }
}

void Vm::write_stderr(std::string_view text) {
  if (capture_stderr) {
    *capture_stderr += text;
  } else if (!text.empty()) {
    std::fwrite(text.data(), 1, text.size(), stderr);
  }
}

void Vm::print_line(std::string_view text) {
  write_stdout(text);
  write_stdout("\n");
}

void Vm::flush_stdout() {
  if (!capture_output && !capture_stdout_enabled) std::fflush(stdout);
}

int32_t Vm::read_stdin(uint8_t* dst, std::size_t max_len) {
  if (stdin_pending_pos < stdin_pending.size() && max_len > 0) {
    const std::size_t n = std::min(max_len, stdin_pending.size() - stdin_pending_pos);
    std::memcpy(dst, stdin_pending.data() + stdin_pending_pos, n);
    stdin_pending_pos += n;
    if (stdin_pending_pos == stdin_pending.size()) {
      stdin_pending.clear();
      stdin_pending_pos = 0;
    }
    last_io_errno = 0;
    return static_cast<int32_t>(n);
  }
  return read_stdin_raw(dst, max_len);
}

std::optional<std::string> Vm::read_stdin_line() {
  std::size_t scanned = stdin_pending_pos;
  while (true) {
    const std::size_t nl = stdin_pending.find('\n', scanned);
    if (nl != std::string::npos) {
      std::string line = stdin_pending.substr(stdin_pending_pos, nl - stdin_pending_pos);
      stdin_pending_pos = nl + 1;
      if (stdin_pending_pos == stdin_pending.size()) {
        stdin_pending.clear();
        stdin_pending_pos = 0;
      }
      if (!line.empty() && line.back() == '\r') line.pop_back();
      last_io_errno = 0;
      return line;
    }
    scanned = stdin_pending.size();
    uint8_t chunk[4096];
    const int32_t n = read_stdin_raw(chunk, sizeof chunk);
    if (n < 0) return std::nullopt;
    if (n == 0) {
      // End of input: the unterminated rest is the last line.
      if (stdin_pending_pos == stdin_pending.size()) return std::nullopt;
      std::string line = stdin_pending.substr(stdin_pending_pos);
      stdin_pending.clear();
      stdin_pending_pos = 0;
      if (!line.empty() && line.back() == '\r') line.pop_back();
      last_io_errno = 0;
      return line;
    }
    stdin_pending.append(reinterpret_cast<const char*>(chunk), static_cast<std::size_t>(n));
  }
}

int32_t Vm::read_stdin_raw(uint8_t* dst, std::size_t max_len) {
  if (inject_stdin) {
    const std::size_t avail = inject_stdin_pos < inject_stdin->size() ? inject_stdin->size() - inject_stdin_pos : 0;
    std::size_t n = std::min(max_len, avail);
    if (n > static_cast<std::size_t>(std::numeric_limits<int32_t>::max()))
      n = static_cast<std::size_t>(std::numeric_limits<int32_t>::max());
    if (n > 0) std::memcpy(dst, inject_stdin->data() + inject_stdin_pos, n);
    inject_stdin_pos += n;
    last_io_errno = 0;
    return static_cast<int32_t>(n);
  }
  ssize_t r;
  do {
    r = ::read(STDIN_FILENO, dst, max_len);
  } while (r < 0 && errno == EINTR);
  if (r < 0) {
    last_io_errno = errno;
    return -1;
  }
  last_io_errno = 0;
  return static_cast<int32_t>(r);
}

std::expected<const FnBody*, std::string> Vm::prepare_global(uint32_t gi, bool load) {
  if (global_ready_[gi]) return nullptr;
  const uint32_t init = global_init_fn_[gi];
  if (!init_started_[init]) {
    init_started_[init] = 1;
    return body_for(init, {});
  }
  // Its initializer is running (on the stack): a store is the initializer (or
  // code it calls) setting it; a load is a cycle.
  if (load)
    return std::unexpected(std::format("cyclic initialization: '{}' is used before its initializer '{}' has set it",
                                       module_.globals[gi].name, module_.function(init).name));
  global_ready_[gi] = 1;
  return nullptr;
}

// Allocates every immortal instance. Runs before any code is compiled or loaded, which bakes their addresses in.
void Vm::load_immortals() {
  const std::size_t n = module_.classes.size();
  immortal_base_.assign(n, nullptr);
  immortal_stride_.assign(n, 0);
  immortal_entries_.assign(n, nullptr);
  immortal_ready_.assign(n, 0);
  for (std::size_t ci = 0; ci < n; ++ci) {
    const ClassInfo& c = module_.classes[ci];
    if (!c.is_immortal()) continue;
    // (No layout: body_for reports it where the class is used.)
    const MethodTable* mt = types_.class_mt(static_cast<uint32_t>(ci));
    if (!mt) continue;
    const auto stride = static_cast<uint32_t>(align8(mt->base_size));
    std::byte* base = heap_.alloc_immortal_instances(mt, c.immortal_count);
    immortal_base_[ci] = base;
    immortal_stride_[ci] = stride;
    if (!mt->has_refs()) continue;
    RefMap& map = immortal_ref_maps_.emplace_back();
    map.words.assign((std::size_t{stride} / 8 * c.immortal_count + 63) / 64, 0);
    for (uint32_t k = 0; k < c.immortal_count; ++k)
      for (const GcRun& run : mt->ref_runs.span(types_.mt_base()))
        for (uint32_t r = 0; r < run.count; ++r) {
          const std::size_t slot = (std::size_t{k} * stride + run.offset) / 8 + r;
          map.words[slot / 64] |= uint64_t{1} << (slot % 64);
        }
    immortal_roots_.push_back(heap_.roots().add_block(reinterpret_cast<uint64_t*>(base), map));
  }
}

void Vm::mark_uninitialized() {
  // In place: compiled code holds the addresses.
  for (std::size_t i = 0; i < global_ready_.size(); ++i) global_ready_[i] = global_init_fn_[i] == kUnresolved;
  std::ranges::fill(init_started_, uint8_t{0});
  for (std::size_t ci = 0; ci < immortal_ready_.size(); ++ci)
    immortal_ready_[ci] = immortal_base_[ci] != nullptr && module_.classes[ci].immortal_init.empty();
}

void Vm::restart() {
  assert(restartable_);
  std::ranges::fill(globals_, uint64_t{0});
  for (std::size_t ci = 0; ci < immortal_base_.size(); ++ci)
    for (uint32_t k = 0; immortal_base_[ci] && k < module_.classes[ci].immortal_count; ++k)
      std::memset(immortal_base_[ci] + std::size_t{k} * immortal_stride_[ci] + sizeof(Object), 0,
                  immortal_stride_[ci] - sizeof(Object));
  mark_uninitialized();
  globals_initialized_ = false;
  stdin_pending.clear();
  stdin_pending_pos = 0;
}

ArrayObject* Vm::immortal_entries(uint32_t class_index) {
  ArrayObject*& entries = immortal_entries_.at(class_index);
  if (entries) return entries;
  const ClassInfo& c = module_.classes[class_index];
  const MethodTable* mt = types_.mt_for(Type::ref_array(Type::ref_class(c.name), ArrayKind::Immutable));
  entries = heap_.alloc_image_array(mt, c.immortal_count);
  for (uint32_t k = 0; k < c.immortal_count; ++k) {
    const std::byte* instance = immortal_base_[class_index] + std::size_t{k} * immortal_stride_[class_index];
    std::memcpy(entries->data() + 8 * std::size_t{k}, &instance, sizeof instance);
  }
  return entries;
}

std::expected<const FnBody*, std::string> Vm::prepare_immortal(uint32_t class_index) {
  uint8_t& state = immortal_ready_[class_index];
  if (state == 1) return nullptr;
  const ClassInfo& c = module_.classes[class_index];
  if (state == 2) return std::unexpected(std::format("cyclic initialization of '{}'", c.name));
  auto body = body_for(c.immortal_init_index, {});
  if (body) state = 2;
  return body;
}

std::expected<void, std::string> Vm::init_globals() {
  if (globals_initialized_) return {};
  globals_initialized_ = true;
  uint32_t init_idx = module_.index_of("__kit_init");
  if (init_idx == kUnresolved) return {};
  const Function& init_fn = module_.function(init_idx);
  if (init_fn.is_extern() || init_fn.num_params != 0 || !init_fn.ret.is_void()) return {};
  auto r = call(init_idx, {});
  if (!r) return std::unexpected(r.error());
  return {};
}

std::expected<Value, std::string> Vm::call_extern(const Function& fn, std::span<const Value> args) {
  native_fault_ = NativeFault::None;  // an early validation error must not inherit the last call's fault
  auto it = natives_.find(fn.binding());
  if (it == natives_.end() || !it->second.fn)
    return std::unexpected(std::format("unresolved extern function '{}'", fn.name));
  const NativeEntry& entry = it->second;
  if (entry.params.size() != fn.num_params || entry.ret != fn.ret)
    return std::unexpected(std::format("extern function '{}' signature does not match runtime binding", fn.name));
  for (std::size_t i = 0; i < entry.params.size(); ++i) {
    if (entry.params[i] != fn.regs[i].type)
      return std::unexpected(std::format("extern function '{}' parameter {} type does not match runtime binding",
                                         fn.name, i + 1));
    if (auto ok = check_boundary(types_, std::format("'{}' argument {}", fn.name, i + 1), fn.regs[i].type, args[i]);
        !ok)
      return std::unexpected(ok.error());
  }
  NativeContext ctx{*this, heap_, types_};
  auto result = entry.fn(ctx, args);
  native_fault_ = ctx.fault;
  if (!result) return result;
  if (auto ok = check_boundary(types_, std::format("'{}' result", fn.name), fn.ret, *result); !ok)
    return std::unexpected(ok.error());
  return result;
}

const Profile* Vm::profile_of(std::string_view function) const {
  const uint32_t idx = module_.index_of(function);
  return idx == kUnresolved || !plain_[idx] ? nullptr : plain_[idx]->profile.get();
}

std::expected<Value, std::string> Vm::call(std::string_view function,
                                                    std::span<const Value> args) {
  uint32_t idx = module_.index_of(function);
  if (idx == kUnresolved) return std::unexpected(std::format("no function named '{}'", function));
  return call(idx, args);
}

std::expected<Value, std::string> Vm::call(uint32_t function_index,
                                                    std::span<const Value> args) {
  if (function_index >= module_.function_count())
    return std::unexpected(std::format("function index {} out of range", function_index));
  const Function& fn = module_.function(function_index);
  if (fn.is_generic()) return std::unexpected(std::format("cannot call generic function '{}' from the host", fn.name));
  // The host has nowhere to receive the error.
  if (fn.fallible) return std::unexpected(std::format("cannot call fallible function '{}' from the host", fn.name));
  if (!fn.captures.empty())
    return std::unexpected(std::format("cannot directly call capturing closure '{}'", fn.name));
  if (args.size() != fn.num_params)
    return std::unexpected(
        std::format("'{}' expects {} argument(s), got {}", fn.name, fn.num_params, args.size()));
  for (std::size_t i = 0; i < args.size(); ++i) {
    if (auto ok = check_boundary(types_, std::format("'{}' argument {}", fn.name, i + 1), fn.regs[i].type, args[i]);
        !ok)
      return std::unexpected(ok.error());
  }
  if (fn.ret.is_wide() || std::ranges::any_of(fn.params(), [](const RegInfo& r) { return r.type.is_wide(); }))
    return std::unexpected(std::format("'{}' takes or returns a struct or optional value: it cannot be run directly", fn.name));
  std::vector<Value> call_args(args.begin(), args.end());
  if (!globals_initialized_) {
    // Protect any ref arguments across `__kit_init` in case it allocates/collects.
    HandleScope scope(heap_);
    std::vector<std::pair<std::size_t, Handle<Object>>> rooted;
    for (std::size_t i = 0; i < call_args.size(); ++i) {
      if (call_args[i].type.is_ref() && call_args[i].bits != 0)
        rooted.emplace_back(i, Handle<Object>(heap_, as_obj(call_args[i].bits)));
    }
    if (auto ok = init_globals(); !ok) return std::unexpected(ok.error());
    if (exit_code_) return Value{Type::void_(), 0};
    for (const auto& [i, h] : rooted) call_args[i].bits = from_obj(h.get());
  }
  // The refs in call_args are unrooted from here: nothing may allocate on the GC
  // heap until they are in the entry frame's slots (body_for and compilation
  // only make MethodTables and image objects).
  if (fn.binding_kind == BindingKind::Native) return call_extern(fn, call_args);
  if (!fn.is_extern() && fn.blocks.empty()) return std::unexpected(std::format("'{}' has no body", fn.name));
  task_->set_frame_limit(max_frames);
  if (task_->frame_top >= task_->frame_end) return std::unexpected("stack overflow");
  auto body = body_for(function_index, {});
  if (!body) return std::unexpected(body.error());

  std::size_t base = task_->free_slot();
  if (base + (*body)->frame_slots > task_->slot_capacity) return std::unexpected("stack overflow");
  for (std::size_t i = 0; i < call_args.size(); ++i) task_->slots[base + i] = call_args[i].bits;
  jit_->ensure_compiled(**body);
  auto v = jit_->enter(**body, task_->slots + base);
  if (!v) return std::unexpected(v.error());
  if (!*v) return Value{Type::void_(), 0};  // Process.exit
  return Value{fn.ret, **v};
}

}  // namespace kit
