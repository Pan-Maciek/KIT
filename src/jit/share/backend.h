#pragma once

// What the portable JIT needs of an instruction set (jit/cpu/) and of its
// pairing with an operating system (jit/os_cpu/).

#include <asmjit/core.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "jit/precompiled.h"
#include "jit/share/jit_internal.h"

namespace kit::jit_backend {

struct RuntimeStubs {
  // The entry trampoline: runs `code` on the window `regs`.
  EntryResult (*entry)(JitContext*, void* code, uint64_t* regs, EntryRecord* rec, uint32_t body_id) = nullptr;
  // Back into the trampoline that pushed `rec`.
  void (*unwind)(EntryRecord* rec) = nullptr;
  // The code table entry of every body that is not compiled.
  void* slow = nullptr;
  // Into compiled code at `target`, as the activation `frame` with the stack pointer `rsp`
  // (an exception handler).
  void (*resume)(JitContext*, Task::Frame* frame, uint64_t rsp, void* target) = nullptr;
};

void* generate_binding_stub(asmjit::JitRuntime& rt, const Function& fn);
RuntimeStubs generate_stubs(asmjit::JitRuntime& rt);

// Generates the code of `b` into `code` and records where it points outside itself.
void generate_body(JitImpl& j, const FnBody& b, asmjit::CodeHolder& code, std::vector<Reloc>& relocs,
                   std::vector<asmjit::Label>& block_labels, int tier, const std::vector<DeoptPoint>* plan,
                   std::vector<asmjit::Label>* resume_labels, std::vector<PoolSlot>* slots);

// Writes `value` at the place `r` names in precompiled code.
void patch_reloc(std::span<uint8_t> code, const Reloc& r, uint64_t value);
// Fills `code` with trapping bytes up to a multiple of `alignment`.
void pad_code(std::vector<uint8_t>& code, std::size_t alignment);
// Puts finished machine code into `code` as it is.
void embed_code(asmjit::CodeHolder& code, std::span<const uint8_t> bytes);
std::string_view arch_name();

}  // namespace kit::jit_backend
