#include "jit/share/analysis.h"
#include "ir/successors.h"

#include "jit/share/jit_internal.h"

#include <algorithm>

namespace kit {

std::vector<uint8_t> loop_headers(const Function& fn) {
  const std::size_t n = fn.blocks.size();
  std::vector<uint8_t> header(n, 0);
  if (n == 0) return header;
  // A header is the target of a DFS back edge (an edge to a grey ancestor).
  // Index-order back edges alone misclassify the acyclic jumps inlining and
  // SSA append (callee blocks jump to earlier continuation blocks).
  struct Visit {
    BlockId block;
    std::vector<BlockId> succ;
    std::size_t next = 0;
  };
  std::vector<uint8_t> color(n, 0);  // 0 white, 1 grey, 2 black
  std::vector<Visit> stack;
  auto push = [&](BlockId b) {
    color[b] = 1;
    Visit v{b, {}, 0};
    for_each_successor(fn, fn.blocks[b].instrs.back(), [&](BlockId target, Reg) {
      if (target < n) v.succ.push_back(target);
    });
    stack.push_back(std::move(v));
  };
  push(0);
  while (!stack.empty()) {
    Visit& top = stack.back();
    if (top.next == top.succ.size()) {
      color[top.block] = 2;
      stack.pop_back();
      continue;
    }
    const BlockId to = top.succ[top.next++];
    if (color[to] == 1) header[to] = 1;
    else if (color[to] == 0) push(to);
  }
  return header;
}

void block_successors(const Function& fn, const Block& b, std::vector<BlockId>& out) {
  out.clear();
  for_each_successor(fn, b.instrs.back(), [&](BlockId target, Reg) { out.push_back(target); });
}

bool needs_init_check(const JitImpl& j, const FnBody& b, const Instr& in) {
  const Shape s = op_info(in).shape;
  if (in.op == Op::ConstObj || in.op == Op::ConstEntries)
    return !j.immortal_ready(b.fn->members[static_cast<std::size_t>(in.imm)].class_index);
  if (s != Shape::GlobalLoad && s != Shape::GlobalStore) return false;
  return !j.global_ready(b.global_index[static_cast<std::size_t>(in.imm)]);
}

BodyAnalysis analyze_body(const JitImpl& j, const FnBody& b, bool has_slots, bool has_plan) {
  const Function& fn = *b.fn;
  BodyAnalysis result;
  const std::size_t nblocks = fn.blocks.size();
  const std::size_t nregs = fn.regs.size();
  const std::size_t nwords = (nregs + 63) / 64;

  bool init_check = false;
  for (std::size_t bi = 0; bi < nblocks; ++bi) {
    const Instr* code = b.block_start[bi];
    const std::size_t ninstrs = fn.blocks[bi].instrs.size();
    for (std::size_t i = 0; i < ninstrs; ++i) {
      if (is_array_new(code[i].op) || code[i].op == Op::Throw) result.has_safepoint = true;
      if (needs_init_check(j, b, code[i])) init_check = true;
      if (op_family(code[i].op) == Family::Print) result.has_helper = true;
      const Family fam = op_family(code[i].op);
      const TypeKind ty = op_info(code[i]).type;
      if (fam == Family::Rem && ty == TypeKind::F64) result.has_helper = true;
      if (fam == Family::Hash && (ty == TypeKind::F64 || ty == TypeKind::Ref)) result.has_helper = true;
      switch (plain_call(code[i].op)) {
        case Op::New:
        case Op::NewInline:
        case Op::Call:
        case Op::CallIface:
        case Op::EqVirt:
        case Op::HashVirt:
        case Op::ClosureCall: result.has_safepoint = true; break;
        case Op::ClosureNew:
          if (!fn.calls[static_cast<std::size_t>(code[i].imm)].args.empty()) result.has_safepoint = true;
          break;
        case Op::EqF64Same:
        case Op::EqStruct:
        case Op::HashStruct:
        case Op::F64ToI32:
        case Op::F64ToI64:
        case Op::F64ToU32:
        case Op::F64ToU64: result.has_helper = true; break;
        default: break;
      }
    }
  }
  // Shared code would have to move its body and pool from the machine stack into that frame.
  result.kit_no_frame = !result.has_safepoint && !(init_check && has_slots) && !result.has_helper && !b.has_loops &&
                        !(has_slots && has_plan) && fn.handlers.empty();
  if (init_check) result.has_safepoint = true;
  // A fault in a covered block resumes in this activation after allocating the exception object,
  // so its ref slots must be what a collection can read, as at any safepoint.
  if (!fn.handlers.empty()) result.has_safepoint = true;
  // Shared code with bets (or their resume points) needs a frame: deopt changes its pool.
  // The unwinder relies on every activation that can be passed by an exception having a frame.
  result.leaf_no_frame = !result.has_safepoint && !result.has_helper && !b.has_loops && !b.has_wide() &&
                         !(has_slots && has_plan) && fn.handlers.empty();
  result.is_header = loop_headers(fn);

  // 1. Forward definite-assignment dataflow to find local registers that may
  // be read before being written (plus all local refs when safepoints exist).
  std::vector<uint8_t> needs_zero(nregs, 0);
  if (nblocks > 0 && nregs > fn.num_params) {
    std::vector<RegBits> def_in(nblocks, RegBits(nwords, ~uint64_t{0}));
    std::vector<char> reached(nblocks, 0), queued(nblocks, 0);
    RegBits entry(nwords, 0);
    for (std::size_t r = 0; r < fn.num_params; ++r) bit_set(entry, r);
    def_in[0] = std::move(entry);
    reached[0] = 1;
    queued[0] = 1;
    std::vector<BlockId> work{0}, succ;
    auto flow = [&](BlockId s, const RegBits& from) {
      bool changed = !reached[s];
      reached[s] = 1;
      for (std::size_t w = 0; w < nwords; ++w) {
        uint64_t v = def_in[s][w] & from[w];
        if (v != def_in[s][w]) changed = true;
        def_in[s][w] = v;
      }
      if (changed && !queued[s]) {
        queued[s] = 1;
        work.push_back(s);
      }
    };
    while (!work.empty()) {
      BlockId bi = work.back();
      work.pop_back();
      queued[bi] = 0;
      RegBits cur = def_in[bi];
      const Instr* code = b.block_start[bi];
      const std::size_t ninstrs = fn.blocks[bi].instrs.size();
      for (std::size_t i = 0; i < ninstrs; ++i)
        if (code[i].dst != kNoReg && !is_try_call(code[i].op)) bit_set(cur, code[i].dst);
      block_successors(fn, fn.blocks[bi], succ);
      for (std::size_t si = 0; si < succ.size(); ++si) {
        RegBits from = cur;
        if (const Reg def = edge_def(fn, fn.blocks[bi], si); def != kNoReg) bit_set(from, def);
        flow(succ[si], from);
      }
      // Exceptional edges: a covered block may be left from its first instruction on.
      for (const ExceptionHandler& h : fn.handlers) {
        if (!h.covers(bi)) continue;
        RegBits from = def_in[bi];
        bit_set(from, h.ex_reg);
        flow(h.handler_block, from);
      }
    }
    for (std::size_t bi = 0; bi < nblocks; ++bi) {
      if (!reached[bi]) continue;
      RegBits cur = def_in[bi];
      const Instr* code = b.block_start[bi];
      const std::size_t ninstrs = fn.blocks[bi].instrs.size();
      for (std::size_t i = 0; i < ninstrs; ++i) {
        for_each_read(fn, code[i], [&](Reg r) {
          if (!bit_test(cur, r)) needs_zero[r] = 1;
        });
        if (code[i].dst != kNoReg) bit_set(cur, code[i].dst);
      }
    }
  }
  if (result.has_safepoint) {
    b.ref_map.for_each([&](std::size_t r) {
      // (Slots past the registers are struct and byref storage, zeroed as a whole.)
      if (r >= fn.num_params && r < nregs) needs_zero[r] = 1;
    });
  }
  result.zero_regs.clear();
  for (std::size_t r = fn.num_params; r < nregs; ++r)
    if (needs_zero[r]) result.zero_regs.push_back(static_cast<Reg>(r));

  // 2. Backward liveness dataflow across blocks + predecessor counts.
  result.pred_count.assign(nblocks, 0);
  if (nblocks > 0) result.pred_count[0] = 1;
  result.live_in.assign(nblocks, RegBits(nwords, 0));
  result.live_out.assign(nblocks, RegBits(nwords, 0));
  std::vector<RegBits> blk_use(nblocks, RegBits(nwords, 0));
  std::vector<RegBits> blk_def(nblocks, RegBits(nwords, 0));
  std::vector<BlockId> succ;
  for (std::size_t bi = 0; bi < nblocks; ++bi) {
    block_successors(fn, fn.blocks[bi], succ);
    for (BlockId s : succ) ++result.pred_count[s];
    for (const ExceptionHandler& h : fn.handlers)
      if (h.covers(bi)) ++result.pred_count[h.handler_block];
    const Instr* code = b.block_start[bi];
    const std::size_t ninstrs = fn.blocks[bi].instrs.size();
    for (std::size_t i = 0; i < ninstrs; ++i) {
      for_each_read(fn, code[i], [&](Reg r) {
        if (!bit_test(blk_def[bi], r)) bit_set(blk_use[bi], r);
      });
      if (code[i].dst != kNoReg && !is_try_call(code[i].op)) bit_set(blk_def[bi], code[i].dst);
    }
  }
  if (!fn.handlers.empty()) {
    result.handler_live.assign(nblocks, RegBits(nwords, 0));
    result.is_handler.assign(nblocks, 0);
    for (const ExceptionHandler& h : fn.handlers) result.is_handler[h.handler_block] = 1;
  }
  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t bi = nblocks; bi-- > 0;) {
      // `out` includes what a fallible call writes on an edge; `through` is what
      // has to be live before the terminator.
      RegBits out(nwords, 0);
      RegBits through(nwords, 0);
      block_successors(fn, fn.blocks[bi], succ);
      for (std::size_t si = 0; si < succ.size(); ++si) {
        RegBits in = result.live_in[succ[si]];
        for (std::size_t w = 0; w < nwords; ++w) out[w] |= in[w];
        if (const Reg def = edge_def(fn, fn.blocks[bi], si); def != kNoReg) in[def / 64] &= ~(uint64_t{1} << (def % 64));
        for (std::size_t w = 0; w < nwords; ++w) through[w] |= in[w];
      }
      // What a handler reads is live throughout the blocks it covers, whatever they define.
      for (const ExceptionHandler& h : fn.handlers) {
        if (!h.covers(bi)) continue;
        RegBits in = result.live_in[h.handler_block];
        in[h.ex_reg / 64] &= ~(uint64_t{1} << (h.ex_reg % 64));  // the unwinder writes it
        for (std::size_t w = 0; w < nwords; ++w) result.handler_live[bi][w] |= in[w];
      }
      for (std::size_t w = 0; w < nwords; ++w) {
        uint64_t in_w = blk_use[bi][w] | (through[w] & ~blk_def[bi][w]);
        if (!result.handler_live.empty()) in_w |= result.handler_live[bi][w];
        if (out[w] != result.live_out[bi][w] || in_w != result.live_in[bi][w]) changed = true;
        result.live_out[bi][w] = out[w];
        result.live_in[bi][w] = in_w;
      }
    }
  }
  return result;
}

