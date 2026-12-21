#include "jit/ssa.h"
#include "ir/successors.h"

#include <algorithm>
#include <bit>
#include <format>
#include <map>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "jit/share/reads.h"

namespace kit {
namespace {

using Bits = std::vector<uint64_t>;
constexpr std::size_t kShareLimit = 6000;  // values: above this registers are not shared (the matrix is quadratic)
void bit_set(Bits& b, std::size_t i) { b[i / 64] |= uint64_t{1} << (i % 64); }
bool bit_test(const Bits& b, std::size_t i) { return ((b[i / 64] >> (i % 64)) & 1) != 0; }

void successors_of(const Function& fn, const Instr& t, std::vector<uint32_t>& out) {
  out.clear();
  // SSA has one predecessor per block even when several edges go there.
  for_each_successor(fn, t, [&](BlockId target, Reg) {
    if (std::find(out.begin(), out.end(), target) == out.end()) out.push_back(target);
  });
}

uint16_t reg_field(const Instr& in, int k) { return k == 0 ? in.a : k == 1 ? in.b : in.c; }
Val& val_field(SsaInstr& si, int k) { return k == 0 ? si.a : k == 1 ? si.b : si.c; }
const Val& val_field(const SsaInstr& si, int k) { return k == 0 ? si.a : k == 1 ? si.b : si.c; }

std::vector<uint32_t> compute_rpo(const Ssa& ssa) {
  const std::size_t nb = ssa.blocks.size();
  std::vector<uint8_t> seen(nb, 0);
  std::vector<std::pair<uint32_t, std::size_t>> stack{{0, 0}};
  seen[0] = 1;
  std::vector<uint32_t> post;
  while (!stack.empty()) {
    const uint32_t bi = stack.back().first;
    if (stack.back().second < ssa.blocks[bi].succs.size()) {
      const uint32_t s = ssa.blocks[bi].succs[stack.back().second++];
      if (!seen[s]) {
        seen[s] = 1;
        stack.push_back({s, 0});
      }
    } else {
      post.push_back(bi);
      stack.pop_back();
    }
  }
  return {post.rbegin(), post.rend()};
}

// Immediate dominators (Cooper, Harvey, Kennedy).
void compute_idom(Ssa& ssa, const std::vector<uint32_t>& rpo) {
  const std::size_t nb = ssa.blocks.size();
  for (SsaBlock& blk : ssa.blocks) blk.idom = ~0u;
  std::vector<uint32_t> order(nb, ~0u);
  for (std::size_t i = 0; i < rpo.size(); ++i) order[rpo[i]] = static_cast<uint32_t>(i);
  ssa.blocks[0].idom = 0;
  for (bool changed = true; changed;) {
    changed = false;
    for (uint32_t bi : rpo) {
      if (bi == 0) continue;
      uint32_t idom = ~0u;
      for (uint32_t p : ssa.blocks[bi].preds) {
        if (ssa.blocks[p].idom == ~0u) continue;
        if (idom == ~0u) {
          idom = p;
          continue;
        }
        uint32_t x = p, y = idom;
        while (x != y) {
          while (order[x] > order[y]) x = ssa.blocks[x].idom;
          while (order[y] > order[x]) y = ssa.blocks[y].idom;
        }
        idom = x;
      }
      if (ssa.blocks[bi].idom != idom) {
        ssa.blocks[bi].idom = idom;
        changed = true;
      }
    }
  }
}

}  // namespace

int32_t Ssa::add_const(int64_t v) {
  for (std::size_t i = 0; i < consts.size(); ++i)
    if (consts[i] == v) return static_cast<int32_t>(i);
  consts.push_back(v);
  return static_cast<int32_t>(consts.size() - 1);
}

std::optional<Ssa> build_ssa(const Function& fn, std::span<const std::span<const Instr>> code) {
  const std::size_t nb = code.size(), nregs = fn.regs.size(), nwords = (nregs + 63) / 64;
  if (nb == 0) return std::nullopt;
  Ssa ssa;
  ssa.fn = &fn;
  ssa.consts = fn.consts;
  ssa.blocks.resize(nb);

  // The graph, and the blocks reachable from the entry in reverse postorder.
  std::vector<uint32_t> succ;
  for (std::size_t bi = 0; bi < nb; ++bi) {
    successors_of(fn, code[bi].back(), succ);
    ssa.blocks[bi].succs = succ;
  }
  const std::vector<uint32_t> rpo = compute_rpo(ssa);
  for (uint32_t bi : rpo) ssa.blocks[bi].reachable = true;
  for (uint32_t bi : rpo)
    for (uint32_t s : ssa.blocks[bi].succs) ssa.blocks[s].preds.push_back(bi);
  if (!ssa.blocks[0].preds.empty()) return std::nullopt;

  // Immediate dominators and dominance frontiers.
  compute_idom(ssa, rpo);
  std::vector<std::vector<uint32_t>> children(nb), frontier(nb);
  for (uint32_t bi : rpo)
    if (bi != 0) children[ssa.blocks[bi].idom].push_back(bi);
  for (uint32_t bi : rpo) {
    if (ssa.blocks[bi].preds.size() < 2) continue;
    for (uint32_t p : ssa.blocks[bi].preds) {
      for (uint32_t runner = p; runner != ssa.blocks[bi].idom; runner = ssa.blocks[runner].idom) {
        auto& df = frontier[runner];
        if (std::find(df.begin(), df.end(), bi) == df.end()) df.push_back(bi);
      }
    }
  }

  // Registers read before written in a block, written in it, and live into it: phis are
  // only needed where the register is live.
  std::vector<Bits> uses(nb, Bits(nwords, 0)), defs(nb, Bits(nwords, 0)), live_in(nb, Bits(nwords, 0));
  std::vector<std::vector<uint32_t>> def_blocks(nregs);
  for (uint32_t bi : rpo) {
    for (const Instr& in : code[bi]) {
      auto use = [&](Reg r) {
        if (!bit_test(defs[bi], r)) bit_set(uses[bi], r);
      };
      for_each_read(fn, in, use);
      auto define = [&](Reg r) {
        if (r == kNoReg || bit_test(defs[bi], r)) return;
        bit_set(defs[bi], r);
        def_blocks[r].push_back(bi);
      };
      define(in.dst);
      if (is_try_call(in.op)) define(fn.calls[static_cast<std::size_t>(in.imm)].err_reg);
    }
  }
  for (bool changed = true; changed;) {
    changed = false;
    for (auto it = rpo.rbegin(); it != rpo.rend(); ++it) {
      const uint32_t bi = *it;
      Bits live(nwords, 0);
      for (uint32_t s : ssa.blocks[bi].succs)
        for (std::size_t w = 0; w < nwords; ++w) live[w] |= live_in[s][w];
      for (std::size_t w = 0; w < nwords; ++w) live[w] = uses[bi][w] | (live[w] & ~defs[bi][w]);
      if (live != live_in[bi]) {
        live_in[bi] = std::move(live);
        changed = true;
      }
    }
  }

  // Phis at the iterated dominance frontier of the definitions (the entry block defines
  // every register: the parameters, and zero for the rest), where the register is live.
  auto new_value = [&](SsaValue::Def def, Reg reg, uint32_t block, uint32_t index) {
    ssa.values.push_back({def, reg, block, index});
    return static_cast<Val>(ssa.values.size() - 1);
  };
  std::vector<std::vector<Reg>> phi_regs(nb);
  for (std::size_t r = 0; r < nregs; ++r) {
    std::vector<uint8_t> has_phi(nb, 0), queued(nb, 0);
    std::vector<uint32_t> work = def_blocks[r];
    for (uint32_t d : work) queued[d] = 1;
    if (!queued[0]) {
      work.push_back(0);
      queued[0] = 1;
    }
    while (!work.empty()) {
      const uint32_t x = work.back();
      work.pop_back();
      for (uint32_t y : frontier[x]) {
        if (has_phi[y] || !bit_test(live_in[y], r)) continue;
        has_phi[y] = 1;
        phi_regs[y].push_back(static_cast<Reg>(r));
        if (!queued[y]) {
          queued[y] = 1;
          work.push_back(y);
        }
      }
    }
  }
  for (uint32_t bi : rpo) {
    SsaBlock& blk = ssa.blocks[bi];
    for (Reg r : phi_regs[bi]) {
      SsaPhi& phi = blk.phis.emplace_back();
      phi.args.assign(blk.preds.size(), kNoVal);
      phi.dst = new_value(SsaValue::Def::Phi, r, bi, static_cast<uint32_t>(blk.phis.size() - 1));
    }
  }

  for (std::size_t bi = 0; bi < nb; ++bi) {
    const Instr& term = code[bi].back();
    auto back = [&](uint32_t t) {
      if (t <= bi) ssa.blocks[t].is_header = true;
    };
    if (term.op == Op::Jmp) back(term.b);
    else if (term.op == Op::Br) back(term.b), back(term.c);
    else if (term.op == Op::Switch) {
      const SwitchInfo& sw = fn.switches[static_cast<std::size_t>(term.imm)];
      back(sw.default_block);
      for (const SwitchCase& c : sw.cases) back(c.target);
    } else if (is_try_call(term.op)) {
      const CallInfo& ci = fn.calls[static_cast<std::size_t>(term.imm)];
      back(ci.ok_block);
      back(ci.err_block);
    }
  }

  // Renaming: walk the dominator tree with a stack of versions per register.
  std::vector<Val> entry_val(nregs, kNoVal);
  std::vector<std::vector<Val>> stack(nregs);
  auto top = [&](Reg r) {
    if (!stack[r].empty()) return stack[r].back();
    if (entry_val[r] == kNoVal)
      entry_val[r] = new_value(r < fn.num_params ? SsaValue::Def::Param : SsaValue::Def::Zero, r, 0, 0);
    return entry_val[r];
  };
  struct Walk {
    uint32_t block;
    std::size_t next_child;
    std::vector<Reg> pushed;  // registers whose stack gets popped when the block is left
  };
  std::vector<Walk> walk;
  auto enter = [&](uint32_t bi) {
    walk.push_back({bi, 0, {}});
    SsaBlock& blk = ssa.blocks[bi];
    std::vector<Reg>& pushed = walk.back().pushed;
    for (SsaPhi& phi : blk.phis) {
      const Reg r = ssa.values[phi.dst].reg;
      stack[r].push_back(phi.dst);
      pushed.push_back(r);
    }
    if (blk.is_header)
      for (std::size_t r = 0; r < nregs; ++r)
        if (bit_test(live_in[bi], r)) blk.osr_in.push_back({static_cast<Reg>(r), top(static_cast<Reg>(r))});
    blk.instrs.reserve(code[bi].size());
    for (std::size_t i = 0; i < code[bi].size(); ++i) {
      SsaInstr& si = blk.instrs.emplace_back();
      si.in = code[bi][i];
      si.at = fn.blocks[bi].position(i);
      const unsigned mask = use_mask(si.in);
      for (int k = 0; k < 3; ++k)
        if (mask >> k & 1) val_field(si, k) = top(reg_field(si.in, k));
      if (has_args(si.in))
        for (Reg r : fn.calls[static_cast<std::size_t>(si.in.imm)].args) si.args.push_back(top(r));
      if (si.in.dst != kNoReg) {
        si.dst = new_value(SsaValue::Def::Instr, si.in.dst, bi, static_cast<uint32_t>(i));
        stack[si.in.dst].push_back(si.dst);
        pushed.push_back(si.in.dst);
      }
      if (is_try_call(si.in.op)) {
        const Reg err = fn.calls[static_cast<std::size_t>(si.in.imm)].err_reg;
        si.err = new_value(SsaValue::Def::Instr, err, bi, static_cast<uint32_t>(i));
        stack[err].push_back(si.err);
        pushed.push_back(err);
      }
    }
    for (uint32_t s : blk.succs) {
      SsaBlock& sb = ssa.blocks[s];
      const auto k = static_cast<std::size_t>(std::find(sb.preds.begin(), sb.preds.end(), bi) - sb.preds.begin());
      for (SsaPhi& phi : sb.phis) phi.args[k] = top(ssa.values[phi.dst].reg);
    }
  };
  enter(0);
  while (!walk.empty()) {
    Walk& w = walk.back();
    if (w.next_child < children[w.block].size()) {
      enter(children[w.block][w.next_child++]);
    } else {
      for (Reg r : w.pushed) stack[r].pop_back();
      walk.pop_back();
    }
  }
  return ssa;
}

std::string verify_ssa(const Ssa& ssa) {
  auto dominates = [&](uint32_t a, uint32_t b) {
    for (uint32_t x = b;; x = ssa.blocks[x].idom) {
      if (x == a) return true;
      if (x == 0) return false;
    }
  };
  std::vector<uint8_t> defined(ssa.values.size(), 0);
  auto def = [&](Val v) -> std::string {
    if (v >= ssa.values.size()) return "bad value";
    if (defined[v]++) return std::format("v{} is defined twice", v);
    return {};
  };
  // `at` is where the use is: a block and an instruction index (phis: the end of a predecessor).
  auto use = [&](Val v, uint32_t block, std::size_t index) -> std::string {
    if (v == kNoVal || v >= ssa.values.size()) return "use of no value";
    const SsaValue& d = ssa.values[v];
    if (d.def == SsaValue::Def::Param || d.def == SsaValue::Def::Zero) return {};
    if (d.block == block) {
      if (d.def == SsaValue::Def::Phi || d.index < index) return {};
      return std::format("v{} is used in block {} before its definition", v, block);
    }
    if (!dominates(d.block, block)) return std::format("v{} (block {}) does not dominate its use in block {}", v, d.block, block);
    return {};
  };
  for (std::size_t bi = 0; bi < ssa.blocks.size(); ++bi) {
    const SsaBlock& blk = ssa.blocks[bi];
    if (!blk.reachable) continue;
    for (const SsaPhi& phi : blk.phis) {
      if (phi.dead) continue;
      if (auto e = def(phi.dst); !e.empty()) return e;
      if (phi.args.size() != blk.preds.size()) return std::format("phi v{} has the wrong number of arguments", phi.dst);
      for (std::size_t k = 0; k < phi.args.size(); ++k) {
        const uint32_t p = blk.preds[k];
        if (auto e = use(phi.args[k], p, ssa.blocks[p].instrs.size()); !e.empty()) return e;
      }
    }
    for (std::size_t i = 0; i < blk.instrs.size(); ++i) {
      const SsaInstr& si = blk.instrs[i];
      if (si.dead) continue;
      const unsigned mask = use_mask(si.in);
      for (int k = 0; k < 3; ++k)
        if ((mask >> k & 1) != 0) {
          if (auto e = use(val_field(si, k), static_cast<uint32_t>(bi), i); !e.empty()) return e;
        }
      for (Val v : si.args)
        if (auto e = use(v, static_cast<uint32_t>(bi), i); !e.empty()) return e;
      if (si.dst != kNoVal)
        if (auto e = def(si.dst); !e.empty()) return e;
      if (si.err != kNoVal)
        if (auto e = def(si.err); !e.empty()) return e;
    }
  }
  return {};
}

namespace {

// Instructions with no effect and no way to fail: removable when nobody reads the result.
bool is_pure(const Ssa& ssa, const Instr& in) {
  if (in.op == Op::ConstObj || in.op == Op::ConstEntries) {
    // Otherwise it may run the initializer.
    return ssa.immortal_ready && ssa.immortal_ready[ssa.fn->members[static_cast<std::size_t>(in.imm)].class_index] == 1;
  }
  if (in.op == Op::Not) return true;
  const OpInfo& info = op_info(in);
  switch (info.shape) {
    case Shape::Const:
    case Shape::ConstStr:
    case Shape::Mov: return true;
    case Shape::Unary: return info.family == Family::Neg || info.family == Family::Convert;
    case Shape::Binary: {
      const Family f = info.family;
      return (is_arithmetic(f) && f != Family::Div && f != Family::Rem) || is_compare(f);
    }
    default: return false;
  }
}


// The instruction that made `v`, looking through moves (which stay where they change the static type).
const SsaInstr* source_of(const Ssa& ssa, Val v) {
  for (;;) {
    const SsaValue& sv = ssa.values[v];
    if (sv.def != SsaValue::Def::Instr) return nullptr;
    const SsaInstr& si = ssa.blocks[sv.block].instrs[sv.index];
    if (si.in.op != Op::Mov) return &si;
    v = si.a;
  }
}

// Which one object (or null) a reference value is, if the code says: `const.obj`, `const.entries`, `const.null`.
struct Identity {
  enum class Kind : uint8_t { Unknown, Null, Instance, Entries } kind = Kind::Unknown;
  uint32_t class_index = 0;
  uint32_t instance = 0;
  bool operator==(const Identity&) const = default;
};

Identity identity_of(const Ssa& ssa, Val v) {
  const SsaInstr* si = source_of(ssa, v);
  if (!si) return {};
  auto cls = [&] { return ssa.fn->members[static_cast<std::size_t>(si->in.imm)].class_index; };
  if (si->in.op == Op::ConstNull) return {Identity::Kind::Null, 0, 0};
  if (si->in.op == Op::ConstObj) return {Identity::Kind::Instance, cls(), si->in.a};
  if (si->in.op == Op::ConstEntries) return {Identity::Kind::Entries, cls(), 0};
  return {};
}

// Evaluates `x f y` on i32 or i64 operands (as sign-extended values) the way compiled code does. False when it
// would trap or is not an integer operation of one of those types.
bool eval_binary(TypeKind t, Family f, int64_t x, int64_t y, int64_t& out) {
  if (t == TypeKind::I32) {
    const auto a = static_cast<int32_t>(x), b = static_cast<int32_t>(y);
    const auto ua = static_cast<uint32_t>(a), ub = static_cast<uint32_t>(b);
    switch (f) {
      case Family::Add: out = static_cast<int32_t>(ua + ub); return true;
      case Family::Sub: out = static_cast<int32_t>(ua - ub); return true;
      case Family::Mul: out = static_cast<int32_t>(ua * ub); return true;
      case Family::And: out = a & b; return true;
      case Family::Or: out = a | b; return true;
      case Family::Xor: out = a ^ b; return true;
      case Family::Shl: out = static_cast<int32_t>(ua << (ub & 31)); return true;
      case Family::Shr: out = a >> (ub & 31); return true;
      case Family::Ushr: out = static_cast<int32_t>(ua >> (ub & 31)); return true;
      case Family::Div:
        if (b == 0) return false;
        out = b == -1 ? static_cast<int32_t>(0 - ua) : a / b;
        return true;
      case Family::Rem:
        if (b == 0) return false;
        out = b == -1 ? 0 : a % b;
        return true;
      case Family::Eq: out = a == b; return true;
      case Family::Ne: out = a != b; return true;
      case Family::Lt: out = a < b; return true;
      case Family::Le: out = a <= b; return true;
      case Family::Gt: out = a > b; return true;
      case Family::Ge: out = a >= b; return true;
      default: return false;
    }
  }
  if (t == TypeKind::I64) {
    const uint64_t ua = static_cast<uint64_t>(x), ub = static_cast<uint64_t>(y);
    switch (f) {
      case Family::Add: out = static_cast<int64_t>(ua + ub); return true;
      case Family::Sub: out = static_cast<int64_t>(ua - ub); return true;
      case Family::Mul: out = static_cast<int64_t>(ua * ub); return true;
      case Family::And: out = x & y; return true;
      case Family::Or: out = x | y; return true;
      case Family::Xor: out = x ^ y; return true;
      case Family::Shl: out = static_cast<int64_t>(ua << (ub & 63)); return true;
      case Family::Shr: out = x >> (ub & 63); return true;
      case Family::Ushr: out = static_cast<int64_t>(ua >> (ub & 63)); return true;
      case Family::Div:
        if (y == 0) return false;
        out = y == -1 ? static_cast<int64_t>(0 - ua) : x / y;
        return true;
      case Family::Rem:
        if (y == 0) return false;
        out = y == -1 ? 0 : x % y;
        return true;
      case Family::Eq: out = x == y; return true;
      case Family::Ne: out = x != y; return true;
      case Family::Lt: out = x < y; return true;
      case Family::Le: out = x <= y; return true;
      case Family::Gt: out = x > y; return true;
      case Family::Ge: out = x >= y; return true;
      default: return false;
    }
  }
  return false;
}

// One round of constant folding on i32 / i64 code: operations on constants become constants, a constant
// second operand becomes an immediate (which the compiler lowers better: shifts, magic-number division,
// compare with immediate), and identities (x + 0, x * 1, ...) become copies. True if anything changed.
bool fold_constants(Ssa& ssa) {
  struct Known {
    bool is = false;
    int64_t v = 0;
  };
  std::vector<Known> known(ssa.values.size());
  bool changed = false;
  auto set_const = [&](SsaInstr& si, Op op, int64_t v) {
    Instr in;
    in.op = op;
    in.dst = si.in.dst;
    in.imm = uses_const_pool(in) ? ssa.add_const(v) : static_cast<int32_t>(v);
    si.in = in;
    si.a = si.b = si.c = kNoVal;
    known[si.dst] = {true, v};
    changed = true;
  };
  auto make_copy = [&](SsaInstr& si, Val of) {
    Instr in;
    in.op = Op::Mov;
    in.dst = si.in.dst;
    si.in = in;
    si.a = of;
    si.b = si.c = kNoVal;
    changed = true;
  };
  for (bool again = true; again;) {
    again = false;
    const bool before = changed;
    for (SsaBlock& blk : ssa.blocks) {
      if (!blk.reachable) continue;
      for (SsaInstr& si : blk.instrs) {
        if (si.dead || si.dst == kNoVal) continue;
        const OpInfo& info = op_info(si.in);
        if (info.shape == Shape::Const) {
          if (si.in.op == Op::ConstI32) known[si.dst] = {true, static_cast<int32_t>(static_cast<uint32_t>(si.in.imm))};
          else if (si.in.op == Op::ConstI64) known[si.dst] = {true, ssa.const_value(si.in)};
          else if (si.in.op == Op::ConstBool) known[si.dst] = {true, si.in.imm != 0};
          continue;
        }
        if ((info.family == Family::ArrayLoad || info.family == Family::ArrayStore) && !si.in.imm_b() && si.b != kNoVal &&
            known[si.b].is) {  // a constant index
          si.in.flags |= kImmB;
          si.in.imm = static_cast<int32_t>(known[si.b].v);
          si.in.b = kNoReg;
          si.b = kNoVal;
          changed = true;
          continue;
        }
        if (info.shape == Shape::Binary && info.type == TypeKind::Ref && !si.in.imm_b() &&
            (info.family == Family::Eq || info.family == Family::Ne)) {
          const Identity x = identity_of(ssa, si.a), y = identity_of(ssa, si.b);
          if (x.kind != Identity::Kind::Unknown && y.kind != Identity::Kind::Unknown) {
            set_const(si, Op::ConstBool, (x == y) == (info.family == Family::Eq));
            again = true;
          }
          continue;
        }
        if (info.shape != Shape::Binary || (info.type != TypeKind::I32 && info.type != TypeKind::I64)) continue;
        const Family f = info.family;
        const bool cmp = is_compare(f);
        if (!is_arithmetic(f) && !cmp) continue;
        auto canon = [&](int64_t v) { return info.type == TypeKind::I32 ? static_cast<int64_t>(static_cast<int32_t>(v)) : v; };
        Known a = known[si.a], b;
        if (si.in.imm_b()) b = {true, canon(ssa.const_value(si.in))};
        else b = known[si.b];
        const Op const_op = cmp ? Op::ConstBool : info.type == TypeKind::I32 ? Op::ConstI32 : Op::ConstI64;
        if (a.is && b.is) {
          int64_t out;
          if (eval_binary(info.type, f, a.v, b.v, out)) {
            set_const(si, const_op, out);
            again = true;
          }
          continue;
        }
        const bool commutative = f == Family::Add || f == Family::Mul || f == Family::And || f == Family::Or ||
                                 f == Family::Xor || f == Family::Eq || f == Family::Ne;
        if (a.is && !b.is && commutative) {
          std::swap(si.a, si.b);
          std::swap(a, b);
        }
        if (!b.is) continue;
        // x op constant
        if (!cmp) {
          const int64_t c = b.v;
          const bool zero_id = c == 0 && (f == Family::Add || f == Family::Sub || f == Family::Or || f == Family::Xor ||
                                          f == Family::Shl || f == Family::Shr || f == Family::Ushr);
          const bool one_id = c == 1 && (f == Family::Mul || f == Family::Div);
          if (zero_id || one_id || (c == -1 && f == Family::And)) {
            make_copy(si, si.a);
            again = true;
            continue;
          }
          if (c == 0 && (f == Family::Mul || f == Family::And)) {
            set_const(si, const_op, 0);
            again = true;
            continue;
          }
        }
        if (!si.in.imm_b()) {
          si.in.flags |= kImmB;
          si.in.imm = uses_const_pool(si.in) ? ssa.add_const(b.v) : static_cast<int32_t>(b.v);
          si.in.b = kNoReg;
          si.b = kNoVal;
          changed = true;
        }
      }
    }
    (void)before;
  }
  return changed;
}

// A `br` on a constant becomes a `jmp`; the edge not taken is removed (with its phi arguments) and the blocks
// that can no longer be reached are dropped. True if anything changed. `idom` may go stale, but only in the
// safe direction: removing edges never makes a dominator stop dominating.
bool fold_branches(Ssa& ssa) {
  auto remove_edge = [&](uint32_t pred, uint32_t succ) {
    SsaBlock& sb = ssa.blocks[succ];
    const auto k = static_cast<std::size_t>(std::find(sb.preds.begin(), sb.preds.end(), pred) - sb.preds.begin());
    if (k == sb.preds.size()) return;
    sb.preds.erase(sb.preds.begin() + static_cast<std::ptrdiff_t>(k));
    for (SsaPhi& phi : sb.phis) phi.args.erase(phi.args.begin() + static_cast<std::ptrdiff_t>(k));
    auto& ps = ssa.blocks[pred].succs;
    ps.erase(std::remove(ps.begin(), ps.end(), succ), ps.end());
  };
  bool changed = false;
  for (uint32_t bi = 0; bi < ssa.blocks.size(); ++bi) {
    SsaBlock& blk = ssa.blocks[bi];
    if (!blk.reachable || blk.instrs.empty()) continue;
    SsaInstr& br = blk.instrs.back();
    if (br.dead || br.a == kNoVal) continue;
    const SsaValue& sv = ssa.values[br.a];
    if (br.in.op == Op::Br) {
      if (sv.def != SsaValue::Def::Instr) continue;
      const SsaInstr& def = ssa.blocks[sv.block].instrs[sv.index];
      if (def.dead || def.in.op != Op::ConstBool) continue;
      const uint16_t taken = def.in.imm != 0 ? br.in.b : br.in.c;
      const uint16_t other = def.in.imm != 0 ? br.in.c : br.in.b;
      Instr jmp;
      jmp.op = Op::Jmp;
      jmp.b = taken;
      br.in = jmp;
      br.a = br.b = br.c = kNoVal;
      if (other != taken) remove_edge(bi, other);
      changed = true;
    } else if (br.in.op == Op::Switch) {
      int32_t key = 0;
      if (sv.def == SsaValue::Def::Zero) {
        key = 0;
      } else if (sv.def == SsaValue::Def::Instr) {
        const SsaInstr& def = ssa.blocks[sv.block].instrs[sv.index];
        if (def.dead) continue;
        if (def.in.op == Op::ConstI32) key = def.in.imm;
        else if (def.in.op == Op::Default) key = 0;
        else continue;
      } else {
        continue;
      }
      const SwitchInfo& sw = ssa.fn->switches[static_cast<std::size_t>(br.in.imm)];
      BlockId taken = sw.default_block;
      for (const SwitchCase& c : sw.cases) {
        if (c.value == key) {
          taken = c.target;
          break;
        }
      }
      Instr jmp;
      jmp.op = Op::Jmp;
      jmp.b = taken;
      br.in = jmp;
      br.a = br.b = br.c = kNoVal;
      const std::vector<uint32_t> old_succs = blk.succs;
      for (uint32_t s : old_succs)
        if (s != taken) remove_edge(bi, s);
      changed = true;
    }
  }
  if (!changed) return false;
  std::vector<uint8_t> reach(ssa.blocks.size(), 0);
  std::vector<uint32_t> work{0};
  reach[0] = 1;
  while (!work.empty()) {
    const uint32_t b = work.back();
    work.pop_back();
    for (uint32_t s : ssa.blocks[b].succs)
      if (!reach[s]) reach[s] = 1, work.push_back(s);
  }
  for (uint32_t bi = 0; bi < ssa.blocks.size(); ++bi) {
    SsaBlock& blk = ssa.blocks[bi];
    if (!blk.reachable || reach[bi]) continue;
    blk.reachable = false;
    const std::vector<uint32_t> succs = blk.succs;
    for (uint32_t s : succs) remove_edge(bi, s);
    blk.preds.clear();
    blk.phis.clear();
  }
  compute_idom(ssa, compute_rpo(ssa));
  return true;
}

// Only whitelist instructions whose effects we know. Unknown operations (including
// calls, allocations, global initialization and stores through aliases) invalidate
// all mutable reads. Lengths are immutable, even across a moving collection.
enum class Effect { Pure, Length, Read, Barrier };

Effect effect_of(const Ssa& ssa, const Instr& in) {
  if (is_t_op(in)) return Effect::Barrier;
  if (in.op == Op::ArrayLen || in.op == Op::FieldArrayLen || in.op == Op::StringLen) return Effect::Length;
  const OpInfo& info = op_info(in);
  if (info.family == Family::FieldLoad || info.family == Family::ArrayLoad) return Effect::Read;
  if (is_pure(ssa, in)) return Effect::Pure;
  return Effect::Barrier;
}

}  // namespace

void optimize_ssa(Ssa& ssa) {
  const Function& fn = *ssa.fn;
  std::vector<Val> repl(ssa.values.size(), kNoVal);
  auto find = [&](Val v) {
    while (repl[v] != kNoVal) v = repl[v];
    return v;
  };
  auto same_type = [&](Val x, Val y) { return fn.regs[ssa.values[x].reg].type == fn.regs[ssa.values[y].reg].type; };

  auto propagate = [&] {
    // Copies and phis that merge one value: their result is that value.
    for (bool changed = true; changed;) {
      changed = false;
      for (SsaBlock& blk : ssa.blocks) {
        if (!blk.reachable) continue;
        for (SsaPhi& phi : blk.phis) {
          if (phi.dead) continue;
          Val only = kNoVal;
          bool single = true;
          for (Val a : phi.args) {
            a = find(a);
            if (a == phi.dst || a == only) continue;
            if (only != kNoVal) single = false;
            only = a;
          }
          if (single && only != kNoVal && same_type(phi.dst, only)) {
            repl[phi.dst] = only;
            phi.dead = true;
            changed = true;
          }
        }
        for (SsaInstr& si : blk.instrs) {
          if (si.dead || si.in.op != Op::Mov) continue;
          const Val src = find(si.a);
          if (src == si.dst || !same_type(si.dst, src)) continue;
          repl[si.dst] = src;
          si.dead = true;
          changed = true;
        }
      }
    }
    for (SsaBlock& blk : ssa.blocks) {
      for (auto& e : blk.osr_in) e.second = find(e.second);
      for (SsaPhi& phi : blk.phis)
        for (Val& a : phi.args) a = find(a);
      for (SsaInstr& si : blk.instrs) {
        for (int k = 0; k < 3; ++k)
          if (val_field(si, k) != kNoVal) val_field(si, k) = find(val_field(si, k));
        for (Val& a : si.args) a = find(a);
      }
    }
  };
  propagate();
  for (bool again = true; again;) {
    again = fold_constants(ssa);
    again |= fold_branches(ssa);
    if (again) propagate();
  }

  // Local value numbering. The first load stays in place, including its traps.
  // Never introduce a live-in at an OSR entry. Propagation also updates osr_in.
  //
  // A `field.store` of a resolved field does not end the epoch: it only invalidates loads of that same field
  // (whatever the object, since two registers may name one object), and makes its value the one a later load of the
  // field of the same object returns (store-to-load forwarding). Array elements and other fields are not touched
  // by it. Calls, allocations, array stores and the like still end the epoch.
  using Key = std::tuple<Op, uint8_t, uint8_t, Val, Val, int64_t, uint64_t>;
  struct Stored {
    Val value;
    uint32_t epoch, field_epoch;
    TypeKind type;
  };
  //
  // The tables carry over from a block to the blocks it dominates that have it as their only predecessor (the
  // straight lines inlining leaves behind, and the arms of a branch): what held at the end of the block holds
  // at their start. Merge points (loop headers among them) start empty.
  struct State {
    std::map<Key, Val> available;
    std::map<std::pair<Val, int64_t>, Stored> stored;
    std::map<int64_t, uint32_t> field_epoch;
    uint32_t epoch = 0;
  };
  bool reused = false;
  auto field_id = [&](const Instr& in) -> std::optional<int64_t> {
    const MemberRef& m = fn.members[static_cast<std::size_t>(in.imm)];
    if (m.class_index == kUnresolved || m.field_index == kUnresolved) return std::nullopt;
    return (static_cast<int64_t>(m.class_index) << 32) | m.field_index;
  };
  // The object a reference value is, looking through copies that only change the static type (the receiver of an
  // inlined trait method is the allocation, seen as the trait).
  auto object_of = [&](Val v) {
    v = find(v);
    for (;;) {
      const SsaValue& sv = ssa.values[v];
      if (sv.def != SsaValue::Def::Instr) return v;
      const SsaInstr& def = ssa.blocks[sv.block].instrs[sv.index];
      if (def.dead || def.in.op != Op::Mov || !fn.regs[sv.reg].type.is_ref() ||
          !fn.regs[ssa.values[def.a].reg].type.is_ref())
        return v;
      v = find(def.a);
    }
  };
  auto number = [&](SsaBlock& blk, State& st) {
    auto& available = st.available;
    auto& stored = st.stored;
    auto& field_epoch = st.field_epoch;
    uint32_t& epoch = st.epoch;
    for (SsaInstr& si : blk.instrs) {
      if (si.dead) continue;
      const Instr& in = si.in;
      if (!is_t_op(in) && op_info(in).family == Family::FieldStore) {
        const std::optional<int64_t> fid = field_id(in);
        if (!fid) {
          ++epoch;
        } else {
          const uint32_t fe = ++field_epoch[*fid];
          stored[{object_of(si.a), *fid}] = Stored{find(si.c), epoch, fe, op_info(in).type};
        }
        continue;
      }
      if (in.op == Op::FieldLoad) {
        const std::optional<int64_t> fid = field_id(in);
        if (fid) {
          auto it = stored.find({object_of(si.a), *fid});
          if (it != stored.end() && it->second.epoch == epoch && it->second.field_epoch == field_epoch[*fid] &&
              it->second.type == op_info(in).type && same_type(si.dst, find(it->second.value))) {
            repl[si.dst] = find(it->second.value);
            si.dead = true;
            reused = true;
            ++ssa.reused_loads;
            continue;
          }
        }
      }
      // Jumps, branches and returns read and write no memory; they end a block, not what is known about it.
      if (!is_t_op(in)) {
        const Shape shape = op_info(in).shape;
        if (shape == Shape::Jmp || shape == Shape::Br || shape == Shape::Switch || shape == Shape::Ret) continue;
      }
      const Effect effect = effect_of(ssa, in);
      if (effect == Effect::Barrier) {
        ++epoch;
        continue;
      }
      // Constants and type-changing moves are cheap and can carry extra operands.
      if (effect == Effect::Pure && op_info(in).shape != Shape::Binary) continue;
      const Val a = find(si.a), b = si.b == kNoVal ? kNoVal : find(si.b);
      int64_t operand = ssa.const_value(in);
      uint32_t load_field_epoch = 0;
      if (in.op == Op::FieldLoad) {
        // Separate occurrences may have different member table indices.
        const std::optional<int64_t> fid = field_id(in);
        if (!fid) continue;
        operand = *fid;
        load_field_epoch = field_epoch[*fid];
      }
      const Key key{in.op, in.mod, in.flags, a, b, operand,
                    effect == Effect::Read ? (static_cast<uint64_t>(epoch) << 32) | load_field_epoch : 0};
      auto [it, fresh] = available.emplace(key, si.dst);
      if (fresh || !same_type(si.dst, it->second)) continue;
      repl[si.dst] = it->second;
      si.dead = true;
      reused = true;
      if (effect == Effect::Pure) ++ssa.reused_exprs;
      else ++ssa.reused_loads;
    }
  };
  {
    std::vector<std::vector<uint32_t>> children(ssa.blocks.size());
    for (uint32_t bi = 1; bi < ssa.blocks.size(); ++bi)
      if (ssa.blocks[bi].reachable) children[ssa.blocks[bi].idom].push_back(bi);
    std::vector<std::pair<uint32_t, State>> work;
    work.emplace_back(0, State{});
    while (!work.empty()) {
      auto [bi, st] = std::move(work.back());
      work.pop_back();
      SsaBlock& blk = ssa.blocks[bi];
      if (!blk.reachable) continue;
      number(blk, st);
      for (uint32_t c : children[bi]) {
        const SsaBlock& child = ssa.blocks[c];
        // `is_header` only says that a jump to the block goes to a lower index, which inlining does to plain
        // straight lines; a loop header has the loop's back edge as a second predecessor.
        const bool continues = child.preds.size() == 1 && child.preds[0] == bi;
        work.emplace_back(c, continues ? st : State{});
      }
    }
  }
  if (reused) {
    propagate();
    // A forwarded constant (`x = 10; ...; x * 2`) folds like any other.
    for (bool again = true; again;) {
      again = fold_constants(ssa);
      again |= fold_branches(ssa);
      if (again) propagate();
    }
  }

  // Dead code: a value nobody reads, from an instruction that has no other effect.
  std::vector<uint32_t> uses(ssa.values.size(), 0);
  auto count = [&](const SsaBlock& blk, int delta) {
    for (const SsaPhi& phi : blk.phis)
      if (!phi.dead)
        for (Val a : phi.args) uses[a] += static_cast<uint32_t>(delta);
    for (const SsaInstr& si : blk.instrs) {
      if (si.dead) continue;
      for (int k = 0; k < 3; ++k)
        if (val_field(si, k) != kNoVal) uses[val_field(si, k)] += static_cast<uint32_t>(delta);
      for (Val a : si.args) uses[a] += static_cast<uint32_t>(delta);
    }
  };
  for (const SsaBlock& blk : ssa.blocks)
    if (blk.reachable) count(blk, 1);
  for (bool changed = true; changed;) {
    changed = false;
    for (SsaBlock& blk : ssa.blocks) {
      if (!blk.reachable) continue;
      for (SsaPhi& phi : blk.phis) {
        if (phi.dead || uses[phi.dst] != 0) continue;
        phi.dead = true;
        for (Val a : phi.args) --uses[a];
        changed = true;
      }
      for (SsaInstr& si : blk.instrs) {
        if (si.dead || si.dst == kNoVal || uses[si.dst] != 0 || !is_pure(ssa, si.in)) continue;
        si.dead = true;
        for (int k = 0; k < 3; ++k)
          if (val_field(si, k) != kNoVal) --uses[val_field(si, k)];
        for (Val a : si.args) --uses[a];
        changed = true;
      }
    }
  }

  // Put a comparison next to its branch before register assignment. Only
  // cross independent pure instructions, so call/guard positions stay fixed.
  for (SsaBlock& blk : ssa.blocks) {
    if (!blk.reachable || blk.instrs.back().in.op != Op::Br) continue;
    auto& code = blk.instrs;
    const Val cond = code.back().a;
    const auto& def = ssa.values[cond];
    if (def.def != SsaValue::Def::Instr || &ssa.blocks[def.block] != &blk ||
        !is_compare(op_info(code[def.index].in).family)) continue;
    const auto first = code.begin() + def.index;
    const auto branch = code.end() - 1;
    if (first + 1 == branch || !std::all_of(first + 1, branch, [&](const SsaInstr& si) {
          return si.dead || (is_pure(ssa, si.in) && si.a != cond && si.b != cond && si.c != cond);
        })) continue;
    std::rotate(first, first + 1, branch);
    for (auto it = first; it != branch; ++it)
      if (!it->dead) ssa.values[it->dst].index = static_cast<uint32_t>(it - code.begin());
  }
}

namespace {

// Facts that hold on the edge into a block that has one predecessor ending in `br cond`: the comparison
// `x rel y` of an i32 compare is true there (or false, negated). `y` is a value or an immediate.
struct Fact {
  Family rel;
  Val x;
  Val y;  // kNoVal: `imm`
  int64_t imm;
};

Family negate(Family f) {
  switch (f) {
    case Family::Lt: return Family::Ge;
    case Family::Le: return Family::Gt;
    case Family::Gt: return Family::Le;
    case Family::Ge: return Family::Lt;
    case Family::Eq: return Family::Ne;
    default: return Family::Eq;
  }
}

Family mirror(Family f) {
  switch (f) {
    case Family::Lt: return Family::Gt;
    case Family::Le: return Family::Ge;
    case Family::Gt: return Family::Lt;
    case Family::Ge: return Family::Le;
    default: return f;
  }
}

class CheckEliminator {
 public:
  explicit CheckEliminator(Ssa& s) : ssa_(s) {}

