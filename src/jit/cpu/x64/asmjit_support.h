#pragma once

// asmjit error reporting, for the x86-64 backend and the System V stubs.

#include "jit/share/platform.h"
KIT_JIT_REQUIRE_ARCH_X64;

#include <asmjit/core.h>

#include <cstdio>

namespace kit::x64 {

class JitErrorHandler : public asmjit::ErrorHandler {
 public:
  void handle_error(asmjit::Error err, const char* message, asmjit::BaseEmitter*) override {
    if (!failed) std::fprintf(stderr, "kit: jit: asmjit error %u: %s\n", static_cast<unsigned>(err), message);
    failed = true;
  }
  bool failed = false;
};

}  // namespace kit::x64
