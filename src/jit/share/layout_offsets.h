#pragma once

// Offsets of the runtime structures that generated code reads and writes.

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "jit/share/jit_internal.h"
#include "runtime/heap.h"
#include "runtime/object.h"
#include "vm/vm.h"

namespace kit {

static_assert(std::is_standard_layout_v<Task::Frame>);
static_assert(std::is_standard_layout_v<Heap::AllocState>);
static_assert(std::is_standard_layout_v<Heap::BarrierState>);
static_assert(std::is_standard_layout_v<MetaSpan<InterfaceDispatch>>);
static_assert(std::is_standard_layout_v<InterfaceDispatch>);
static_assert(std::is_standard_layout_v<EntryRecord>);
static_assert(std::is_standard_layout_v<JitContext>);
inline constexpr int32_t kFrameSize = sizeof(Task::Frame);
inline constexpr int32_t kOffFrameBody = offsetof(Task::Frame, body);
inline constexpr int32_t kOffFrameSite = offsetof(Task::Frame, site);
inline constexpr int32_t kOffFrameRegs = offsetof(Task::Frame, regs);
inline constexpr int32_t kOffFramePool = offsetof(Task::Frame, pool);
// In the body a frame names.
constexpr int32_t off_calls_counter(int tier) {
  return static_cast<int32_t>(offsetof(FrameBody, counters) + static_cast<std::size_t>(tier) * sizeof(FrameBody::Counters) +
                              offsetof(FrameBody::Counters, calls));
}
constexpr int32_t off_loops_counter(int tier) {
  return off_calls_counter(tier) + static_cast<int32_t>(offsetof(FrameBody::Counters, loops));
}
inline constexpr int32_t kOffTaskFrameTop = offsetof(Task, frame_top);
inline constexpr int32_t kOffTaskFrameEnd = offsetof(Task, frame_end);
inline constexpr int32_t kOffCtxTask = offsetof(JitContext, task);
inline constexpr int32_t kOffCtxCodeTable = offsetof(JitContext, code_table);
inline constexpr int32_t kOffCtxGlobals = offsetof(JitContext, globals);
inline constexpr int32_t kOffCtxBodies = offsetof(JitContext, bodies);
inline constexpr int32_t kOffCtxSlotsEnd = offsetof(JitContext, slots_end);
inline constexpr int32_t kOffCtxAlloc = offsetof(JitContext, alloc);
inline constexpr int32_t kOffCtxGlobalReady = offsetof(JitContext, global_ready);
inline constexpr int32_t kOffCtxImmortalReady = offsetof(JitContext, immortal_ready);
inline constexpr int32_t kOffCtxMtBase = offsetof(JitContext, mt_base);
inline constexpr int32_t kOffCtxOldBegin = offsetof(JitContext, barrier) + offsetof(Heap::BarrierState, old_begin);
inline constexpr int32_t kOffCtxOldSpan = offsetof(JitContext, barrier) + offsetof(Heap::BarrierState, old_span);
inline constexpr int32_t kOffCtxTierCalls = offsetof(JitContext, tier_calls);
inline constexpr int32_t kOffCtxTierLoops = offsetof(JitContext, tier_loops);
inline constexpr int32_t kOffCtxT1Calls = offsetof(JitContext, t1_calls);
inline constexpr int32_t kOffCtxT1Loops = offsetof(JitContext, t1_loops);
constexpr int32_t off_ctx_helper(Helper h) {
  return static_cast<int32_t>(offsetof(JitContext, helpers) + static_cast<std::size_t>(h) * sizeof(uint64_t));
}
inline constexpr int32_t kOffCtxCards = offsetof(JitContext, barrier) + offsetof(Heap::BarrierState, cards);
inline constexpr int32_t kOffAllocTop = offsetof(Heap::AllocState, top);
inline constexpr int32_t kOffAllocLimit = offsetof(Heap::AllocState, limit);
inline constexpr int32_t kOffAllocObjects = offsetof(Heap::AllocState, objects_allocated);
// MethodTable fields named `..Off`, and InterfaceDispatch's, hold 32-bit arena offsets (from JitContext::mt_base).
inline constexpr int32_t kOffMtSupertypeOff = offsetof(MethodTable, supertype_off);
inline constexpr int32_t kOffMtItablesOff =
    offsetof(MethodTable, itables_fast) + offsetof(MetaSpan<InterfaceDispatch>, off);
inline constexpr int32_t kOffMtItablesCount =
    offsetof(MethodTable, itables_fast) + offsetof(MetaSpan<InterfaceDispatch>, count);
inline constexpr int32_t kOffMtGvmCount = offsetof(MethodTable, gvm_count);
inline constexpr int32_t kOffMtGvmIds = offsetof(MethodTable, gvm_ids);
inline constexpr int32_t kOffMtDispatchIdsOff = offsetof(MethodTable, dispatch_ids_off);
inline constexpr int32_t kOffIdIfaceOff = offsetof(InterfaceDispatch, iface_off);
inline constexpr int32_t kOffIdBodyIdsOff = offsetof(InterfaceDispatch, body_ids_off);
inline constexpr int32_t kOffIdSize = sizeof(InterfaceDispatch);
inline constexpr int32_t kOffRecSavedRsp = offsetof(EntryRecord, saved_rsp);
inline constexpr int32_t kOffRecStatus = offsetof(EntryRecord, status);
inline constexpr int32_t kOffArrayLength = 8;    // ArrayObject::length (object.h)
inline constexpr int32_t kOffClosureBodyId = 8;    // ClosureObject::body_id (object.h)
inline constexpr int32_t kOffClosureNumCaps = 12;  // ClosureObject::num_captures (object.h)

}  // namespace kit
