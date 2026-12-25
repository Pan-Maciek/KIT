// JitImpl construction, tiering, precompile, enter, and errors.

#include "jit/share/jit_internal.h"

#include <algorithm>
#include <cstdio>
#include <format>
#include <memory>

#if defined(KIT_JIT_ASAN)
#include <sanitizer/asan_interface.h>
#endif

#include "ir/op.h"
#include "ir/printer.h"
#include "ir/successors.h"
#include "jit/inliner.h"
#include "jit/share/analysis.h"
#include "jit/share/backend.h"
#include "jit/share/os.h"
#include "jit/ssa.h"
#include "runtime/layout.h"
#include "runtime/log.h"

namespace kit {

JitImpl::JitImpl(Vm& in, JitOptions opts) : vm(in), task(*in.task_), options(std::move(opts)) {
  backend = jit_backend::make_backend();
  void* table = jit_os::reserve_table(kCodeTableCapacity * sizeof(void*));
  if (!table) jit_fatal("cannot reserve the code table");
  code_table = static_cast<void**>(table);
  table = jit_os::reserve_table(kCodeTableCapacity * sizeof(void*));
  if (!table) jit_fatal("cannot reserve the body table");
  body_table = static_cast<const FnBody**>(table);
  ctx.bodies = body_table;
  ctx.mt_base = in.types_.mt_base();
  ctx.task = &task;
  ctx.code_table = code_table;
  ctx.globals = in.globals_.data();
  ctx.global_ready = in.global_ready_.data();
  ctx.immortal_ready = in.immortal_ready_.data();
  ctx.slots_end = task.slots + task.slot_capacity;
  ctx.impl = this;
  ctx.entry = nullptr;
  ctx.alloc = &in.heap_.alloc_;
  ctx.barrier = in.heap_.barrier();
  ctx.tier_calls = options.tier_calls;
  ctx.tier_loops = options.tier_loops;
  ctx.t1_calls = options.t1_calls;
  ctx.t1_loops = options.t1_loops;
  for (uint32_t h = 0; h < static_cast<uint32_t>(Helper::kCount); ++h)
    ctx.helpers[h] = helper_address(static_cast<Helper>(h));

  analyze_interfaces();

  const jit_backend::RuntimeStubs stubs = backend->runtime_stubs();
  entry_fn = stubs.entry;
  unwind_fn = stubs.unwind;
  slow_stub = stubs.slow;
  resume_fn = stubs.resume;
  thrown_root = in.heap_.roots().add_source(*this);
  log::startup("make the JIT");
  if (in.saved_) load_saved();
}

namespace {

// What the generated trait getter or setter `fn` of a class does, if it is nothing but one field access: a getter is
// `field.load` of the field of its `this` (then `nonnull` of it for a lateinit property, and moves) and `ret`; a setter
// is `field.store` of its one parameter into it and `ret`. The field is a primitive or a reference of a non-generic
// class, so that its offset is the same for every receiver.
std::optional<JitImpl::UniformAccessor> accessor_of(const Module& m, const TypeTable& types, const Function& fn) {
  using Trap = JitImpl::UniformAccessor::Trap;
  const bool getter = fn.meta.generated == GeneratedKind::TraitGetter;
  const bool setter = fn.meta.generated == GeneratedKind::TraitSetter;
  if ((!getter && !setter) || fn.is_generic() || fn.fallible || fn.is_extern() || fn.blocks.size() != 1) return std::nullopt;
  if (fn.num_params != (getter ? 1 : 2) || !fn.handlers.empty()) return std::nullopt;
  const std::vector<Instr>& code = fn.blocks[0].instrs;
  if (code.empty() || code.back().op != Op::Ret) return std::nullopt;
  JitImpl::UniformAccessor u;
  u.setter = setter;
  const Instr* access = nullptr;
  Reg value = kNoReg;  // a getter: the register that holds what the field gave, through the `nonnull` and the moves
  bool nonnull = false;
  for (std::size_t i = 0; i + 1 < code.size(); ++i) {
    const Instr& in = code[i];
    const Shape shape = op_info(in).shape;
    if (!access && getter && shape == Shape::FieldLoad && in.a == 0 && !is_t_op(in)) {
      access = &in;
      value = in.dst;
    } else if (!access && setter && shape == Shape::FieldStore && in.a == 0 && in.c == 1 && !is_t_op(in)) {
      access = &in;
    } else if (access && getter && in.op == Op::NonNull && in.a == value && !nonnull) {
      nonnull = true;
      value = in.dst;
    } else if (access && getter && in.op == Op::Mov && in.a == value) {
      value = in.dst;
    } else {
      return std::nullopt;
    }
  }
  if (!access) return std::nullopt;
  if (getter && (code.back().a != value || value == kNoReg)) return std::nullopt;
  if (setter && code.back().a != kNoReg) return std::nullopt;
  const MemberRef& mr = fn.members[static_cast<std::size_t>(access->imm)];
  if (mr.struct_index != kUnresolved || mr.class_index >= m.classes.size() || !mr.type_args.empty()) return std::nullopt;
  const ClassInfo& owner = m.classes[mr.class_index];
  if (owner.is_generic() || owner.is_interface || mr.field_index >= owner.fields.size() ||
      owner.fields[mr.field_index].inline_array)
    return std::nullopt;
  const Type ft = owner.fields[mr.field_index].type;
  if (ft.is_struct() || ft.is_opt_value() || ft.has_params()) return std::nullopt;
  const MethodTable* mt = types.class_mt(mr.class_index);
  if (!mt || mr.field_index >= mt->field_offsets.size()) return std::nullopt;
  u.offset = mt->field_offsets.span(types.mt_base())[mr.field_index];
  u.kind = storage_kind(*access);
  if (getter && u.kind == TypeKind::Ref) {
    const Type loaded = fn.regs[access->dst].type;
    if (nonnull) u.trap = Trap::Null;
    else if (!loaded.is_nullable()) u.trap = Trap::Uninitialized;
  } else if (getter && nonnull) {
    return std::nullopt;
  }
  return u;
}

}  // namespace

void JitImpl::analyze_interfaces() {
  const Module& m = vm.module_;
  if (vm.saved_) {
    const auto sole = vm.saved_->part<uint32_t>(SavedPart::SoleImplementors);
    sole_implementor.assign(sole.begin(), sole.end());
    if (options.uniform_fields)
      for (const SavedAccessor& a : vm.saved_->part<SavedAccessor>(SavedPart::Accessors))
        uniform_accessors.emplace(uint64_t{a.iface} << 32 | a.slot,
                                  UniformAccessor{a.offset, static_cast<TypeKind>(a.kind),
                                                  static_cast<UniformAccessor::Trap>(a.trap), a.setter != 0});
    return;
  }
  sole_implementor.assign(m.classes.size(), kUnresolved);
  std::vector<bool> seen(m.classes.size());
  for (uint32_t cls = 0; cls < m.classes.size(); ++cls) {
    const ClassInfo& c = m.classes[cls];
    if (c.is_interface) continue;
    for (const IfaceImplInfo& ii : c.iface_impls) {
      if (ii.iface_index >= m.classes.size()) continue;
      const ClassInfo& iface = m.classes[ii.iface_index];
      // Arrays and closures also implement Any. A generic class can have
      // many distinct MethodTables, even if it is the only declaration.
      if (!iface.is_interface || iface.name == "Any" || iface.is_generic()) continue;
      sole_implementor[ii.iface_index] = !seen[ii.iface_index] && !c.is_generic() ? cls : kUnresolved;
      seen[ii.iface_index] = true;
    }
  }
  if (options.uniform_fields) find_uniform_accessors();
}

// The accessor slots that every concrete implementor backs by a stored field at one offset (§5A). For such a slot a
// call.iface is the field's load or store. A slot with an implementor that computes it (`get()` / `set()`), forwards it
// (`by`), keeps it in a field elsewhere (another trait's fields went first), or is generic, cannot use this shortcut.
void JitImpl::find_uniform_accessors() {
  const Module& m = vm.module_;
  struct Candidate {
    UniformAccessor a;
    bool seen = false;
    bool uniform = true;
  };
  std::unordered_map<uint64_t, Candidate> found;
  for (const ClassInfo& c : m.classes) {
    if (c.is_interface) continue;
    for (const IfaceImplInfo& ii : c.iface_impls) {
      if (ii.iface_index >= m.classes.size()) continue;
      const ClassInfo& iface = m.classes[ii.iface_index];
      if (!iface.is_interface || ii.impl_indices.size() != iface.vtable.size()) continue;
      for (std::size_t k = 0; k < iface.vtable.size(); ++k) {
        Candidate& cand = found[uint64_t{ii.iface_index} << 32 | k];
        if (!cand.uniform) continue;
        std::optional<UniformAccessor> a;
        const uint32_t impl = ii.impl_indices[k];
        if (!c.is_generic() && !iface.is_generic() && impl < m.function_count() && iface.vtable[k].type_params.empty() &&
            !iface.vtable[k].fallible)
          a = accessor_of(m, vm.types_, m.function(impl));
        if (!a || (cand.seen && !(cand.a == *a))) {
          cand.uniform = false;
          continue;
        }
        cand.a = *a;
        cand.seen = true;
      }
    }
  }
  for (const auto& [key, cand] : found)
    if (cand.uniform && cand.seen) uniform_accessors.emplace(key, cand.a);
}

// The closed world: a module's classes are all there are, so the classes that implement a trait are known before any
// code runs, and generic arguments are invariant, so a receiver typed `I<A>` of a sole `class C<T> : I<T>` is a `C<A>`.
void JitImpl::find_exact_targets() {
  const Module& m = vm.module_;
  struct Found {
    uint32_t cls, impl;
    bool many = false, generic = false, differ = false;
  };
  std::unordered_map<uint64_t, Found> found;
  for (uint32_t cls = 0; cls < m.classes.size(); ++cls) {
    const ClassInfo& c = m.classes[cls];
    if (c.is_interface) continue;
    for (const IfaceImplInfo& ii : c.iface_impls) {
      if (ii.iface_index >= m.classes.size() || m.classes[ii.iface_index].name == "Any") continue;
      // A generic class serves only if its parameters are the trait's arguments, in order.
      bool generic = c.is_generic();
      bool mapped = ii.iface_args.size() == c.type_params.size();
      for (uint32_t i = 0; mapped && i < ii.iface_args.size(); ++i) mapped = ii.iface_args[i] == Type::param(i);
      const auto entries = std::ranges::count(c.iface_impls, ii.iface_index, &IfaceImplInfo::iface_index);
      for (std::size_t slot = 0; slot < ii.impl_indices.size(); ++slot) {
        const uint32_t impl = ii.impl_indices[slot];
        const bool usable = entries == 1 && impl != kUnresolved && (!generic || mapped);
        auto [it, added] = found.try_emplace(uint64_t{ii.iface_index} << 32 | slot, Found{cls, impl});
        Found& f = it->second;
        if (!added && f.cls != cls) f.many = true;
        f.generic |= generic;
        f.differ |= !usable || f.impl != impl;
      }
    }
  }
  exact_targets.emplace();
  for (const auto& [key, f] : found) {
    // Several classes share a body only if its instantiation cannot depend on which of them the receiver is.
    if (f.differ || (f.many && (f.generic || m.function(f.impl).is_generic()))) continue;
    exact_targets->emplace(key, f.cls);
  }
}

const MethodTable* JitImpl::exact_target_mt(const FnBody& b, std::size_t i) {
  if (!options.exact_calls || b.call_gvm[i] != kNoGvm) return nullptr;
  const CallInfo& ci = b.fn->calls[i];
  const MethodTable* trait = b.call_iface_mt[i];
  if (!trait || ci.args.empty()) return nullptr;
  if (!exact_targets) find_exact_targets();
  auto it = exact_targets->find(uint64_t{ci.callee_index} << 32 | ci.slot_index);
  if (it == exact_targets->end()) return nullptr;
  const ClassInfo& c = vm.module_.classes[it->second];
  if (!c.is_generic()) return vm.types_.class_mt(it->second);
  return vm.types_.find_mt(Type::ref_class(c.name, trait->type_args.span(vm.types_.mt_base())));
}

// Every object's class has a MethodTable, so these are all the receivers there were.
void JitImpl::check_exact_targets() {
  if (!exact_targets) find_exact_targets();
  const std::byte* const base = vm.types_.mt_base();
  for (std::size_t n = 0; n < vm.types_.size(); ++n) {
    const MethodTable* mt = vm.types_.at(n);
    if (mt->is_interface || mt->has_no_instances || mt->class_index >= vm.module_.classes.size()) continue;
    for (const InterfaceEntry& ie : mt->itables.span(base)) {
      const uint32_t iface = ie.iface(base)->class_index;
      const auto methods = ie.methods.span(base);
      for (std::size_t slot = 0; slot < methods.size(); ++slot) {
        auto it = exact_targets->find(uint64_t{iface} << 32 | slot);
        if (it == exact_targets->end() || it->second == mt->class_index) continue;
        const ClassInfo& known = vm.module_.classes[it->second];
        const auto same = std::ranges::find(known.iface_impls, iface, &IfaceImplInfo::iface_index);
        if (known.is_generic() || same == known.iface_impls.end() || same->impl_indices.at(slot) != methods[slot])
          jit_fatal(std::format("KIT_CHECK_FACTS: '{}' implements a trait of which '{}' was taken for the only target",
                                mt->name_view(base), known.name));
      }
    }
  }
}

JitImpl::~JitImpl() {
  if (options.check_facts) check_exact_targets();
  jit_os::release_table(code_table, kCodeTableCapacity * sizeof(void*));
  jit_os::release_table(body_table, kCodeTableCapacity * sizeof(void*));
}

uint32_t JitImpl::exact_receiver_class(const FnBody& b, std::size_t call_index) const {
  if (auto it = b.exact_receiver.find(static_cast<uint32_t>(call_index)); it != b.exact_receiver.end()) return it->second;
  const CallInfo& ci = b.fn->calls[call_index];
  if (ci.args.empty()) return kUnresolved;
  const Type t = b.reg_types[ci.args[0]];
  if (t.is_class() && t.type_args().empty()) {
    const uint32_t cls = vm.module_.class_index(t.class_name());
    if (cls != kUnresolved) {
      const auto& c = vm.module_.classes[cls];
      if (!c.is_interface && !c.is_generic()) return cls;
    }
  }
  return ci.callee_index < sole_implementor.size() ? sole_implementor[ci.callee_index] : kUnresolved;
}

// "name" or "name<T, U>": the function and the element types of this instance.
void JitImpl::note_code(const void* code, std::size_t size, const FnBody& b) const {
  if (!options.perf_map) return;
  const std::string path = std::format("/tmp/perf-{}.map", jit_os::process_id());
  std::FILE* out = std::fopen(path.c_str(), "a");
  if (!out) return;
  const std::string line = std::format("{:x} {:x} {}\n", reinterpret_cast<uintptr_t>(code), size, body_name(b));
  std::fwrite(line.data(), 1, line.size(), out);
  std::fclose(out);
}

std::string JitImpl::body_name(const FnBody& b) const {
  std::string what = b.fn->name;
  if (!b.inst.empty()) {
    what += '<';
    for (std::size_t i = 0; i < b.inst.size(); ++i) what += (i ? ", " : "") + element_spelling(b.inst[i]);
    what += '>';
  }
  return what;
}

void JitImpl::compile(const FnBody& b, int tier) {
  if (tier == 0) {
    if (options.sealed) jit_fatal(std::format("no precompiled code for '{}', and this Vm compiles none", body_name(b)));
    // A dump shows the C++ JIT's listing, so dumped bodies are its own.
    const bool dumped = !options.dump.empty() && (options.dump == "*" || options.dump == b.fn->name);
    if (!dumped && uses_kit() && compile_with_kit(b)) return;
  }
  build(b, tier, nullptr);
  install(b, tier);
}

// Tier 1 has no bets, inlining or OSR renumbering. For this subset the only changes to
// instructions on instantiation are storage modifiers. Everything else that varies is
// either encoded here or fetched through the new body's pool. Unknown templates opt out.
static std::string tier_one_key(JitImpl& jit, const FnBody& b) {
  if (b.has_wide() || !b.fn->handlers.empty()) return {};
  std::string key;
  auto put = [&](uint32_t v) { key.append(reinterpret_cast<const char*>(&v), sizeof v); };
  put(b.fn_index);
  put(b.frame_slots);
  for (const Type& t : b.reg_types) {
    key.push_back(static_cast<char>(t.kind));
    key.push_back(t.is_nullable());
  }
  for (uint32_t offset : b.member_offset) put(offset);
  for (std::size_t bi = 0; bi < b.fn->blocks.size(); ++bi) {
    const auto& original = b.fn->blocks[bi].instrs;
    for (std::size_t i = 0; i < original.size(); ++i) {
      const Instr& in = b.block_start[bi][i];
      if (in.op != original[i].op) return {};  // call.t may change operands too
      if (is_t_op(original[i])) key.push_back(static_cast<char>(in.mod));
      const Family family = op_family(in.op);
      if (is_arithmetic(family) || is_compare(family)) continue;
      switch (in.op) {
        case Op::ConstI32: case Op::ConstI64: case Op::ConstF64: case Op::ConstBool:
        case Op::ConstNull: case Op::ConstStr: case Op::Default: case Op::Mov:
        case Op::Not: case Op::NonNull: case Op::Br: case Op::Jmp: case Op::Switch:
        case Op::Ret: case Op::Trap: case Op::ArrayLen: case Op::StringLen:
        case Op::ArrayNew: case Op::ArrayLoad: case Op::ArrayStore:
        case Op::FieldLoad: case Op::FieldStore: break;
        case Op::New: put(b.member_mt[in.imm]->base_size); break;
        case Op::CallIface: key.push_back(b.call_gvm[in.imm] == kNoGvm); break;
        case Op::Call:
          if (!b.call_target[in.imm] && !jit.resolve_call(b, in.imm)) return {};
          break;
        default: return {};
      }
    }
  }
  return key;
}

void* JitImpl::build(const FnBody& b, int tier, const std::vector<DeoptPoint>* plan, const FnBody* view) {
  const FnBody& code_body = view ? *view : b;
  const Function& fn = *code_body.fn;
  const uint64_t pinned_before = stats.pinned_loops;
  const bool dump = !options.dump.empty() && (options.dump == "*" || options.dump == fn.name);
  if (tier == 1 && !b.profile) b.profile = std::make_unique<Profile>(fn.blocks.size(), fn.calls.size());
  // A generic body is compiled so that another instantiation may run the code.
  const bool share = shares(b);
  std::string shape;
  const TierOneTemplate* prior = nullptr;
  if (tier == 1 && share && !dump && !view && !plan) {
    shape = tier_one_key(*this, b);
    if (!shape.empty()) {
      if (auto it = tier_one.find(shape); it != tier_one.end()) prior = &it->second;
    }
  }
  if (prior && !options.check_facts) {
    fill_pool(b, b, tier, prior->slots);
    b.tier_code[tier] = prior->body->tier_code[tier];
    b.osr_entries[tier] = prior->body->osr_entries[tier];
    ++stats.compiled;
    ++stats.tiered;
    ++stats.shared;
    ++stats.reused_tier1;
    if (options.log) log::write("jit", "reuse {} tier 1", body_name(b));
    return b.tier_code[tier];
  }
  jit_backend::BodyImage image = backend->compile_body(*this, code_body, tier, plan, share, dump);
  if (image.failed) jit_fatal(std::format("cannot compile '{}'", fn.name));
  const std::vector<uint8_t>& code = image.code;
  // Where this compilation's loop headers and resume points are: the same in an identical one.
  std::vector<uint32_t> osr(tier > 0 ? fn.blocks.size() : 0, kNoOffset);
  if (tier > 0) {
    const std::vector<uint8_t> header = loop_headers(fn);
    for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi)
      if (header[bi] && !(view && view->renumbered && !view->osr_map.contains(static_cast<uint32_t>(bi))))
        osr[bi] = image.block_offsets[bi];
  }
  std::string key;
  void* fnptr = nullptr;
  bool same = false;
  const uint64_t* pool = nullptr;
  if (share) {
    key = shared_key(b, tier, image.slots, code);
    if (auto it = shared_code.find(key); it != shared_code.end()) {
      fnptr = it->second;
      same = true;
    }
    pool = fill_pool(b, code_body, tier, image.slots);
  }
  if (!same && !(fnptr = backend->install(code))) jit_fatal(std::format("cannot compile '{}'", fn.name));
  if (share && !same) shared_code.emplace(std::move(key), fnptr);
  if (!same) note_code(fnptr, code.size(), b);
  if (!fn.handlers.empty()) {
    std::vector<uint32_t> offsets;
    for (const ExceptionHandler& h : fn.handlers) offsets.push_back(image.block_offsets[h.handler_block]);
    add_handler_code(fnptr, code.size(), std::move(offsets));
  }
  if (dump) std::fprintf(stderr, "jit: %s (%zu bytes)\n%s\n", body_name(b).c_str(), code.size(), image.listing.c_str());
  if (options.log) {
    std::string notes;
    if (stats.pinned_loops > pinned_before)
      notes += std::format(", {} loop(s) in registers", stats.pinned_loops - pinned_before);
    if (view && view->hoisted) notes += std::format(", {} invariant(s) hoisted", view->hoisted);
    if (view && (view->reused_exprs || view->reused_loads))
      notes += std::format(", {} expression(s) and {} load(s) reused", view->reused_exprs, view->reused_loads);
    if (view && view->elided_checks) notes += std::format(", {} null/bounds check(s) elided", view->elided_checks);
    if (tier == 2 && plan) notes += ", resume target of failed bets";
    if (tier == 3) notes += std::format(", {} bet(s)", plan ? plan->size() : 0);
    if (same) notes += ", shared";
    log::write("jit", "compile {} tier {} ({} bytes{})", body_name(b), tier, code.size(), notes);
  }
  ++stats.compiled;
  if (tier > 0) ++stats.tiered;
  if (same) {
    ++stats.shared;
    if (tier >= 2) ++stats.shared_hot;
  } else {
    stats.code_bytes += code.size();
  }
  b.tier_code[tier] = fnptr;
  b.tier_view[tier] = view;
  if (tier > 0) {
    b.osr_entries[tier].assign(fn.blocks.size(), nullptr);
    for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi)
      if (osr[bi] != kNoOffset) b.osr_entries[tier][bi] = static_cast<char*>(fnptr) + osr[bi];
  }
  if (prior) {
    // In checking mode the byte and slot lookup above must find exactly this entry.
    if (!same || prior->body->tier_code[tier] != fnptr || prior->body->osr_entries[tier] != b.osr_entries[tier])
      jit_fatal(std::format("incompatible tier 1 template for '{}'", body_name(b)));
  } else if (!shape.empty()) {
    tier_one.emplace(std::move(shape), TierOneTemplate{&b, std::move(image.slots)});
  }
  if (tier == 2 && plan) {
    b.deopt_pools.resize(b.deopts.size(), nullptr);
    for (std::size_t i = 0; i < plan->size(); ++i) {
      b.deopt_entries[(*plan)[i].id] = static_cast<char*>(fnptr) + image.resume_points[i];
      b.deopt_pools[(*plan)[i].id] = pool;
    }
  }
  return fnptr;
}

