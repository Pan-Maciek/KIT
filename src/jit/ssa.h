#pragma once

// SSA for tier 3 (docs/internals/jit.md, "SSA"). The stored IR stays non-SSA: `build_ssa` makes
// an SSA form of one body in memory (pruned, over the IR registers), `verify_ssa` checks
// it, and `lower_ssa` turns it back into ordinary IR with one register per value, which
// the template compiler runs. `ssa_view` does all of it and makes a view of the body.

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "jit/inliner.h"
#include "vm/vm.h"

namespace kit {

using Val = uint32_t;
inline constexpr Val kNoVal = 0xFFFFFFFFu;

struct SsaInstr {
  Instr in;  // as in the IR; its register fields are not meaningful, the values below are
  SourceMark at = {};  // its source position, which moves with it
  Val dst = kNoVal;
  Val a = kNoVal, b = kNoVal, c = kNoVal;  // `in.a/b/c` where the opcode reads them as registers
  Val err = kNoVal;                        // a fallible call's second definition: its error register
  std::vector<Val> args;                   // arguments of Call, ClosureNew, ClosureCall
  bool dead = false;                       // removed by optimize_ssa (kept so indices stay put)
};

struct SsaPhi {
  Val dst = kNoVal;
  std::vector<Val> args;  // one per entry of SsaBlock::preds
  bool dead = false;
};

struct SsaBlock {
  bool reachable = false;
  std::vector<uint32_t> preds, succs;  // distinct
  uint32_t idom = ~0u;                 // of the entry block: itself
  std::vector<SsaPhi> phis;
  std::vector<SsaInstr> instrs;  // the same instructions as the IR block, in order
  // Loop headers only (a jump to them goes backwards): the value each live-in IR register has on entry,
  // which is what an activation entering the block by OSR holds in the register's slot.
  std::vector<std::pair<Reg, Val>> osr_in;
  bool is_header = false;
};

struct SsaValue {
  enum class Def : uint8_t { Param, Zero, Phi, Instr };
  Def def = Def::Instr;
  Reg reg = kNoReg;       // the IR register this is a version of (its type)
  uint32_t block = 0;     // where it is defined
  uint32_t index = 0;     // Phi: index in phis; Instr: index in instrs
};

struct Ssa {
  uint32_t reused_exprs = 0;
  uint32_t reused_loads = 0;
  const Function* fn = nullptr;
  std::vector<int64_t> consts;
  std::vector<SsaBlock> blocks;
  std::vector<SsaValue> values;
  // Per Module::classes index: 1 if the immortal class is initialized (null: none is known to be). `const.obj` /
  // `const.entries` of one have no effect.
  const uint8_t* immortal_ready = nullptr;

  int32_t add_const(int64_t v);
  int64_t const_value(const Instr& in) const {
    if (uses_const_pool(in)) {
      if (in.imm >= 0 && static_cast<std::size_t>(in.imm) < consts.size())
        return consts[static_cast<std::size_t>(in.imm)];
      return 0;
    }
    return static_cast<int64_t>(in.imm);
  }
};

// `code[i]` is block i (as quickened). Nothing if the body cannot be put in SSA form
// (its entry block is a branch target).
std::optional<Ssa> build_ssa(const Function& fn, std::span<const std::span<const Instr>> code);

// Empty if `ssa` is well formed: every value defined once, every use dominated by its
// definition, phis with one argument per predecessor.
std::string verify_ssa(const Ssa& ssa);

// Copy propagation, removal of phis whose arguments are all one value, folding (constants, and identity
// comparisons of `const.obj` / `const.entries` / `const.null`), local value numbering and dead code
// elimination. The first potentially trapping load stays in place.
void optimize_ssa(Ssa& ssa);

// Marks the instructions whose null check or bounds check is redundant (`kNonNull`, `kInBounds` in their
// flags): a reference already dereferenced or allocated on every path, an array index checked before,
// and indices of counted loops (`for (i in 0 until a.size)`, `while (i < a.size)`). Returns how many
// checks were removed. Run after optimize_ssa.
uint32_t elide_checks(Ssa& ssa);

// Reconstruct loop invariants at an OSR entry, before changing the frame.
bool restore_invariants(const FnBody& view, uint32_t header, std::vector<uint64_t>& slots);

// A readable form, for tests and debugging.
std::string print_ssa(const Ssa& ssa);

// The body with its code put through SSA and back, with a register per value. It
// computes what `b` does. Nothing if that is not possible (too many registers).
// `immortal_ready`: see Ssa::immortal_ready.
std::optional<Inlined> ssa_view(const FnBody& b, const uint8_t* immortal_ready = nullptr);

}  // namespace kit
