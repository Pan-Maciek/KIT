#include "jit/ssa.h"

#include <algorithm>
#include <format>
#include <utility>

namespace kit {
namespace {

using Bits = std::vector<uint64_t>;
void bit_set(Bits& b, std::size_t i) { b[i / 64] |= uint64_t{1} << (i % 64); }
bool bit_test(const Bits& b, std::size_t i) { return ((b[i / 64] >> (i % 64)) & 1) != 0; }

// Which of `in.a`, `in.b`, `in.c` the opcode reads as registers (bit 0, 1, 2). Call
// arguments are not here (see has_args).
unsigned use_mask(const Instr& in) {
  switch (op_info(in.op).shape) {
    case Shape::Const:
    case Shape::ConstStr:
    case Shape::New:
    case Shape::GlobalLoad:
    case Shape::Jmp:
    case Shape::Call:
    case Shape::ClosureNew: return 0;
    case Shape::Mov:
    case Shape::Unary:
    case Shape::Br:
    case Shape::FieldLoad:
    case Shape::GlobalStore:
    case Shape::TypeOp:
    case Shape::Effect:
    case Shape::ClosureCap:
    case Shape::ClosureCall: return 1;
    case Shape::Ret: return in.a != kNoReg ? 1 : 0;
    case Shape::Binary: return in.imm_b() ? 1 : 3;
    case Shape::Store: return in.imm_b() ? 5 : 7;
    case Shape::FieldStore: return 5;
  }
  return 0;
}

bool has_args(const Instr& in) {
  const Shape s = op_info(in.op).shape;
  return s == Shape::Call || s == Shape::ClosureNew || s == Shape::ClosureCall;
}


void successors_of(const Instr& t, std::vector<uint32_t>& out) {
  out.clear();
  if (t.op == Op::Jmp) out.push_back(t.b);
  else if (t.op == Op::Br) {
    out.push_back(t.b);
    if (t.c != t.b) out.push_back(t.c);
  }
}

uint16_t reg_field(const Instr& in, int k) { return k == 0 ? in.a : k == 1 ? in.b : in.c; }
Val& val_field(SsaInstr& si, int k) { return k == 0 ? si.a : k == 1 ? si.b : si.c; }
const Val& val_field(const SsaInstr& si, int k) { return k == 0 ? si.a : k == 1 ? si.b : si.c; }

}  // namespace

std::optional<Ssa> build_ssa(const Function& fn, std::span<const std::span<const Instr>> code) {
  const std::size_t nb = code.size(), nregs = fn.regs.size(), nwords = (nregs + 63) / 64;
  if (nb == 0) return std::nullopt;
  Ssa ssa;
  ssa.fn = &fn;
  ssa.blocks.resize(nb);

  // The graph, and the blocks reachable from the entry in reverse postorder.
  std::vector<uint32_t> succ;
  for (std::size_t bi = 0; bi < nb; ++bi) {
    successors_of(code[bi].back(), succ);
    ssa.blocks[bi].succs = succ;
  }
  std::vector<uint32_t> rpo;
  {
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
    rpo.assign(post.rbegin(), post.rend());
    for (uint32_t bi : rpo) ssa.blocks[bi].reachable = true;
  }
  for (uint32_t bi : rpo)
    for (uint32_t s : ssa.blocks[bi].succs) ssa.blocks[s].preds.push_back(bi);
  if (!ssa.blocks[0].preds.empty()) return std::nullopt;

  // Immediate dominators (Cooper, Harvey, Kennedy) and dominance frontiers.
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
      const unsigned mask = use_mask(in);
      for (int k = 0; k < 3; ++k)
        if (mask >> k & 1) use(reg_field(in, k));
      if (has_args(in))
        for (Reg r : fn.calls[static_cast<std::size_t>(in.imm)].args) use(r);
      if (in.dst != kNoReg && !bit_test(defs[bi], in.dst)) {
        bit_set(defs[bi], in.dst);
        def_blocks[in.dst].push_back(bi);
      }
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
    blk.instrs.reserve(code[bi].size());
    for (std::size_t i = 0; i < code[bi].size(); ++i) {
      SsaInstr& si = blk.instrs.emplace_back();
      si.in = code[bi][i];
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
      if (auto e = def(phi.dst); !e.empty()) return e;
      if (phi.args.size() != blk.preds.size()) return std::format("phi v{} has the wrong number of arguments", phi.dst);
      for (std::size_t k = 0; k < phi.args.size(); ++k) {
        const uint32_t p = blk.preds[k];
        if (auto e = use(phi.args[k], p, ssa.blocks[p].instrs.size()); !e.empty()) return e;
      }
    }
    for (std::size_t i = 0; i < blk.instrs.size(); ++i) {
      const SsaInstr& si = blk.instrs[i];
      const unsigned mask = use_mask(si.in);
      for (int k = 0; k < 3; ++k)
        if ((mask >> k & 1) != 0) {
          if (auto e = use(val_field(si, k), static_cast<uint32_t>(bi), i); !e.empty()) return e;
        }
      for (Val v : si.args)
        if (auto e = use(v, static_cast<uint32_t>(bi), i); !e.empty()) return e;
      if (si.dst != kNoVal)
        if (auto e = def(si.dst); !e.empty()) return e;
    }
  }
  return {};
}

