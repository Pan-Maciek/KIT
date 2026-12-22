// Runtime helpers called from compiled code: pure functions, struct equality
// and hash, and JitImpl's static entry points (C ABI).

#include "jit/share/jit_internal.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include "ir/op.h"
#include "ir/printer.h"

namespace kit {

namespace {

template <typename S>
S f64_to_int(double d) {  // truncating, saturating, NaN -> 0
  constexpr S lo = std::numeric_limits<S>::min();
  constexpr S hi = std::numeric_limits<S>::max();
  if (std::isnan(d)) return 0;
  if (d <= static_cast<double>(lo)) return lo;
  if (d >= static_cast<double>(hi)) return hi;
  return static_cast<S>(d);
}

double jit_fmod(double x, double y) { return std::fmod(x, y); }
uint64_t jit_f64_to_i32(double d) { return static_cast<uint32_t>(f64_to_int<int32_t>(d)); }
uint64_t jit_f64_to_i64(double d) { return static_cast<uint64_t>(f64_to_int<int64_t>(d)); }
uint64_t jit_f64_to_u32(double d) { return f64_to_int<uint32_t>(d); }
uint64_t jit_f64_to_u64(double d) { return f64_to_int<uint64_t>(d); }
uint64_t jit_eq_f64_same(double x, double y) { return x == y || (x != x && y != y); }
uint64_t jit_hash_f64(double d) {
  auto x = static_cast<uint64_t>(f64_to_int<int64_t>(d));
  return x ^ (x >> 32);
}
// call.t on structs (docs/internals/ir.md "Equality and hashing"): field by field, each
// as call.t treats its type.
template <typename T>
T load_field(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

// The value of a primitive field as its register holds it (an f64 as its bits).
uint64_t field_bits(TypeKind k, const uint8_t* p) {
  switch (k) {
    case TypeKind::I8: return static_cast<uint32_t>(load_field<int8_t>(p));
    case TypeKind::U8: return load_field<uint8_t>(p);
    case TypeKind::Bool: return load_field<uint8_t>(p) != 0;
    case TypeKind::I16: return static_cast<uint32_t>(load_field<int16_t>(p));
    case TypeKind::U16: return load_field<uint16_t>(p);
    case TypeKind::I64:
    case TypeKind::U64:
    case TypeKind::F64:
    case TypeKind::Ref: return load_field<uint64_t>(p);
    default: return load_field<uint32_t>(p);
  }
}

uint64_t scalar_hash(TypeKind k, const uint8_t* p) {
  if (k == TypeKind::F64) return jit_hash_f64(load_field<double>(p));
  if (k == TypeKind::Bool) return field_bits(k, p) ? 1231 : 1237;
  const uint64_t x = field_bits(k, p);
  const bool wide = k == TypeKind::I64 || k == TypeKind::U64;
  return x ^ (x >> (wide ? 32 : 16));
}

// Optional values: absent equals absent only; the payload follows the flag at half the size.
bool opt_equals(TypeKind k, const uint8_t* a, const uint8_t* b) {
  if ((a[0] != 0) != (b[0] != 0)) return false;
  if (a[0] == 0) return true;
  const uint32_t at = storage_size(Type(k));
  if (k == TypeKind::F64) return jit_eq_f64_same(load_field<double>(a + at), load_field<double>(b + at));
  return field_bits(k, a + at) == field_bits(k, b + at);
}

uint64_t opt_hash(TypeKind k, const uint8_t* a) { return a[0] ? scalar_hash(k, a + storage_size(Type(k))) : 0; }

bool struct_equals(const ValueLayout& v, const uint8_t* a, const uint8_t* b) {
  for (std::size_t i = 0; i < v.field_types.size(); ++i) {
    const Type ft = v.field_types[i];
    const uint8_t *x = a + v.field_offsets[i], *y = b + v.field_offsets[i];
    if (const ValueLayout* inner = v.field_layouts[i]) {
      if (ft.is_opt_value()) {
        const uint32_t flag = inner->opt.flag;
        if ((x[flag] != 0) != (y[flag] != 0)) return false;
        if (x[flag] == 0) continue;
      }
      if (!struct_equals(*inner, x, y)) return false;
    } else if (ft.is_opt_value()) {
      if (!opt_equals(ft.kind, x, y)) return false;
    } else if (ft.kind == TypeKind::F64) {
      if (!jit_eq_f64_same(load_field<double>(x), load_field<double>(y))) return false;
    } else if (field_bits(ft.kind, x) != field_bits(ft.kind, y)) {
      return false;
    }
  }
  return true;
}

uint64_t struct_hash(const ValueLayout& v, const uint8_t* a) {
  uint64_t h = 1;
  for (std::size_t i = 0; i < v.field_types.size(); ++i) {
    const Type ft = v.field_types[i];
    const uint8_t* p = a + v.field_offsets[i];
    uint64_t x;
    if (const ValueLayout* inner = v.field_layouts[i]) {
      const bool absent = ft.is_opt_value() && p[inner->opt.flag] == 0;
      x = absent ? 0 : struct_hash(*inner, p);
    } else if (ft.is_opt_value()) x = opt_hash(ft.kind, p);
    else x = scalar_hash(ft.kind, p);
    h = h * 31 + x;
  }
  return h;
}

}  // namespace

void JitImpl::h_raise(JitContext* ctx, uint32_t kind, uint32_t site) {
  JitImpl& j = *ctx->impl;
  // An exception that left a nested entry, passed on by a native, goes on unwinding in this one.
  if (j.has_thrown()) {
    Object* ex = std::exchange(j.thrown, nullptr);
    if (kind == kRaisePending && !j.pending_exit) j.raise_exception(ex, true);
  }
  // A fault nothing catches stays a plain error: no object is made for it.
  const NativeFault fault = std::exchange(j.pending_fault, NativeFault::None);
  if (const MethodTable* mt = j.fault_class(kind, fault)) {
    if (site) j.task.top().site = site;
    if (j.fault_caught(mt)) j.raise_fault(kind, site, mt);
  }
  j.prepare_raise(kind, site);  // leaves no live C++ objects behind
  j.unwind();
}

SlowResult JitImpl::h_slow_call(JitContext* ctx, uint32_t id, uint64_t* regs) { return ctx->impl->slow_call(id, regs); }

void* JitImpl::h_hot(JitContext* ctx, const FnBody* b, uint32_t block, uint32_t from) {
  return ctx->impl->hot(*b, block, from);
}

void* JitImpl::h_deopt(JitContext* ctx, const FnBody* b, uint32_t id) { return ctx->impl->deopt(*b, id); }

Object* JitImpl::h_new(JitContext* ctx, const MethodTable* mt) { return ctx->impl->vm.heap_.alloc_instance(mt); }

ArrayObject* JitImpl::h_new_array(JitContext* ctx, const MethodTable* mt, uint32_t len) {
  return ctx->impl->vm.heap_.alloc_array(mt, len);
}

Object* JitImpl::h_new_inline(JitContext* ctx, const MethodTable* mt, uint32_t len) {
  return ctx->impl->vm.heap_.alloc_inline(mt, len);
}

ClosureObject* JitImpl::h_new_closure(JitContext* ctx, const MethodTable* mt, uint32_t body_id, uint32_t num_caps) {
  return ctx->impl->vm.heap_.alloc_closure(mt, body_id, num_caps);
}

// Vm::prepare_global for compiled code: the body id of the initializer
// to call, -1 to go ahead with the access, or -2 (message in pending).
int64_t JitImpl::h_global(JitContext* ctx, uint32_t gi, uint32_t load) {
  JitImpl& j = *ctx->impl;
  // Returning to the frame that started this global's initializer means it has returned.
  if (!j.initializing_globals.empty()) {
    const auto& top = j.initializing_globals.back();
    if (top.global == gi && top.frame == j.task.frame_top) j.initializing_globals.pop_back();
  }
  const uint32_t init = j.vm.global_init_fn_[gi];
  const bool started =
      init != kUnresolved && init < j.vm.init_started_.size() && j.vm.init_started_[init] != 0;
  auto res = j.vm.prepare_global(gi, load != 0);
  if (!res) {
    j.pending = std::move(res.error());
    return -2;
  }
  if (*res) {
    if (!started) j.initializing_globals.push_back({gi, init, j.task.frame_top});
    return static_cast<int64_t>((*res)->id);
  }
  return -1;
}

// Vm::prepare_immortal for compiled code: the body id of the initializer to call, -1 to go ahead, or -2 (message in
// pending). `done`: the initializer this code called has returned.
int64_t JitImpl::h_immortal_init(JitContext* ctx, uint32_t class_index, uint32_t done) {
  JitImpl& j = *ctx->impl;
  if (done) {
    j.initializing.pop_back();
    j.vm.immortal_ready_[class_index] = 1;
    return -1;
  }
  auto res = j.vm.prepare_immortal(class_index);
  if (!res) {
    j.pending = std::move(res.error());
    return -2;
  }
  if (!*res) return -1;
  j.initializing.push_back({class_index, j.task.frame_top});
  return (*res)->id;
}

// The body id a call.iface dispatches to, or -1 (message in pending).
int64_t JitImpl::h_dispatch(JitContext* ctx, Object* recv, const FnBody* caller, uint32_t call_index, uint32_t op) {
  JitImpl& j = *ctx->impl;
  auto res = j.vm.dispatch(*caller, call_index, static_cast<Op>(op), recv->mt(j.vm.types().mt_base()));
  if (!res) {
    j.pending = std::move(res.error());
    return -1;
  }
  return (*res)->id;
}

uint64_t JitImpl::h_eq_struct(JitContext* ctx, const uint8_t* a, const uint8_t* b, uint32_t index) {
  if (static_cast<int32_t>(index) < 0) return opt_equals(static_cast<TypeKind>(-1 - static_cast<int32_t>(index)), a, b);
  return struct_equals(ctx->impl->vm.types().value_layout(index), a, b);
}

uint64_t JitImpl::h_hash_struct(JitContext* ctx, const uint8_t* a, const uint8_t*, uint32_t index) {
  if (static_cast<int32_t>(index) < 0) return opt_hash(static_cast<TypeKind>(-1 - static_cast<int32_t>(index)), a);
  return struct_hash(ctx->impl->vm.types().value_layout(index), a);
}

void JitImpl::h_exit(JitContext* ctx, int32_t status) {
  auto& j = *ctx->impl;
  j.vm.request_exit(status);
  j.pending_exit = true;
  j.prepare_raise(kRaisePending, 0);
  j.unwind();
}

// Resolves a borrowed NativeBuffer to its payload. The payload is calloc'd and never moves, so the
// pointer stays valid while the wrapper stays rooted by the call's argument slot; no C call is a
// safepoint. A closed buffer records the fault, and the stub raises it before C is entered.
uint64_t JitImpl::h_native_payload(JitContext* ctx, uint64_t wrapper) {
  auto& j = *ctx->impl;
  auto bytes = j.vm.heap().native_bytes(reinterpret_cast<NativeBufferObject*>(wrapper));
  if (bytes.data()) return reinterpret_cast<uint64_t>(bytes.data());
  j.pending = "native buffer is closed";
  j.pending_fault = NativeFault::Closed;
  return 0;
}

// Called after C returns, when allocation can safely collect. Only the wrapper
// enters a Kit reference slot. Its type preserves the declared phantom argument.
Object* JitImpl::h_wrap_pointer(JitContext* ctx, void* address, const Type* result) {
  if (!address) return nullptr;
  auto& vm = ctx->impl->vm;
  const auto* mt = vm.types().mt_for(*result);
  if (!mt) h_raise(ctx, kRaiseCast, 0);
  auto* ptr = static_cast<NativePtrObject*>(vm.heap().alloc_instance(mt));
  if (!ptr) h_raise(ctx, kRaiseOom, 0);
  ptr->address = address;
  return ptr;
}

void JitImpl::h_print(JitContext* ctx, uint32_t mod, uint64_t bits) {
  Vm& in = ctx->impl->vm;
  switch (static_cast<TypeKind>(mod)) {
    case TypeKind::I32: in.print_line(std::to_string(as_i32(bits))); break;
    case TypeKind::U32: in.print_line(std::to_string(static_cast<uint32_t>(bits))); break;
    case TypeKind::U64: in.print_line(std::to_string(bits)); break;
    case TypeKind::I64: in.print_line(std::to_string(static_cast<int64_t>(bits))); break;
    case TypeKind::F64: in.print_line(format_f64(std::bit_cast<double>(bits))); break;
    case TypeKind::Bool: in.print_line(bits ? "true" : "false"); break;
    default: {
      auto* str = reinterpret_cast<Object*>(bits);
      in.print_line(str ? in.types().string_view(str) : std::string_view("null"));
      break;
    }
  }
}

uint64_t JitImpl::helper_address(Helper h) const {
  switch (h) {
    case Helper::Raise: return fn_addr(&JitImpl::h_raise);
    case Helper::New: return fn_addr(&JitImpl::h_new);
    case Helper::NewArray: return fn_addr(&JitImpl::h_new_array);
    case Helper::NewInline: return fn_addr(&JitImpl::h_new_inline);
    case Helper::NewClosure: return fn_addr(&JitImpl::h_new_closure);
    case Helper::Dispatch: return fn_addr(&JitImpl::h_dispatch);
    case Helper::Print: return fn_addr(&JitImpl::h_print);
    case Helper::Global: return fn_addr(&JitImpl::h_global);
    case Helper::Hot: return fn_addr(&JitImpl::h_hot);
    case Helper::Deopt: return fn_addr(&JitImpl::h_deopt);
    case Helper::Fmod: return fn_addr(&jit_fmod);
    case Helper::F64ToI32: return fn_addr(&jit_f64_to_i32);
    case Helper::F64ToI64: return fn_addr(&jit_f64_to_i64);
    case Helper::F64ToU32: return fn_addr(&jit_f64_to_u32);
    case Helper::F64ToU64: return fn_addr(&jit_f64_to_u64);
    case Helper::EqF64Same: return fn_addr(&jit_eq_f64_same);
    case Helper::HashF64: return fn_addr(&jit_hash_f64);
    case Helper::EqStruct: return fn_addr(&JitImpl::h_eq_struct);
    case Helper::HashStruct: return fn_addr(&JitImpl::h_hash_struct);
    case Helper::Throw: return fn_addr(&JitImpl::h_throw);
    case Helper::ImmortalInit: return fn_addr(&JitImpl::h_immortal_init);
    case Helper::kCount: break;
  }
  jit_fatal("unknown helper");
}

}  // namespace kit
