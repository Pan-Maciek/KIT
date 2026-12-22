// The stubs between C++ and compiled code under the System V AMD64 ABI, for ELF and Mach-O.
//
// Compiled code keeps (src/jit/cpu/x64/abi_x64.h): rbx the slot window, r12 the JitContext, r13 the Task,
// r14 the code table and r15 the current frame. All are callee-saved in C, so the C++ called here keeps them.

#include "jit/os_cpu/sysv_x64/stubs_offsets.h"

#ifdef __APPLE__
#define SYM(name) _##name
#define HIDDEN(name) .private_extern SYM(name)
#else
#define SYM(name) name
#define HIDDEN(name) .hidden SYM(name)
#endif

#define FUNCTION(name) \
  .globl SYM(name);    \
  HIDDEN(name);        \
  .p2align 4;          \
  SYM(name):

#define COMMA ,

  .text

// EntryResult kit_jit_entry(JitContext* ctx, void* code, uint64_t* regs, EntryRecord* rec, uint32_t body_id)
// Runs compiled code. The result is rax with status 0 in rdx; kit_jit_unwind comes back here with another.
FUNCTION(kit_jit_entry)
  pushq %rbp
  pushq %rbx
  pushq %r12
  pushq %r13
  pushq %r14
  pushq %r15
  subq $8, %rsp  // 16-byte alignment at the call below
  movq %rsp, KIT_REC_SAVED_RSP(%rcx)
  movq %rdi, %r12
  movq KIT_CTX_TASK(%rdi), %r13
  movq KIT_CTX_CODE_TABLE(%rdi), %r14
  movq %rdx, %rbx
  movq KIT_TASK_FRAME_TOP(%r13), %r15
  subq $KIT_FRAME_SIZE, %r15
  movl %r8d, %eax  // every body is entered with its id in eax
  callq *%rsi
  xorl %edx, %edx  // kStatusOk
Lexit:
  addq $8, %rsp
  popq %r15
  popq %r14
  popq %r13
  popq %r12
  popq %rbx
  popq %rbp
  retq

// void kit_jit_unwind(EntryRecord* rec): back into the trampoline that pushed rec.
FUNCTION(kit_jit_unwind)
  movq KIT_REC_SAVED_RSP(%rdi), %rsp
  movq KIT_REC_STATUS(%rdi), %rdx
  xorl %eax, %eax
  jmp Lexit

// The code table entry of every body that is not compiled: eax = body id, rbx = the body's window with the
// arguments.
FUNCTION(kit_jit_slow)
  subq $8, %rsp
  movq %r12, %rdi
  movl %eax, %esi
  movq %rbx, %rdx
  callq SYM(kit_jit_slow_call)
  addq $8, %rsp
  testq %rdx, %rdx
  jz 1f
  cmpq $1, %rdx
  je 2f
  jmpq *%rdx  // compiled just now: run it as if called directly
1:
  retq
2:
  subq $8, %rsp
  movq %r12, %rdi
  movl $KIT_RAISE_PENDING, %esi
  xorl %edx, %edx
  callq SYM(kit_jit_raise)
  int3

// void kit_jit_resume(JitContext* ctx, Task::Frame* frame, uint64_t rsp, void* target): the fixed registers of
// compiled code as `frame` has them, and no register cache.
FUNCTION(kit_jit_resume)
  movq %rdx, %rsp
  movq %rdi, %r12
  movq KIT_CTX_TASK(%rdi), %r13
  movq KIT_CTX_CODE_TABLE(%rdi), %r14
  movq %rsi, %r15
  movq KIT_FRAME_REGS(%rsi), %rbx
  jmpq *%rcx

// The intrinsic exit(Int): Nothing.
FUNCTION(kit_jit_exit)
  subq $8, %rsp
  movq %r12, %rdi
  movl (%rbx), %esi
  callq SYM(kit_jit_exit_call)
  ud2

// A C binding, called as a body is: no frame, arguments in the window. r11 = its CCall. The arguments stay in
// their slots, where the GC sees the wrappers; C gets what kit_jit_marshal makes of them on the machine stack.
FUNCTION(kit_jit_ccall)
  pushq %rbp
  movq %rsp, %rbp
  pushq %r11  // -8(%rbp)
  movq %rbx, %r10  // where the values are
  cmpl $0, KIT_CCALL_MARSHAL(%r11)
  je 1f
  movl KIT_CCALL_NPARAMS(%r11), %eax
  shlq $3, %rax
  subq %rax, %rsp
  andq $-16, %rsp
  movq %r12, %rdi
  movq %r11, %rsi
  movq %rbx, %rdx
  movq %rsp, %rcx
  callq SYM(kit_jit_marshal)
  testl %eax, %eax
  jz 9f
  movq %rsp, %r10
  movq -8(%rbp), %r11
1:
  andq $-16, %rsp
  movl KIT_CCALL_NSTACK(%r11), %ecx
  testl $1, %ecx
  jz 2f
  subq $8, %rsp
