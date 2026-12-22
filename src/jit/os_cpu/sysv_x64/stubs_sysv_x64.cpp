// What the assembly stubs call in C++.

#include "jit/os_cpu/sysv_x64/stubs_sysv_x64.h"

#include "native/bindings.h"
#include "runtime/object.h"

using kit::JitContext;
using kit::JitImpl;
namespace x = kit::jit_backend;

extern "C" {

kit::SlowResult kit_jit_slow_call(JitContext* ctx, uint32_t id, uint64_t* regs) {
  return JitImpl::h_slow_call(ctx, id, regs);
}

[[noreturn]] void kit_jit_raise(JitContext* ctx, uint32_t kind, uint32_t site) { JitImpl::h_raise(ctx, kind, site); }

[[noreturn]] void kit_jit_exit_call(JitContext* ctx, int32_t status) { JitImpl::h_exit(ctx, status); }

kit::Object* kit_jit_wrap_pointer(JitContext* ctx, void* address, const kit::Type* result) {
  return JitImpl::h_wrap_pointer(ctx, address, result);
}

// The C values of the arguments of `call`, from the window `regs`. 0: a buffer is closed, and the fault is pending.
int kit_jit_marshal(JitContext* ctx, const x::CCall* call, const uint64_t* regs, uint64_t* out) {
  const kit::Function& fn = *call->fn;
  for (uint32_t i = 0; i < call->nparams; ++i) {
    out[i] = regs[i];
    const kit::Type type = fn.regs[i].type;
    const char arg = kit::abi_code(type);
    if (arg != 'b' && arg != 'B' && arg != 'p' && arg != 'P') continue;
    // Only a null wrapper may skip resolution. A closed wrapper still raises.
    if (type.is_nullable() && regs[i] == 0) continue;
    if (type.class_name() == kit::kNativePtrName) {
      out[i] = *reinterpret_cast<const uint64_t*>(regs[i] + sizeof(kit::Object));
    } else if (!(out[i] = JitImpl::h_native_payload(ctx, regs[i]))) {
      return 0;
    }
  }
  return 1;
}

}  // extern "C"