void JitImpl::install(const FnBody& b, int tier) {
  b.jit_code = b.tier_code[tier];
  code_table[b.id] = b.jit_code;
  b.tier = static_cast<uint8_t>(tier);
}

std::vector<DeoptPoint> JitImpl::plan_bets(const FnBody& b) {
  std::vector<DeoptPoint> plan;
  if (!b.profile) return plan;
  const Function& fn = *b.fn;
  const uint64_t need = std::max<uint64_t>(options.bet_samples, 1);
  for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi) {
    const std::vector<Instr>& instrs = fn.blocks[bi].instrs;
    const Instr* code = b.block_start[bi];
    for (std::size_t i = 0; i < instrs.size(); ++i) {
      const Instr& in = code[i];
      if (plain_call(in.op) == Op::CallIface) {
        const auto call_index = static_cast<uint32_t>(in.imm);
        if (b.no_bets.contains((static_cast<uint64_t>(DeoptPoint::Kind::Receiver) << 32) | call_index)) continue;
        // A trait accessor read at one offset has no dispatch to bet on.
        if (const CallInfo& ci = fn.calls[call_index];
            in.op == Op::CallIface && uniform_accessor(ci.callee_index, ci.slot_index))
          continue;
        if (exact_receiver_class(b, call_index) != kUnresolved) continue;  // called directly
        const ReceiverProfile& rp = b.profile->receivers.at(call_index);
        if (rp.other != 0 || rp.total() < need || !rp.entries[0].mt || rp.entries[1].mt) continue;
        auto target = vm.dispatch(b, call_index, in.op, rp.entries[0].mt);
        if (!target) continue;
        DeoptPoint p;
        p.kind = DeoptPoint::Kind::Receiver;
        p.block = p.resume_block = static_cast<uint32_t>(bi);
        p.index = p.resume_index = static_cast<uint32_t>(i);
        p.key = call_index;
        p.mt = rp.entries[0].mt;
        p.target = *target;
        plan.push_back(p);
      } else if (in.op == Op::Br && i + 1 == instrs.size() && in.b != in.c) {
        if (b.no_bets.contains((static_cast<uint64_t>(DeoptPoint::Kind::Branch) << 32) | bi)) continue;
        const BranchProfile& bp = b.profile->branches.at(bi);
        if (bp.total < need || (bp.taken != 0 && bp.taken != bp.total)) continue;
        DeoptPoint p;
        p.kind = DeoptPoint::Kind::Branch;
        p.cold_then = bp.taken == 0;
        p.block = p.index = static_cast<uint32_t>(bi);
        p.index = static_cast<uint32_t>(i);
        p.key = static_cast<uint32_t>(bi);
        p.resume_block = p.cold_then ? in.b : in.c;
        p.resume_index = 0;
        plan.push_back(p);
      }
    }
  }
  return plan;
}

