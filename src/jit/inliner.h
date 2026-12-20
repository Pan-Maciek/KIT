#pragma once

// Inlining for tier 3 (docs/internals/jit.md, "Inlining"). Works on the IR in memory: the
// stored IR is not changed. `inline_calls` merges small direct callees into a copy
// of a body, which then goes through the same compiler as any other body.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "vm/vm.h"

namespace kit {

struct InlineOptions {
  uint32_t max_callee_instrs = 40;   // a callee larger than this stays a call
  uint32_t max_total_instrs = 200;   // all that is inlined into one body
  uint32_t max_regs = 2048;          // registers of the merged body
};

struct Inlined {
  std::unique_ptr<FnBody> view;  // `origin` is the body it was made from
  // Per block and instruction of the origin: (block, index) of that instruction in the view.
  std::vector<std::vector<std::pair<uint32_t, uint32_t>>> where;
};

// How the inliner resolves a call target without owning a type-erased closure:
// `call` resolves a direct `call`; `exact` (when set) resolves a `call.iface`
// whose receiver is known to be exactly `class_index`. Null means do not inline.
struct InlineResolver {
  void* context = nullptr;
  const FnBody* (*call)(void* context, const FnBody& caller, std::size_t call_index) = nullptr;
  const FnBody* (*exact)(void* context, const FnBody& caller, std::size_t call_index, uint32_t class_index) = nullptr;
};

// Inlines the `call`s of `b` that are worth it, once (the inlined code keeps its own
// calls). Generic bodies use quickened code and closed register types. Returns
// nothing if no call was inlined. `b` may be a view of an earlier round (the inlined code's calls are then
// candidates): so are the `call.iface`s whose receiver `b.exact_receiver` says is a non-null object of one class,
// if `resolver.exact` is given.
std::optional<Inlined> inline_calls(const FnBody& b, const InlineOptions& options, const InlineResolver& resolver);

}  // namespace kit