  uint32_t run() {
    const std::size_t nb = ssa_.blocks.size();
    if (nb == 0 || nb > 2000) return 0;
    children_.assign(nb, {});
    for (uint32_t bi = 1; bi < nb; ++bi)
      if (ssa_.blocks[bi].reachable) children_[ssa_.blocks[bi].idom].push_back(bi);
    own_.assign(nb, {});
    for (uint32_t bi = 0; bi < nb; ++bi) collect_edge_facts(bi);
    nonnull_.assign(ssa_.values.size(), 0);
    // Walk the dominator tree; what was seen in a block holds in every block it dominates.
    struct Frame {
      uint32_t block;
      std::size_t next;
      std::size_t nn_mark, seen_mark;
    };
    std::vector<Frame> walk;
    auto enter = [&](uint32_t bi) {
      walk.push_back({bi, 0, nn_log_.size(), seen_.size()});
      visit(bi);
    };
    enter(0);
    while (!walk.empty()) {
      Frame& f = walk.back();
      if (f.next < children_[f.block].size()) {
        enter(children_[f.block][f.next++]);
      } else {
        while (nn_log_.size() > f.nn_mark) nonnull_[nn_log_.back()] = 0, nn_log_.pop_back();
        seen_.resize(f.seen_mark);
        walk.pop_back();
      }
    }
    return elided_;
  }

