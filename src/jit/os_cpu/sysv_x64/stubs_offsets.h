#pragma once

// The offsets stubs_sysv_x64.S reads, which an assembler cannot take from the C++ types. backend_x64.cpp checks
// them against those.

#define KIT_FRAME_SIZE 32     // sizeof(Task::Frame)
#define KIT_FRAME_REGS 16     // Task::Frame::regs
#define KIT_TASK_FRAME_TOP 24 // Task::frame_top
#define KIT_CTX_TASK 0        // JitContext::task
#define KIT_CTX_CODE_TABLE 8  // JitContext::code_table
#define KIT_REC_SAVED_RSP 8   // EntryRecord::saved_rsp
#define KIT_REC_STATUS 16     // EntryRecord::status

// CCall (stubs_sysv_x64.h)
#define KIT_CCALL_TARGET 0
#define KIT_CCALL_RESULT 8
#define KIT_CCALL_MARSHAL 16
#define KIT_CCALL_RET 20
#define KIT_CCALL_NPARAMS 24
#define KIT_CCALL_NGP 28
#define KIT_CCALL_NFP 32
#define KIT_CCALL_NSTACK 36
#define KIT_CCALL_GP 40     // uint32[6]
#define KIT_CCALL_FP 64     // uint32[8]
#define KIT_CCALL_STACK 96  // const uint32*

// LeafCall (stubs_sysv_x64.h)
#define KIT_LEAF_FN 0
#define KIT_LEAF_VM 8
#define KIT_LEAF_SLOW 16
#define KIT_LEAF_BODY 24

// CCall::ret, how the C result becomes the value in rax
#define KIT_RET_WORD 0     // as it is
#define KIT_RET_INT32 1    // zero-extended from 32 bits
#define KIT_RET_DOUBLE 2   // from xmm0
#define KIT_RET_NONE 3     // zero
#define KIT_RET_POINTER 4  // wrapped in a NativePtr

#define KIT_RAISE_PENDING 8  // kRaisePending
