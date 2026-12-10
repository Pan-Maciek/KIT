// Baseline JIT: code generation, stubs and runtime helpers (docs/jit.md).
//
// Register convention inside compiled code (all callee-saved in SysV, so C++
// helpers preserve them):
//   rbx  regs of the current frame (its slot window)
//   r12  JitContext*
//   r13  Task*
//   r14  code table (one code pointer per FnBody id)
//   r15  the current Task::Frame*
// Scratch: rax rcx rdx rsi rdi r8-r11, xmm0-xmm1. No value stays in a machine
// register across IR instructions, so every helper call is GC-safe.

#include "jit/jit.h"

#include <sys/mman.h>

#include <asmjit/x86.h>

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <functional>
#include <limits>
#include <string_view>
#include <vector>

#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
#endif

#include "ir/op.h"
#include "ir/printer.h"
#include "runtime/heap.h"
#include "runtime/object.h"
#include "vm/interpreter.h"

namespace kit {

namespace {

using namespace asmjit;
using x86::Gp;
using x86::Mem;

// Why jit_raise unwinds (see JitImpl::message for the texts).
enum RaiseKind : uint32_t {
  kRaiseNull,
  kRaiseDivZero,
  kRaiseBounds,
  kRaiseNegLen,
  kRaiseCast,
  kRaiseOom,
  kRaiseOverflow,
  kRaiseNotQuickened,
  kRaisePending,      // a message (or exit) left by C++ code in JitImpl::pending
  kRaiseResolveCall,  // a `call` whose target failed to resolve
  kRaiseResolveHook,  // an $eq.hook / $hash.hook whose target failed to resolve
};

}  // namespace

// One active entry trampoline (an escape point). Lives on the C++ stack of
// JitImpl::enter.
struct EntryRecord {
  EntryRecord* prev;
  uint64_t saved_rsp;       // rsp inside the trampoline, restored by the unwind stub
  uint64_t status;          // set before unwinding: kStatusError / kStatusExit
  std::size_t frame_base;   // Task::frame_count at entry: frames above it belong to this entry
};

constexpr uint64_t kStatusOk = 0;
constexpr uint64_t kStatusError = 1;
constexpr uint64_t kStatusExit = 2;

// Two-register results (rax:rdx in SysV).
struct EntryResult {
  uint64_t value;
  uint64_t status;
};
struct SlowResult {
  uint64_t value;
  uint64_t action;  // 0: return value; 1: raise JitImpl::pending; else: code address to tail-jump to
};

namespace {

constexpr std::size_t kCodeTableCapacity = std::size_t{1} << 20;  // bodies

int32_t as_i32(uint64_t s) { return static_cast<int32_t>(static_cast<uint32_t>(s)); }

template <typename S>
S f64_to_int(double d) {  // as the interpreter: truncating, saturating, NaN -> 0
  constexpr S lo = std::numeric_limits<S>::min();
  constexpr S hi = std::numeric_limits<S>::max();
  if (std::isnan(d)) return 0;
  if (d <= static_cast<double>(lo)) return lo;
  if (d >= static_cast<double>(hi)) return hi;
  return static_cast<S>(d);
}

}  // namespace

// What compiled code reaches through r12. Plain data: generated code uses
// offsetof on it.
struct JitContext {
  Task* task;
  void** code_table;
  uint64_t* globals;
  uint64_t* slots_end;  // task->slots + task->slot_capacity
  JitImpl* impl;
  EntryRecord* entry;   // the innermost active entry
};

struct JitImpl {
  JitImpl(Interpreter& in, JitOptions opts);
  ~JitImpl();

  void* hot_code(const FnBody& b);
  void compile(const FnBody& b);
  std::expected<std::optional<uint64_t>, std::string> enter(const FnBody& b, uint64_t* regs);

  // Error path.
  void prepare_raise(uint32_t kind, const Instr* in);
  std::string message(uint32_t kind, const Instr* in);
  [[noreturn]] void unwind();

  SlowResult slow_call(uint32_t id, uint64_t* regs);

  // Runtime helpers called from compiled code (members: they reach the
  // Interpreter's internals).
  [[noreturn]] static void h_raise(JitContext* ctx, uint32_t kind, const Instr* in);
  static SlowResult h_slow_call(JitContext* ctx, uint32_t id, uint64_t* regs);
  static Object* h_new(JitContext* ctx, const MethodTable* mt);
  static ArrayObject* h_new_array(JitContext* ctx, const MethodTable* mt, uint32_t len);
  static int64_t h_dispatch(JitContext* ctx, Object* recv, const FnBody* caller, uint32_t call_index, uint32_t op);
  static void h_print(JitContext* ctx, uint32_t op, uint64_t bits);

  std::expected<const FnBody*, std::string> resolve_call(const FnBody& b, std::size_t i) {
    return interp.resolve_call(b, i);
  }
  std::expected<const FnBody*, std::string> hook_target(const FnBody& b, std::size_t i) {
    return interp.hook_target(b, i);
  }

  Interpreter& interp;
  Task& task;
  JitOptions options;
  JitStats stats;
  JitRuntime rt;
  JitContext ctx{};
  void** code_table = nullptr;
  bool usable = false;  // the stubs were generated

  EntryResult (*entry_fn)(JitContext*, void* code, uint64_t* regs, EntryRecord* rec) = nullptr;
  void (*unwind_fn)(EntryRecord* rec) = nullptr;
  void* slow_stub = nullptr;

  std::string pending;        // kRaisePending: the message
  bool pending_exit = false;  // kRaisePending: Process.exit instead of an error
  std::string error;          // the error being returned through the innermost entry
};

// --- runtime helpers called from compiled code -------------------------------

namespace {

uint64_t jit_is_subtype(const Object* o, const MethodTable* target) { return o->mt()->is_subtype_of(target) ? 1 : 0; }

double jit_fmod(double x, double y) { return std::fmod(x, y); }
uint64_t jit_f64_to_i32(double d) { return static_cast<uint32_t>(f64_to_int<int32_t>(d)); }
uint64_t jit_f64_to_i64(double d) { return static_cast<uint64_t>(f64_to_int<int64_t>(d)); }
uint64_t jit_hash_f64(double d) {
  auto x = static_cast<uint64_t>(f64_to_int<int64_t>(d));
  return static_cast<uint32_t>(x ^ (x >> 32));
}


template <typename F>
uint64_t fn_addr(F* f) {
  return reinterpret_cast<uint64_t>(f);
}

// --- code generation ---------------------------------------------------------

constexpr int32_t kFrameSize = sizeof(Task::Frame);
constexpr int32_t kOffFrameFn = offsetof(Task::Frame, fn);
constexpr int32_t kOffFramePc = offsetof(Task::Frame, pc);
constexpr int32_t kOffFrameBase = offsetof(Task::Frame, base);
constexpr int32_t kOffFrameRetDst = offsetof(Task::Frame, ret_dst);
constexpr int32_t kOffFrameRefMap = offsetof(Task::Frame, ref_map);
constexpr int32_t kOffFrameBody = offsetof(Task::Frame, body);
constexpr int32_t kOffTaskSlots = offsetof(Task, slots);
constexpr int32_t kOffTaskFrames = offsetof(Task, frames);
constexpr int32_t kOffTaskFrameCount = offsetof(Task, frame_count);
constexpr int32_t kOffTaskFrameLimit = offsetof(Task, frame_limit);
constexpr int32_t kOffCtxTask = offsetof(JitContext, task);
constexpr int32_t kOffCtxCodeTable = offsetof(JitContext, code_table);
constexpr int32_t kOffCtxGlobals = offsetof(JitContext, globals);
constexpr int32_t kOffCtxSlotsEnd = offsetof(JitContext, slots_end);
constexpr int32_t kOffRecSavedRsp = offsetof(EntryRecord, saved_rsp);
constexpr int32_t kOffRecStatus = offsetof(EntryRecord, status);
constexpr int32_t kOffArrayLength = 16;   // ArrayObject::length (object.h)
constexpr int32_t kOffStringLength = 24;  // StringObject::byte_length (object.h)

const Gp kRegs = x86::rbx;
const Gp kCtx = x86::r12;
const Gp kTask = x86::r13;
const Gp kCode = x86::r14;
const Gp kFrame = x86::r15;

class ErrorFlag : public ErrorHandler {
 public:
  void handle_error(Error err, const char* message, BaseEmitter*) override {
    if (!failed) std::fprintf(stderr, "kit: jit: asmjit error %u: %s\n", static_cast<unsigned>(err), message);
    failed = true;
  }
  bool failed = false;
};

class BodyCompiler {
 public:
  BodyCompiler(JitImpl& j, const FnBody& b, x86::Assembler& a)
      : j_(j), b_(b), fn_(*b.fn), a_(a), nregs_(static_cast<int32_t>(b.fn->regs.size())) {}