 private:
  struct Seen {
    Val arr;
    Val idx;  // kNoVal: `imm`
    int64_t imm;
  };

  Ssa& ssa_;
  std::vector<std::vector<uint32_t>> children_;
  std::vector<std::vector<Fact>> own_;  // per block: facts of its single in-edge
  std::vector<uint8_t> nonnull_;
  std::vector<Val> nn_log_;
  std::vector<Seen> seen_;
  std::unordered_map<Val, int> nonneg_state_;       // 1: being decided (assumed), 2: yes, 3: no
  int deciding_ = 0;                                 // phis currently in state 1 (assumptions active)
  std::unordered_map<Val, Val> bounded_cache_;       // header phi -> array its value stays below the length of
  std::unordered_set<Val> positive_counters_;
  uint32_t elided_ = 0;

  const SsaInstr* instr_of(Val v) const {
    const SsaValue& sv = ssa_.values[v];
    if (sv.def != SsaValue::Def::Instr) return nullptr;
    return &ssa_.blocks[sv.block].instrs[sv.index];
  }
  bool konst(Val v, int64_t& k) const {
    const SsaInstr* si = instr_of(v);
    if (!si || si->in.op != Op::ConstI32) return false;
    k = static_cast<int32_t>(static_cast<uint32_t>(si->in.imm));
    return true;
  }
  // The array (or the object with an inline array) whose length `n` is, or kNoVal.
  Val len_of(Val n) const {
    const SsaInstr* si = instr_of(n);
    return si && (si->in.op == Op::ArrayLen || si->in.op == Op::FieldArrayLen) ? si->a : kNoVal;
  }
  // `u` is `n - 1`: returns n, or kNoVal.
  Val minus_one_of(Val u) const {
    const SsaInstr* si = instr_of(u);
    if (!si || si->in.op != Op::Sub || si->in.mod != static_cast<uint8_t>(TypeKind::I32)) return kNoVal;
    int64_t k;
    if (si->in.imm_b()) return si->in.imm == 1 ? si->a : kNoVal;
    return konst(si->b, k) && k == 1 ? si->a : kNoVal;
  }
  bool dominates(uint32_t a, uint32_t b) const {
    for (uint32_t x = b;; x = ssa_.blocks[x].idom) {
      if (x == a) return true;
      if (x == 0) return false;
    }
  }

