// The stubs between C++ and compiled code under the System V AMD64 ABI.

#include "jit/os_cpu/sysv_x64/stubs_sysv_x64.h"

#include <asmjit/x86.h>

#include "jit/cpu/x64/abi_x64.h"
#include "jit/cpu/x64/asmjit_support.h"
#include "jit/share/jit_internal.h"
#include "jit/share/layout_offsets.h"
#include "native/bindings.h"

namespace kit::jit_backend {

[[noreturn]] static void intrinsic_exit(JitContext* ctx, int32_t status) {
  auto& j = *ctx->impl;
  j.vm.request_exit(status);
  j.pending_exit = true;
  j.prepare_raise(kRaisePending, nullptr);
  j.unwind();
}

// Resolves a borrowed NativeBuffer to its payload. The payload is calloc'd and never moves, so the
// pointer stays valid while the wrapper stays rooted by the call's argument slot; no C call is a
// safepoint. A closed buffer records the fault, and the stub raises it before C is entered.
static uint64_t native_payload(JitContext* ctx, uint64_t wrapper) {
  auto& j = *ctx->impl;
  auto bytes = j.vm.heap().native_bytes(reinterpret_cast<NativeBufferObject*>(wrapper));
  if (bytes.data()) return reinterpret_cast<uint64_t>(bytes.data());
  j.pending = "native buffer is closed";
  j.pending_fault = NativeFault::Closed;
  return 0;
}

// Called after C returns, when allocation can safely collect. Only the wrapper
// enters a Kit reference slot. Its type preserves the declared phantom argument.
static Object* wrap_pointer(JitContext* ctx, void* address, const Type* result) {
  if (!address) return nullptr;
  auto& vm = ctx->impl->vm;
  const auto* mt = vm.types().mt_for(*result);
  if (!mt) JitImpl::h_raise(ctx, kRaiseCast, nullptr);
  auto* ptr = static_cast<NativePtrObject*>(vm.heap().alloc_instance(mt));
  if (!ptr) JitImpl::h_raise(ctx, kRaiseOom, nullptr);
  ptr->address = address;
  return ptr;
}

void* generate_binding_stub(asmjit::JitRuntime& rt, const Function& fn) {
  namespace x86 = asmjit::x86;
  using x64::kRegs;
  asmjit::CodeHolder code;
  code.init(rt.environment(), rt.cpu_features());
  x64::JitErrorHandler errors;
  code.set_error_handler(&errors);
  x86::Assembler a(&code);
  if (fn.binding_kind == BindingKind::Intrinsic) {
    // The loader has checked the sole registered intrinsic, exit(Int): Nothing.
    a.sub(x86::rsp, 8);
    a.mov(x86::rdi, x64::kCtx);
    a.mov(x86::esi, x86::dword_ptr(kRegs));
    a.mov(x86::r11, fn_addr(&intrinsic_exit));
    a.call(x86::r11);
    a.ud2();
  } else {
    constexpr std::array gp = {x86::rdi, x86::rsi, x86::rdx, x86::rcx, x86::r8, x86::r9};
    constexpr std::array fp = {x86::xmm0, x86::xmm1, x86::xmm2, x86::xmm3,
                               x86::xmm4, x86::xmm5, x86::xmm6, x86::xmm7};
    // Each buffer or opaque handle gets a private stack slot for the C pointer.
    // The slots are never GC roots; the wrappers stay in the argument slots.
    std::vector<int> pointer_slot(fn.num_params, -1);
    int nptr = 0;
    for (int i = 0; i < fn.num_params; ++i) {
      const char arg = abi_code(fn.regs[i].type);
      if (arg == 'b' || arg == 'B' || arg == 'p' || arg == 'P') pointer_slot[i] = nptr++;
    }
    // Entry rsp is 8 mod 16. The frame (a multiple of 16 plus 8) keeps the helper calls aligned.
    const int frame = nptr ? (nptr * 8 + 15) / 16 * 16 + 8 : 0;
    if (frame) a.sub(x86::rsp, frame);
    asmjit::Label closed = a.new_label();
    for (int i = 0; i < fn.num_params; ++i) {
      if (pointer_slot[i] < 0) continue;
      a.mov(x86::rdi, x64::kCtx);
      a.mov(x86::rsi, x86::qword_ptr(kRegs, i * 8));
      // Only a null wrapper may skip resolution. A closed wrapper still raises.
      asmjit::Label resolved = a.new_label();
      if (fn.regs[i].type.is_nullable()) {
        a.xor_(x86::eax, x86::eax);
        a.test(x86::rsi, x86::rsi);
        a.jz(resolved);
      }
      if (fn.regs[i].type.class_name() == kNativePtrName) {
        a.mov(x86::rax, x86::qword_ptr(x86::rsi, sizeof(Object)));
      } else {
        a.mov(x86::r11, fn_addr(&native_payload));
        a.call(x86::r11);
        a.test(x86::rax, x86::rax);
        a.jz(closed);
      }
      a.bind(resolved);
      a.mov(x86::qword_ptr(x86::rsp, pointer_slot[i] * 8), x86::rax);
    }
    auto src = [&](int i) {
      return pointer_slot[i] >= 0 ? x86::qword_ptr(x86::rsp, pointer_slot[i] * 8) : x86::qword_ptr(kRegs, i * 8);
    };
    unsigned ng = 0, nf = 0;
    std::vector<int> stack;
    for (int i = 0; i < fn.num_params; ++i) {
      if (fn.regs[i].type == Type::f64()) {
        if (nf < fp.size()) a.movsd(fp[nf++], src(i));
        else stack.push_back(i);
      } else if (ng < gp.size()) a.mov(gp[ng++], src(i));
      else stack.push_back(i);
    }
    // Without a frame the entry rsp is 8 mod 16; with one it is 0 mod 16. Pad so the call is aligned.
    const int pad = static_cast<int>(stack.size() & 1) ^ (frame == 0 ? 1 : 0);
    if (pad) a.sub(x86::rsp, 8);
    int pushed = 0;
    for (auto it = stack.rbegin(); it != stack.rend(); ++it, ++pushed) {
      const int i = *it;
      if (pointer_slot[i] >= 0) a.push(x86::qword_ptr(x86::rsp, (pad + pushed + pointer_slot[i]) * 8));
      else a.push(x86::qword_ptr(kRegs, i * 8));
    }
    a.mov(x86::r11, fn_addr(c_symbol(fn.binding_name)->address));
    a.call(x86::r11);
    a.add(x86::rsp, static_cast<int>((stack.size() + pad) * 8) + frame);
    if (abi_code(fn.ret) == 'P') {
      a.mov(x86::rdi, x64::kCtx);
      a.mov(x86::rsi, x86::rax);
      a.mov(x86::rdx, reinterpret_cast<uint64_t>(&fn.ret));
      a.mov(x86::r11, fn_addr(&wrap_pointer));
      a.jmp(x86::r11);
    } else if (fn.ret == Type::f64()) a.movq(x86::rax, x86::xmm0);
    else if (fn.ret.is_void()) a.xor_(x86::eax, x86::eax);
    else if (fn.ret == Type::i32() || fn.ret == Type::u32()) a.mov(x86::eax, x86::eax);
    a.ret();
    // Closed buffer: the helper left the fault pending. Raising never returns.
    a.bind(closed);
    a.mov(x86::rdi, x64::kCtx);
    a.mov(x86::esi, kRaisePending);
    a.xor_(x86::edx, x86::edx);
    a.mov(x86::r11, fn_addr(&JitImpl::h_raise));
    a.call(x86::r11);
    a.ud2();
  }
  void* entry = nullptr;
  if (errors.failed || rt.add(&entry, &code) != asmjit::Error::kOk) jit_fatal("cannot generate extern stub");
  return entry;
}

void* generate_leaf_stub(asmjit::JitRuntime& rt, LeafFn leaf, Vm& vm, uint32_t body_id, void* slow) {
  namespace x86 = asmjit::x86;
  asmjit::CodeHolder code;
  code.init(rt.environment(), rt.cpu_features());
  x64::JitErrorHandler errors;
  code.set_error_handler(&errors);
  x86::Assembler a(&code);
  asmjit::Label failed = a.new_label();
  a.sub(x86::rsp, 8);
  a.mov(x86::rdi, reinterpret_cast<uint64_t>(&vm));
  a.mov(x86::rsi, x64::kRegs);
  a.mov(x86::r11, fn_addr(leaf));
  a.call(x86::r11);
  a.add(x86::rsp, 8);
  a.test(x86::rdx, x86::rdx);
  a.jnz(failed);
  a.ret();
  // The arguments are still in their slots: run the call again through the slow path.
  a.bind(failed);
  a.mov(x86::eax, body_id);
  a.mov(x86::r11, reinterpret_cast<uint64_t>(slow));
  a.jmp(x86::r11);
  void* entry = nullptr;
  if (errors.failed || rt.add(&entry, &code) != asmjit::Error::kOk) jit_fatal("cannot generate native stub");
  return entry;
}

RuntimeStubs generate_sysv_x64_stubs(asmjit::JitRuntime& rt) {
  namespace x86 = asmjit::x86;
  using x64::kCode;
  using x64::kCtx;
  using x64::kFrame;
  using x64::kRegs;
  using x64::kTask;

  asmjit::CodeHolder code;
  code.init(rt.environment(), rt.cpu_features());
  x64::JitErrorHandler errors;
  code.set_error_handler(&errors);
  x86::Assembler a(&code);
  asmjit::Label entry = a.new_label(), exit = a.new_label(), unwind = a.new_label(), slow = a.new_label(),
                resume = a.new_label();

  // EntryResult entry(JitContext* ctx, void* code, uint64_t* regs, EntryRecord* rec, uint32_t body_id)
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
  a.mov(kFrame, x86::qword_ptr(kTask, kOffTaskFrameTop));
  a.sub(kFrame, kFrameSize);
  a.mov(x86::eax, x86::r8d);  // every body is entered with its id in eax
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
  asmjit::Label ret_value = a.new_label(), raise_pending = a.new_label();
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

  // void resume(JitContext* ctx, Task::Frame* frame, uint64_t rsp, void* target): the fixed
  // registers of compiled code as `frame` has them, and no register cache.
  a.bind(resume);
  a.mov(x86::rsp, x86::rdx);
  a.mov(kCtx, x86::rdi);
  a.mov(kTask, x86::qword_ptr(x86::rdi, kOffCtxTask));
  a.mov(kCode, x86::qword_ptr(x86::rdi, kOffCtxCodeTable));
  a.mov(kFrame, x86::rsi);
  a.mov(kRegs, x86::qword_ptr(x86::rsi, kOffFrameRegs));
  a.jmp(x86::rcx);

  void* base = nullptr;
  if (errors.failed || rt.add(&base, &code) != asmjit::Error::kOk) jit_fatal("cannot generate the runtime stubs");
  auto at = [&](asmjit::Label l) { return static_cast<char*>(base) + code.label_offset(l); };
  RuntimeStubs stubs;
  stubs.entry = reinterpret_cast<EntryResult (*)(JitContext*, void*, uint64_t*, EntryRecord*, uint32_t)>(at(entry));
  stubs.unwind = reinterpret_cast<void (*)(EntryRecord*)>(at(unwind));
  stubs.slow = at(slow);
  stubs.resume = reinterpret_cast<void (*)(JitContext*, Task::Frame*, uint64_t, void*)>(at(resume));
  return stubs;
}

}  // namespace kit::jit_backend