2:
  movq KIT_CCALL_STACK(%r11), %rdx
3:
  testl %ecx, %ecx
  jz 4f
  decl %ecx
  movl (%rdx,%rcx,4), %eax
  pushq (%r10,%rax,8)
  jmp 3b
4:
  cmpl $0, KIT_CCALL_NFP(%r11)
  je 5f
  movl KIT_CCALL_FP+0(%r11), %eax
  movsd (%r10,%rax,8), %xmm0
  movl KIT_CCALL_FP+4(%r11), %eax
  movsd (%r10,%rax,8), %xmm1
  movl KIT_CCALL_FP+8(%r11), %eax
  movsd (%r10,%rax,8), %xmm2
  movl KIT_CCALL_FP+12(%r11), %eax
  movsd (%r10,%rax,8), %xmm3
  movl KIT_CCALL_FP+16(%r11), %eax
  movsd (%r10,%rax,8), %xmm4
  movl KIT_CCALL_FP+20(%r11), %eax
  movsd (%r10,%rax,8), %xmm5
  movl KIT_CCALL_FP+24(%r11), %eax
  movsd (%r10,%rax,8), %xmm6
  movl KIT_CCALL_FP+28(%r11), %eax
  movsd (%r10,%rax,8), %xmm7
5:
  movl KIT_CCALL_NGP(%r11), %eax
  testl %eax, %eax
  jz 6f
  movl KIT_CCALL_GP+0(%r11), %edi
  movq (%r10,%rdi,8), %rdi
  cmpl $1, %eax
  je 6f
  movl KIT_CCALL_GP+4(%r11), %esi
  movq (%r10,%rsi,8), %rsi
  cmpl $2, %eax
  je 6f
  movl KIT_CCALL_GP+8(%r11), %edx
  movq (%r10,%rdx,8), %rdx
  cmpl $3, %eax
  je 6f
  movl KIT_CCALL_GP+12(%r11), %ecx
  movq (%r10,%rcx,8), %rcx
  cmpl $4, %eax
  je 6f
  movl KIT_CCALL_GP+16(%r11), %r8d
  movq (%r10,%r8,8), %r8
  cmpl $5, %eax
  je 6f
  movl KIT_CCALL_GP+20(%r11), %r9d
  movq (%r10,%r9,8), %r9
6:
  movl KIT_CCALL_NFP(%r11), %eax  // how many vector registers, for a variadic callee
  callq *KIT_CCALL_TARGET(%r11)
  movq -8(%rbp), %r11
  movl KIT_CCALL_RET(%r11), %ecx
  cmpl $KIT_RET_INT32, %ecx
  jne 7f
  movl %eax, %eax
7:
  cmpl $KIT_RET_DOUBLE, %ecx
  jne 7f
  movq %xmm0, %rax
7:
  cmpl $KIT_RET_NONE, %ecx
  jne 7f
  xorl %eax, %eax
7:
  cmpl $KIT_RET_POINTER, %ecx
  je 8f
  leave
  retq
8:
  movq %r12, %rdi
  movq %rax, %rsi
  movq KIT_CCALL_RESULT(%r11), %rdx
  leave
  jmp SYM(kit_jit_wrap_pointer)
  // The runtime has recorded that a buffer is closed.
9:
  andq $-16, %rsp
  movq %r12, %rdi
  movl $KIT_RAISE_PENDING, %esi
  xorl %edx, %edx
  callq SYM(kit_jit_raise)
  ud2

// The C functions of one scalar argument, which include most that are called in loops: nothing to look up in a
// CCall. r11 = the function itself.
#define C_ONE(name, load, result) \
  FUNCTION(name)                  \
  subq $8, %rsp;                  \
  load;                           \
  callq *%r11;                    \
  result;                         \
  addq $8, %rsp;                  \
  retq

C_ONE(kit_jit_c_word, movq (%rbx) COMMA %rdi, nop)
C_ONE(kit_jit_c_int32, movq (%rbx) COMMA %rdi, movl %eax COMMA %eax)
C_ONE(kit_jit_c_to_double, movq (%rbx) COMMA %rdi, movq %xmm0 COMMA %rax)
C_ONE(kit_jit_c_of_double, movsd (%rbx) COMMA %xmm0, nop)

// A native with a direct form. r11 = its LeafCall. One that fails leaves an error in rdx, and the call is made
// again the slow way, which reports it: the arguments are still in their slots.
FUNCTION(kit_jit_leaf)
  pushq %r11  // also aligns the stack
  movq KIT_LEAF_VM(%r11), %rdi
  movq %rbx, %rsi
  callq *KIT_LEAF_FN(%r11)
  popq %r11
  testq %rdx, %rdx
  jnz 1f
  retq
1:
  movl KIT_LEAF_BODY(%r11), %eax
  jmpq *KIT_LEAF_SLOW(%r11)

#ifndef __APPLE__
  .section .note.GNU-stack,"",@progbits
#endif