  void collect_edge_facts(uint32_t bi) {
    const SsaBlock& blk = ssa_.blocks[bi];
    if (!blk.reachable || blk.preds.size() != 1) return;
    const SsaBlock& pred = ssa_.blocks[blk.preds[0]];
    if (pred.instrs.empty()) return;
    const SsaInstr& br = pred.instrs.back();
    if (br.in.op != Op::Br || br.in.b == br.in.c || br.a == kNoVal) return;
    const SsaInstr* cmp = instr_of(br.a);
    if (!cmp || cmp->dead) return;
    const OpInfo& info = op_info(cmp->in);
    if (info.shape != Shape::Binary || !is_compare(info.family) || info.type != TypeKind::I32) return;
    Family rel = info.family;
    if (bi != br.in.b) rel = negate(rel);
    Fact f{rel, cmp->a, kNoVal, 0};
    int64_t k;
    if (cmp->in.imm_b()) f.imm = static_cast<int32_t>(static_cast<uint32_t>(cmp->in.imm));
    else if (konst(cmp->b, k)) f.imm = k;
    else f.y = cmp->b;
    own_[bi].push_back(f);
    if (f.y != kNoVal) own_[bi].push_back({mirror(rel), f.y, f.x, 0});
  }

  template <typename F>
  void facts_at(uint32_t bi, F&& f) const {
    for (uint32_t x = bi;; x = ssa_.blocks[x].idom) {
      for (const Fact& fact : own_[x]) f(fact);
      if (x == 0) break;
    }
  }