  void run() {
    for (std::size_t i = 0; i < fn_.blocks.size(); ++i) blocks_.push_back(a_.new_label());
    prologue();
    for (std::size_t bi = 0; bi < fn_.blocks.size(); ++bi) {
      a_.bind(blocks_[bi]);
      next_block_ = bi + 1;
      const Instr* code = b_.block_start[bi];
      for (std::size_t i = 0; i < fn_.blocks[bi].instrs.size(); ++i) emit(code[i]);
    }
    // Out-of-line slow paths and error stubs.
    for (std::size_t i = 0; i < slow_.size(); ++i) slow_[i]();
    for (const Stub& s : stubs_) {
      a_.bind(s.label);
      a_.mov(x86::rdi, kCtx);
      a_.mov(x86::esi, s.kind);
      emit_runtime_ptr(x86::rdx, s.in);
      call_helper(fn_addr(&JitImpl::h_raise));
      a_.int3();
    }
  }

 private:
  struct Stub {
    Label label;
    uint32_t kind;
    const Instr* in;
  };

  static Mem slot(uint32_t r) { return x86::qword_ptr(kRegs, static_cast<int32_t>(r) * 8); }
  static Mem slot32(uint32_t r) { return x86::dword_ptr(kRegs, static_cast<int32_t>(r) * 8); }
  Mem callee_slot(std::size_t i) const { return x86::qword_ptr(kRegs, (nregs_ + static_cast<int32_t>(i)) * 8); }

  // The one place absolute addresses of runtime objects (Instrs, Functions,
  // RefMaps, bodies, MethodTables, string literals) enter the code; a
  // precompiled image would record a fixup here (docs/jit.md).
  void emit_runtime_ptr(const Gp& dst, const void* p) { a_.mov(dst, reinterpret_cast<uint64_t>(p)); }
  void call_helper(uint64_t addr) {
    a_.mov(x86::r11, addr);  // a helper address (a fixup in precompiled code)
    a_.call(x86::r11);
  }

  // GC barrier hooks (design.md §4): every inline load / store of a ref from /
  // to a heap object goes through these. GC v1's barriers are no-ops.
  void emit_load_barrier(const Gp& holder, const Mem& slot, const Gp& value) {
    (void)holder;
    (void)slot;
    (void)value;
  }
  void emit_store_barrier(const Gp& holder, const Mem& slot, const Gp& value) {
    (void)holder;
    (void)slot;
    (void)value;
  }

  Label raise(uint32_t kind, const Instr* in) {
    Label l = a_.new_label();
    stubs_.push_back({l, kind, in});
    return l;
  }

  void prologue() {
    Label overflow = raise(kRaiseOverflow, nullptr);
    a_.push(kFrame);  // also aligns rsp to 16 for helper calls
    a_.mov(x86::rax, x86::qword_ptr(kTask, kOffTaskFrameCount));
    a_.cmp(x86::rax, x86::qword_ptr(kTask, kOffTaskFrameLimit));
    a_.jae(overflow);
    a_.lea(x86::rcx, x86::ptr(kRegs, nregs_ * 8));
    a_.cmp(x86::rcx, x86::qword_ptr(kCtx, kOffCtxSlotsEnd));
    a_.ja(overflow);
    a_.lea(x86::rcx, x86::ptr(x86::rax, 1));
    a_.mov(x86::qword_ptr(kTask, kOffTaskFrameCount), x86::rcx);
    a_.imul(kFrame, x86::rax, kFrameSize);
    a_.add(kFrame, x86::qword_ptr(kTask, kOffTaskFrames));
    emit_runtime_ptr(x86::rax, &fn_);
    a_.mov(x86::qword_ptr(kFrame, kOffFrameFn), x86::rax);
    emit_runtime_ptr(x86::rax, b_.block_start[0]);
    a_.mov(x86::qword_ptr(kFrame, kOffFramePc), x86::rax);
    a_.mov(x86::rax, kRegs);
    a_.sub(x86::rax, x86::qword_ptr(kTask, kOffTaskSlots));
    a_.shr(x86::rax, 3);
    a_.mov(x86::qword_ptr(kFrame, kOffFrameBase), x86::rax);
    a_.mov(x86::word_ptr(kFrame, kOffFrameRetDst), kNoReg);
    emit_runtime_ptr(x86::rax, &b_.ref_map);
    a_.mov(x86::qword_ptr(kFrame, kOffFrameRefMap), x86::rax);
    emit_runtime_ptr(x86::rax, &b_);
    a_.mov(x86::qword_ptr(kFrame, kOffFrameBody), x86::rax);
    // Registers start zeroed.
    int32_t first = fn_.num_params, count = nregs_ - first;
    if (count > 0 && count <= 16) {
      a_.xor_(x86::eax, x86::eax);
      for (int32_t r = first; r < nregs_; ++r) a_.mov(slot(static_cast<uint32_t>(r)), x86::rax);
    } else if (count > 16) {
      a_.lea(x86::rdi, x86::ptr(kRegs, first * 8));
      a_.mov(x86::ecx, count);
      a_.xor_(x86::eax, x86::eax);
      a_.rep().stos(x86::qword_ptr(x86::rdi), x86::rax);
    }
  }