std::string print_ssa(const Ssa& ssa) {
  std::string s;
  auto v = [](Val x) { return x == kNoVal ? std::string("_") : std::format("v{}", x); };
  for (std::size_t bi = 0; bi < ssa.blocks.size(); ++bi) {
    const SsaBlock& blk = ssa.blocks[bi];
    if (!blk.reachable) continue;
    s += std::format("{}:\n", ssa.fn->blocks[bi].label);
    for (const SsaPhi& phi : blk.phis) {
      s += std::format("  {} = phi", v(phi.dst));
      for (std::size_t k = 0; k < phi.args.size(); ++k)
        s += std::format("{} [{}] {}", k ? "," : "", ssa.fn->blocks[blk.preds[k]].label, v(phi.args[k]));
      s += "\n";
    }
    for (const SsaInstr& si : blk.instrs) {
      s += "  ";
      if (si.dst != kNoVal) s += v(si.dst) + " = ";
      s += std::string(op_name(si.in.op));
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

std::optional<Inlined> ssa_view(const FnBody& b) {
  const Function& fn = *b.fn;
  if (fn.is_extern || fn.blocks.empty()) return std::nullopt;
  const std::size_t nb = fn.blocks.size();
  std::vector<std::span<const Instr>> code;
  for (std::size_t bi = 0; bi < nb; ++bi) code.emplace_back(b.block_start[bi], fn.blocks[bi].instrs.size());
  std::optional<Ssa> built = build_ssa(fn, code);
  if (!built) return std::nullopt;
  const Ssa& ssa = *built;
  if (!verify_ssa(ssa).empty()) return std::nullopt;

  // A register per value. The parameters keep theirs: the caller writes the arguments there.
  std::vector<RegInfo> regs(fn.regs.begin(), fn.regs.begin() + fn.num_params);
  std::vector<Reg> reg_origin;  // per new register: the IR register it stands for
  for (Reg r = 0; r < fn.num_params; ++r) reg_origin.push_back(r);
  std::vector<Reg> reg_of(ssa.values.size(), kNoReg);
  auto new_reg = [&](Reg origin, const std::string& name) -> bool {
    if (regs.size() >= kMaxRegs - 1) return false;
    regs.push_back({name, fn.regs[origin].type});
    reg_origin.push_back(origin);
    return true;
  };
  for (std::size_t v = 0; v < ssa.values.size(); ++v) {
    const SsaValue& sv = ssa.values[v];
    if (sv.def == SsaValue::Def::Param) {
      reg_of[v] = sv.reg;
    } else {
      if (!new_reg(sv.reg, std::format("{}.{}", fn.regs[sv.reg].name, v))) return std::nullopt;
      reg_of[v] = static_cast<Reg>(regs.size() - 1);
    }
  }

  std::vector<CallInfo> calls = fn.calls;
  std::vector<uint32_t> call_origin;  // per appended call: the call it copies
  std::vector<std::vector<Instr>> out(nb);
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
  auto edge_copies = [&](uint32_t pred, uint32_t succ, std::vector<Instr>& to) {
    const SsaBlock& sb = ssa.blocks[succ];
    const auto k = static_cast<std::size_t>(std::find(sb.preds.begin(), sb.preds.end(), pred) - sb.preds.begin());
    std::vector<std::pair<Reg, Reg>> pending;  // (dst, src)
    for (const SsaPhi& phi : sb.phis)
      if (reg_of[phi.dst] != reg_of[phi.args[k]]) pending.push_back({reg_of[phi.dst], reg_of[phi.args[k]]});
    while (!pending.empty()) {
      bool progress = false;
      for (std::size_t i = 0; i < pending.size(); ++i) {
        const Reg d = pending[i].first;
        const bool read = std::any_of(pending.begin(), pending.end(), [&](auto& c) { return c.second == d; });
        if (read) continue;
        to.push_back(mov(d, pending[i].second));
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
      to.push_back(mov(tmp, d));
      for (auto& c : pending)
        if (c.second == d) c.second = tmp;
    }
  };
  auto has_phis = [&](uint32_t bi) { return !ssa.blocks[bi].phis.empty(); };

  for (uint32_t bi = 0; bi < nb; ++bi) {
    const SsaBlock& blk = ssa.blocks[bi];
    result.where[bi].assign(code[bi].size(), {bi, 0});  // unreachable blocks too: earlier stages map into them
    if (!blk.reachable) continue;
    std::vector<Instr>& o = out[bi];
    if (bi == 0) {
      for (std::size_t v = 0; v < ssa.values.size(); ++v) {
        if (ssa.values[v].def != SsaValue::Def::Zero) continue;
        Instr zero;
        zero.op = Op::Default;
        zero.dst = reg_of[v];
        o.push_back(zero);
      }
    }
    for (std::size_t i = 0; i < blk.instrs.size(); ++i) {
      const SsaInstr& si = blk.instrs[i];
      Instr in = si.in;
      if (i + 1 == blk.instrs.size() && blk.succs.size() == 1 && has_phis(blk.succs[0])) edge_copies(bi, blk.succs[0], o);
      result.where[bi][i] = {bi, static_cast<uint32_t>(o.size())};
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
        call_origin.push_back(static_cast<uint32_t>(in.imm));
        in.imm = static_cast<int64_t>(calls.size());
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
          edge_copies(bi, s, eb.instrs);
          Instr jmp;
          jmp.op = Op::Jmp;
          jmp.b = static_cast<uint16_t>(s);
          eb.instrs.push_back(jmp);
          extra.push_back(std::move(eb));
          if (in.b == s) in.b = edge;
          else in.c = edge;
        }
      }
      o.push_back(in);
    }
    if (failed) return std::nullopt;
  }

  // The new function and the view of the body that runs it.
  auto nf = std::make_unique<Function>(fn);
  nf->regs = std::move(regs);
  nf->calls = std::move(calls);
  for (std::size_t bi = 0; bi < nb; ++bi) {
    if (ssa.blocks[bi].reachable) {
      nf->blocks[bi].instrs = std::move(out[bi]);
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
  v->member_mt = b.member_mt;
  v->member_offset = b.member_offset;
  v->global_index = b.global_index;
  v->type_op_mt = b.type_op_mt;
  v->call_iface_mt = b.call_iface_mt;
  v->call_target = b.call_target;
  for (uint32_t c : call_origin) {
    v->call_iface_mt.push_back(b.call_iface_mt[c]);
    v->call_target.push_back(b.call_target[c]);
  }
  v->closure_sites.resize(nf->calls.size());
  v->ref_map.words.assign((nf->regs.size() + 63) / 64, 0);
  for (std::size_t r = 0; r < nf->regs.size(); ++r) {
    const Reg o = reg_origin[r];
    if ((b.ref_map.words[o / 64] >> (o % 64)) & 1) v->ref_map.words[r / 64] |= uint64_t{1} << (r % 64);
    v->reg_mt.push_back(b.reg_mt[o]);
  }
  for (const Block& blk : nf->blocks) v->block_start.push_back(blk.instrs.data());
  for (std::size_t bi = 0; bi < nf->blocks.size(); ++bi) {
    const Instr& term = nf->blocks[bi].instrs.back();
    if ((term.op == Op::Jmp && term.b <= bi) || (term.op == Op::Br && (term.b <= bi || term.c <= bi))) v->has_loops = true;
  }
  v->scopes = b.scopes;
  v->block_scope = b.block_scope;
  v->block_scope.resize(nf->blocks.size(), -1);
  v->renumbered = true;
  v->origin = b.origin ? b.origin : &b;
  v->id = b.id;
  v->fn = nf.get();
  v->owned_fn = std::move(nf);
  result.view = std::move(v);
  return result;
}

}  // namespace kit