  // Is x >= 0 where it is used in block `at`?
  bool nonneg(Val v, uint32_t at, int depth = 0) {
    if (depth > 6) return false;
    int64_t k;
    if (konst(v, k)) return k >= 0;
    bool yes = false;
    facts_at(at, [&](const Fact& f) {
      if (f.x != v || f.y != kNoVal) return;
      if ((f.rel == Family::Ge && f.imm >= 0) || (f.rel == Family::Gt && f.imm >= -1) || (f.rel == Family::Eq && f.imm >= 0))
        yes = true;
    });
    if (yes) return true;
    const SsaValue& sv = ssa_.values[v];
    if (sv.def == SsaValue::Def::Instr) {
      const SsaInstr& si = ssa_.blocks[sv.block].instrs[sv.index];
      if (si.in.op == Op::And && si.in.mod == static_cast<uint8_t>(TypeKind::I32))
        return si.in.imm_b() && si.in.imm >= 0;
      if (si.in.op == Op::Ushr && si.in.mod == static_cast<uint8_t>(TypeKind::I32))
        return si.in.imm_b() && (si.in.imm & 31) > 0;
      return si.in.op == Op::ArrayLen || si.in.op == Op::FieldArrayLen;
    }
    if (sv.def == SsaValue::Def::Phi) return nonneg_phi(v, depth);
    return false;
  }

  // x is a header phi of a loop: its other arguments are >= 0 and the argument from the loop is `x + 1`
  // where that cannot overflow (x is below something, or bounded by the counted loop pattern).
  bool nonneg_phi(Val p, int depth) {
    auto it = nonneg_state_.find(p);
    if (it != nonneg_state_.end()) return it->second != 3;
    nonneg_state_[p] = 1;
    ++deciding_;
    const SsaValue& sv = ssa_.values[p];
    const SsaBlock& blk = ssa_.blocks[sv.block];
    const SsaPhi& phi = blk.phis[sv.index];
    bool ok = true;
    for (std::size_t k = 0; ok && k < phi.args.size(); ++k) {
      const Val arg = phi.args[k];
      const uint32_t pred = blk.preds[k];
      if (arg == p) continue;
      if (nonneg(arg, pred, depth + 1)) continue;
      const SsaInstr* add = instr_of(arg);
      int64_t c;
      const bool plus_one = add && add->in.op == Op::Add &&
                            add->in.mod == static_cast<uint8_t>(TypeKind::I32) && add->a == p &&
                            (add->in.imm_b() ? add->in.imm == 1 : (add->b != kNoVal && konst(add->b, c) && c == 1));
      if (plus_one) {
        const uint32_t at = ssa_.values[arg].block;
        bool below = bounded_phi(p) != kNoVal;
        facts_at(at, [&](const Fact& f) { below |= f.x == p && f.rel == Family::Lt; });
        if (below) continue;
      }
      ok = false;
    }
    --deciding_;
    // A phi decided while another phi is still an unproved assumption must not
    // keep that result: the outer phi may fail, leaving this cached "yes" stale.
    if (deciding_ == 0) nonneg_state_[p] = ok ? 2 : 3;
    else nonneg_state_.erase(p);
    return ok;
  }

  // The counted loop `for (i in a..<n)` the front end emits: header phi i = (init, i + 1), the
  // increment is only reached when `i != last` (last = len - 1), and init < len on entry. Then
  // i <= len - 1 wherever i is visible. Returns the array, or kNoVal.
  Val bounded_phi(Val p) {
    if (auto it = bounded_cache_.find(p); it != bounded_cache_.end()) return it->second;
    bounded_cache_[p] = kNoVal;
    const SsaValue& sv = ssa_.values[p];
    if (sv.def != SsaValue::Def::Phi) return kNoVal;
    const uint32_t h = sv.block;
    const SsaBlock& blk = ssa_.blocks[h];
    if (blk.preds.size() != 2) return kNoVal;
    const SsaPhi& phi = blk.phis[sv.index];
    const int latch = dominates(h, blk.preds[0]) ? 0 : dominates(h, blk.preds[1]) ? 1 : -1;
    if (latch < 0 || dominates(h, blk.preds[1 - latch])) return kNoVal;
    const Val init = phi.args[1 - latch], next = phi.args[latch];
    const uint32_t pre = blk.preds[1 - latch];
    const SsaInstr* add = instr_of(next);
    int64_t c;
    if (!add || add->in.op != Op::Add || add->in.mod != static_cast<uint8_t>(TypeKind::I32) || add->a != p ||
        !(add->in.imm_b() ? add->in.imm == 1 : (add->b != kNoVal && konst(add->b, c) && c == 1)))
      return kNoVal;
    const uint32_t inc = ssa_.values[next].block;
    if (!nonneg(init, pre)) return kNoVal;
    Val result = kNoVal;
    facts_at(inc, [&](const Fact& f) {
      if (result != kNoVal || f.x != p || f.rel != Family::Ne || f.y == kNoVal) return;
      const Val last = f.y, n = minus_one_of(last), arr = n == kNoVal ? kNoVal : len_of(n);
      if (arr == kNoVal) return;
      bool entered = false;  // init < len on the way in
      facts_at(pre, [&](const Fact& g) { entered |= g.x == init && g.rel == Family::Lt && g.y == n; });
      if (entered) result = arr;
    });
    // This counter only increments under the no-wrap proof above.
    int64_t start;
    if (result != kNoVal && konst(init, start) && start > 0) positive_counters_.insert(p);
    bounded_cache_[p] = result;
    return result;
  }

  // Is idx < len(arr) where it is used in block `at`?
  bool below_length(Val idx, Val arr, uint32_t at) {
    bool yes = false;
    facts_at(at, [&](const Fact& f) {
      if (f.x != idx || f.y == kNoVal) return;
      if (f.rel == Family::Lt && len_of(f.y) == arr) yes = true;
      if (f.rel == Family::Le) {
        const Val n = minus_one_of(f.y);
        if (n != kNoVal && len_of(n) == arr) yes = true;
      }
    });
    if (yes) return true;
    return ssa_.values[idx].def == SsaValue::Def::Phi && bounded_phi(idx) == arr;
  }

  // For a[i - 1], require a strictly positive i before using i < len.
  // Nonnegative alone would incorrectly accept the first iteration at zero.
  bool previous_in_bounds(Val idx, Val arr, uint32_t at) {
    const Val i = minus_one_of(idx);
    if (i == kNoVal || !below_length(i, arr, at)) return false;
    if (positive_counters_.contains(i)) return true;
    bool positive = false;
    facts_at(at, [&](const Fact& f) {
      if (f.x != i || f.y != kNoVal) return;
      if ((f.rel == Family::Gt && f.imm >= 0) || (f.rel == Family::Ge && f.imm >= 1)) positive = true;
    });
    return positive;
  }

  void mark_nonnull(Val v) {
    if (!nonnull_[v]) {
      nonnull_[v] = 1;
      nn_log_.push_back(v);
    }
  }