void compute_block_uses(const Function& fn, const RegBits& live_out, const RegBits* handler_live, const Instr* code,
                        std::size_t ninstrs, std::vector<int32_t>& def_last_use) {
  def_last_use.assign(ninstrs, -1);
  std::vector<int32_t> last_read(fn.regs.size(), -1);
  for (std::size_t r = 0; r < fn.regs.size(); ++r)
    if (bit_test(live_out, r)) last_read[r] = static_cast<int32_t>(ninstrs);
  for (std::size_t i = ninstrs; i-- > 0;) {
    if (code[i].dst != kNoReg) {
      def_last_use[i] = last_read[code[i].dst];
      // A fallible call leaves the old value in place on its error edge.
      if (!is_try_call(code[i].op)) last_read[code[i].dst] = -1;
    }
    for_each_read(fn, code[i], [&](Reg r) {
      if (last_read[r] < static_cast<int32_t>(i)) last_read[r] = static_cast<int32_t>(i);
    });
    if (handler_live) {  // a call, a `throw`, or a fault of any instruction
      for (std::size_t r = 0; r < fn.regs.size(); ++r)
        if (bit_test(*handler_live, r)) last_read[r] = std::max(last_read[r], static_cast<int32_t>(i) + 1);
    }
  }
}

}  // namespace kit
