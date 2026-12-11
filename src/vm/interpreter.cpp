#include "vm/interpreter.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <format>
#include <limits>
#include <type_traits>

#include "ir/printer.h"

namespace kit {

namespace {

// Slot <-> typed value helpers (see the encoding in value.h).
inline int32_t as_i32(uint64_t s) { return static_cast<int32_t>(static_cast<uint32_t>(s)); }
inline int64_t as_i64(uint64_t s) { return static_cast<int64_t>(s); }
inline double as_f64(uint64_t s) { return std::bit_cast<double>(s); }
inline uint64_t from_i32(int32_t v) { return static_cast<uint32_t>(v); }
inline uint64_t from_i64(int64_t v) { return static_cast<uint64_t>(v); }
inline uint64_t from_f64(double v) { return std::bit_cast<uint64_t>(v); }
inline uint64_t from_bool(bool v) { return v ? 1 : 0; }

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

}  // namespace

Interpreter::Interpreter(const Module& m, HeapOptions heap_options, JitOptions jit_options)
    : module_(m),
      types_(m),
      heap_(heap_options),
      globals_(m.globals.size(), 0),
      globals_ref_map_(RefMap::for_globals(m.globals)) {
  heap_.register_task(&main_task_);
  if (!globals_.empty()) heap_.register_roots(globals_.data(), &globals_ref_map_);
  global_ready_.assign(m.globals.size(), 1);
  global_init_fn_.assign(m.globals.size(), kUnresolved);
  init_started_.assign(m.functions.size(), 0);
  for (std::size_t i = 0; i < m.globals.size(); ++i) {
    if (m.globals[i].init.empty()) continue;
    global_init_fn_[i] = m.index_of(m.globals[i].init);
    if (global_init_fn_[i] != kUnresolved) global_ready_[i] = 0;
  }
  register_builtin_natives(natives_);
  strings_.resize(m.functions.size());
  plain_.resize(m.functions.size());
  receiver_class_.assign(m.functions.size(), kUnresolved);
  for (std::size_t i = 0; i < m.functions.size(); ++i) {
    const Function& fn = m.functions[i];
    for (const std::string& str : fn.strings) strings_[i].push_back(heap_.alloc_image_string(types_.string_mt(), str));
    if (fn.num_this_tparams > 0) receiver_class_[i] = m.class_index(fn.regs[0].type.class_name());
  }
  if (jit_options.enabled) jit_ = std::make_unique<Jit>(*this, std::move(jit_options));
}

std::string_view FnBody::block_label(const Instr* pc) const {
  for (std::size_t i = 0; i < block_start.size(); ++i)
    if (pc >= block_start[i] && pc < block_start[i] + fn->blocks[i].instrs.size()) return fn->blocks[i].label;
  return "?";
}

std::expected<const FnBody*, std::string> Interpreter::body_for(uint32_t fn_index, std::span<const Type> inst_in) {
  const Function& fn = module_.functions[fn_index];
  std::vector<Type> inst;
  for (Type t : inst_in) inst.push_back(t.erased());
  std::unique_ptr<FnBody>* slot;
  if (inst.empty()) {
    slot = &plain_[fn_index];
  } else {
    std::string key = std::to_string(fn_index);
    for (Type t : inst) key += std::format(":{}/{}", static_cast<int>(t.kind), static_cast<const void*>(t.ref_type));
    slot = &instantiations_[key];
  }
  if (*slot) return slot->get();
  std::string what = fn.name;
  if (!inst.empty()) {
    what += '<';
    for (std::size_t i = 0; i < inst.size(); ++i) what += (i ? ", " : "") + element_spelling(inst[i]);
    what += '>';
  }
  auto fail = [&](std::string msg) { return std::unexpected(std::format("invalid instantiation {}: {}", what, msg)); };
  if (inst.size() != fn.type_params.size()) return fail("wrong number of type arguments");

  auto b = std::make_unique<FnBody>();
  b->fn = &fn;
  b->fn_index = fn_index;
  b->inst = inst;
  b->strings = &strings_[fn_index];
  auto publish = [&]() -> const FnBody* {
    b->id = static_cast<uint32_t>(bodies_.size());
    bodies_.push_back(b.get());
    if (jit_) jit_->add_body(*b);
    *slot = std::move(b);
    return slot->get();
  };
  if (fn.is_extern) return publish();
  auto closed = [&](Type t) { return t.subst(inst); };
  auto mt_of = [&](Type t) -> std::expected<const MethodTable*, std::string> {
    auto c = closed(t);
    if (!c) return fail(std::format("type {} needs a nullable primitive", to_string(t)));
    const MethodTable* mt = types_.mt_for(*c);
    if (!mt && !types_.error().empty()) return std::unexpected(types_.error());
    return mt;
  };

  // Registers: the RefMap and array MethodTables under this instantiation.
  std::vector<Type> reg_types;
  b->ref_map.words.assign((fn.regs.size() + 63) / 64, 0);
  for (std::size_t i = 0; i < fn.regs.size(); ++i) {
    auto t = closed(fn.regs[i].type);
    if (!t) return fail(std::format("register %{} has type {}", fn.regs[i].name, to_string(fn.regs[i].type)));
    reg_types.push_back(*t);
    if (t->is_ref()) b->ref_map.words[i / 64] |= uint64_t{1} << (i % 64);
    b->reg_mt.push_back(t->is_array() ? types_.mt_for(*t) : nullptr);
  }
  b->capture_is_ref.reserve(fn.captures.size());
  for (std::size_t i = 0; i < fn.captures.size(); ++i) {
    auto ct = closed(fn.captures[i]);
    if (!ct) return fail(std::format("capture {} has type {}", i, to_string(fn.captures[i])));
    b->capture_is_ref.push_back(ct->is_ref() ? 1 : 0);
  }
  b->closure_sites.resize(fn.calls.size());
  // Classes and fields named by the body.
  std::vector<Type> field_types;  // per member: the field's closed type (void for `new`)
  for (const MemberRef& mr : fn.members) {
    const ClassInfo& c = module_.classes[mr.class_index];
    auto mt = mt_of(Type::ref_class(c.name, mr.type_args));
    if (!mt) return std::unexpected(mt.error());
    b->member_mt.push_back(*mt);
    b->member_offset.push_back(mr.field.empty() ? 0 : (*mt)->field_offsets[mr.field_index]);
    Type ft = Type::void_();
    if (!mr.field.empty()) {
      auto f = c.fields[mr.field_index].type.subst(mr.type_args);
      if (f) f = closed(*f);
      if (!f) return fail(std::format("field {}.{} needs a nullable primitive", c.name, mr.field));
      ft = *f;
    }
    field_types.push_back(ft);
  }
  for (const GlobalRef& gr : fn.globals) b->global_index.push_back(gr.global_index);
  for (const CallInfo& ci : fn.calls) {
    const MethodTable* imt = nullptr;
    if (!ci.method.empty()) {
      auto mt = mt_of(Type::ref_class(ci.callee, ci.type_args));
      if (!mt) return std::unexpected(mt.error());
      imt = *mt;
    }
    b->call_iface_mt.push_back(imt);
  }
  b->call_target.assign(fn.calls.size(), nullptr);
  for (Type to : fn.type_ops) {
    auto mt = mt_of(to);
    if (!mt) return std::unexpected(mt.error());
    b->type_op_mt.push_back(*mt);
  }
  // Code: generic functions get a quickened copy with concrete `.t` ops.
  if (!fn.is_generic()) {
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
        if (!is_t_op(in.op)) continue;
        Type storage;
        if (in.op == Op::FieldLoadT || in.op == Op::FieldStoreT) storage = field_types[static_cast<std::size_t>(in.imm)];
        else if (in.op == Op::ArrayNewT) storage = reg_types[in.dst].element();
        else storage = reg_types[in.a].element();
        in.op = concrete_t_op(in.op, storage.kind);
      }
      b->block_start.push_back(out.data());
    }
  }
  b->is_loop_header.assign(fn.blocks.size(), 0);
  for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi) {
    const Instr& term = fn.blocks[bi].instrs.back();
    if (term.op == Op::Jmp) {
      if (term.b <= bi) {
        b->is_loop_header[term.b] = 1;
        b->has_loops = true;
      }
    } else if (term.op == Op::Br) {
      if (term.b <= bi) {
        b->is_loop_header[term.b] = 1;
        b->has_loops = true;
      }
      if (term.c <= bi) {
        b->is_loop_header[term.c] = 1;
        b->has_loops = true;
      }
    }
  }
  return publish();
}

