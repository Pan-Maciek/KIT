// BodyCompiler definitions; included by jit_codegen.inc.

template <typename F>
void BodyCompiler::for_each_read(const Instr& in, F&& f) const {
  const OpInfo& info = op_info(in);
  switch (info.shape) {
    case Shape::Const:
    case Shape::ConstStr:
    case Shape::New:
    case Shape::GlobalLoad:
    case Shape::Jmp:
    case Shape::Trap:
      break;
    case Shape::Mov:
    case Shape::Unary:
    case Shape::Br:
    case Shape::Switch:
    case Shape::FieldLoad:
    case Shape::GlobalStore:
    case Shape::TypeOp:
    case Shape::Effect:
      f(in.a);
      break;
    case Shape::Ret:
      if (in.a != kNoReg) f(in.a);
      break;
    case Shape::Binary:
      f(in.a);
      if (!in.imm_b()) f(in.b);
      break;
    case Shape::Store:
      f(in.a);
      if (!in.imm_b()) f(in.b);
      f(in.c);
      break;
    case Shape::FieldStore:
    case Shape::RefStore:
      f(in.a);
      f(in.c);
      break;
    case Shape::Call:
    case Shape::ClosureNew:
      for (Reg r : fn_.calls[static_cast<std::size_t>(in.imm)].args) f(r);
      break;
    case Shape::ClosureCap:
      f(in.a);
      break;
    case Shape::ClosureCall:
      f(in.a);
      for (Reg r : fn_.calls[static_cast<std::size_t>(in.imm)].args) f(r);
      break;
  }
}

void BodyCompiler::successors(const Block& b, std::vector<BlockId>& out) const {
  out.clear();
  const Instr& t = b.instrs.back();
  if (t.op == Op::Jmp) {
    out.push_back(t.b);
  } else if (t.op == Op::Br) {
    out.push_back(t.b);
    out.push_back(t.c);
  } else if (t.op == Op::Switch) {
    const SwitchInfo& sw = fn_.switches[static_cast<std::size_t>(t.imm)];
    out.push_back(sw.default_block);
    for (const SwitchCase& c : sw.cases) out.push_back(c.target);
  }
}

