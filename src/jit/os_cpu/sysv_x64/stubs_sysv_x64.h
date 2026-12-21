#pragma once

#include "jit/share/platform.h"
KIT_JIT_REQUIRE_OS_CPU_SYSV_X64;

#include <asmjit/core.h>

#include "jit/share/backend.h"

namespace kit::jit_backend {

// The entry, unwind and slow-call stubs under the System V AMD64 ABI.
RuntimeStubs generate_sysv_x64_stubs(asmjit::JitRuntime& rt);
void* generate_binding_stub(asmjit::JitRuntime& rt, const Function& fn);
void* generate_leaf_stub(asmjit::JitRuntime& rt, LeafFn leaf, Vm& vm, uint32_t body_id, void* slow);

}  // namespace kit::jit_backend
