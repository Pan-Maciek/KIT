#include "jit/share/platform.h"
KIT_JIT_REQUIRE_OS_CPU_MACOS_X64;

#include "jit/os_cpu/sysv_x64/stubs_sysv_x64.h"

namespace kit::jit_backend {

RuntimeStubs generate_stubs(asmjit::JitRuntime& rt) { return generate_sysv_x64_stubs(rt); }

}  // namespace kit::jit_backend