void BodyCompiler::analyze() {
  const std::size_t nblocks = fn_.blocks.size();
  const std::size_t nregs = fn_.regs.size();
  const std::size_t nwords = (nregs + 63) / 64;

  has_safepoint_ = false;
  has_helper_ = false;
  for (std::size_t bi = 0; bi < nblocks; ++bi) {
    const Instr* code = b_.block_start[bi];
    const std::size_t ninstrs = fn_.blocks[bi].instrs.size();
    for (std::size_t i = 0; i < ninstrs; ++i) {
      if (is_array_new(code[i].op)) has_safepoint_ = true;
      if (needs_init_check(code[i])) has_safepoint_ = true;
      if (op_family(code[i].op) == Family::Print) has_helper_ = true;
      const Family fam = op_family(code[i].op);
      const TypeKind ty = op_info(code[i]).type;
      if (fam == Family::Rem && ty == TypeKind::F64) has_helper_ = true;
      if (fam == Family::Hash && (ty == TypeKind::F64 || ty == TypeKind::Ref)) has_helper_ = true;
      switch (code[i].op) {
        case Op::New:
        case Op::Call:
        case Op::CallVirt:
        case Op::CallIface:
        case Op::EqVirt:
        case Op::HashVirt:
        case Op::ClosureCall: has_safepoint_ = true; break;
        case Op::ClosureNew:
          if (!fn_.calls[static_cast<std::size_t>(code[i].imm)].args.empty()) has_safepoint_ = true;
          break;
        case Op::EqF64Same:
        case Op::EqStruct:
        case Op::HashStruct:
        case Op::F64ToI32:
        case Op::F64ToI64:
        case Op::F64ToU32:
        case Op::F64ToU64: has_helper_ = true; break;
        default: break;
      }
    }
  }
  // Shared code with bets (or their resume points) needs a frame: deopt changes its pool.
  leaf_no_frame_ = !has_safepoint_ && !has_helper_ && !b_.has_loops && !b_.has_wide() && !(slots_ && plan_);
  is_header_ = loop_headers(fn_);

  // 1. Forward definite-assignment dataflow to find local registers that may
  // be read before being written (plus all local refs when safepoints exist).
  std::vector<uint8_t> needs_zero(nregs, 0);
  if (nblocks > 0 && nregs > fn_.num_params) {
    std::vector<Bits> def_in(nblocks, Bits(nwords, ~uint64_t{0}));
    std::vector<char> reached(nblocks, 0), queued(nblocks, 0);
    Bits entry(nwords, 0);
    for (std::size_t r = 0; r < fn_.num_params; ++r) bit_set(entry, r);
    def_in[0] = std::move(entry);
    reached[0] = 1;
    queued[0] = 1;
    std::vector<BlockId> work{0}, succ;
    while (!work.empty()) {
      BlockId bi = work.back();
      work.pop_back();
      queued[bi] = 0;
      Bits cur = def_in[bi];
      const Instr* code = b_.block_start[bi];
      const std::size_t ninstrs = fn_.blocks[bi].instrs.size();
      for (std::size_t i = 0; i < ninstrs; ++i)
        if (code[i].dst != kNoReg) bit_set(cur, code[i].dst);
      successors(fn_.blocks[bi], succ);
      for (BlockId s : succ) {
        bool changed = !reached[s];
        reached[s] = 1;
        for (std::size_t w = 0; w < nwords; ++w) {
          uint64_t v = def_in[s][w] & cur[w];
          if (v != def_in[s][w]) changed = true;
          def_in[s][w] = v;
        }
        if (changed && !queued[s]) {
          queued[s] = 1;
          work.push_back(s);
        }
      }
    }
    for (std::size_t bi = 0; bi < nblocks; ++bi) {
      if (!reached[bi]) continue;
      Bits cur = def_in[bi];
      const Instr* code = b_.block_start[bi];
      const std::size_t ninstrs = fn_.blocks[bi].instrs.size();
      for (std::size_t i = 0; i < ninstrs; ++i) {
        for_each_read(code[i], [&](Reg r) {
          if (!bit_test(cur, r)) needs_zero[r] = 1;
        });
        if (code[i].dst != kNoReg) bit_set(cur, code[i].dst);
      }
    }
  }
  if (has_safepoint_) {
    b_.ref_map.for_each([&](std::size_t r) {
      // (Slots past the registers are struct and byref storage, zeroed as a whole.)
      if (r >= fn_.num_params && r < nregs) needs_zero[r] = 1;
    });
  }
  zero_regs_.clear();
  for (std::size_t r = fn_.num_params; r < nregs; ++r)
    if (needs_zero[r]) zero_regs_.push_back(static_cast<Reg>(r));

  // 2. Backward liveness dataflow across blocks + predecessor counts.
  pred_count_.assign(nblocks, 0);
  if (nblocks > 0) pred_count_[0] = 1;
  live_in_.assign(nblocks, Bits(nwords, 0));
  live_out_.assign(nblocks, Bits(nwords, 0));
  std::vector<Bits> blk_use(nblocks, Bits(nwords, 0));
  std::vector<Bits> blk_def(nblocks, Bits(nwords, 0));
  std::vector<BlockId> succ;
  for (std::size_t bi = 0; bi < nblocks; ++bi) {
    successors(fn_.blocks[bi], succ);
    for (BlockId s : succ) ++pred_count_[s];
    const Instr* code = b_.block_start[bi];
    const std::size_t ninstrs = fn_.blocks[bi].instrs.size();
    for (std::size_t i = 0; i < ninstrs; ++i) {
      for_each_read(code[i], [&](Reg r) {
        if (!bit_test(blk_def[bi], r)) bit_set(blk_use[bi], r);
      });
      if (code[i].dst != kNoReg) bit_set(blk_def[bi], code[i].dst);
    }
  }
  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t bi = nblocks; bi-- > 0;) {
      Bits out(nwords, 0);
      successors(fn_.blocks[bi], succ);
      for (BlockId s : succ)
        for (std::size_t w = 0; w < nwords; ++w) out[w] |= live_in_[s][w];
      for (std::size_t w = 0; w < nwords; ++w) {
        uint64_t in_w = blk_use[bi][w] | (out[w] & ~blk_def[bi][w]);
        if (out[w] != live_out_[bi][w] || in_w != live_in_[bi][w]) changed = true;
        live_out_[bi][w] = out[w];
        live_in_[bi][w] = in_w;
      }
    }
  }
}

void BodyCompiler::compute_block_uses(std::size_t bi, const Instr* code, std::size_t ninstrs) {
  def_last_use_.assign(ninstrs, -1);
  std::vector<int32_t> last_read(fn_.regs.size(), -1);
  for (std::size_t r = 0; r < fn_.regs.size(); ++r)
    if (bit_test(live_out_[bi], r)) last_read[r] = static_cast<int32_t>(ninstrs);
  for (std::size_t i = ninstrs; i-- > 0;) {
    if (code[i].dst != kNoReg) {
      def_last_use_[i] = last_read[code[i].dst];
      last_read[code[i].dst] = -1;
    }
    for_each_read(code[i], [&](Reg r) {
      if (last_read[r] < static_cast<int32_t>(i)) last_read[r] = static_cast<int32_t>(i);
    });
  }
}