void JitImpl::promote(const FnBody& b) {
  std::vector<DeoptPoint> plan;
  if (b.deopt_count < options.max_deopts) plan = plan_bets(b);
  // Inlining and SSA make views: the body with its small callees merged in, and its code
  // through SSA and back, which tier 2 and 3 code run as. The bets were planned on `b`, so
  // they move to where their instructions are.
  const FnBody* view = nullptr;
  std::vector<std::vector<std::pair<uint32_t, uint32_t>>> where;  // per block and instruction of b
  auto compose = [&](std::vector<std::vector<std::pair<uint32_t, uint32_t>>> next) {
    if (where.empty()) {
      where = std::move(next);
      return;
    }
    for (auto& block : where)
      for (auto& at : block) at = next.at(at.first).at(at.second);
  };
  InlineOptions io;
  io.max_callee_instrs = options.inline_max_instrs;
  io.max_total_instrs = options.inline_max_total;
  auto resolve = [](void* ctx, const FnBody& caller, std::size_t i) -> const FnBody* {
    auto r = static_cast<JitImpl*>(ctx)->resolve_call(caller, i);
    return r ? *r : nullptr;
  };
  auto resolve_exact = [](void* ctx, const FnBody& caller, std::size_t i, uint32_t cls) -> const FnBody* {
    auto r = static_cast<JitImpl*>(ctx)->dispatch_exact(caller, i, cls);
    return r ? *r : nullptr;
  };
  InlineResolver resolver{this, resolve, resolve_exact};
  auto inline_round = [&](const FnBody& from, bool exact) {
    InlineResolver round{resolver.context, resolver.call, exact ? resolver.exact : nullptr};
    auto inl = inline_calls(from, io, round);
    if (!inl) return false;
    compose(std::move(inl->where));
    view = inl->view.get();
    b.views.push_back(std::move(inl->view));
    ++stats.inlined;
    for (const auto& scope : view->scopes)
      if (scope.callee->is_generic()) ++stats.generic_inlines;
    if (options.log)
      log::write("jit", "inline {}: calls merged into a view of {} instructions", body_name(b),
                 [&] { std::size_t n = 0; for (const auto& bl : view->fn->blocks) n += bl.instrs.size(); return n; }());
    return true;
  };
  auto ssa_round = [&] {
    auto ssa = ssa_view(view ? *view : b, options.restartable ? nullptr : vm.immortal_ready_.data());
    if (!ssa) {
      if (options.log) log::write("jit", "ssa {}: no view of {} instructions", body_name(b),
                                  [&] { std::size_t n = 0; for (const auto& bl : (view ? view : &b)->fn->blocks) n += bl.instrs.size(); return n; }());
      return false;
    }
    compose(std::move(ssa->where));
    stats.ssa_regs_in += (view ? view : &b)->fn->regs.size();
    stats.ssa_regs_out += ssa->view->fn->regs.size();
    stats.hoisted += ssa->view->hoisted;
    stats.reused_exprs += ssa->view->reused_exprs;
    stats.reused_loads += ssa->view->reused_loads;
    stats.checks_elided += ssa->view->elided_checks;
    view = ssa->view.get();
    b.views.push_back(std::move(ssa->view));
    ++stats.ssa_views;
    return true;
  };
  if (options.inlining) inline_round(b, false);
  if (options.ssa && ssa_round() && options.inlining) {
    // SSA shows which receivers are exact (fresh objects), and the code merged in has calls of its own: merge those
    // too, and let SSA see through them (constructors and trait property getters of a new object). Only for bodies
    // without loops, which no OSR entry maps into these views.
    constexpr int kMaxRounds = 4;
    for (int round = 1; round < kMaxRounds && !has_cycle(*view->fn); ++round) {
      if (!inline_round(*view, true)) break;
      if (!ssa_round()) break;
    }
  }
  if (view) {
    for (DeoptPoint& p : plan) {
      auto [block, index] = where.at(p.block).at(p.index);
      p.block = block;
      p.index = index;
      if (p.kind == DeoptPoint::Kind::Receiver) {
        p.resume_block = block;
        p.resume_index = index;
      } else {
        // A branch bet resumes at the cold edge's entry in the view. SSA may
        // have redirected it through an edge-copy block (phis), so read the
        // target from the view's branch itself instead of the origin block id.
        // A branch folded to a jump has no guard and no deopt; keep a valid
        // resume location for the baseline entry anyway.
        const auto& instrs = view->fn->blocks[block].instrs;
        if (index < instrs.size() && view->block_start[block][index].op == Op::Br) {
          const Instr& br = view->block_start[block][index];
          p.resume_block = p.cold_then ? br.b : br.c;
          p.resume_index = 0;
        } else {
          p.resume_block = block;
          p.resume_index = index < instrs.size() ? index : 0;
        }
      }
    }
  }
  if (plan.empty()) {
    build(b, 2, nullptr, view);
    install(b, 2);
    return;
  }
  const uint32_t version = ++b.t2_version;
  for (DeoptPoint& p : plan) {
    p.id = static_cast<uint32_t>(b.deopts.size());
    p.version = version;
    b.deopts.push_back(p);
  }
  b.deopt_entries.resize(b.deopts.size(), nullptr);
  build(b, 2, &plan, view);  // where failed bets resume
  build(b, 3, &plan, view);
  install(b, 3);
  ++stats.t2_compiled;
}

