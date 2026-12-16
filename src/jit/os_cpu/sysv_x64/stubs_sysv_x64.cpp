// The stubs between C++ and compiled code under the System V AMD64 ABI.

#include "jit/os_cpu/sysv_x64/stubs_sysv_x64.h"

#include <asmjit/x86.h>

#include "jit/cpu/x64/abi_x64.h"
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

void* generate_binding_stub(asmjit::JitRuntime& rt, const Function& fn) {
  namespace x86 = asmjit::x86;
  using x64::kRegs;
  asmjit::CodeHolder code;
  code.init(rt.environment(), rt.cpu_features());
  JitErrorHandler errors;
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
    unsigned ng = 0, nf = 0;
    std::vector<int> stack;
    for (int i = 0; i < fn.num_params; ++i) {
      auto src = x86::qword_ptr(kRegs, i * 8);
      if (fn.regs[i].type == Type::f64()) {
        if (nf < fp.size()) a.movsd(fp[nf++], src);
        else stack.push_back(i);
      } else if (ng < gp.size()) a.mov(gp[ng++], src);
      else stack.push_back(i);
    }
    // Entry rsp is 8 mod 16. Padding precedes the right-to-left stack arguments.
    const bool pad = stack.size() % 2 == 0;
    if (pad) a.sub(x86::rsp, 8);
    for (auto it = stack.rbegin(); it != stack.rend(); ++it) a.push(x86::qword_ptr(kRegs, *it * 8));
    a.mov(x86::r11, fn_addr(c_symbol(fn.binding_name)->address));
    a.call(x86::r11);
    a.add(x86::rsp, (stack.size() + pad) * 8);
    if (fn.ret == Type::f64()) a.movq(x86::rax, x86::xmm0);
    else if (fn.ret.is_void()) a.xor_(x86::eax, x86::eax);
    else if (fn.ret == Type::i32() || fn.ret == Type::u32()) a.mov(x86::eax, x86::eax);
    a.ret();
  }
  void* entry = nullptr;
  if (errors.failed || rt.add(&entry, &code) != asmjit::Error::kOk) jit_fatal("cannot generate extern stub");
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
  JitErrorHandler errors;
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
