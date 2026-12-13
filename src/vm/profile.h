#pragma once

// What T1 code records about a body (docs/internals/jit.md, "T1: profiling"). Plain data
// the generated code updates in place; the optimizing tier will read it. Indexed
// like the IR: branches by the block that ends in the `br`, receivers by
// `Function::calls` index (`Instr::imm`; the instruction's `!site` id names the
// same place across builds).

#include <cstdint>
#include <vector>

namespace kit {

struct MethodTable;

struct BranchProfile {
  uint64_t taken = 0;  // times the condition was true
  uint64_t total = 0;  // times the branch ran
};

// The receiver classes seen at a `call.virt` / `call.iface`: the first four
// MethodTables with counts, and the number of calls on any other.
struct ReceiverProfile {
  static constexpr int kEntries = 4;
  struct Entry {
    const MethodTable* mt = nullptr;
    uint64_t count = 0;
  };
  Entry entries[kEntries];
  uint64_t other = 0;

  uint64_t total() const {
    uint64_t n = other;
    for (const Entry& e : entries) n += e.count;
    return n;
  }
};

struct Profile {
  Profile(std::size_t blocks, std::size_t calls) : branches(blocks), receivers(calls) {}
  std::vector<BranchProfile> branches;    // per block
  std::vector<ReceiverProfile> receivers; // per Function::calls entry

  // Forgets everything: after a deoptimization the profile is gathered afresh.
  void clear() {
    branches.assign(branches.size(), {});
    receivers.assign(receivers.size(), {});
  }
};

}  // namespace kit