// call.t on values of a closed type: primitives compare / hash by value (NaN
// equals NaN here), references call the object's method.
void Interpreter::quicken_call_t(Instr& in, const CallInfo& ci, std::span<const Type> reg_types) {
  bool eq = ci.method == "equals";
  Op op;
  switch (reg_types[ci.args[0]].kind) {
    case TypeKind::I8:
    case TypeKind::U8:
    case TypeKind::I16:
    case TypeKind::U16:
    case TypeKind::U32:
    case TypeKind::Char:
    case TypeKind::I32: op = eq ? Op::EqI32 : Op::HashI32; break;
    case TypeKind::U64:
    case TypeKind::I64: op = eq ? Op::EqI64 : Op::HashI64; break;
    case TypeKind::F64: op = eq ? Op::EqF64Same : Op::HashF64; break;
    case TypeKind::Bool: op = eq ? Op::EqBool : Op::HashBool; break;
    default: in.op = eq ? Op::EqVirt : Op::HashVirt; return;  // imm stays the call index
  }
  in.op = op;
  in.a = ci.args[0];
  in.b = eq ? ci.args[1] : in.b;
  in.imm = 0;
}

std::expected<const FnBody*, std::string> Interpreter::body_for_receiver(uint32_t fn_index,
                                                                          const MethodTable* recv) {
  const Function& fn = module_.functions[fn_index];
  if (!fn.is_generic()) return body_for(fn_index, {});
  // Verified: an implementation's type parameters are all `this` parameters.
  uint32_t cls = receiver_class_[fn_index];
  for (const MethodTable* m = recv; m; m = m->parent)
    if (m->class_index == cls) return body_for(fn_index, m->type_args);
  // A default method of a generic interface: `this` parameters are the interface's.
  for (const InterfaceEntry& ie : recv->itables)
    if (ie.iface->class_index == cls) return body_for(fn_index, ie.iface->type_args);
  return std::unexpected(std::format("internal error: no generic context for '{}' on {}", fn.name, recv->name));
}

std::expected<const FnBody*, std::string> Interpreter::resolve_call(const FnBody& caller, std::size_t call_index) {
  const CallInfo& ci = caller.fn->calls[call_index];
  std::vector<Type> args;
  for (Type t : ci.type_args) {
    auto c = t.subst(caller.inst);
    if (!c) return std::unexpected(std::format("invalid instantiation of '{}': type argument {} needs a nullable primitive",
                                               ci.callee, to_string(t)));
    args.push_back(*c);
  }
  auto r = body_for(ci.callee_index, args);
  if (r) caller.call_target[call_index] = *r;
  return r;
}