  // Operand b of a Binary / Store: register or immediate.
  void load_b32(const Gp& dst, const Instr& in) {
    if (in.imm_b()) a_.mov(dst, static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
    else a_.mov(dst, slot32(in.b));
  }
  void load_b64(const Gp& dst, const Instr& in) {
    if (in.imm_b()) a_.mov(dst, static_cast<uint64_t>(in.imm));
    else a_.mov(dst, slot(in.b));
  }
  void load_b_f64(const x86::Vec& dst, const Instr& in) {
    if (in.imm_b()) {
      a_.mov(x86::rax, static_cast<uint64_t>(in.imm));
      a_.movq(dst, x86::rax);
    } else {
      a_.movsd(dst, slot(in.b));
    }
  }
  void store_d(const Gp& src) { a_.mov(slot(cur_->dst), src.r64()); }

  // dst = setcc result (0/1).
  void store_cc(x86::CondCode cc) {
    a_.set(cc, x86::cl);
    a_.movzx(x86::ecx, x86::cl);
    a_.mov(slot(cur_->dst), x86::rcx);
  }

  void null_check(const Gp& r, const Instr& in) {
    a_.test(r, r);
    a_.jz(raise(kRaiseNull, &in));
  }

  void set_return_pc(const Instr& in) {
    emit_runtime_ptr(x86::rax, &in + 1);
    a_.mov(x86::qword_ptr(kFrame, kOffFramePc), x86::rax);
  }

  // Calls the body whose id is in rax (arguments already in the callee window).
  void call_body_in_rax() {
    a_.lea(kRegs, x86::ptr(kRegs, nregs_ * 8));
    a_.call(x86::qword_ptr(kCode, x86::rax, 3));
    a_.lea(kRegs, x86::ptr(kRegs, -nregs_ * 8));
  }

  void emit_call(const Instr& in) {
    const auto call_index = static_cast<std::size_t>(in.imm);
    const CallInfo& ci = fn_.calls[call_index];
    for (std::size_t i = 0; i < ci.args.size(); ++i) {
      a_.mov(x86::rax, slot(ci.args[i]));
      a_.mov(callee_slot(i), x86::rax);
    }
    set_return_pc(in);
    if (in.op == Op::Call) {
      const FnBody* cb = b_.call_target[call_index];
      if (!cb) {
        auto res = j_.resolve_call(b_, call_index);
        if (!res) {
          a_.jmp(raise(kRaiseResolveCall, &in));
          return;
        }
        cb = *res;
      }
      a_.mov(x86::eax, cb->id);
    } else {
      a_.mov(x86::rsi, slot(ci.args[0]));
      null_check(x86::rsi, in);
      a_.mov(x86::rdi, kCtx);
      emit_runtime_ptr(x86::rdx, &b_);
      a_.mov(x86::ecx, static_cast<uint32_t>(call_index));
      a_.mov(x86::r8d, static_cast<uint32_t>(in.op));
      call_helper(fn_addr(&JitImpl::h_dispatch));
      a_.test(x86::rax, x86::rax);
      a_.js(raise(kRaisePending, &in));
    }
    call_body_in_rax();
    if (in.dst != kNoReg) a_.mov(slot(in.dst), x86::rax);
  }

  // $eq.hook / $hash.hook: identity and null checks inline, then a call of the hook.
  void emit_hook(const Instr& in) {
    const auto hi = static_cast<std::size_t>(in.imm);
    auto res = j_.hook_target(b_, hi);
    Label done = a_.new_label(), set_false = a_.new_label();
    a_.mov(x86::rax, slot(in.a));
    if (in.op == Op::EqHook) {
      Label set_true = a_.new_label(), call = a_.new_label();
      a_.mov(x86::rcx, slot(in.b));
      a_.cmp(x86::rax, x86::rcx);
      a_.je(set_true);
      a_.test(x86::rax, x86::rax);
      a_.jz(set_false);
      a_.test(x86::rcx, x86::rcx);
      a_.jz(set_false);
      a_.jmp(call);
      a_.bind(set_true);
      a_.mov(slot(in.dst), 1);
      a_.jmp(done);
      a_.bind(call);
      a_.mov(callee_slot(0), x86::rax);
      a_.mov(callee_slot(1), x86::rcx);
    } else {
      a_.test(x86::rax, x86::rax);
      a_.jz(set_false);
      a_.mov(callee_slot(0), x86::rax);
    }
    if (!res) {
      a_.jmp(raise(kRaiseResolveHook, &in));
    } else {
      set_return_pc(in);
      a_.mov(x86::eax, (*res)->id);
      call_body_in_rax();
      a_.mov(slot(in.dst), x86::rax);
      a_.jmp(done);
    }
    a_.bind(set_false);
    a_.mov(slot(in.dst), 0);
    a_.bind(done);
  }

  void emit_div32(const Instr& in) {
    bool rem = in.op == Op::RemI32;
    Label normal = a_.new_label(), store = a_.new_label();
    a_.mov(x86::eax, slot32(in.a));
    load_b32(x86::ecx, in);
    a_.test(x86::ecx, x86::ecx);
    a_.jz(raise(kRaiseDivZero, &in));
    a_.cmp(x86::ecx, -1);
    a_.jne(normal);
    if (rem) a_.xor_(x86::eax, x86::eax);
    else a_.neg(x86::eax);  // INT_MIN / -1 wraps to INT_MIN
    a_.jmp(store);
    a_.bind(normal);
    a_.cdq(x86::edx, x86::eax);
    a_.idiv(x86::edx, x86::eax, x86::ecx);
    if (rem) a_.mov(x86::eax, x86::edx);
    a_.bind(store);
    store_d(x86::rax);
  }

  void emit_div64(const Instr& in) {
    bool rem = in.op == Op::RemI64;
    Label normal = a_.new_label(), store = a_.new_label();
    a_.mov(x86::rax, slot(in.a));
    load_b64(x86::rcx, in);
    a_.test(x86::rcx, x86::rcx);
    a_.jz(raise(kRaiseDivZero, &in));
    a_.cmp(x86::rcx, -1);
    a_.jne(normal);
    if (rem) a_.xor_(x86::eax, x86::eax);
    else a_.neg(x86::rax);
    a_.jmp(store);
    a_.bind(normal);
    a_.cqo(x86::rdx, x86::rax);
    a_.idiv(x86::rdx, x86::rax, x86::rcx);
    if (rem) a_.mov(x86::rax, x86::rdx);
    a_.bind(store);
    store_d(x86::rax);
  }

  // i64 op with operand b (immediates that do not fit 32 bits go through rcx).
  template <typename F>
  void bin64(const Instr& in, F op) {
    a_.mov(x86::rax, slot(in.a));
    if (in.imm_b() && in.imm >= INT32_MIN && in.imm <= INT32_MAX) {
      op(x86::rax, Imm(in.imm));
    } else {
      load_b64(x86::rcx, in);
      op(x86::rax, x86::rcx);
    }
    store_d(x86::rax);
  }
  template <typename F>
  void bin32(const Instr& in, F op) {
    a_.mov(x86::eax, slot32(in.a));
    if (in.imm_b()) op(x86::eax, Imm(static_cast<int32_t>(static_cast<uint32_t>(in.imm))));
    else op(x86::eax, slot32(in.b));
    store_d(x86::rax);
  }
  void shift32(const Instr& in, InstId id) {
    a_.mov(x86::eax, slot32(in.a));
    if (in.imm_b()) {
      a_.emit(id, x86::eax, Imm(in.imm & 31));
    } else {
      a_.mov(x86::ecx, slot32(in.b));
      a_.emit(id, x86::eax, x86::cl);
    }
    store_d(x86::rax);
  }
  void shift64(const Instr& in, InstId id) {
    a_.mov(x86::rax, slot(in.a));
    if (in.imm_b()) {
      a_.emit(id, x86::rax, Imm(in.imm & 63));
    } else {
      a_.mov(x86::ecx, slot32(in.b));
      a_.emit(id, x86::rax, x86::cl);
    }
    store_d(x86::rax);
  }
  void cmp32(const Instr& in, x86::CondCode cc) {
    a_.mov(x86::eax, slot32(in.a));
    if (in.imm_b()) a_.cmp(x86::eax, static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
    else a_.cmp(x86::eax, slot32(in.b));
    store_cc(cc);
  }
  void cmp64(const Instr& in, x86::CondCode cc) {
    a_.mov(x86::rax, slot(in.a));
    if (in.imm_b() && in.imm >= INT32_MIN && in.imm <= INT32_MAX) {
      a_.cmp(x86::rax, static_cast<int32_t>(in.imm));
    } else {
      load_b64(x86::rdx, in);
      a_.cmp(x86::rax, x86::rdx);
    }
    store_cc(cc);
  }
  template <typename F>
  void binf64(const Instr& in, F op) {
    a_.movsd(x86::xmm0, slot(in.a));
    load_b_f64(x86::xmm1, in);
    op(x86::xmm0, x86::xmm1);
    a_.movsd(slot(in.dst), x86::xmm0);
  }
  // f64 comparisons: unordered (NaN) operands compare false, except `ne`.
  void cmpf64(const Instr& in) {
    a_.movsd(x86::xmm0, slot(in.a));
    load_b_f64(x86::xmm1, in);
    switch (in.op) {
      case Op::EqF64:
        a_.ucomisd(x86::xmm0, x86::xmm1);
        a_.setnp(x86::al);
        a_.sete(x86::cl);
        a_.and_(x86::cl, x86::al);
        break;
      case Op::NeF64:
        a_.ucomisd(x86::xmm0, x86::xmm1);
        a_.setp(x86::al);
        a_.setne(x86::cl);
        a_.or_(x86::cl, x86::al);
        break;
      case Op::LtF64: a_.ucomisd(x86::xmm1, x86::xmm0); a_.seta(x86::cl); break;
      case Op::LeF64: a_.ucomisd(x86::xmm1, x86::xmm0); a_.setae(x86::cl); break;
      case Op::GtF64: a_.ucomisd(x86::xmm0, x86::xmm1); a_.seta(x86::cl); break;
      default: a_.ucomisd(x86::xmm0, x86::xmm1); a_.setae(x86::cl); break;  // GeF64
    }
    a_.movzx(x86::ecx, x86::cl);
    a_.mov(slot(in.dst), x86::rcx);
  }

  // f64 -> int: cvttsd2si, with a helper for NaN and out-of-range inputs
  // (where cvttsd2si returns the "integer indefinite" value).
  void f64_to_int(const Instr& in, bool wide) {
    Label slow = a_.new_label(), done = a_.new_label();
    a_.movsd(x86::xmm0, slot(in.a));
    if (wide) {
      a_.cvttsd2si(x86::rax, x86::xmm0);
      a_.mov(x86::rcx, uint64_t{0x8000000000000000});
      a_.cmp(x86::rax, x86::rcx);
    } else {
      a_.cvttsd2si(x86::eax, x86::xmm0);
      a_.cmp(x86::eax, INT32_MIN);
    }
    a_.je(slow);
    a_.bind(done);
    store_d(x86::rax);
    slow_.push_back([this, slow, done, wide] {
      a_.bind(slow);
      call_helper(wide ? fn_addr(&jit_f64_to_i64) : fn_addr(&jit_f64_to_i32));
      a_.jmp(done);
    });
  }

  void field_load(const Instr& in) {
    const int32_t off = static_cast<int32_t>(b_.member_offset[static_cast<std::size_t>(in.imm)]);
    a_.mov(x86::rax, slot(in.a));
    null_check(x86::rax, in);
    switch (in.op) {
      case Op::FieldLoadI32: a_.mov(x86::ecx, x86::dword_ptr(x86::rax, off)); break;
      case Op::FieldLoadI64:
      case Op::FieldLoadF64: a_.mov(x86::rcx, x86::qword_ptr(x86::rax, off)); break;
      case Op::FieldLoadBool:
      case Op::FieldLoadU8: a_.movzx(x86::ecx, x86::byte_ptr(x86::rax, off)); break;
      default: {  // FieldLoadRef
        Mem m = x86::qword_ptr(x86::rax, off);
        a_.mov(x86::rcx, m);
        emit_load_barrier(x86::rax, m, x86::rcx);
        break;
      }
    }
    a_.mov(slot(in.dst), x86::rcx);
  }

  void field_store(const Instr& in) {
    const int32_t off = static_cast<int32_t>(b_.member_offset[static_cast<std::size_t>(in.imm)]);
    a_.mov(x86::rax, slot(in.a));
    null_check(x86::rax, in);
    a_.mov(x86::rcx, slot(in.c));
    switch (in.op) {
      case Op::FieldStoreI32: a_.mov(x86::dword_ptr(x86::rax, off), x86::ecx); break;
      case Op::FieldStoreI64:
      case Op::FieldStoreF64: a_.mov(x86::qword_ptr(x86::rax, off), x86::rcx); break;
      case Op::FieldStoreBool:
      case Op::FieldStoreU8: a_.mov(x86::byte_ptr(x86::rax, off), x86::cl); break;
      default: {  // FieldStoreRef
        Mem m = x86::qword_ptr(x86::rax, off);
        emit_store_barrier(x86::rax, m, x86::rcx);
        a_.mov(m, x86::rcx);
        break;
      }
    }
  }

  // rax = array (null-checked), rcx = index (bounds-checked).
  void array_elem(const Instr& in) {
    a_.mov(x86::rax, slot(in.a));
    null_check(x86::rax, in);
    load_b32(x86::ecx, in);
    a_.cmp(x86::ecx, x86::dword_ptr(x86::rax, kOffArrayLength));
    a_.jae(raise(kRaiseBounds, &in));
  }

  void array_load(const Instr& in) {
    array_elem(in);
    switch (in.op) {
      case Op::ArrayLoadI32: a_.mov(x86::edx, x86::dword_ptr(x86::rax, x86::rcx, 2, kArrayDataOffset)); break;
      case Op::ArrayLoadI64:
      case Op::ArrayLoadF64: a_.mov(x86::rdx, x86::qword_ptr(x86::rax, x86::rcx, 3, kArrayDataOffset)); break;
      case Op::ArrayLoadBool:
      case Op::ArrayLoadU8: a_.movzx(x86::edx, x86::byte_ptr(x86::rax, x86::rcx, 0, kArrayDataOffset)); break;
      default: {  // ArrayLoadRef
        Mem m = x86::qword_ptr(x86::rax, x86::rcx, 3, kArrayDataOffset);
        a_.mov(x86::rdx, m);
        emit_load_barrier(x86::rax, m, x86::rdx);
        break;
      }
    }
    a_.mov(slot(in.dst), x86::rdx);
  }

  void array_store(const Instr& in) {
    array_elem(in);
    a_.mov(x86::rdx, slot(in.c));
    switch (in.op) {
      case Op::ArrayStoreI32: a_.mov(x86::dword_ptr(x86::rax, x86::rcx, 2, kArrayDataOffset), x86::edx); break;
      case Op::ArrayStoreI64:
      case Op::ArrayStoreF64: a_.mov(x86::qword_ptr(x86::rax, x86::rcx, 3, kArrayDataOffset), x86::rdx); break;
      case Op::ArrayStoreBool:
      case Op::ArrayStoreU8: a_.mov(x86::byte_ptr(x86::rax, x86::rcx, 0, kArrayDataOffset), x86::dl); break;
      default: {  // ArrayStoreRef
        Mem m = x86::qword_ptr(x86::rax, x86::rcx, 3, kArrayDataOffset);
        emit_store_barrier(x86::rax, m, x86::rdx);
        a_.mov(m, x86::rdx);
        break;
      }
    }
  }

  Mem global(const Instr& in) {
    a_.mov(x86::rax, x86::qword_ptr(kCtx, kOffCtxGlobals));
    return x86::qword_ptr(x86::rax, static_cast<int32_t>(b_.global_index[static_cast<std::size_t>(in.imm)]) * 8);
  }

  void emit(const Instr& in) {
    cur_ = &in;
    switch (in.op) {
      // constants & moves
      case Op::ConstI32: a_.mov(x86::eax, static_cast<uint32_t>(in.imm)); store_d(x86::rax); break;
      case Op::ConstI64:
      case Op::ConstF64:
      case Op::ConstBool:
      case Op::ConstNull:
        a_.mov(x86::rax, static_cast<uint64_t>(in.imm));
        store_d(x86::rax);
        break;
      case Op::Default: a_.mov(slot(in.dst), 0); break;
      case Op::Mov: a_.mov(x86::rax, slot(in.a)); store_d(x86::rax); break;
      case Op::FieldLoadT:
      case Op::FieldStoreT:
      case Op::ArrayNewT:
      case Op::ArrayLoadT:
      case Op::ArrayStoreT:
      case Op::EqT:
      case Op::HashT: a_.jmp(raise(kRaiseNotQuickened, &in)); break;

      // i32
      case Op::AddI32: bin32(in, [&](auto d, auto s) { a_.add(d, s); }); break;
      case Op::SubI32: bin32(in, [&](auto d, auto s) { a_.sub(d, s); }); break;
      case Op::MulI32: bin32(in, [&](auto d, auto s) { a_.imul(d, s); }); break;
      case Op::AndI32: bin32(in, [&](auto d, auto s) { a_.and_(d, s); }); break;
      case Op::OrI32: bin32(in, [&](auto d, auto s) { a_.or_(d, s); }); break;
      case Op::XorI32: bin32(in, [&](auto d, auto s) { a_.xor_(d, s); }); break;
      case Op::DivI32:
      case Op::RemI32: emit_div32(in); break;
      case Op::ShlI32: shift32(in, x86::Inst::kIdShl); break;
      case Op::ShrI32: shift32(in, x86::Inst::kIdSar); break;
      case Op::UshrI32: shift32(in, x86::Inst::kIdShr); break;
      case Op::NegI32: a_.mov(x86::eax, slot32(in.a)); a_.neg(x86::eax); store_d(x86::rax); break;

      // i64
      case Op::AddI64: bin64(in, [&](auto d, auto s) { a_.add(d, s); }); break;
      case Op::SubI64: bin64(in, [&](auto d, auto s) { a_.sub(d, s); }); break;
      case Op::MulI64: bin64(in, [&](auto d, auto s) { a_.imul(d, s); }); break;
      case Op::AndI64: bin64(in, [&](auto d, auto s) { a_.and_(d, s); }); break;
      case Op::OrI64: bin64(in, [&](auto d, auto s) { a_.or_(d, s); }); break;
      case Op::XorI64: bin64(in, [&](auto d, auto s) { a_.xor_(d, s); }); break;
      case Op::DivI64:
      case Op::RemI64: emit_div64(in); break;
      case Op::ShlI64: shift64(in, x86::Inst::kIdShl); break;
      case Op::ShrI64: shift64(in, x86::Inst::kIdSar); break;
      case Op::UshrI64: shift64(in, x86::Inst::kIdShr); break;
      case Op::NegI64: a_.mov(x86::rax, slot(in.a)); a_.neg(x86::rax); store_d(x86::rax); break;

      // f64
      case Op::AddF64: binf64(in, [&](auto d, auto s) { a_.addsd(d, s); }); break;
      case Op::SubF64: binf64(in, [&](auto d, auto s) { a_.subsd(d, s); }); break;
      case Op::MulF64: binf64(in, [&](auto d, auto s) { a_.mulsd(d, s); }); break;
      case Op::DivF64: binf64(in, [&](auto d, auto s) { a_.divsd(d, s); }); break;
      case Op::RemF64:
        a_.movsd(x86::xmm0, slot(in.a));
        load_b_f64(x86::xmm1, in);
        call_helper(fn_addr(&jit_fmod));
        a_.movsd(slot(in.dst), x86::xmm0);
        break;
      case Op::NegF64: a_.mov(x86::rax, slot(in.a)); a_.btc(x86::rax, 63); store_d(x86::rax); break;

      // bool
      case Op::Not: a_.mov(x86::rax, slot(in.a)); a_.xor_(x86::eax, 1); store_d(x86::rax); break;
      case Op::AndBool: bin64(in, [&](auto d, auto s) { a_.and_(d, s); }); break;
      case Op::OrBool: bin64(in, [&](auto d, auto s) { a_.or_(d, s); }); break;
      case Op::XorBool: bin64(in, [&](auto d, auto s) { a_.xor_(d, s); }); break;

      // comparisons
      case Op::EqI32: cmp32(in, x86::CondCode::kE); break;
      case Op::NeI32: cmp32(in, x86::CondCode::kNE); break;
      case Op::LtI32: cmp32(in, x86::CondCode::kL); break;
      case Op::LeI32: cmp32(in, x86::CondCode::kLE); break;
      case Op::GtI32: cmp32(in, x86::CondCode::kG); break;
      case Op::GeI32: cmp32(in, x86::CondCode::kGE); break;
      case Op::EqI64: cmp64(in, x86::CondCode::kE); break;
      case Op::NeI64: cmp64(in, x86::CondCode::kNE); break;
      case Op::LtI64: cmp64(in, x86::CondCode::kL); break;
      case Op::LeI64: cmp64(in, x86::CondCode::kLE); break;
      case Op::GtI64: cmp64(in, x86::CondCode::kG); break;
      case Op::GeI64: cmp64(in, x86::CondCode::kGE); break;
      case Op::EqF64:
      case Op::NeF64:
      case Op::LtF64:
      case Op::LeF64:
      case Op::GtF64:
      case Op::GeF64: cmpf64(in); break;
      case Op::EqBool:
      case Op::EqRef: cmp64(in, x86::CondCode::kE); break;
      case Op::NeBool:
      case Op::NeRef: cmp64(in, x86::CondCode::kNE); break;

      // hashing
      case Op::HashI32:
        a_.mov(x86::eax, slot32(in.a));
        a_.mov(x86::ecx, x86::eax);
        a_.shr(x86::ecx, 16);
        a_.xor_(x86::eax, x86::ecx);
        store_d(x86::rax);
        break;
      case Op::HashI64:
        a_.mov(x86::rax, slot(in.a));
        a_.mov(x86::rcx, x86::rax);
        a_.shr(x86::rcx, 32);
        a_.xor_(x86::eax, x86::ecx);
        store_d(x86::rax);
        break;
      case Op::HashF64:
        a_.movsd(x86::xmm0, slot(in.a));
        call_helper(fn_addr(&jit_hash_f64));
        store_d(x86::rax);
        break;
      case Op::HashBool:
        a_.mov(x86::eax, 1237);
        a_.mov(x86::ecx, 1231);
        a_.cmp(slot(in.a), 0);
        a_.cmovne(x86::eax, x86::ecx);
        store_d(x86::rax);
        break;
      case Op::EqHook:
      case Op::HashHook: emit_hook(in); break;

      // conversions
      case Op::I32ToI64: a_.movsxd(x86::rax, slot32(in.a)); store_d(x86::rax); break;
      case Op::I64ToI32: a_.mov(x86::eax, slot32(in.a)); store_d(x86::rax); break;
      case Op::I32ToF64:
        a_.xorps(x86::xmm0, x86::xmm0);
        a_.cvtsi2sd(x86::xmm0, slot32(in.a));
        a_.movsd(slot(in.dst), x86::xmm0);
        break;
      case Op::I64ToF64:
        a_.xorps(x86::xmm0, x86::xmm0);
        a_.cvtsi2sd(x86::xmm0, slot(in.a));
        a_.movsd(slot(in.dst), x86::xmm0);
        break;
      case Op::F64ToI32: f64_to_int(in, false); break;
      case Op::F64ToI64: f64_to_int(in, true); break;

      // calls & control flow
      case Op::Call:
      case Op::CallVirt:
      case Op::CallIface: emit_call(in); break;
      case Op::Ret:
        if (in.a != kNoReg) a_.mov(x86::rax, slot(in.a));
        else a_.xor_(x86::eax, x86::eax);
        a_.dec(x86::qword_ptr(kTask, kOffTaskFrameCount));
        a_.pop(kFrame);
        a_.ret();
        break;
      case Op::Jmp:
        if (in.b != next_block_) a_.jmp(blocks_[in.b]);
        break;
      case Op::Br:
        a_.cmp(slot(in.a), 0);
        if (in.c == next_block_) {
          a_.jne(blocks_[in.b]);
        } else if (in.b == next_block_) {
          a_.je(blocks_[in.c]);
        } else {
          a_.jne(blocks_[in.b]);
          a_.jmp(blocks_[in.c]);
        }
        break;

      // heap
      case Op::ConstStr:
        emit_runtime_ptr(x86::rax, (*b_.strings)[static_cast<std::size_t>(in.imm)]);
        store_d(x86::rax);
        break;
      case Op::New:
        a_.mov(x86::rdi, kCtx);
        emit_runtime_ptr(x86::rsi, b_.member_mt[static_cast<std::size_t>(in.imm)]);
        call_helper(fn_addr(&JitImpl::h_new));
        a_.test(x86::rax, x86::rax);
        a_.jz(raise(kRaiseOom, &in));
        store_d(x86::rax);
        break;
      case Op::IsType: {
        Label done = a_.new_label();
        a_.xor_(x86::eax, x86::eax);
        a_.mov(x86::rdi, slot(in.a));
        a_.test(x86::rdi, x86::rdi);
        a_.jz(done);
        emit_runtime_ptr(x86::rsi, b_.type_op_mt[static_cast<std::size_t>(in.imm)]);
        call_helper(fn_addr(&jit_is_subtype));
        a_.bind(done);
        store_d(x86::rax);
        break;
      }
      case Op::Cast: {
        Label ok = a_.new_label();
        a_.mov(x86::rdi, slot(in.a));
        a_.test(x86::rdi, x86::rdi);
        a_.jz(ok);
        emit_runtime_ptr(x86::rsi, b_.type_op_mt[static_cast<std::size_t>(in.imm)]);
        call_helper(fn_addr(&jit_is_subtype));
        a_.test(x86::eax, x86::eax);
        a_.jz(raise(kRaiseCast, &in));
        a_.bind(ok);
        a_.mov(x86::rax, slot(in.a));
        store_d(x86::rax);
        break;
      }
      case Op::NonNull:
        a_.mov(x86::rax, slot(in.a));
        null_check(x86::rax, in);
        store_d(x86::rax);
        break;
      case Op::FieldLoadI32:
      case Op::FieldLoadI64:
      case Op::FieldLoadF64:
      case Op::FieldLoadBool:
      case Op::FieldLoadU8:
      case Op::FieldLoadRef: field_load(in); break;
      case Op::FieldStoreI32:
      case Op::FieldStoreI64:
      case Op::FieldStoreF64:
      case Op::FieldStoreBool:
      case Op::FieldStoreU8:
      case Op::FieldStoreRef: field_store(in); break;
      case Op::ArrayNewI32:
      case Op::ArrayNewI64:
      case Op::ArrayNewF64:
      case Op::ArrayNewBool:
      case Op::ArrayNewU8:
      case Op::ArrayNewRef:
        a_.mov(x86::edx, slot32(in.a));
        a_.test(x86::edx, x86::edx);
        a_.js(raise(kRaiseNegLen, &in));
        a_.mov(x86::rdi, kCtx);
        emit_runtime_ptr(x86::rsi, b_.reg_mt[in.dst]);
        call_helper(fn_addr(&JitImpl::h_new_array));
        a_.test(x86::rax, x86::rax);
        a_.jz(raise(kRaiseOom, &in));
        store_d(x86::rax);
        break;
      case Op::ArrayLen:
        a_.mov(x86::rax, slot(in.a));
        null_check(x86::rax, in);
        a_.mov(x86::ecx, x86::dword_ptr(x86::rax, kOffArrayLength));
        store_d(x86::rcx);
        break;
      case Op::ArrayLoadI32:
      case Op::ArrayLoadI64:
      case Op::ArrayLoadF64:
      case Op::ArrayLoadBool:
      case Op::ArrayLoadU8:
      case Op::ArrayLoadRef: array_load(in); break;
      case Op::ArrayStoreI32:
      case Op::ArrayStoreI64:
      case Op::ArrayStoreF64:
      case Op::ArrayStoreBool:
      case Op::ArrayStoreU8:
      case Op::ArrayStoreRef: array_store(in); break;
      case Op::StringLen:
        a_.mov(x86::rax, slot(in.a));
        null_check(x86::rax, in);
        a_.mov(x86::ecx, x86::dword_ptr(x86::rax, kOffStringLength));
        store_d(x86::rcx);
        break;

      // globals
      case Op::GlobalLoadI32:
      case Op::GlobalLoadI64:
      case Op::GlobalLoadF64:
      case Op::GlobalLoadBool:
      case Op::GlobalLoadRef: {
        Mem g = global(in);
        a_.mov(x86::rcx, g);
        store_d(x86::rcx);
        break;
      }
      case Op::GlobalLoadU8: {
        Mem g = global(in);
        a_.movzx(x86::ecx, g.clone_resized(1));
        store_d(x86::rcx);
        break;
      }
      case Op::GlobalStoreI32: {
        Mem g = global(in);
        a_.mov(x86::ecx, slot32(in.a));
        a_.mov(g, x86::rcx);
        break;
      }
      case Op::GlobalStoreI64:
      case Op::GlobalStoreF64:
      case Op::GlobalStoreRef: {
        Mem g = global(in);
        a_.mov(x86::rcx, slot(in.a));
        a_.mov(g, x86::rcx);
        break;
      }
      case Op::GlobalStoreBool: {
        Mem g = global(in);
        a_.cmp(slot(in.a), 0);
        a_.setne(x86::cl);
        a_.movzx(x86::ecx, x86::cl);
        a_.mov(g, x86::rcx);
        break;
      }
      case Op::GlobalStoreU8: {
        Mem g = global(in);
        a_.movzx(x86::ecx, x86::byte_ptr(kRegs, static_cast<int32_t>(in.a) * 8));
        a_.mov(g, x86::rcx);
        break;
      }

      // debug output
      case Op::PrintI32:
      case Op::PrintI64:
      case Op::PrintF64:
      case Op::PrintBool:
      case Op::PrintStr:
        a_.mov(x86::rdi, kCtx);
        a_.mov(x86::esi, static_cast<uint32_t>(in.op));
        a_.mov(x86::rdx, slot(in.a));
        call_helper(fn_addr(&JitImpl::h_print));
        break;
    }
  }

  JitImpl& j_;
  const FnBody& b_;
  const Function& fn_;
  x86::Assembler& a_;
  const int32_t nregs_;
  const Instr* cur_ = nullptr;
  std::size_t next_block_ = 0;
  std::vector<Label> blocks_;
  std::vector<Stub> stubs_;
  std::vector<std::function<void()>> slow_;
};

bool env_flag(const char* name, bool& out) {
  const char* e = std::getenv(name);
  if (!e || !*e) return false;
  out = std::string_view(e) != "0";
  return true;
}

}  // namespace

// --- JitImpl -------------------------------------------------------------------

void JitImpl::h_raise(JitContext* ctx, uint32_t kind, const Instr* in) {
  ctx->impl->prepare_raise(kind, in);  // leaves no live C++ objects behind
  ctx->impl->unwind();
}

SlowResult JitImpl::h_slow_call(JitContext* ctx, uint32_t id, uint64_t* regs) { return ctx->impl->slow_call(id, regs); }

Object* JitImpl::h_new(JitContext* ctx, const MethodTable* mt) { return ctx->impl->interp.heap_.alloc_instance(mt); }

ArrayObject* JitImpl::h_new_array(JitContext* ctx, const MethodTable* mt, uint32_t len) {
  return ctx->impl->interp.heap_.alloc_array(mt, len);
}

// The body id a call.virt / call.iface dispatches to, or -1 (message in pending).
int64_t JitImpl::h_dispatch(JitContext* ctx, Object* recv, const FnBody* caller, uint32_t call_index, uint32_t op) {
  JitImpl& j = *ctx->impl;
  auto res = j.interp.dispatch(*caller, call_index, static_cast<Op>(op), recv->mt());
  if (!res) {
    j.pending = std::move(res.error());
    return -1;
  }
  return (*res)->id;
}

void JitImpl::h_print(JitContext* ctx, uint32_t op, uint64_t bits) {
  Interpreter& in = ctx->impl->interp;
  switch (static_cast<Op>(op)) {
    case Op::PrintI32: in.print_line(std::to_string(as_i32(bits))); break;
    case Op::PrintI64: in.print_line(std::to_string(static_cast<int64_t>(bits))); break;
    case Op::PrintF64: in.print_line(format_f64(std::bit_cast<double>(bits))); break;
    case Op::PrintBool: in.print_line(bits ? "true" : "false"); break;
    default: {
      auto* str = reinterpret_cast<StringObject*>(bits);
      in.print_line(str ? str->view() : std::string_view("null"));
      break;
    }
  }
}


JitImpl::JitImpl(Interpreter& in, JitOptions opts) : interp(in), task(*in.task_), options(std::move(opts)) {
  void* table = ::mmap(nullptr, kCodeTableCapacity * sizeof(void*), PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (table == MAP_FAILED) {
    std::fprintf(stderr, "kit: jit: cannot reserve the code table\n");
    std::abort();
  }
  code_table = static_cast<void**>(table);
  ctx.task = &task;
  ctx.code_table = code_table;
  ctx.globals = in.globals_.data();
  ctx.slots_end = task.slots + task.slot_capacity;
  ctx.impl = this;
  ctx.entry = nullptr;

  // Stubs: the entry trampoline (with the unwind target) and the slow-call stub.
  CodeHolder code;
  code.init(rt.environment(), rt.cpu_features());
  ErrorFlag errors;
  code.set_error_handler(&errors);
  x86::Assembler a(&code);
  Label entry = a.new_label(), exit = a.new_label(), unwind = a.new_label(), slow = a.new_label();

  // EntryResult entry(JitContext* ctx, void* code, uint64_t* regs, EntryRecord* rec)
  a.bind(entry);
  a.push(x86::rbp);
  a.push(x86::rbx);
  a.push(x86::r12);
  a.push(x86::r13);
  a.push(x86::r14);
  a.push(x86::r15);
  a.sub(x86::rsp, 8);  // 16-byte alignment at the call below
  a.mov(x86::qword_ptr(x86::rcx, kOffRecSavedRsp), x86::rsp);
  a.mov(kCtx, x86::rdi);
  a.mov(kTask, x86::qword_ptr(x86::rdi, kOffCtxTask));
  a.mov(kCode, x86::qword_ptr(x86::rdi, kOffCtxCodeTable));
  a.mov(kRegs, x86::rdx);
  a.call(x86::rsi);
  a.xor_(x86::edx, x86::edx);  // kStatusOk
  a.bind(exit);
  a.add(x86::rsp, 8);
  a.pop(x86::r15);
  a.pop(x86::r14);
  a.pop(x86::r13);
  a.pop(x86::r12);
  a.pop(x86::rbx);
  a.pop(x86::rbp);
  a.ret();

  // void unwind(EntryRecord* rec): back into the trampoline that pushed rec.
  a.bind(unwind);
  a.mov(x86::rsp, x86::qword_ptr(x86::rdi, kOffRecSavedRsp));
  a.mov(x86::rdx, x86::qword_ptr(x86::rdi, kOffRecStatus));
  a.xor_(x86::eax, x86::eax);
  a.jmp(exit);

  // The code table entry of every body that is not compiled: eax = body id,
  // rbx = the body's window with the arguments.
  Label ret_value = a.new_label(), raise_pending = a.new_label();
  a.bind(slow);
  a.sub(x86::rsp, 8);
  a.mov(x86::rdi, kCtx);
  a.mov(x86::esi, x86::eax);
  a.mov(x86::rdx, kRegs);
  a.mov(x86::r11, fn_addr(&JitImpl::h_slow_call));
  a.call(x86::r11);
  a.add(x86::rsp, 8);
  a.test(x86::rdx, x86::rdx);
  a.jz(ret_value);
  a.cmp(x86::rdx, 1);
  a.je(raise_pending);
  a.jmp(x86::rdx);  // compiled just now: run it as if called directly
  a.bind(ret_value);
  a.ret();
  a.bind(raise_pending);
  a.sub(x86::rsp, 8);
  a.mov(x86::rdi, kCtx);
  a.mov(x86::esi, kRaisePending);
  a.xor_(x86::edx, x86::edx);
  a.mov(x86::r11, fn_addr(&JitImpl::h_raise));
  a.call(x86::r11);
  a.int3();

  void* base = nullptr;
  if (errors.failed || rt.add(&base, &code) != Error::kOk) {
    std::fprintf(stderr, "kit: jit: cannot generate the runtime stubs; running interpreted\n");
    return;
  }
  auto at = [&](Label l) { return static_cast<char*>(base) + code.label_offset(l); };
  entry_fn = reinterpret_cast<EntryResult (*)(JitContext*, void*, uint64_t*, EntryRecord*)>(at(entry));
  unwind_fn = reinterpret_cast<void (*)(EntryRecord*)>(at(unwind));
  slow_stub = at(slow);
  usable = true;
}

JitImpl::~JitImpl() { ::munmap(code_table, kCodeTableCapacity * sizeof(void*)); }

void* JitImpl::hot_code(const FnBody& b) {
  if (b.jit_code) return b.jit_code;
  if (b.jit_failed) return nullptr;
  if (!usable || b.fn->is_extern || b.fn->blocks.empty()) {
    b.jit_failed = true;
    return nullptr;
  }
  if (b.calls < options.threshold) {
    ++b.calls;
    return nullptr;
  }
  compile(b);
  return b.jit_code;
}

void JitImpl::compile(const FnBody& b) {
  const Function& fn = *b.fn;
  CodeHolder code;
  code.init(rt.environment(), rt.cpu_features());
  ErrorFlag errors;
  code.set_error_handler(&errors);
  StringLogger logger;
  bool dump = !options.dump.empty() && (options.dump == "*" || options.dump == fn.name);
  if (dump) code.set_logger(&logger);
  x86::Assembler a(&code);
  BodyCompiler(*this, b, a).run();
  void* fnptr = nullptr;
  if (errors.failed || rt.add(&fnptr, &code) != Error::kOk) {
    b.jit_failed = true;
    ++stats.failed;
    return;
  }
  if (dump) {
    std::string what = fn.name;
    if (!b.inst.empty()) {
      what += '<';
      for (std::size_t i = 0; i < b.inst.size(); ++i) what += (i ? ", " : "") + element_spelling(b.inst[i]);
      what += '>';
    }
    std::fprintf(stderr, "jit: %s (%zu bytes)\n%s\n", what.c_str(), code.code_size(), logger.data());
  }
  ++stats.compiled;
  stats.code_bytes += code.code_size();
  b.jit_code = fnptr;
  code_table[b.id] = fnptr;
}

std::expected<std::optional<uint64_t>, std::string> JitImpl::enter(const FnBody& b, uint64_t* regs) {
  EntryRecord rec{ctx.entry, 0, kStatusOk, task.frame_count};
  ctx.entry = &rec;
  EntryResult r = entry_fn(&ctx, b.jit_code, regs, &rec);
  ctx.entry = rec.prev;
  if (r.status == kStatusOk) return r.value;
  if (r.status == kStatusExit) return std::nullopt;
  return std::unexpected(std::move(error));
}

std::string JitImpl::message(uint32_t kind, const Instr* in) {
  const Task::Frame& top = task.top();
  const uint64_t* regs = task.slots + top.base;
  const FnBody& body = *top.body;
  switch (kind) {
    case kRaiseNull: return std::format("null reference in '{}'", op_name(in->op));
    case kRaiseDivZero: return "division by zero";
    case kRaiseBounds: {
      auto* arr = reinterpret_cast<const ArrayObject*>(regs[in->a]);
      int32_t idx = in->imm_b() ? static_cast<int32_t>(in->imm) : as_i32(regs[in->b]);
      return std::format("array index {} out of bounds for length {}", idx, arr->length);
    }
    case kRaiseNegLen: return std::format("negative array length {}", as_i32(regs[in->a]));
    case kRaiseCast: {
      auto* o = reinterpret_cast<const Object*>(regs[in->a]);
      const MethodTable* target = body.type_op_mt[static_cast<std::size_t>(in->imm)];
      return std::format("cannot cast {} to {}", o->mt()->name, target->name);
    }
    case kRaiseOom:
      return std::format("out of memory (live data exceeds the heap limit of {} bytes)",
                         interp.heap_.options().max_size);
    case kRaiseOverflow: return std::format("stack overflow (more than {} frames)", interp.max_frames);
    case kRaiseNotQuickened: return std::format("internal error: '{}' was not quickened", op_name(in->op));
    case kRaiseResolveCall: {
      auto r = interp.resolve_call(body, static_cast<std::size_t>(in->imm));
      return r ? std::string("internal error: call resolution changed") : std::move(r.error());
    }
    case kRaiseResolveHook: {
      auto r = interp.hook_target(body, static_cast<std::size_t>(in->imm));
      return r ? std::string("internal error: hook resolution changed") : std::move(r.error());
    }
    default: return std::move(pending);  // kRaisePending
  }
}

void JitImpl::prepare_raise(uint32_t kind, const Instr* in) {
  EntryRecord* rec = ctx.entry;
  if (kind == kRaisePending && pending_exit) {
    pending_exit = false;
    rec->status = kStatusExit;
    task.frame_count = rec->frame_base;
    return;
  }
  // The top frame is the one that faulted (or, for a stack overflow in a
  // prologue and for errors coming back through the slow-call stub, the
  // caller, whose pc is the call's return pc: the same block).
  if (in) task.top().pc = in;
  std::string msg = message(kind, in);
  for (std::size_t i = task.frame_count; i-- > rec->frame_base;) {
    const Task::Frame& f = task.frames[i];
    msg += std::format("\n  at {} (block '{}')", f.fn->name, f.body->block_label(f.pc));
  }
  error = std::move(msg);
  rec->status = kStatusError;
  task.frame_count = rec->frame_base;
}

void JitImpl::unwind() {
#if defined(__SANITIZE_ADDRESS__)
  __asan_handle_no_return();
#endif
  unwind_fn(ctx.entry);
  __builtin_unreachable();
}

SlowResult JitImpl::slow_call(uint32_t id, uint64_t* regs) {
  const FnBody& b = *interp.bodies_[id];
  const Function& fn = *b.fn;
  if (fn.is_extern) {
    std::vector<Value> args;
    args.reserve(fn.num_params);
    for (std::size_t i = 0; i < fn.num_params; ++i) args.push_back(Value{fn.regs[i].type, regs[i]});
    auto res = interp.call_extern(fn, args);
    if (!res) {
      pending = std::move(res.error());
      return {0, 1};
    }
    if (interp.exit_code_) {
      pending_exit = true;
      return {0, 1};
    }
    return {res->bits, 0};
  }
  if (void* code = hot_code(b)) return {0, reinterpret_cast<uint64_t>(code)};
  // Run it in the interpreter, on the window the compiled caller prepared.
  auto base = static_cast<std::size_t>(regs - task.slots);
  if (task.frame_count >= task.frame_limit || base + fn.regs.size() > task.slot_capacity) {
    pending = std::format("stack overflow (more than {} frames)", interp.max_frames);
    return {0, 1};
  }
  interp.push_frame(&b, base, kNoReg);
  auto res = interp.execute();
  if (!res) {
    pending = std::move(res.error());
    return {0, 1};
  }
  if (interp.exiting_) {
    interp.exiting_ = false;
    pending_exit = true;
    return {0, 1};
  }
  return {res->bits, 0};
}

// --- Jit -----------------------------------------------------------------------

JitOptions JitOptions::from_env() {
  JitOptions o;
  env_flag("KIT_JIT", o.enabled);
  if (const char* t = std::getenv("KIT_JIT_THRESHOLD"); t && *t) o.threshold = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  if (const char* d = std::getenv("KIT_JIT_DUMP"); d && *d) o.dump = d;
  return o;
}

Jit::Jit(Interpreter& interp, JitOptions options) : impl_(std::make_unique<JitImpl>(interp, std::move(options))) {}
Jit::~Jit() = default;

void Jit::add_body(const FnBody& b) {
  if (b.id >= kCodeTableCapacity) {
    std::fprintf(stderr, "kit: jit: more than %zu function bodies\n", kCodeTableCapacity);
    std::abort();
  }
  impl_->code_table[b.id] = impl_->slow_stub;
}

void* Jit::hot_code(const FnBody& b) { return impl_->hot_code(b); }

std::expected<std::optional<uint64_t>, std::string> Jit::enter(const FnBody& b, uint64_t* regs) {
  return impl_->enter(b, regs);
}

const JitOptions& Jit::options() const { return impl_->options; }
const JitStats& Jit::stats() const { return impl_->stats; }

}  // namespace kit