void* JitImpl::deopt(const FnBody& made_from, uint32_t id) {
  const FnBody& b = made_from.origin ? *made_from.origin : made_from;
  ++stats.deopts;
  ++b.deopt_count;
  const DeoptPoint& p = b.deopts.at(id);
  if (options.log)
    log::write("jit", "deopt {} (bet {} failed, {} so far{})", body_name(b), id, b.deopt_count,
               b.tier == 3 && p.version == b.t2_version ? "; back to tier 1" : "");
  b.no_bets.insert(p.assumption());
  if (b.tier == 3 && p.version == b.t2_version) {
    // Back to tier 1: later calls profile again, with this bet excluded. Running
    // activations of the tier 3 code stay valid, since every bet is checked.
    b.counters[1] = {};
    b.profile->clear();
    install(b, 1);
    ++stats.invalidated;
  }
  // The resume code is another compilation; a body running shared code has a frame.
  if (id < b.deopt_pools.size() && b.deopt_pools[id]) (task.frame_top - 1)->pool = b.deopt_pools[id];
  return b.deopt_entries.at(id);
}

void* JitImpl::hot(const FnBody& b, uint32_t block, uint32_t from) {
  if (b.tier == from && from < 2) {
    if (from == 0) compile(b, 1);
    else promote(b);
  }
  if (b.tier <= from || block == kNoBlock || block >= b.osr_entries[b.tier].size() || !b.osr_entries[b.tier][block])
    return nullptr;
  if (const FnBody* view = b.tier_view[b.tier]) {
    // The code runs on the view's frame, which has more registers: the activation
    // becomes one of the view's (its callee registers start out zero).
    Task::Frame& top = *(task.frame_top - 1);
    const std::size_t have = b.fn->regs.size(), want = view->fn->regs.size();
    if (top.regs + want + 64 > ctx.slots_end) return nullptr;
    if (view->renumbered) {
      std::vector<uint64_t> old(top.regs, top.regs + have);
      if (!restore_invariants(*view, block, old)) return nullptr;
      std::fill(top.regs, top.regs + want, uint64_t{0});
      for (auto [to, from_reg] : view->osr_map.at(block)) top.regs[to] = old[from_reg];
    } else {
      std::fill(top.regs + have, top.regs + want, uint64_t{0});
    }
    top.body = view;
  }
  if (b.entry_pool[b.tier]) (task.frame_top - 1)->pool = b.entry_pool[b.tier];
  ++stats.osr_entries;
  if (options.log) log::write("jit", "osr {} block {}: tier {} -> {}", body_name(b), block, from, int{b.tier});
  return b.osr_entries[b.tier][block];
}