std::expected<const FnBody::ClosureSite*, std::string> Interpreter::resolve_closure(const FnBody& caller,
                                                                                      std::size_t call_index) {
  FnBody::ClosureSite& site = caller.closure_sites[call_index];
  if (site.body) return &site;
  const CallInfo& ci = caller.fn->calls[call_index];
  std::vector<Type> args;
  for (Type t : ci.type_args) {
    auto c = t.subst(caller.inst);
    if (!c)
      return std::unexpected(std::format("invalid instantiation of '{}': type argument {} needs a nullable primitive",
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
  Type fn_ty = Type::ref_func(params, *ret).non_null();
  const MethodTable* fn_mt = types_.mt_for(fn_ty);
  if (!fn_mt) return std::unexpected(types_.error().empty() ? "invalid closure function type" : types_.error());
  ClosureObject* singleton = nullptr;
  const MethodTable* cmt = nullptr;
  if (cap_types.empty() && cb->singleton) {
    singleton = cb->singleton;
    cmt = singleton->mt();
  } else {
    cmt = types_.make_closure_mt(fn_mt, cap_types, fn_mt->name);
    if (cap_types.empty()) {
      singleton = heap_.alloc_image_closure(cmt, cb->id);
      cb->singleton = singleton;
    }
  }
  site = {cb, cmt, singleton};
  return &site;
}

std::expected<const FnBody*, std::string> Interpreter::dispatch(const FnBody& caller, std::size_t call_index, Op op,
                                                                const MethodTable* mt) {
  const CallInfo& ci = caller.fn->calls[call_index];
  const void** cache = nullptr;
  uint32_t* id_cache = nullptr;
  uint32_t impl = kUnresolved;
  if (op != Op::CallIface) {  // call.virt, and the virtual forms of call.t
    cache = &mt->vtable_bodies[ci.slot_index];
    id_cache = &mt->vtable_ids[ci.slot_index];
    impl = mt->vtable[ci.slot_index];
  } else {
    const MethodTable* iface_mt = caller.call_iface_mt[call_index];
    for (const InterfaceEntry& ie : mt->itables) {
      if (ie.iface == iface_mt) {
        cache = &ie.bodies[ci.slot_index];
        id_cache = &ie.body_ids[ci.slot_index];
        impl = ie.methods[ci.slot_index];
        break;
      }
    }
    if (!cache) return std::unexpected("interface method dispatch failed");
  }
  if (*cache) return static_cast<const FnBody*>(*cache);
  auto res = body_for_receiver(impl, mt);
  if (res) {
    *cache = *res;
    *id_cache = (*res)->id;
  }
  return res;
}

Interpreter::~Interpreter() {
  if (!globals_.empty()) heap_.unregister_roots(globals_.data());
  heap_.unregister_task(&main_task_);
}

void Interpreter::register_native(std::string name, NativeEntry entry) {
  natives_[std::move(name)] = std::move(entry);
}

void Interpreter::write_stdout(std::string_view text) {
  if (capture_output) {
    *capture_output += text;
  } else if (!text.empty()) {
    std::fwrite(text.data(), 1, text.size(), stdout);
  }
}

void Interpreter::write_stderr(std::string_view text) {
  if (capture_stderr) {
    *capture_stderr += text;
  } else if (!text.empty()) {
    std::fwrite(text.data(), 1, text.size(), stderr);
  }
}

void Interpreter::print_line(std::string_view text) {
  write_stdout(text);
  write_stdout("\n");
}

bool Interpreter::globals_ready(const FnBody& b) const {
  for (uint32_t gi : b.global_index)
    if (gi < global_ready_.size() && !global_ready_[gi]) return false;
  return true;
}

std::expected<void, std::string> Interpreter::init_globals() {
  if (globals_initialized_) return {};
  globals_initialized_ = true;
  uint32_t init_idx = module_.index_of("__kit_init");
  if (init_idx == kUnresolved) return {};
  const Function& init_fn = module_.functions[init_idx];
  if (init_fn.is_extern || init_fn.num_params != 0 || !init_fn.ret.is_void()) return {};
  auto r = call(init_idx, {});
  if (!r) return std::unexpected(r.error());
  return {};
}

std::expected<Value, std::string> Interpreter::call_extern(const Function& fn, std::span<const Value> args) {
  auto it = natives_.find(fn.name);
  if (it == natives_.end() || !it->second.fn)
    return std::unexpected(std::format("unresolved extern function '{}'", fn.name));
  const NativeEntry& entry = it->second;
  // Nullability is static only: natives are bound by erased types.
  if (entry.params.size() != fn.num_params || entry.ret.erased() != fn.ret.erased())
    return std::unexpected(std::format("extern function '{}' signature does not match runtime binding", fn.name));
  for (std::size_t i = 0; i < entry.params.size(); ++i) {
    if (entry.params[i].erased() != fn.regs[i].type.erased())
      return std::unexpected(std::format("extern function '{}' parameter {} type does not match runtime binding",
                                         fn.name, i + 1));
  }
  NativeContext ctx{*this, heap_, types_};
  return entry.fn(ctx, args);
}

std::expected<Value, std::string> Interpreter::call(std::string_view function,
                                                    std::span<const Value> args) {
  uint32_t idx = module_.index_of(function);
  if (idx == kUnresolved) return std::unexpected(std::format("no function named '{}'", function));
  return call(idx, args);
}

std::expected<Value, std::string> Interpreter::call(uint32_t function_index,
                                                    std::span<const Value> args) {
  if (function_index >= module_.functions.size())
    return std::unexpected(std::format("function index {} out of range", function_index));
  const Function& fn = module_.functions[function_index];
  if (fn.is_generic()) return std::unexpected(std::format("cannot call generic function '{}' from the host", fn.name));
  if (!fn.captures.empty())
    return std::unexpected(std::format("cannot directly call capturing closure '{}'", fn.name));
  if (args.size() != fn.num_params)
    return std::unexpected(
        std::format("'{}' expects {} argument(s), got {}", fn.name, fn.num_params, args.size()));
  for (std::size_t i = 0; i < args.size(); ++i) {
    bool null_to_ref = args[i].type.is_ref() && fn.regs[i].type.is_ref() && args[i].bits == 0;
    if (args[i].type.erased() != fn.regs[i].type.erased() && !null_to_ref)
      return std::unexpected(std::format("'{}' argument {} should be {}, got {}", fn.name, i + 1,
                                         to_string(fn.regs[i].type), to_string(args[i].type)));
  }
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
  if (fn.is_extern) return call_extern(fn, call_args);
  if (fn.blocks.empty()) return std::unexpected(std::format("'{}' has no body", fn.name));
  task_->set_frame_limit(max_frames);
  if (task_->frame_top >= task_->frame_end) return std::unexpected("stack overflow");
  auto body = body_for(function_index, {});
  if (!body) return std::unexpected(body.error());

  std::size_t base = task_->free_slot();
  if (base + fn.regs.size() > task_->slot_capacity) return std::unexpected("stack overflow");
  for (std::size_t i = 0; i < call_args.size(); ++i) task_->slots[base + i] = call_args[i].bits;
  if (jit_ && jit_->hot_code(**body)) {
    auto v = jit_->enter(**body, task_->slots + base);
    if (!v) return std::unexpected(v.error());
    if (!*v) return Value{Type::void_(), 0};  // Process.exit
    return Value{fn.ret, **v};
  }
  push_frame(*body, base, kNoReg);
  auto r = execute();
  exiting_ = false;
  return r;
}

void Interpreter::push_frame(const FnBody* b, std::size_t base, Reg ret_dst) {
  const Function* fn = b->fn;
  std::fill(task_->slots + base + fn->num_params, task_->slots + base + fn->regs.size(), uint64_t{0});
  *task_->frame_top++ = {b, b->block_start[0], task_->slots + base, ret_dst};
}

std::expected<Value, std::string> Interpreter::execute() {
  // Returns when the frame that was on top at entry returns.
  const std::size_t entry_depth = task_->frame_count() - 1;

  const Frame& top0 = task_->top();
  const FnBody* fi = static_cast<const FnBody*>(top0.body);
  const Function* fn = fi->fn;
  const Instr* pc = top0.pc;
  uint64_t* r = top0.regs;

  // Builds an error with a kit-level stack trace and unwinds to entry.
  auto fail = [&](std::string msg) -> std::unexpected<std::string> {
    task_->top().pc = pc - 1;  // the faulting instruction
    for (std::size_t i = task_->frame_count(); i-- > entry_depth;) {
      const Frame& f = task_->frames[i];
      auto* fb = static_cast<const FnBody*>(f.body);
      msg += std::format("\n  at {} (block '{}')", fb->fn->name, fb->block_label(f.pc));
    }
    task_->frame_top = task_->frames + entry_depth;
    return std::unexpected(std::move(msg));
  };

  auto null_error = [&](const Instr& in) { return fail(std::format("null reference in '{}'", op_name(in.op))); };
  auto oom_error = [&]() {
    return fail(std::format("out of memory (live data exceeds the heap limit of {} bytes)", heap_.options().max_size));
  };

#define A r[in.a]
#define B (in.imm_b() ? static_cast<uint64_t>(in.imm) : r[in.b])
#define C r[in.c]
#define D r[in.dst]
#define BIN(conv_in, conv_out, expr)        \
  {                                         \
    auto x = conv_in(A);                    \
    auto y = conv_in(B);                    \
    D = conv_out(expr);                     \
    break;                                  \
  }
#define CMP(conv_in, expr) BIN(conv_in, from_bool, expr)

  for (;;) {
    const Instr& in = *pc++;
    switch (in.op) {
      // constants & moves
      case Op::ConstI32:
      case Op::ConstI64:
      case Op::ConstF64:
      case Op::ConstBool:
      case Op::ConstNull:
        // imm already holds the slot encoding (i32 gets normalized).
        D = in.op == Op::ConstI32 ? from_i32(static_cast<int32_t>(in.imm)) : static_cast<uint64_t>(in.imm);
        break;
      case Op::Default: D = 0; break;
      case Op::FieldLoadT:
      case Op::FieldStoreT:
      case Op::ArrayNewT:
      case Op::ArrayLoadT:
      case Op::ArrayStoreT:
      case Op::CallT:
        return fail(std::format("internal error: '{}' was not quickened", op_name(in.op)));  // the zero of every kind is all-zero bits
      case Op::Mov: D = A; break;

      // i32
      case Op::AddU32:
      case Op::AddI32: BIN(as_i32, from_i32, wrap_add(x, y))
      case Op::SubU32:
      case Op::SubI32: BIN(as_i32, from_i32, wrap_sub(x, y))
      case Op::MulU32:
      case Op::MulI32: BIN(as_i32, from_i32, wrap_mul(x, y))
      case Op::DivU32:
      case Op::RemU32: {
        auto x = static_cast<uint32_t>(A), y = static_cast<uint32_t>(B);
        if (y == 0) return fail("division by zero");
        D = in.op == Op::DivU32 ? x / y : x % y;
        break;
      }
      case Op::LtU32: D = from_bool(static_cast<uint32_t>(A) < static_cast<uint32_t>(B)); break;
      case Op::LeU32: D = from_bool(static_cast<uint32_t>(A) <= static_cast<uint32_t>(B)); break;
      case Op::GtU32: D = from_bool(static_cast<uint32_t>(A) > static_cast<uint32_t>(B)); break;
      case Op::GeU32: D = from_bool(static_cast<uint32_t>(A) >= static_cast<uint32_t>(B)); break;
      case Op::DivI32:
      case Op::RemI32: {
        int32_t x = as_i32(A), y = as_i32(B);
        if (y == 0) return fail("division by zero");
        bool overflow = x == std::numeric_limits<int32_t>::min() && y == -1;
        if (in.op == Op::DivI32) D = from_i32(overflow ? x : x / y);
        else D = from_i32(overflow ? 0 : x % y);
        break;
      }
      case Op::AndU32:
      case Op::AndI32: BIN(as_i32, from_i32, x & y)
      case Op::OrU32:
      case Op::OrI32: BIN(as_i32, from_i32, x | y)
      case Op::XorU32:
      case Op::XorI32: BIN(as_i32, from_i32, x ^ y)
      case Op::ShlU32:
      case Op::ShlI32: BIN(as_i32, from_i32, shift_left(x, y))
      case Op::ShrI32: BIN(as_i32, from_i32, shift_right(x, y))
      case Op::ShrU32:
      case Op::UshrI32: BIN(as_i32, from_i32, shift_right_unsigned(x, y))
      case Op::NegI32: D = from_i32(wrap_neg(as_i32(A))); break;

      // i64
      case Op::AddU64:
      case Op::AddI64: BIN(as_i64, from_i64, wrap_add(x, y))
      case Op::SubU64:
      case Op::SubI64: BIN(as_i64, from_i64, wrap_sub(x, y))
      case Op::MulU64:
      case Op::MulI64: BIN(as_i64, from_i64, wrap_mul(x, y))
      case Op::DivU64:
      case Op::RemU64: {
        auto x = static_cast<uint64_t>(A), y = static_cast<uint64_t>(B);
        if (y == 0) return fail("division by zero");
        D = in.op == Op::DivU64 ? x / y : x % y;
        break;
      }
      case Op::LtU64: D = from_bool(static_cast<uint64_t>(A) < static_cast<uint64_t>(B)); break;
      case Op::LeU64: D = from_bool(static_cast<uint64_t>(A) <= static_cast<uint64_t>(B)); break;
      case Op::GtU64: D = from_bool(static_cast<uint64_t>(A) > static_cast<uint64_t>(B)); break;
      case Op::GeU64: D = from_bool(static_cast<uint64_t>(A) >= static_cast<uint64_t>(B)); break;
      case Op::DivI64:
      case Op::RemI64: {
        int64_t x = as_i64(A), y = as_i64(B);
        if (y == 0) return fail("division by zero");
        bool overflow = x == std::numeric_limits<int64_t>::min() && y == -1;
        if (in.op == Op::DivI64) D = from_i64(overflow ? x : x / y);
        else D = from_i64(overflow ? 0 : x % y);
        break;
      }
      case Op::AndU64:
      case Op::AndI64: BIN(as_i64, from_i64, x & y)
      case Op::OrU64:
      case Op::OrI64: BIN(as_i64, from_i64, x | y)
      case Op::XorU64:
      case Op::XorI64: BIN(as_i64, from_i64, x ^ y)
      case Op::ShlU64:
      case Op::ShlI64: BIN(as_i64, from_i64, shift_left(x, y))
      case Op::ShrI64: BIN(as_i64, from_i64, shift_right(x, y))
      case Op::ShrU64:
      case Op::UshrI64: BIN(as_i64, from_i64, shift_right_unsigned(x, y))
      case Op::NegI64: D = from_i64(wrap_neg(as_i64(A))); break;

      // f64
      case Op::AddF64: BIN(as_f64, from_f64, x + y)
      case Op::SubF64: BIN(as_f64, from_f64, x - y)
      case Op::MulF64: BIN(as_f64, from_f64, x * y)
      case Op::DivF64: BIN(as_f64, from_f64, x / y)
      case Op::RemF64: BIN(as_f64, from_f64, std::fmod(x, y))
      case Op::NegF64: D = from_f64(-as_f64(A)); break;

      // bool
      case Op::Not: D = A ^ 1; break;
      case Op::AndBool: D = A & B; break;
      case Op::OrBool: D = A | B; break;
      case Op::XorBool: D = A ^ B; break;

      // comparisons
      case Op::EqU32:
      case Op::EqI32: CMP(as_i32, x == y)
      case Op::NeU32:
      case Op::NeI32: CMP(as_i32, x != y)
      case Op::LtI32: CMP(as_i32, x < y)
      case Op::LeI32: CMP(as_i32, x <= y)
      case Op::GtI32: CMP(as_i32, x > y)
      case Op::GeI32: CMP(as_i32, x >= y)
      case Op::EqU64:
      case Op::EqI64: CMP(as_i64, x == y)
      case Op::NeU64:
      case Op::NeI64: CMP(as_i64, x != y)
      case Op::LtI64: CMP(as_i64, x < y)
      case Op::LeI64: CMP(as_i64, x <= y)
      case Op::GtI64: CMP(as_i64, x > y)
      case Op::GeI64: CMP(as_i64, x >= y)
      case Op::EqF64: CMP(as_f64, x == y)
      case Op::EqF64Same: CMP(as_f64, x == y || (x != x && y != y))
      case Op::NeF64: CMP(as_f64, x != y)
      case Op::LtF64: CMP(as_f64, x < y)
      case Op::LeF64: CMP(as_f64, x <= y)
      case Op::GtF64: CMP(as_f64, x > y)
      case Op::GeF64: CMP(as_f64, x >= y)
      case Op::EqBool:
      case Op::EqRef: D = from_bool(A == B); break;
      case Op::NeBool:
      case Op::NeRef: D = from_bool(A != B); break;

      // hashing (the eq.t / hash.t of primitive instantiations; docs/ir.md "Equality and hashing")
      case Op::HashI32: {
        uint32_t x = static_cast<uint32_t>(as_i32(A));
        D = from_i32(static_cast<int32_t>(x ^ (x >> 16)));
        break;
      }
      case Op::HashI64:
      case Op::HashF64: {
        uint64_t x = in.op == Op::HashI64 ? A : static_cast<uint64_t>(f64_to_int<int64_t>(as_f64(A)));
        D = from_i32(static_cast<int32_t>(static_cast<uint32_t>(x ^ (x >> 32))));
        break;
      }
      case Op::HashBool: D = from_i32(A ? 1231 : 1237); break;
      case Op::HashRef:
        D = from_i32(static_cast<int32_t>(heap_.identity_hash(reinterpret_cast<Object*>(A))));
        break;
      // conversions
      case Op::I32ToI64: D = from_i64(as_i32(A)); break;
      case Op::I64ToI32: D = from_i32(static_cast<int32_t>(as_i64(A))); break;
      case Op::I32ToI8: D = from_i32(static_cast<int8_t>(as_i32(A))); break;
      case Op::I32ToU8: D = from_i32(static_cast<uint8_t>(as_i32(A))); break;
      case Op::I32ToI16: D = from_i32(static_cast<int16_t>(as_i32(A))); break;
      case Op::I32ToU16: D = from_i32(static_cast<uint16_t>(as_i32(A))); break;
      case Op::I32ToChar:
      case Op::I32ToU32:
      case Op::U32ToI32: D = from_i32(as_i32(A)); break;
      case Op::I64ToU64:
      case Op::U64ToI64: D = A; break;
      case Op::U32ToI64:
      case Op::U32ToU64:
      case Op::U64ToU32: D = static_cast<uint32_t>(A); break;
      case Op::U32ToF64: D = from_f64(static_cast<uint32_t>(A)); break;
      case Op::U64ToF64: D = from_f64(static_cast<double>(A)); break;
      case Op::F64ToU32: D = f64_to_int<uint32_t>(as_f64(A)); break;
      case Op::F64ToU64: D = f64_to_int<uint64_t>(as_f64(A)); break;
      case Op::I32ToF64: D = from_f64(as_i32(A)); break;
      case Op::I64ToF64: D = from_f64(static_cast<double>(as_i64(A))); break;
      case Op::F64ToI32: D = from_i32(f64_to_int<int32_t>(as_f64(A))); break;
      case Op::F64ToI64: D = from_i64(f64_to_int<int64_t>(as_f64(A))); break;

      // calls & control flow
      case Op::EqVirt:
      case Op::HashVirt: {
        const CallInfo& vc = fn->calls[static_cast<std::size_t>(in.imm)];
        const uint64_t x = r[vc.args[0]];
        if (in.op == Op::EqVirt) {
          const uint64_t y = r[vc.args[1]];
          if (x == y || !x || !y) {
            D = from_bool(x == y);
            break;
          }
        } else if (!x) {
          D = 0;
          break;
        }
      }
        [[fallthrough]];
      case Op::Call:
      case Op::CallVirt:
      case Op::CallIface:
      case Op::ClosureCall: {
        const auto call_index = static_cast<std::size_t>(in.imm);
        const CallInfo& ci = fn->calls[call_index];
        const FnBody* cb;
        Object* closure_env = nullptr;
        // Resolved bodies are cached: per call site for `call`, per
        // MethodTable slot for dynamic dispatch (each instantiation has its MT).
        if (in.op == Op::Call) {
          cb = fi->call_target[call_index];
          if (!cb) {
            auto res = resolve_call(*fi, call_index);
            if (!res) return fail(res.error());
            cb = *res;
          }
        } else if (in.op == Op::ClosureCall) {
          closure_env = as_obj(A);
          if (!closure_env) return null_error(in);
          cb = bodies_[static_cast<ClosureObject*>(closure_env)->body_id];
        } else {
          Object* recv = as_obj(r[ci.args[0]]);
          if (!recv) return null_error(in);
          auto res = dispatch(*fi, call_index, in.op, recv->mt());
          if (!res) return fail(res.error());
          cb = *res;
        }
        const Function* callee = cb->fn;
        if (callee->is_extern) {
          task_->top().pc = pc;
          std::vector<Value> nargs;
          nargs.reserve(ci.args.size());
          for (std::size_t i = 0; i < ci.args.size(); ++i)
            nargs.push_back(Value{callee->regs[i].type, r[ci.args[i]]});
          auto res = call_extern(*callee, nargs);
          if (!res) return fail(res.error());
          if (exit_code_) {
            task_->frame_top = task_->frames + entry_depth;
            exiting_ = true;
            return Value{Type::void_(), 0};
          }
          if (in.dst != kNoReg) D = res->bits;
          break;
        }
        std::size_t base = task_->free_slot();
        if (task_->frame_top >= task_->frame_end || base + callee->regs.size() > task_->slot_capacity)
          return fail(std::format("stack overflow (more than {} frames)", max_frames));
        task_->top().pc = pc;
        if (closure_env) {
          task_->slots[base] = from_obj(closure_env);
          for (std::size_t i = 0; i < ci.args.size(); ++i) task_->slots[base + 1 + i] = r[ci.args[i]];
        } else {
          for (std::size_t i = 0; i < ci.args.size(); ++i) task_->slots[base + i] = r[ci.args[i]];
        }
        if (jit_ && jit_->hot_code(*cb)) {
          auto v = jit_->enter(*cb, task_->slots + base);
          if (!v) return fail(v.error());
          if (!*v) {  // Process.exit
            task_->frame_top = task_->frames + entry_depth;
            exiting_ = true;
            return Value{Type::void_(), 0};
          }
          if (in.dst != kNoReg) D = **v;
          break;
        }
        fi = cb;
        push_frame(fi, base, in.dst);
        fn = callee;
        pc = fi->block_start[0];
        r = task_->slots + base;
        break;
      }
      case Op::Ret: {
        uint64_t v = in.a != kNoReg ? A : 0;
        const Frame done = *--task_->frame_top;
        if (task_->frame_count() == entry_depth) return Value{done.body->fn->ret, v};
        const Frame& caller = task_->top();
        fi = static_cast<const FnBody*>(caller.body);
        fn = fi->fn;
        pc = caller.pc;
        r = caller.regs;
        if (done.ret_dst != kNoReg) r[done.ret_dst] = v;
        break;
      }
      case Op::Jmp:
      case Op::Br: {
        BlockId target = in.op == Op::Jmp ? in.b : (A != 0 ? in.b : in.c);
        if (jit_ && fi->is_loop_header[target]) {
          if (void* code = jit_->osr_code(*fi, target)) {
            (void)code;
            Reg saved_ret_dst = task_->top().ret_dst;
            Type saved_ret_type = fn->ret;
            task_->top().pc = fi->block_start[target];
            auto v = jit_->enter_osr(*fi, target, r);
            if (!v) {
              std::string msg = std::move(v.error());
              for (std::size_t i = task_->frame_count(); i-- > entry_depth;) {
                const Frame& f = task_->frames[i];
                auto* fb = static_cast<const FnBody*>(f.body);
                msg += std::format("\n  at {} (block '{}')", fb->fn->name, fb->block_label(f.pc));
              }
              task_->frame_top = task_->frames + entry_depth;
              return std::unexpected(std::move(msg));
            }
            if (!*v) {
              task_->frame_top = task_->frames + entry_depth;
              exiting_ = true;
              return Value{Type::void_(), 0};
            }
            if (task_->frame_count() == entry_depth) return Value{saved_ret_type, **v};
            const Frame& caller = task_->top();
            fi = static_cast<const FnBody*>(caller.body);
            fn = fi->fn;
            pc = caller.pc;
            r = caller.regs;
            if (saved_ret_dst != kNoReg) r[saved_ret_dst] = **v;
            break;
          }
        }
        pc = fi->block_start[target];
        break;
      }

      // --- heap -------------------------------------------------------------
      case Op::ConstStr: D = from_obj((*fi->strings)[static_cast<std::size_t>(in.imm)]); break;
      case Op::New: {
        Object* o = heap_.alloc_instance(fi->member_mt[static_cast<std::size_t>(in.imm)]);
        if (!o) return oom_error();
        D = from_obj(o);
        break;
      }
      case Op::ClosureNew: {
        const auto call_index = static_cast<std::size_t>(in.imm);
        const FnBody::ClosureSite* site = &fi->closure_sites[call_index];
        if (!site->body) {
          auto res = resolve_closure(*fi, call_index);
          if (!res) return fail(res.error());
          site = *res;
        }
        if (site->singleton) {
          D = from_obj(site->singleton);
          break;
        }
        const CallInfo& ci = fn->calls[call_index];
        ClosureObject* clo = heap_.alloc_closure(site->mt, site->body->id, static_cast<uint32_t>(ci.args.size()));
        if (!clo) return oom_error();
        const auto& is_ref = site->body->capture_is_ref;
        for (std::size_t i = 0; i < ci.args.size(); ++i) {
          uint64_t v = r[ci.args[i]];
          if (is_ref[i]) store_ref(clo, clo->captures() + i, as_obj(v));
          else clo->captures()[i] = v;
        }
        D = from_obj(clo);
        break;
      }
      case Op::ClosureCap: {
        auto* clo = static_cast<ClosureObject*>(as_obj(A));
        if (!clo) return null_error(in);
        auto idx = static_cast<std::size_t>(in.imm);
        D = fi->capture_is_ref[idx] ? from_obj(load_ref(clo, clo->captures() + idx)) : clo->captures()[idx];
        break;
      }
      case Op::IsType: {
        Object* o = as_obj(A);
        const MethodTable* target = fi->type_op_mt[static_cast<std::size_t>(in.imm)];
        D = from_bool(o != nullptr && o->mt()->is_subtype_of(target));
        break;
      }
      case Op::Cast: {
        Object* o = as_obj(A);
        const MethodTable* target = fi->type_op_mt[static_cast<std::size_t>(in.imm)];
        if (o != nullptr && !o->mt()->is_subtype_of(target))
          return fail(std::format("cannot cast {} to {}", o->mt()->name, target->name));
        D = A;
        break;
      }
      case Op::NonNull:
        if (A == 0) return null_error(in);
        D = A;
        break;

#define FIELD_LOAD(T, conv)                                                    \
  {                                                                            \
    Object* o = as_obj(A);                                                     \
    if (!o) return null_error(in);                                             \
    D = conv(o->load<T>(fi->member_offset[static_cast<std::size_t>(in.imm)])); \
    break;                                                                     \
  }
#define FIELD_STORE(T, conv)                                                   \
  {                                                                            \
    Object* o = as_obj(A);                                                     \
    if (!o) return null_error(in);                                             \
    o->store<T>(fi->member_offset[static_cast<std::size_t>(in.imm)], conv(C)); \
    break;                                                                     \
  }
      case Op::FieldLoadI32: FIELD_LOAD(int32_t, from_i32)
      case Op::FieldLoadI64: FIELD_LOAD(int64_t, from_i64)
      case Op::FieldLoadF64: FIELD_LOAD(double, from_f64)
      case Op::FieldLoadBool: FIELD_LOAD(uint8_t, uint64_t)
      case Op::FieldLoadU8: FIELD_LOAD(uint8_t, uint64_t)
      case Op::FieldLoadI8: FIELD_LOAD(int8_t, from_i32)
      case Op::FieldLoadI16: FIELD_LOAD(int16_t, from_i32)
      case Op::FieldLoadU16: FIELD_LOAD(uint16_t, uint64_t)
      case Op::FieldLoadRef: {
        Object* o = as_obj(A);
        if (!o) return null_error(in);
        D = from_obj(load_ref(o, o->bytes() + fi->member_offset[static_cast<std::size_t>(in.imm)]));
        break;
      }
      case Op::FieldStoreI32: FIELD_STORE(int32_t, as_i32)
      case Op::FieldStoreI64: FIELD_STORE(int64_t, as_i64)
      case Op::FieldStoreF64: FIELD_STORE(double, as_f64)
      case Op::FieldStoreBool: FIELD_STORE(uint8_t, static_cast<uint8_t>)
      case Op::FieldStoreU8:
      case Op::FieldStoreI8: FIELD_STORE(uint8_t, static_cast<uint8_t>)
      case Op::FieldStoreI16:
      case Op::FieldStoreU16: FIELD_STORE(uint16_t, static_cast<uint16_t>)
      case Op::FieldStoreRef: {
        Object* o = as_obj(A);
        if (!o) return null_error(in);
        store_ref(o, o->bytes() + fi->member_offset[static_cast<std::size_t>(in.imm)], as_obj(C));
        break;
      }
#undef FIELD_LOAD
#undef FIELD_STORE

      case Op::ArrayNewI32:
      case Op::ArrayNewI64:
      case Op::ArrayNewF64:
      case Op::ArrayNewBool:
      case Op::ArrayNewU8:
      case Op::ArrayNewI8:
      case Op::ArrayNewI16:
      case Op::ArrayNewU16:
      case Op::ArrayNewRef: {
        int32_t len = as_i32(A);
        if (len < 0) return fail(std::format("negative array length {}", len));
        ArrayObject* arr = heap_.alloc_array(fi->reg_mt[in.dst], static_cast<uint32_t>(len));
        if (!arr) return oom_error();
        D = from_obj(arr);
        break;
      }
      case Op::ArrayFreeze: {
        auto* arr = static_cast<ArrayObject*>(as_obj(A));
        if (!arr) return null_error(in);
        arr->mt_word = reinterpret_cast<uintptr_t>(fi->reg_mt[in.dst]);
        D = from_obj(arr);
        break;
      }
      case Op::ArrayLen: {
        auto* arr = static_cast<ArrayObject*>(as_obj(A));
        if (!arr) return null_error(in);
        D = from_i32(static_cast<int32_t>(arr->length));
        break;
      }

// Null + bounds check; then `elem` points at element B of array A.
#define ARRAY_ELEM(size)                                                                      \
  auto* arr = static_cast<ArrayObject*>(as_obj(A));                                           \
  if (!arr) return null_error(in);                                                            \
  int32_t idx = as_i32(B);                                                                    \
  if (static_cast<uint32_t>(idx) >= arr->length)                                              \
    return fail(std::format("array index {} out of bounds for length {}", idx, arr->length)); \
  std::byte* elem = arr->data() + static_cast<std::size_t>(idx) * (size)
#define ARRAY_LOAD(T, conv)           \
  {                                   \
    ARRAY_ELEM(sizeof(T));            \
    T v;                              \
    std::memcpy(&v, elem, sizeof(T)); \
    D = conv(v);                      \
    break;                            \
  }
#define ARRAY_STORE(T, conv)          \
  {                                   \
    ARRAY_ELEM(sizeof(T));            \
    T v = conv(C);                    \
    std::memcpy(elem, &v, sizeof(T)); \
    break;                            \
  }
      case Op::ArrayLoadI32: ARRAY_LOAD(int32_t, from_i32)
      case Op::ArrayLoadI64: ARRAY_LOAD(int64_t, from_i64)
      case Op::ArrayLoadF64: ARRAY_LOAD(double, from_f64)
      case Op::ArrayLoadBool: ARRAY_LOAD(uint8_t, uint64_t)
      case Op::ArrayLoadU8: ARRAY_LOAD(uint8_t, uint64_t)
      case Op::ArrayLoadI8: ARRAY_LOAD(int8_t, from_i32)
      case Op::ArrayLoadI16: ARRAY_LOAD(int16_t, from_i32)
      case Op::ArrayLoadU16: ARRAY_LOAD(uint16_t, uint64_t)
      case Op::ArrayLoadRef: {
        ARRAY_ELEM(8);
        D = from_obj(load_ref(arr, elem));
        break;
      }
      case Op::ArrayStoreI32: ARRAY_STORE(int32_t, as_i32)
      case Op::ArrayStoreI64: ARRAY_STORE(int64_t, as_i64)
      case Op::ArrayStoreF64: ARRAY_STORE(double, as_f64)
      case Op::ArrayStoreBool: ARRAY_STORE(uint8_t, static_cast<uint8_t>)
      case Op::ArrayStoreU8:
      case Op::ArrayStoreI8: ARRAY_STORE(uint8_t, static_cast<uint8_t>)
      case Op::ArrayStoreI16:
      case Op::ArrayStoreU16: ARRAY_STORE(uint16_t, static_cast<uint16_t>)
      case Op::ArrayStoreRef: {
        ARRAY_ELEM(8);
        store_ref(arr, elem, as_obj(C));
        break;
      }
#undef ARRAY_ELEM
#undef ARRAY_LOAD
#undef ARRAY_STORE

      case Op::StringLen: {
        auto* str = static_cast<StringObject*>(as_obj(A));
        if (!str) return null_error(in);
        D = from_i32(static_cast<int32_t>(str->byte_length));
        break;
      }

      // --- globals (statics) -------------------------------------------------
      case Op::GlobalLoadI32:
      case Op::GlobalLoadI64:
      case Op::GlobalLoadF64:
      case Op::GlobalLoadBool:
      case Op::GlobalLoadRef:
      case Op::GlobalLoadU8:
      case Op::GlobalLoadI8:
      case Op::GlobalLoadI16:
      case Op::GlobalLoadU16:
      case Op::GlobalStoreI8:
      case Op::GlobalStoreI16:
      case Op::GlobalStoreU16:
      case Op::GlobalStoreI32:
      case Op::GlobalStoreI64:
      case Op::GlobalStoreF64:
      case Op::GlobalStoreRef:
      case Op::GlobalStoreBool:
      case Op::GlobalStoreU8: {
        const uint32_t gi = fi->global_index[static_cast<std::size_t>(in.imm)];
        const bool load = op_info(in.op).shape == Shape::GlobalLoad;
        if (!global_ready_[gi]) {
          const uint32_t init = global_init_fn_[gi];
          if (init_started_[init]) {
            // Its initializer is running (on the stack): a store is the
            // initializer (or code it calls) setting it; a load is a cycle.
            if (load)
              return fail(std::format("cyclic initialization: '{}' is used before its initializer '{}' has set it",
                                      module_.globals[gi].name, module_.functions[init].name));
            global_ready_[gi] = 1;
          } else {
            // First access: run the initializer, then execute this
            // instruction again.
            init_started_[init] = 1;
            auto body = body_for(init, {});
            if (!body) return fail(body.error());
            const Function* callee = (*body)->fn;
            std::size_t base = task_->free_slot();
            if (task_->frame_top >= task_->frame_end || base + callee->regs.size() > task_->slot_capacity)
              return fail(std::format("stack overflow (more than {} frames)", max_frames));
            task_->top().pc = pc - 1;
            fi = *body;
            push_frame(fi, base, kNoReg);
            fn = callee;
            pc = fi->block_start[0];
            r = task_->slots + base;
            break;
          }
        }
        switch (in.op) {
          case Op::GlobalStoreI32: globals_[gi] = from_i32(as_i32(A)); break;
          case Op::GlobalStoreI64:
          case Op::GlobalStoreF64:
          case Op::GlobalStoreRef: globals_[gi] = A; break;
          case Op::GlobalStoreBool: globals_[gi] = A ? 1 : 0; break;
          case Op::GlobalStoreU8: globals_[gi] = A & 0xFFu; break;
          case Op::GlobalStoreI8: globals_[gi] = from_i32(static_cast<int8_t>(as_i32(A))); break;
          case Op::GlobalStoreI16: globals_[gi] = from_i32(static_cast<int16_t>(as_i32(A))); break;
          case Op::GlobalStoreU16: globals_[gi] = A & 0xFFFFu; break;
          default: D = globals_[gi]; break;
        }
        break;
      }

      // --- TEMPORARY debug output --------------------------------------------
      case Op::PrintI32: print_line(std::to_string(as_i32(A))); break;
      case Op::PrintU32: print_line(std::to_string(static_cast<uint32_t>(A))); break;
      case Op::PrintU64: print_line(std::to_string(A)); break;
      case Op::PrintI64: print_line(std::to_string(as_i64(A))); break;
      case Op::PrintF64: print_line(format_f64(as_f64(A))); break;
      case Op::PrintBool: print_line(A ? "true" : "false"); break;
      case Op::PrintStr: {
        auto* str = static_cast<StringObject*>(as_obj(A));
        print_line(str ? str->view() : std::string_view("null"));
        break;
      }
    }
  }

#undef A
#undef B
#undef C
#undef D
#undef BIN
#undef CMP
}

}  // namespace kit
