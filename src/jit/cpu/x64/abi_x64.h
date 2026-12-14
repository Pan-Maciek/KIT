#pragma once

// Register convention inside compiled code (all callee-saved in SysV, so C++
// helpers preserve them):
//   rbx  regs of the current frame (its slot window)
//   r12  JitContext*
//   r13  Task*
//   r14  code table (one code pointer per FnBody id)
//   r15  the current Task::Frame*
// Intra-block GP cache (caller-saved, flushed before safepoints, C++ helper
// calls and block exits): r8, r9, r10, rsi, rdi, r11.
// Scratch (never cached): rax, rcx, rdx, xmm0, xmm1.

#include "jit/share/platform.h"
KIT_JIT_REQUIRE_ARCH_X64;

#include <asmjit/x86.h>

#include <array>

namespace kit::x64 {

inline constexpr asmjit::x86::Gp kRegs = asmjit::x86::rbx;
inline constexpr asmjit::x86::Gp kCtx = asmjit::x86::r12;
inline constexpr asmjit::x86::Gp kTask = asmjit::x86::r13;
inline constexpr asmjit::x86::Gp kCode = asmjit::x86::r14;
inline constexpr asmjit::x86::Gp kFrame = asmjit::x86::r15;

inline constexpr std::array<asmjit::x86::Gp, 6> kCacheRegs = {
    asmjit::x86::r8, asmjit::x86::r9, asmjit::x86::r10, asmjit::x86::rsi, asmjit::x86::rdi, asmjit::x86::r11,
};

}  // namespace kit::x64
