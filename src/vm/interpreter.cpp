#include "vm/interpreter.h"

#include <bit>
#include <cmath>
#include <format>
#include <limits>
#include <type_traits>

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

}  // namespace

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
  if (args.size() != fn.num_params)
    return std::unexpected(
        std::format("'{}' expects {} argument(s), got {}", fn.name, fn.num_params, args.size()));
  for (std::size_t i = 0; i < args.size(); ++i)
    if (args[i].type != fn.regs[i].type)
      return std::unexpected(std::format("'{}' argument {} should be {}, got {}", fn.name, i + 1,
                                         to_string(fn.regs[i].type), to_string(args[i].type)));
  if (fn.blocks.empty()) return std::unexpected(std::format("'{}' has no body", fn.name));
  if (task_->frames.size() >= max_frames) return std::unexpected("stack overflow");

  std::size_t base = task_->slots.size();
  task_->slots.resize(base + fn.regs.size(), 0);
  for (std::size_t i = 0; i < args.size(); ++i) task_->slots[base + i] = args[i].bits;
  task_->frames.push_back({&fn, fn.blocks[0].instrs.data(), base, kNoReg});
  return execute();
}

std::expected<Value, std::string> Interpreter::execute() {
  // Returns when the frame that was on top at entry returns.
  const std::size_t entry_depth = task_->frames.size() - 1;

  const Function* fn = task_->frames.back().fn;
  const Instr* pc = task_->frames.back().pc;
  uint64_t* r = task_->slots.data() + task_->frames.back().base;

  // Builds an error with a kit-level stack trace and unwinds to entry.
  auto fail = [&](std::string msg) -> std::unexpected<std::string> {
    task_->frames.back().pc = pc - 1;  // the faulting instruction
    for (std::size_t i = task_->frames.size(); i-- > entry_depth;) {
      const Frame& f = task_->frames[i];
      std::string_view label = "?";
      for (const Block& b : f.fn->blocks) {
        if (f.pc >= b.instrs.data() && f.pc < b.instrs.data() + b.instrs.size()) {
          label = b.label;
          break;
        }
      }
      msg += std::format("\n  at {} (block '{}')", f.fn->name, label);
    }
    task_->slots.resize(task_->frames[entry_depth].base);
    task_->frames.resize(entry_depth);
    return std::unexpected(std::move(msg));
  };

#define A r[in.a]
#define B (in.imm_b() ? static_cast<uint64_t>(in.imm) : r[in.b])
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
      case Op::Mov: D = A; break;

      // i32
      case Op::AddI32: BIN(as_i32, from_i32, wrap_add(x, y))
      case Op::SubI32: BIN(as_i32, from_i32, wrap_sub(x, y))
      case Op::MulI32: BIN(as_i32, from_i32, wrap_mul(x, y))
      case Op::DivI32:
      case Op::RemI32: {
        int32_t x = as_i32(A), y = as_i32(B);
        if (y == 0) return fail("division by zero");
        bool overflow = x == std::numeric_limits<int32_t>::min() && y == -1;
        if (in.op == Op::DivI32) D = from_i32(overflow ? x : x / y);
        else D = from_i32(overflow ? 0 : x % y);
        break;
      }
      case Op::AndI32: BIN(as_i32, from_i32, x & y)
      case Op::OrI32: BIN(as_i32, from_i32, x | y)
      case Op::XorI32: BIN(as_i32, from_i32, x ^ y)
      case Op::ShlI32: BIN(as_i32, from_i32, shift_left(x, y))
      case Op::ShrI32: BIN(as_i32, from_i32, shift_right(x, y))
      case Op::UshrI32: BIN(as_i32, from_i32, shift_right_unsigned(x, y))
      case Op::NegI32: D = from_i32(wrap_neg(as_i32(A))); break;

      // i64
      case Op::AddI64: BIN(as_i64, from_i64, wrap_add(x, y))
      case Op::SubI64: BIN(as_i64, from_i64, wrap_sub(x, y))
      case Op::MulI64: BIN(as_i64, from_i64, wrap_mul(x, y))
      case Op::DivI64:
      case Op::RemI64: {
        int64_t x = as_i64(A), y = as_i64(B);
        if (y == 0) return fail("division by zero");
        bool overflow = x == std::numeric_limits<int64_t>::min() && y == -1;
        if (in.op == Op::DivI64) D = from_i64(overflow ? x : x / y);
        else D = from_i64(overflow ? 0 : x % y);
        break;
      }
      case Op::AndI64: BIN(as_i64, from_i64, x & y)
      case Op::OrI64: BIN(as_i64, from_i64, x | y)
      case Op::XorI64: BIN(as_i64, from_i64, x ^ y)
      case Op::ShlI64: BIN(as_i64, from_i64, shift_left(x, y))
      case Op::ShrI64: BIN(as_i64, from_i64, shift_right(x, y))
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
      case Op::EqI32: CMP(as_i32, x == y)
      case Op::NeI32: CMP(as_i32, x != y)
      case Op::LtI32: CMP(as_i32, x < y)
      case Op::LeI32: CMP(as_i32, x <= y)
      case Op::GtI32: CMP(as_i32, x > y)
      case Op::GeI32: CMP(as_i32, x >= y)
      case Op::EqI64: CMP(as_i64, x == y)
      case Op::NeI64: CMP(as_i64, x != y)
      case Op::LtI64: CMP(as_i64, x < y)
      case Op::LeI64: CMP(as_i64, x <= y)
      case Op::GtI64: CMP(as_i64, x > y)
      case Op::GeI64: CMP(as_i64, x >= y)
      case Op::EqF64: CMP(as_f64, x == y)
      case Op::NeF64: CMP(as_f64, x != y)
      case Op::LtF64: CMP(as_f64, x < y)
      case Op::LeF64: CMP(as_f64, x <= y)
      case Op::GtF64: CMP(as_f64, x > y)
      case Op::GeF64: CMP(as_f64, x >= y)
      case Op::EqBool:
      case Op::EqRef: D = from_bool(A == B); break;
      case Op::NeBool:
      case Op::NeRef: D = from_bool(A != B); break;

      // conversions
      case Op::I32ToI64: D = from_i64(as_i32(A)); break;
      case Op::I64ToI32: D = from_i32(static_cast<int32_t>(as_i64(A))); break;
      case Op::I32ToF64: D = from_f64(as_i32(A)); break;
      case Op::I64ToF64: D = from_f64(static_cast<double>(as_i64(A))); break;
      case Op::F64ToI32: D = from_i32(f64_to_int<int32_t>(as_f64(A))); break;
      case Op::F64ToI64: D = from_i64(f64_to_int<int64_t>(as_f64(A))); break;

      // calls & control flow
      case Op::Call: {
        const CallInfo& ci = fn->calls[static_cast<std::size_t>(in.imm)];
        const Function* callee = &module_.functions[ci.callee_index];
        if (task_->frames.size() >= max_frames)
          return fail(std::format("stack overflow (more than {} frames)", max_frames));
        task_->frames.back().pc = pc;
        std::size_t caller_base = task_->frames.back().base;
        std::size_t base = task_->slots.size();
        task_->slots.resize(base + callee->regs.size(), 0);  // may reallocate: re-derive pointers
        for (std::size_t i = 0; i < ci.args.size(); ++i) task_->slots[base + i] = task_->slots[caller_base + ci.args[i]];
        task_->frames.push_back({callee, callee->blocks[0].instrs.data(), base, in.dst});
        fn = callee;
        pc = task_->frames.back().pc;
        r = task_->slots.data() + base;
        break;
      }
      case Op::Ret: {
        uint64_t v = in.a != kNoReg ? A : 0;
        Frame done = task_->frames.back();
        task_->frames.pop_back();
        task_->slots.resize(done.base);
        if (task_->frames.size() == entry_depth) return Value{done.fn->ret, v};
        const Frame& caller = task_->frames.back();
        fn = caller.fn;
        pc = caller.pc;
        r = task_->slots.data() + caller.base;
        if (done.ret_dst != kNoReg) r[done.ret_dst] = v;
        break;
      }
      case Op::Jmp: pc = fn->blocks[in.b].instrs.data(); break;
      case Op::Br: pc = fn->blocks[A != 0 ? in.b : in.c].instrs.data(); break;

      // arrays: specified but there is no heap yet
      case Op::ArrayNewI32:
      case Op::ArrayLen:
      case Op::ArrayLoadI32:
      case Op::ArrayStoreI32:
        return fail(std::format("'{}' is not executable yet (no heap/GC yet)", op_name(in.op)));
    }
  }

#undef A
#undef B
#undef D
#undef BIN
#undef CMP
}

}  // namespace kit
