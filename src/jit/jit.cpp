// Baseline JIT: code generation, stubs and runtime helpers (docs/internals/jit.md).
//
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

#include "jit/inliner.h"
#include "jit/jit.h"
#include "jit/ssa.h"

#include <sys/mman.h>

#include <asmjit/x86.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <functional>
#include <limits>
#include <string_view>
#include <type_traits>
#include <vector>

#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
#endif

#include "ir/op.h"
#include "ir/printer.h"
#include "jit/precompiled.h"
#include "runtime/heap.h"
#include "runtime/log.h"
#include "runtime/object.h"
#include "vm/vm.h"

namespace kit {

#include "jit/jit_internal.inc"

// --- runtime helpers called from compiled code -------------------------------

namespace {

#include "jit/jit_runtime_helpers.inc"

// --- code generation ---------------------------------------------------------

#include "jit/jit_codegen.inc"

}  // namespace

// --- JitImpl -------------------------------------------------------------------

#include "jit/jit_impl_runtime_helpers.inc"
#include "jit/jit_impl_lifecycle.inc"

// --- Jit -----------------------------------------------------------------------

JitOptions JitOptions::from_env() {
  JitOptions o;
  o.log = log::from_env().jit;
  if (const char* d = std::getenv("KIT_JIT_DUMP"); d && *d) o.dump = d;
  if (const char* t = std::getenv("KIT_TIER_CALLS"); t && *t) o.tier_calls = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  if (const char* t = std::getenv("KIT_TIER_LOOPS"); t && *t) o.tier_loops = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  if (const char* t = std::getenv("KIT_T1_CALLS"); t && *t) o.t1_calls = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  if (const char* t = std::getenv("KIT_T1_LOOPS"); t && *t) o.t1_loops = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  if (const char* t = std::getenv("KIT_BET_SAMPLES"); t && *t) o.bet_samples = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  if (const char* t = std::getenv("KIT_INLINE"); t && *t) o.inlining = std::strtoul(t, nullptr, 10) != 0;
  if (const char* t = std::getenv("KIT_PIN"); t && *t) o.pin_loops = std::strtoul(t, nullptr, 10) != 0;
  if (const char* t = std::getenv("KIT_SSA"); t && *t) o.ssa = std::strtoul(t, nullptr, 10) != 0;
  if (const char* t = std::getenv("KIT_SHARE"); t && *t) o.sharing = std::string_view(t) != "0";
  if (const char* t = std::getenv("KIT_INLINE_MAX"); t && *t) o.inline_max_instrs = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
  return o;
}

Jit::Jit(Vm& vm, JitOptions options) : impl_(std::make_unique<JitImpl>(vm, std::move(options))) {}
Jit::~Jit() = default;

void Jit::add_body(const FnBody& b) {
  if (b.id >= kCodeTableCapacity) {
    std::fprintf(stderr, "kit: jit: more than %zu function bodies\n", kCodeTableCapacity);
    std::abort();
  }
  impl_->code_table[b.id] = impl_->slow_stub;
  impl_->body_table[b.id] = &b;
}

void Jit::ensure_compiled(const FnBody& b) {
  if (!b.jit_code) impl_->compile(b);
}

std::expected<std::optional<uint64_t>, std::string> Jit::enter(const FnBody& b, uint64_t* regs) {
  return impl_->enter(b, regs);
}

std::vector<uint8_t> Jit::precompile() { return impl_->precompile(); }
void Jit::load_precompiled(std::span<const uint8_t> code) { impl_->load_precompiled(code); }

const JitStats& Jit::stats() const { return impl_->stats; }

}  // namespace kit