std::string JitImpl::shared_key(const FnBody& b, int tier, std::span<const PoolSlot> slots,
                                std::span<const uint8_t> code) {
  std::string key;
  key.reserve((3 + 3 * slots.size()) * sizeof(uint32_t) + code.size());
  auto put = [&](uint32_t v) { key.append(reinterpret_cast<const char*>(&v), sizeof v); };
  put(b.fn_index);
  put(static_cast<uint32_t>(tier));
  put(static_cast<uint32_t>(slots.size()));
  for (const PoolSlot& s : slots) {
    put(static_cast<uint32_t>(s.kind));
    put(s.a);
    put(s.b);
  }
  key.append(reinterpret_cast<const char*>(code.data()), code.size());
  return key;
}

const uint64_t* JitImpl::fill_pool(const FnBody& b, const FnBody& as, int tier, std::span<const PoolSlot> slots) {
  auto pool = std::make_unique<uint64_t[]>(std::max<std::size_t>(slots.size(), 1));
  for (std::size_t i = 0; i < slots.size(); ++i) pool[i] = runtime_value(as, slots[i].kind, slots[i].a, slots[i].b);
  b.entry_frame[tier] = &as;
  b.entry_pool[tier] = pool.get();
  b.pools.push_back(std::move(pool));
  return b.entry_pool[tier];
}