  void visit(uint32_t bi) {
    SsaBlock& blk = ssa_.blocks[bi];
    for (SsaInstr& si : blk.instrs) {
      if (si.dead) continue;
      const OpInfo& info = op_info(si.in);
      const Family fam = info.family;
      if (plain_call(si.in.op) == Op::CallIface && !si.args.empty()) {  // the receiver
        if (nonnull_[si.args[0]]) {
          si.in.flags |= kNonNull;
          ++elided_;
        }
        mark_nonnull(si.args[0]);
      }
      if (si.dst != kNoVal && (si.in.op == Op::New || si.in.op == Op::NewInline || si.in.op == Op::ConstStr || si.in.op == Op::ConstObj ||
                             si.in.op == Op::ConstEntries || fam == Family::ArrayNew))
        mark_nonnull(si.dst);
      const bool array_op = fam == Family::ArrayLoad || fam == Family::ArrayStore;
      const bool field_op = fam == Family::FieldLoad || fam == Family::FieldStore;
      if (is_t_op(si.in) || !(array_op || field_op || si.in.op == Op::ArrayLen || si.in.op == Op::FieldArrayLen ||
                              si.in.op == Op::StringLen)) continue;
      if (nonnull_[si.a]) {
        si.in.flags |= kNonNull;
        ++elided_;
      }
      mark_nonnull(si.a);
      if (!array_op) continue;
      Seen key{si.a, kNoVal, 0};
      if (si.in.imm_b()) key.imm = si.in.imm;
      else key.idx = si.b;
      bool proven = false;
      for (const Seen& s : seen_) {
        if (s.arr != key.arr || s.idx != key.idx) continue;
        // A successful access at a larger constant proves every smaller
        // nonnegative constant safe. Never move a trap to an earlier access.
        if (s.imm == key.imm || (key.idx == kNoVal && key.imm >= 0 && key.imm < s.imm)) {
          proven = true;
          break;
        }
      }
      if (!proven && key.idx != kNoVal)
        proven = (nonneg(key.idx, bi) && below_length(key.idx, key.arr, bi)) || previous_in_bounds(key.idx, key.arr, bi);
      if (proven) {
        si.in.flags |= kInBounds;
        ++elided_;
      }
      seen_.push_back(key);
    }
  }
};

}  // namespace

uint32_t elide_checks(Ssa& ssa) { return CheckEliminator(ssa).run(); }

std::string print_ssa(const Ssa& ssa) {
  std::string s;
  auto v = [](Val x) { return x == kNoVal ? std::string("_") : std::format("v{}", x); };
  for (std::size_t bi = 0; bi < ssa.blocks.size(); ++bi) {
    const SsaBlock& blk = ssa.blocks[bi];
    if (!blk.reachable) continue;
    s += std::format("{}:\n", ssa.fn->blocks[bi].label);
    for (const SsaPhi& phi : blk.phis) {
      if (phi.dead) continue;
      s += std::format("  {} = phi", v(phi.dst));
      for (std::size_t k = 0; k < phi.args.size(); ++k)
        s += std::format("{} [{}] {}", k ? "," : "", ssa.fn->blocks[blk.preds[k]].label, v(phi.args[k]));
      s += "\n";
    }
    for (const SsaInstr& si : blk.instrs) {
      if (si.dead) continue;
      s += "  ";
      if (si.dst != kNoVal) s += v(si.dst) + " = ";
      s += std::string(op_name(si.in));
      if (si.err != kNoVal) s += " err=" + v(si.err);
      for (Val x : {si.a, si.b, si.c})
        if (x != kNoVal) s += " " + v(x);
      if (!si.args.empty()) {
        s += " (";
        for (std::size_t k = 0; k < si.args.size(); ++k) s += (k ? ", " : "") + v(si.args[k]);
        s += ")";
      }
      s += "\n";
    }
  }
  return s;
}

namespace {

// A fallible call writes its result on the ok edge and its error on the other, and SSA wants a block for
// each of those definitions: the call first writes fresh registers, which a block on each edge moves on.
// Null if the body grows too big for that.
std::unique_ptr<Function> split_try_edges(const Function& fn, std::span<const std::span<const Instr>> code,
                                          std::vector<Reg>& stands_for) {
  auto split = std::make_unique<Function>(fn);
  for (std::size_t bi = 0; bi < code.size(); ++bi) split->blocks[bi].instrs.assign(code[bi].begin(), code[bi].end());
  std::vector<uint8_t> seen(fn.calls.size(), 0);
  for (std::size_t bi = 0; bi < code.size(); ++bi) {
    Instr call = split->blocks[bi].instrs.back();
    if (!is_try_call(call.op)) continue;
    const auto index = static_cast<std::size_t>(call.imm);
    if (seen[index]++ || split->blocks.size() + 2 >= kMaxBlocks - 1 || split->regs.size() + 2 >= kMaxRegs - 1)
      return nullptr;
    CallInfo ci = split->calls[index];
    auto edge = [&](Reg& reg, BlockId& to, const char* suffix) {
      Block eb;
      eb.label = std::format("{}.{}", fn.blocks[bi].label, suffix);
      const SourceMark at = fn.blocks[bi].position(code[bi].size() - 1);
      if (reg != kNoReg) {
        const auto fresh = static_cast<Reg>(split->regs.size());
        split->regs.push_back({std::format("{}.{}", fn.regs[reg].name, suffix), fn.regs[reg].type});
        stands_for.push_back(reg);
        Instr mv;
        mv.op = Op::Mov;
        mv.dst = reg;
        mv.a = fresh;
        eb.append(mv, at);
        reg = fresh;
      }
      Instr jmp;
      jmp.op = Op::Jmp;
      jmp.b = static_cast<uint16_t>(to);
      eb.append(jmp, at);
      to = static_cast<BlockId>(split->blocks.size());
      split->blocks.push_back(std::move(eb));
    };
    edge(call.dst, ci.ok_block, "ok");
    edge(ci.err_reg, ci.err_block, "err");
    split->calls[index] = std::move(ci);
    split->blocks[bi].instrs.back() = call;
  }
  return split;
}

// Find innermost natural loops with a dedicated preheader. Keep the original
// CFG and instruction positions for profile/deopt mapping: leave dead copies
// behind and insert new definitions immediately before the preheader jump.
using Invariants = std::unordered_map<uint32_t, std::vector<Instr>>;

Invariants hoist_invariants(Ssa& ssa, std::size_t origin_regs) {
  Invariants recipes;
  for (uint32_t h = 0; h < ssa.blocks.size(); ++h) {
    SsaBlock& head = ssa.blocks[h];
    if (!head.reachable || !head.is_header) continue;
    // Inline-only registers have no slot in the origin. Reserve those indices
    // for the temporary results appended by restore_invariants.
    std::erase_if(head.osr_in, [&](const auto& pair) { return pair.first >= origin_regs; });
    if (head.preds.size() != 2) continue;
    const uint32_t pre = head.idom;
    if (pre == h || (head.preds[0] != pre && head.preds[1] != pre)) continue;
    auto& prefix = ssa.blocks[pre].instrs;
    if (prefix.back().in.op != Op::Jmp) continue;
    const uint32_t latch = head.preds[head.preds[0] == pre ? 1 : 0];
    uint32_t dom = latch;
    while (dom != h && dom != 0) dom = ssa.blocks[dom].idom;
    if (dom != h) continue;

    std::vector<uint32_t> loop{h};
    std::unordered_set<uint32_t> inside{h};
    if (latch != h) {
      loop.push_back(latch);
      inside.insert(latch);
    }
    bool nested = false, stable = true;
    for (std::size_t i = 0; i < loop.size(); ++i) {
      const auto& block = ssa.blocks[loop[i]];
      if (i != 0) {
        if (block.is_header) {
          nested = true;
          break;
        }
        for (uint32_t p : block.preds)
          if (inside.insert(p).second) loop.push_back(p);
      }
      for (const auto& si : block.instrs)
        if (!si.dead && si.in.op != Op::Br && si.in.op != Op::Jmp && effect_of(ssa, si.in) == Effect::Barrier)
          stable = false;
    }
    if (nested) continue;

    // Even a zero-trip loop executes its preheader. Only move reads whose
    // receiver was allocated or successfully dereferenced before the loop.
    std::unordered_set<Val> nonnull;
    for (const auto& si : prefix) {
      if (si.dead) continue;
      const Family f = op_info(si.in).family;
      if (si.in.op == Op::ArrayLen || si.in.op == Op::FieldArrayLen || si.in.op == Op::StringLen ||
          f == Family::FieldLoad || f == Family::FieldStore || f == Family::ArrayLoad || f == Family::ArrayStore)
        nonnull.insert(si.a);
    }
    // Only use values also available on entry from the unoptimized frame.
    std::unordered_map<Val, Reg> slot;
    for (auto [r, v] : head.osr_in) {
      const auto& def = ssa.values[v];
      if (inside.contains(def.block)) continue;
      slot[v] = r;
      if (def.def == SsaValue::Def::Instr) {
        const Instr& in = ssa.blocks[def.block].instrs[def.index].in;
        if (in.op == Op::New || in.op == Op::NewInline || op_info(in).family == Family::ArrayNew) nonnull.insert(v);
      }
    }
    std::vector<Instr> replay;
    std::vector<SsaInstr> moved;
    // Reverse the predecessor walk so producers usually precede consumers.
    std::reverse(loop.begin() + 1, loop.end());
    for (uint32_t bi : loop) {
      for (auto& si : ssa.blocks[bi].instrs) {
        if (si.dead || si.dst == kNoVal || !slot.contains(si.a) || origin_regs + moved.size() >= kNoReg) continue;
        const Instr& in = si.in;
        const OpInfo& info = op_info(in);
        const bool integer = info.type == TypeKind::I32 || info.type == TypeKind::I64;
        if (in.op == Op::ArrayLen || in.op == Op::FieldArrayLen || (stable && in.op == Op::FieldLoad && integer)) {
          if (!nonnull.contains(si.a)) continue;
        } else if (!integer || info.shape != Shape::Binary || !is_arithmetic(info.family) ||
                   !is_pure(ssa, in) || (!in.imm_b() && !slot.contains(si.b))) {
          continue;
        }
        Instr op = in;
        op.a = slot.at(si.a);
        if (si.b != kNoVal) op.b = slot.at(si.b);
        op.dst = static_cast<Reg>(origin_regs + moved.size());
        slot[si.dst] = op.dst;
        replay.push_back(op);
        head.osr_in.emplace_back(op.dst, si.dst);
        auto& def = ssa.values[si.dst];
        def.block = pre;
        def.index = static_cast<uint32_t>(prefix.size() - 1 + moved.size());
        moved.push_back(si);
        si.dead = true;
      }
    }
    if (moved.empty()) continue;
    prefix.insert(prefix.end() - 1, moved.begin(), moved.end());
    recipes.emplace(h, std::move(replay));
  }
  return recipes;
}

}  // namespace

bool restore_invariants(const FnBody& view, uint32_t header, std::vector<uint64_t>& slots) {
  auto it = view.osr_invariants.find(header);
  if (it == view.osr_invariants.end()) return true;
  for (const Instr& op : it->second) {
    const uint64_t a = slots[op.a];
    const OpInfo& info = op_info(op);
    if (op.op == Op::ArrayLen || op.op == Op::FieldArrayLen || op.op == Op::FieldLoad) {
      if (!a) return false;
      const auto* obj = reinterpret_cast<const Object*>(a);
      uint32_t offset;
      if (op.op == Op::ArrayLen) offset = kOffArrayLengthField;
      else if (op.op == Op::FieldArrayLen) offset = view.origin->reg_mt.at(op.a)->inline_len_off;
      else offset = view.member_offset[static_cast<std::size_t>(op.imm)];
      slots.push_back(info.type == TypeKind::I64 ? obj->load<uint64_t>(offset) : obj->load<uint32_t>(offset));
    } else {
      const int64_t b = op.imm_b() ? view.fn->const_value(op) : static_cast<int64_t>(slots[op.b]);
      int64_t out;
      if (!eval_binary(info.type, info.family, static_cast<int64_t>(a), b, out)) return false;
      slots.push_back(info.type == TypeKind::I32 ? static_cast<uint32_t>(out) : static_cast<uint64_t>(out));
    }
  }
  return true;
}

std::optional<Inlined> ssa_view(const FnBody& b, const uint8_t* immortal_ready) {
  const Function& given = *b.fn;
  // See inline_calls(): struct and byref registers cannot be renamed. A handler reads registers by name, from
  // their slots, after an exceptional edge that SSA does not have: such a body keeps its registers.
  if (given.is_extern() || given.blocks.empty() || b.has_wide() || !given.handlers.empty()) return std::nullopt;
  std::vector<std::span<const Instr>> code;
  for (std::size_t bi = 0; bi < given.blocks.size(); ++bi)
    code.emplace_back(b.block_start[bi], given.blocks[bi].instrs.size());
  std::unique_ptr<Function> split;
  std::vector<Reg> stands_for;  // per register `split` adds: the one it holds a value for
  if (std::any_of(code.begin(), code.end(), [](auto c) { return is_try_call(c.back().op); })) {
    split = split_try_edges(given, code, stands_for);
    if (!split) return std::nullopt;
    code.clear();
    for (const Block& blk : split->blocks) code.emplace_back(blk.instrs);
  }
  const Function& fn = split ? *split : given;
  const std::size_t nb = fn.blocks.size();
  auto base_of = [&](Reg r) -> Reg { return r < given.regs.size() ? r : stands_for[r - given.regs.size()]; };
  std::optional<Ssa> built = build_ssa(fn, code);
  if (!built) return std::nullopt;
  Ssa& ssa = *built;
  if (!verify_ssa(ssa).empty()) return std::nullopt;
  ssa.immortal_ready = immortal_ready;
  optimize_ssa(ssa);
  const std::size_t origin_regs = (b.origin ? b.origin : &b)->fn->regs.size();
  auto invariants = hoist_invariants(ssa, origin_regs);
  if (!verify_ssa(ssa).empty()) return std::nullopt;
  const uint32_t elided = elide_checks(ssa);

  // Registers. The parameters keep theirs: the caller writes the arguments there. Other values
  // share a register when they are never live together and their registers have the same type.
  std::vector<RegInfo> regs(fn.regs.begin(), fn.regs.begin() + fn.num_params);
  std::vector<Reg> reg_origin;  // per new register: the IR register it stands for
  for (Reg r = 0; r < fn.num_params; ++r) reg_origin.push_back(r);
  std::vector<Reg> reg_of(ssa.values.size(), kNoReg);
  std::vector<Bits> entry_live;  // per block: the values live right after its phis (only when registers are shared)
  auto new_reg = [&](Reg origin, const std::string& name) -> bool {
    if (regs.size() >= kMaxRegs - 1) return false;
    regs.push_back({name, fn.regs[origin].type});
    reg_origin.push_back(origin);
    return true;
  };
  {
    const std::size_t nv = ssa.values.size(), nw = (nv + 63) / 64;
    const bool share = nv <= kShareLimit;
    auto bits = [&](std::size_t n) { return std::vector<Bits>(n, Bits(nw, 0)); };

    // Which values are read, and which are related by a copy or a phi (they want one register).
    std::vector<uint8_t> used(nv, 0);
    std::vector<std::vector<Val>> affinity(nv);
    for (const SsaBlock& blk : ssa.blocks) {
      if (!blk.reachable) continue;
      for (const SsaPhi& phi : blk.phis) {
        if (phi.dead) continue;
        for (Val a : phi.args) {
          used[a] = 1;
          affinity[phi.dst].push_back(a);
          affinity[a].push_back(phi.dst);
        }
      }
      for (const SsaInstr& si : blk.instrs) {
        if (si.dead) continue;
        for (int k = 0; k < 3; ++k)
          if (val_field(si, k) != kNoVal) used[val_field(si, k)] = 1;
        for (Val a : si.args) used[a] = 1;
        if (si.in.op == Op::Mov && si.dst != kNoVal) {
          affinity[si.dst].push_back(si.a);
          affinity[si.a].push_back(si.dst);
        }
      }
    }

    // Interference: values live at the same time.
    std::vector<Bits> interferes = share ? bits(nv) : std::vector<Bits>{};
    if (share) {
      const std::size_t nb2 = ssa.blocks.size();
      std::vector<Bits> gen = bits(nb2), kill = bits(nb2), phi_out = bits(nb2), live_in = bits(nb2);
      std::vector<uint32_t> rpo;
      for (uint32_t bi = 0; bi < nb2; ++bi)
        if (ssa.blocks[bi].reachable) rpo.push_back(bi);
      for (uint32_t bi : rpo) {
        const SsaBlock& blk = ssa.blocks[bi];
        for (const SsaPhi& phi : blk.phis) {
          if (phi.dead) continue;
          bit_set(kill[bi], phi.dst);
          for (std::size_t k = 0; k < phi.args.size(); ++k) bit_set(phi_out[blk.preds[k]], phi.args[k]);
        }
        for (const SsaInstr& si : blk.instrs) {
          if (si.dead) continue;
          auto use = [&](Val v) {
            if (!bit_test(kill[bi], v)) bit_set(gen[bi], v);
          };
          for (int k = 0; k < 3; ++k)
            if (val_field(si, k) != kNoVal) use(val_field(si, k));
          for (Val a : si.args) use(a);
          if (si.dst != kNoVal) bit_set(kill[bi], si.dst);
          if (si.err != kNoVal) bit_set(kill[bi], si.err);
        }
      }
      std::vector<Bits> live_out = phi_out;
      for (bool changed = true; changed;) {
        changed = false;
        for (auto it = rpo.rbegin(); it != rpo.rend(); ++it) {
          const uint32_t bi = *it;
          Bits out = phi_out[bi];
          for (uint32_t sc : ssa.blocks[bi].succs)
            for (std::size_t w = 0; w < nw; ++w) out[w] |= live_in[sc][w];
          Bits in(nw);
          for (std::size_t w = 0; w < nw; ++w) in[w] = gen[bi][w] | (out[w] & ~kill[bi][w]);
          if (out != live_out[bi] || in != live_in[bi]) {
            live_out[bi] = std::move(out);
            live_in[bi] = std::move(in);
            changed = true;
          }
        }
      }
      auto edge = [&](Val x, Val y) {
        bit_set(interferes[x], y);
        bit_set(interferes[y], x);
      };
      auto each = [&](const Bits& set, auto&& f) {
        for (std::size_t w = 0; w < nw; ++w)
          for (uint64_t m = set[w]; m; m &= m - 1) f(static_cast<Val>(w * 64 + static_cast<std::size_t>(std::countr_zero(m))));
      };
      for (uint32_t bi : rpo) {
        const SsaBlock& blk = ssa.blocks[bi];
        Bits live = live_out[bi];
        for (std::size_t i = blk.instrs.size(); i-- > 0;) {
          const SsaInstr& si = blk.instrs[i];
          if (si.dead) continue;
          const bool copy = si.in.op == Op::Mov;
          for (const Val d : {si.dst, si.err}) {
            if (d == kNoVal) continue;
            each(live, [&](Val x) {
              if (x != d && !(copy && x == si.a)) edge(d, x);
            });
          }
          for (const Val d : {si.dst, si.err})
            if (d != kNoVal) live[d / 64] &= ~(uint64_t{1} << (d % 64));
          for (int k = 0; k < 3; ++k)
            if (val_field(si, k) != kNoVal) bit_set(live, val_field(si, k));
          for (Val a : si.args) bit_set(live, a);
        }
        if (entry_live.empty()) entry_live.assign(nb2, Bits(nw, 0));
        entry_live[bi] = live;
        for (const SsaPhi& phi : blk.phis) {
          if (phi.dead) continue;
          each(live, [&](Val x) {
            if (x != phi.dst) edge(phi.dst, x);
          });
        }
        if (bi == 0) {
          std::vector<Val> at_entry;
          each(live, [&](Val x) { at_entry.push_back(x); });
          for (Val x : at_entry)
            for (Val y : at_entry)
              if (x != y) edge(x, y);
        }
      }
    }

    // Coloring: parameters first, then in order of definition, preferring the register of a related value.
    std::vector<std::vector<Val>> members;  // per register: the values it holds
    members.resize(fn.num_params);
    std::vector<Val> order;
    for (std::size_t v = 0; v < nv; ++v) {
      const SsaValue& sv = ssa.values[v];
      if (sv.def == SsaValue::Def::Param) {
        reg_of[v] = sv.reg;
        members[sv.reg].push_back(static_cast<Val>(v));
      } else if (sv.def == SsaValue::Def::Zero && used[v]) {
        order.push_back(static_cast<Val>(v));
      }
    }
    for (const SsaBlock& blk : ssa.blocks) {
      if (!blk.reachable) continue;
      for (const SsaPhi& phi : blk.phis)
        if (!phi.dead) order.push_back(phi.dst);
      for (const SsaInstr& si : blk.instrs) {
        if (!si.dead && si.dst != kNoVal) order.push_back(si.dst);
        if (!si.dead && si.err != kNoVal) order.push_back(si.err);
      }
    }
    for (Val v : order) {
      const Type& type = fn.regs[ssa.values[v].reg].type;
      auto fits = [&](Reg r) {
        if (!(regs[r].type == type)) return false;
        for (Val m : members[r])
          if (bit_test(interferes[v], m)) return false;
        return true;
      };
      Reg chosen = kNoReg;
      if (share) {
        for (Val w : affinity[v])
          if (reg_of[w] != kNoReg && fits(reg_of[w])) {
            chosen = reg_of[w];
            break;
          }
        for (std::size_t r = 0; chosen == kNoReg && r < regs.size(); ++r)
          if (fits(static_cast<Reg>(r))) chosen = static_cast<Reg>(r);
      }
      if (chosen == kNoReg) {
        if (!new_reg(ssa.values[v].reg, std::format("{}.{}", fn.regs[ssa.values[v].reg].name, v))) return std::nullopt;
        chosen = static_cast<Reg>(regs.size() - 1);
        members.emplace_back();
      }
      reg_of[v] = chosen;
      members[chosen].push_back(v);
    }
  }

  std::vector<CallInfo> calls = fn.calls;
  std::vector<SwitchInfo> switches = fn.switches;
  std::vector<uint32_t> call_origin;  // per appended call: the call it copies
  std::unordered_map<uint32_t, uint32_t> exact_receiver;  // FnBody::exact_receiver
  std::vector<Block> out(nb);  // the instructions and their source positions
  std::vector<Block> extra;  // blocks for split critical edges, ids nb, nb + 1, ...
  Inlined result;
  result.where.resize(nb);

  auto mov = [](Reg dst, Reg src) {
    Instr in;
    in.op = Op::Mov;
    in.dst = dst;
    in.a = src;
    return in;
  };
  // Copies on the edge pred -> succ for the phis of succ, as moves that behave as one parallel copy.
  bool failed = false;
  auto edge_copies = [&](uint32_t pred, uint32_t succ, Block& to) {
    const SsaBlock& sb = ssa.blocks[succ];
    const SourceMark at = ssa.blocks[pred].instrs.back().at;
    const auto k = static_cast<std::size_t>(std::find(sb.preds.begin(), sb.preds.end(), pred) - sb.preds.begin());
    std::vector<std::pair<Reg, Reg>> pending;  // (dst, src)
    for (const SsaPhi& phi : sb.phis)
      if (!phi.dead && reg_of[phi.dst] != reg_of[phi.args[k]]) pending.push_back({reg_of[phi.dst], reg_of[phi.args[k]]});
    while (!pending.empty()) {
      bool progress = false;
      for (std::size_t i = 0; i < pending.size(); ++i) {
        const Reg d = pending[i].first;
        const bool read = std::any_of(pending.begin(), pending.end(), [&](auto& c) { return c.second == d; });
        if (read) continue;
        to.append(mov(d, pending[i].second), at);
        pending.erase(pending.begin() + static_cast<std::ptrdiff_t>(i));
        progress = true;
        break;
      }
      if (progress) continue;
      // Only cycles are left: save the value of one destination in a new register.
      const Reg d = pending[0].first;
      if (!new_reg(reg_origin[d], std::format("{}.tmp", regs[d].name))) {
        failed = true;
        return;
      }
      const Reg tmp = static_cast<Reg>(regs.size() - 1);
      to.append(mov(tmp, d), at);
      for (auto& c : pending)
        if (c.second == d) c.second = tmp;
    }
  };
  auto has_phis = [&](uint32_t bi) {
    return std::any_of(ssa.blocks[bi].phis.begin(), ssa.blocks[bi].phis.end(), [](const SsaPhi& p) { return !p.dead; });
  };

  for (uint32_t bi = 0; bi < nb; ++bi) {
    const SsaBlock& blk = ssa.blocks[bi];
    result.where[bi].assign(code[bi].size(), {bi, 0});  // unreachable blocks too: earlier stages map into them
    if (!blk.reachable) continue;
    Block& o = out[bi];
    if (bi == 0) {
      for (std::size_t v = 0; v < ssa.values.size(); ++v) {
        if (ssa.values[v].def != SsaValue::Def::Zero || reg_of[v] == kNoReg) continue;
        Instr zero;
        zero.op = Op::Default;
        zero.dst = reg_of[v];
        o.append(zero, blk.instrs.front().at);
      }
    }
    for (std::size_t i = 0; i < blk.instrs.size(); ++i) {
      const SsaInstr& si = blk.instrs[i];
      Instr in = si.in;
      if (i + 1 == blk.instrs.size() && blk.succs.size() == 1 && has_phis(blk.succs[0])) edge_copies(bi, blk.succs[0], o);
      // Hoists only extend the suffix immediately before a jump.
      if (i + 1 == blk.instrs.size()) result.where[bi].back() = {bi, static_cast<uint32_t>(o.instrs.size())};
      else if (i + 1 < code[bi].size()) result.where[bi][i] = {bi, static_cast<uint32_t>(o.instrs.size())};
      if (si.dead) continue;
      if (si.dst != kNoVal) in.dst = reg_of[si.dst];
      for (int k = 0; k < 3; ++k) {
        const Val v = val_field(si, k);
        if (v == kNoVal) continue;
        (k == 0 ? in.a : k == 1 ? in.b : in.c) = reg_of[v];
      }
      if (has_args(in)) {
        CallInfo ci = fn.calls[static_cast<std::size_t>(in.imm)];
        ci.args.clear();
        for (Val v : si.args) ci.args.push_back(reg_of[v]);
        if (si.err != kNoVal) ci.err_reg = reg_of[si.err];
        call_origin.push_back(static_cast<uint32_t>(in.imm));
        if (plain_call(in.op) == Op::CallIface && !si.args.empty())
          if (const SsaInstr* recv = source_of(ssa, si.args[0]);
              recv && (recv->in.op == Op::ConstObj || recv->in.op == Op::New)) {
            const auto& member = fn.members[static_cast<std::size_t>(recv->in.imm)];
            if (member.type_args.empty()) exact_receiver[static_cast<uint32_t>(calls.size())] = member.class_index;
          }
        in.imm = static_cast<int32_t>(calls.size());
        calls.push_back(std::move(ci));
      }
      if (in.op == Op::Br) {
        // A branch to a block with phis goes through a block of its own for the copies.
        for (uint32_t s : blk.succs) {
          if (!has_phis(s) || blk.succs.size() < 2) continue;
          if (nb + extra.size() >= kMaxRegs - 1) return std::nullopt;
          const auto edge = static_cast<uint16_t>(nb + extra.size());
          Block eb;
          eb.label = std::format("{}.edge{}", fn.blocks[bi].label, extra.size());
          edge_copies(bi, s, eb);
          Instr jmp;
          jmp.op = Op::Jmp;
          jmp.b = static_cast<uint16_t>(s);
          eb.append(jmp, si.at);
          extra.push_back(std::move(eb));
          if (in.b == s) in.b = edge;
          else in.c = edge;
        }
      } else if (in.op == Op::Switch) {
        SwitchInfo sw = switches[static_cast<std::size_t>(in.imm)];
        bool split = false;
        for (uint32_t s : blk.succs) {
          if (!has_phis(s) || blk.succs.size() < 2) continue;
          if (nb + extra.size() >= kMaxRegs - 1) return std::nullopt;
          const auto edge = static_cast<uint16_t>(nb + extra.size());
          Block eb;
          eb.label = std::format("{}.edge{}", fn.blocks[bi].label, extra.size());
          edge_copies(bi, s, eb);
          Instr jmp;
          jmp.op = Op::Jmp;
          jmp.b = static_cast<uint16_t>(s);
          eb.append(jmp, si.at);
          extra.push_back(std::move(eb));
          if (sw.default_block == s) sw.default_block = edge;
          for (SwitchCase& c : sw.cases)
            if (c.target == s) c.target = edge;
          split = true;
        }
        if (split) {
          in.imm = static_cast<int64_t>(switches.size());
          switches.push_back(std::move(sw));
        }
      }
      o.append(in, si.at);
    }
    if (failed) return std::nullopt;
  }

  // A block `split_try_edges` made that has nothing to copy is only a jump: the call goes straight on, and
  // the block is left to jump to itself, unreachable.
  for (std::size_t bi = 0; bi < given.blocks.size(); ++bi) {
    if (!ssa.blocks[bi].reachable || !is_try_call(out[bi].instrs.back().op)) continue;
    CallInfo& ci = calls[static_cast<std::size_t>(out[bi].instrs.back().imm)];
    for (BlockId* to : {&ci.ok_block, &ci.err_block}) {
      std::vector<Instr>& eb = out[*to].instrs;
      if (*to < given.blocks.size() || eb.size() != 1 || eb[0].op != Op::Jmp) continue;
      const BlockId at = *to;
      *to = eb[0].b;
      eb[0].b = static_cast<uint16_t>(at);
    }
  }

  // The new function and the view of the body that runs it.
  auto nf = std::make_unique<Function>(fn);
  nf->regs = std::move(regs);
  nf->calls = std::move(calls);
  nf->consts = std::move(ssa.consts);
  nf->switches = std::move(switches);
  for (std::size_t bi = 0; bi < nb; ++bi) {
    nf->blocks[bi].marks.clear();
    if (ssa.blocks[bi].reachable) {
      nf->blocks[bi].instrs = std::move(out[bi].instrs);
      nf->blocks[bi].marks = std::move(out[bi].marks);
    } else {
      Instr spin;  // never runs
      spin.op = Op::Jmp;
      spin.b = static_cast<uint16_t>(bi);
      nf->blocks[bi].instrs = {spin};
    }
  }
  for (Block& eb : extra) nf->blocks.push_back(std::move(eb));

  auto v = std::make_unique<FnBody>();
  v->fn_index = b.fn_index;
  v->inst = b.inst;
  v->strings = b.strings;
  v->capture_is_ref = b.capture_is_ref;
  v->capture_slot = b.capture_slot;
  v->capture_slots = b.capture_slots;
  v->member_mt = b.member_mt;
  v->member_offset = b.member_offset;
  v->global_index = b.global_index;
  v->type_op_mt = b.type_op_mt;
  v->call_iface_mt = b.call_iface_mt;
  v->call_gvm = b.call_gvm;
  v->call_target = b.call_target;
  for (uint32_t c : call_origin) {
    v->call_iface_mt.push_back(b.call_iface_mt[c]);
    v->call_gvm.push_back(b.call_gvm[c]);
    v->call_target.push_back(b.call_target[c]);
  }
  v->exact_receiver = std::move(exact_receiver);
  v->closure_sites.resize(nf->calls.size());
  v->frame_slots = static_cast<uint32_t>(nf->regs.size());
  v->ref_map.words.assign((nf->regs.size() + 63) / 64, 0);
  for (std::size_t r = 0; r < nf->regs.size(); ++r) {
    const Reg o = base_of(reg_origin[r]);
    if ((b.ref_map.words[o / 64] >> (o % 64)) & 1) v->ref_map.words[r / 64] |= uint64_t{1} << (r % 64);
    v->reg_mt.push_back(b.reg_mt[o]);
    v->reg_types.push_back(b.reg_types[o]);
  }
  for (const Block& blk : nf->blocks) v->block_start.push_back(blk.instrs.data());
  v->has_loops = has_cycle(*nf);
  // Entering a loop header by OSR: the frame of the origin has each live register in its own slot;
  // hoisted temporaries follow those slots. Copy live results to their assigned view registers.
  {
    v->osr_invariants = std::move(invariants);
    for (const auto& [header, ops] : v->osr_invariants) v->hoisted += static_cast<uint32_t>(ops.size());
    for (uint32_t bi = 0; bi < nb; ++bi) {
      const SsaBlock& blk = ssa.blocks[bi];
      if (!blk.reachable || !blk.is_header) continue;
      // Copy propagation can map two origin registers holding the same value to
      // one view register: copy once. Two different live values sharing a view
      // register cannot both be live; if it ever happens, do not enter this header.
      std::vector<std::pair<uint16_t, uint16_t>> deduped;
      std::vector<Val> copied;
      bool ok = true;
      for (auto [old_reg, val] : blk.osr_in) {
        // Only values that are still read from the header on: others may share a register with one that is.
        const bool live = entry_live.empty() || bit_test(entry_live[bi], val);
        if (!live || reg_of[val] == kNoReg) continue;
        const auto to = static_cast<uint16_t>(reg_of[val]);
        std::size_t k = 0;
        while (k < deduped.size() && deduped[k].first != to) ++k;
        if (k == deduped.size()) {
          deduped.push_back({to, old_reg});
          copied.push_back(val);
        } else if (copied[k] != val) {
          ok = false;
          break;
        }
      }
      if (ok) v->osr_map[bi] = std::move(deduped);
      else v->osr_map.erase(bi);
    }
  }
  v->scopes = b.scopes;
  v->block_scope = b.block_scope;
  v->block_scope.resize(nf->blocks.size(), -1);
  v->renumbered = true;
  v->elided_checks = elided;
  v->reused_exprs = ssa.reused_exprs;
  v->reused_loads = ssa.reused_loads;
  v->origin = b.origin ? b.origin : &b;
  v->id = b.id;
  v->fn = nf.get();
  v->owned_fn = std::move(nf);
  result.view = std::move(v);
  result.where.resize(given.blocks.size());
  return result;
}

}  // namespace kit
