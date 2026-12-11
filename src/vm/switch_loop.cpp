// The switch interpreter's loop: the reference semantics the compiled tiers are
// tested against. It is its own object file because built executables do not
// contain it (src/kitrt.cpp).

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
          if (is_ref[i]) heap_.store_ref(clo, clo->captures() + i, as_obj(v));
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
        heap_.store_ref(o, o->bytes() + fi->member_offset[static_cast<std::size_t>(in.imm)], as_obj(C));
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
        heap_.store_ref(arr, elem, as_obj(C));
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
          auto init = prepare_global(gi, load);
          if (!init) return fail(init.error());
          if (*init) {
            // First access: run the initializer, then execute this
            // instruction again.
            const Function* callee = (*init)->fn;
            std::size_t base = task_->free_slot();
            if (task_->frame_top >= task_->frame_end || base + callee->regs.size() > task_->slot_capacity)
              return fail(std::format("stack overflow (more than {} frames)", max_frames));
            task_->top().pc = pc - 1;
            fi = *init;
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