uint64_t JitImpl::runtime_value(const FnBody& b, ValueKind kind, uint32_t a, uint32_t bb) {
  auto address = [](const void* p) { return reinterpret_cast<uint64_t>(p); };
  auto offset = [](const MethodTable* mt) { return uint64_t{mt ? mt->mt_off : 0}; };
  switch (kind) {
    case ValueKind::Body: return address(&b);
    case ValueKind::SpecMtOff: return offset((b.origin ? *b.origin : b).deopts.at(a).mt);
    case ValueKind::Branch: return address(&b.profile->branches.at(a));
    case ValueKind::Receiver: return address(&b.profile->receivers.at(a));
    case ValueKind::MemberMt: return address(b.member_mt.at(a));
    case ValueKind::MemberMtOff: return offset(b.member_mt.at(a));
    case ValueKind::CallIfaceMtOff: return offset(b.call_iface_mt.at(a));
    case ValueKind::GvmId: return b.call_gvm.at(a);
    case ValueKind::TypeOpMtOff: return offset(b.type_op_mt.at(a));
    case ValueKind::RegMt: return address(b.reg_mt.at(a));
    case ValueKind::RegMtOff: return offset(b.reg_mt.at(a));
    case ValueKind::ClosureMt: return address(b.closure_sites.at(a).mt);
    case ValueKind::ClosureMtOff: return offset(b.closure_sites.at(a).mt);
    case ValueKind::ClosureSingleton: return address(b.closure_sites.at(a).singleton);
    case ValueKind::String: return address(b.strings->at(a));
    case ValueKind::CalleeId: {
      const FnBody* callee = b.call_target.at(a);
      if (!callee) {
        auto r = vm.resolve_call(b, a);
        if (!r) jit_fatal(r.error());
        callee = *r;
      }
      return callee->id;
    }
    case ValueKind::ClosureBodyId: return b.closure_sites.at(a).body->id;
    case ValueKind::SpecCalleeId: return (b.origin ? *b.origin : b).deopts.at(a).target->id;
    case ValueKind::ImmortalInstance:
      return address(vm.immortal_base_.at(a) + std::size_t{bb} * vm.immortal_stride_.at(a));
    case ValueKind::ImmortalEntries: return address(vm.immortal_entries(a));
    case ValueKind::ExactCalleeId: {
      // b: the immortal class a higher tier knows, or kUnresolved for the site's sole target.
      const MethodTable* mt = bb == kUnresolved ? exact_target_mt(b, a) : vm.types_.class_mt(bb);
      if (!mt) jit_fatal("no sole target for a direct trait call");
      auto r = vm.dispatch(b, a, Op::CallIface, mt);
      if (!r) jit_fatal(r.error());
      return (*r)->id;
    }
  }
  jit_fatal("unknown runtime value");
}

