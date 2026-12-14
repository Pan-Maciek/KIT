#include "jit/share/platform.h"
KIT_JIT_REQUIRE_OS_MACOS;

#include "jit/share/os.h"

namespace kit::jit_os {

// x64 keeps its instruction cache coherent with data writes: nothing to do.
void flush_icache(void*, std::size_t) {}

std::string_view os_name() { return "macos"; }

}  // namespace kit::jit_os
