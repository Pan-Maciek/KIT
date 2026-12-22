#pragma once

// The stubs between C++ and compiled code under the System V AMD64 ABI. They are assembly (stubs_sysv_x64.S), so
// that running tier 0 code needs no code generator of the C++ JIT; this is what they share with C++.

#include "jit/share/platform.h"
KIT_JIT_REQUIRE_OS_CPU_SYSV_X64;

#include <cstdint>

#include "jit/share/jit_internal.h"

namespace kit::jit_backend {

// What kit_jit_ccall calls, for one C binding. A stub in executable memory enters it with this in r11.
struct CCall {
  const void* target = nullptr;
  const Type* result = nullptr;  // of a pointer result: what NativePtr to wrap it in
  uint32_t marshal = 0;          // some argument is a wrapper: kit_jit_marshal makes the C values first
  uint32_t ret = 0;              // KIT_RET_*
  uint32_t nparams = 0;
  uint32_t ngp = 0, nfp = 0, nstack = 0;
  uint32_t gp[6] = {};            // the parameter in each general purpose argument register
  uint32_t fp[8] = {};            // and in each floating point one
  const uint32_t* stack = nullptr;  // those on the stack, the first lowest
  const Function* fn = nullptr;
};

// What kit_jit_leaf calls, for one native with a direct form.
struct LeafCall {
  LeafFn leaf = nullptr;
  Vm* vm = nullptr;
  void* slow = nullptr;  // takes over when it fails
  uint32_t body_id = 0;
};

}  // namespace kit::jit_backend

extern "C" {
// EntryResult kit_jit_entry(JitContext*, void* code, uint64_t* regs, EntryRecord*, uint32_t body_id)
kit::EntryResult kit_jit_entry(kit::JitContext*, void*, uint64_t*, kit::EntryRecord*, uint32_t);
void kit_jit_unwind(kit::EntryRecord*);
void kit_jit_slow();  // the code table entry of every body that is not compiled
void kit_jit_resume(kit::JitContext*, kit::Task::Frame*, uint64_t, void*);
// Entered from compiled code, not from C++.
void kit_jit_exit();
void kit_jit_ccall();
void kit_jit_leaf();
// One scalar argument, with the function in r11: an integer or pointer-sized one returning a word, returning
// 32 bits, returning a double; and a double returning a word.
void kit_jit_c_word();
void kit_jit_c_int32();
void kit_jit_c_to_double();
void kit_jit_c_of_double();
}