std::expected<std::optional<uint64_t>, std::string> JitImpl::enter(const FnBody& b, uint64_t* regs) {
  EntryRecord rec{ctx.entry, 0, kStatusOk, task.frame_top};
  ctx.entry = &rec;
  EntryResult r = entry_fn(&ctx, b.jit_code, regs, &rec, b.id);
  ctx.entry = rec.prev;
  if (r.status == kStatusOk) return r.value;
  if (r.status == kStatusExit) return std::nullopt;
  return std::unexpected(std::move(error));
}

std::string JitImpl::message(uint32_t kind, uint32_t site) {
  const Task::Frame& top = task.top();
  const uint64_t* regs = top.regs;
  const FnBody& body = *static_cast<const FnBody*>(top.body);
  const Instr* in = site ? body.instr_at(site) : nullptr;
  if (!in) {
    switch (kind) {
      case kRaiseNull: return "null reference";
      case kRaiseDivZero: return "division by zero";
      case kRaiseBounds: return "array index out of bounds";
      case kRaiseNegLen: return "negative array length";
      case kRaiseCast: return "invalid cast";
      case kRaiseUninitialized: return "uninitialized non-null value";
      case kRaiseResolveCall: return "internal error: call target could not be resolved";
      case kRaiseResolveClosure: return "internal error: closure target could not be resolved";
      case kRaiseTrap: return "trap";
      case kRaiseViewBounds: return "byte view out of bounds";
      case kRaiseNotQuickened: return "internal error: instruction was not quickened";
      default: break;
    }
  }
  switch (kind) {
    case kRaiseNull: return std::format("null reference in '{}'", op_name(*in));
    case kRaiseUninitialized: return std::format("uninitialized non-null value in '{}'", op_name(*in));
    case kRaiseDivZero: return "division by zero";
    case kRaiseBounds: {
      auto* arr = reinterpret_cast<const Object*>(regs[in->a]);
      int32_t idx = in->imm_b() ? static_cast<int32_t>(in->imm) : as_i32(regs[in->b]);
      // An array, or the class of an inline array (field.array.load / field.array.store).
      // A `ScopedArray` has no table: its length is where a heap array has it.
      const uint32_t length = body.reg_types[in->a].is_ptr()
                                  ? arr->load<uint32_t>(kObjectHeaderSize)
                                  : arr->load<uint32_t>(arr->mt(vm.types().mt_base())->inline_len_off);
      return std::format("array index {} out of bounds for length {}", idx, length);
    }
    case kRaiseNegLen: return std::format("negative array length {}", as_i32(regs[in->a]));
    case kRaiseCast: {
      auto* o = reinterpret_cast<const Object*>(regs[in->a]);
      const MethodTable* target = body.type_op_mt[static_cast<std::size_t>(in->imm)];
      // A box goes by the name of the value it holds (its source name, if the IR has it).
      auto shown = [&](std::string_view name) -> std::string {
        const ClassInfo* c = vm.module().find_class(name);
        if (!c || !c->is_box()) return std::string(name);
        if (!c->meta.owner.empty()) return c->meta.owner;
        return c->box_of.is_struct() ? c->box_of.struct_name() : to_string(c->box_of);
      };
      return std::format("cannot cast {} to {}", shown(o->mt(vm.types().mt_base())->name_view(vm.types().mt_base())),
                         shown(target->name_view(vm.types().mt_base())));
    }
    case kRaiseOom:
      return std::format("out of memory (live data exceeds the heap limit of {} bytes)",
                         vm.heap_.options().max_size);
    case kRaiseOverflow: return std::format("stack overflow (more than {} frames)", vm.max_frames);
    case kRaiseNotQuickened: return std::format("internal error: '{}' was not quickened", op_name(*in));
    case kRaiseResolveCall: {
      auto r = vm.resolve_call(body, static_cast<std::size_t>(in->imm));
      return r ? std::string("internal error: call resolution changed") : std::move(r.error());
    }
    case kRaiseResolveClosure: {
      auto r = vm.resolve_closure(body, static_cast<std::size_t>(in->imm));
      return r ? std::string("internal error: closure resolution changed") : std::move(r.error());
    }
    case kRaiseTrap:
      return std::string(vm.types().string_view(body.strings->at(static_cast<std::size_t>(in->imm))));
    case kRaiseViewBounds: {
      auto* arr = reinterpret_cast<const ArrayObject*>(regs[in->a]);
      int32_t off = in->imm_b() ? static_cast<int32_t>(in->imm) : as_i32(regs[in->b]);
      return std::format("byte view of {} bytes at offset {} is out of bounds for length {}",
                         vm.types().struct_size(body.reg_types[in->dst].byref_elem()), off, arr->length);
    }
    default: return std::move(pending);  // kRaisePending
  }
}

void JitImpl::prepare_raise(uint32_t kind, uint32_t site) {
  EntryRecord* rec = ctx.entry;
  if (kind == kRaisePending && pending_exit) {
    pending_exit = false;
    rec->status = kStatusExit;
    task.frame_top = rec->frame_base;
    abandon_inits(task.frame_top);
    return;
  }
  // The top frame is the one that faulted (or, for a stack overflow in a
  // prologue and for errors coming back through the slow-call stub, the
  // caller, whose site is the call).
  if (site) task.top().site = site;
  std::string msg = message(kind, site);
  append_trace(msg);
  error = std::move(msg);
  rec->status = kStatusError;
  task.frame_top = rec->frame_base;
  abandon_inits(task.frame_top);
}

// A line per frame: `at NAME (FILE:LINE:COL)`, or by the IR block for code with no source position.
void JitImpl::append_trace(std::string& msg) const {
  const EntryRecord* rec = ctx.entry;
  for (const Task::Frame* f = task.frame_top; f-- > rec->frame_base;) {
    auto* fb = static_cast<const FnBody*>(f->body);
    const auto [bi, index] = fb->locate(f->site);
    const bool known = bi < fb->block_start.size();
    auto frame = [&](std::string_view name, const SourceMark& mark, std::string_view label) {
      if (auto at = fb->fn->source_pos(mark))
        msg += std::format("\n  at {} ({}:{}:{})", name, at->file, at->line, at->column);
      else
        msg += std::format("\n  at {} (block '{}')", name, label);
    };
    const SourceMark mark =
        known ? fb->fn->blocks[bi].position(index) : SourceMark{};
    const std::string_view label = known ? std::string_view(fb->fn->blocks[bi].label) : "?";
    if (bi < fb->block_scope.size() && fb->block_scope[bi] >= 0) {
      // Inlined code: the callee and its caller are frames of their own in a trace.
      // A call inlined in a later round was itself in inlined code: its caller is a frame, and so on up.
      int32_t s = fb->block_scope[bi];
      frame(fb->scopes[static_cast<std::size_t>(s)].callee->name, mark, label);
      while (s >= 0) {
        const FnBody::InlineScope& sc = fb->scopes[static_cast<std::size_t>(s)];
        frame(sc.parent >= 0 ? std::string_view(fb->scopes[static_cast<std::size_t>(sc.parent)].callee->name)
                             : std::string_view(fb->fn->name),
              sc.caller_position, sc.caller_label);
        s = sc.parent;
      }
    } else {
      frame(fb->fn->name, mark, label);
    }
  }
}

void JitImpl::unwind() {
#if defined(KIT_JIT_ASAN)
  __asan_handle_no_return();
#endif
  unwind_fn(ctx.entry);
  __builtin_unreachable();
}

SlowResult JitImpl::slow_call(uint32_t id, uint64_t* regs) {
  const FnBody& b = vm.body(id);
  if (b.jit_code) return {b.id, reinterpret_cast<uint64_t>(b.jit_code)};  // it was not made yet
  const Function& fn = *b.fn;
  if (fn.binding_kind == BindingKind::Native) {
    std::vector<Value> args;
    args.reserve(fn.num_params);
    for (std::size_t i = 0; i < fn.num_params; ++i) args.push_back(Value{fn.regs[i].type, regs[i]});
    auto res = vm.call_extern(fn, args);
    if (!res) {
      // Unless the error is the one an exception left a nested entry with (maybe with context
      // around it), the native has dealt with that exception.
      if (has_thrown() && res.error().find(thrown_message) == std::string::npos) thrown = nullptr;
      pending = std::move(res.error());
      pending_fault = vm.native_fault_;
      return {0, 1};
    }
    if (has_thrown()) thrown = nullptr;
    if (vm.exit_code_) {
      pending_exit = true;
      return {0, 1};
    }
    return {res->bits, 0};
  }
  // First call: compile it, and run it as if called directly.
  compile(b);
  return {b.id, reinterpret_cast<uint64_t>(b.jit_code)};  // the id goes back into eax
}

}  // namespace kit
