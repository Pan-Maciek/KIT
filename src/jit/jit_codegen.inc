// IR → x86-64 code generation (BodyCompiler and asmjit glue).
// Included only from jit.cpp (same translation unit).

static_assert(std::is_standard_layout_v<Task::Frame>);
static_assert(std::is_standard_layout_v<Heap::AllocState>);
static_assert(std::is_standard_layout_v<Heap::BarrierState>);
static_assert(std::is_standard_layout_v<MethodTableHeader>);
static_assert(std::is_standard_layout_v<InterfaceDispatch>);
static_assert(std::is_standard_layout_v<EntryRecord>);
static_assert(std::is_standard_layout_v<JitContext>);

constexpr int32_t kFrameSize = sizeof(Task::Frame);
constexpr int32_t kOffFrameBody = offsetof(Task::Frame, body);
constexpr int32_t kOffFramePc = offsetof(Task::Frame, pc);
constexpr int32_t kOffFrameRegs = offsetof(Task::Frame, regs);
constexpr int32_t kOffTaskFrameTop = offsetof(Task, frame_top);
constexpr int32_t kOffTaskFrameEnd = offsetof(Task, frame_end);
constexpr int32_t kOffCtxTask = offsetof(JitContext, task);
constexpr int32_t kOffCtxCodeTable = offsetof(JitContext, code_table);
constexpr int32_t kOffCtxGlobals = offsetof(JitContext, globals);
constexpr int32_t kOffCtxSlotsEnd = offsetof(JitContext, slots_end);
constexpr int32_t kOffCtxAlloc = offsetof(JitContext, alloc);
constexpr int32_t kOffCtxGlobalReady = offsetof(JitContext, global_ready);
constexpr int32_t kOffCtxOldBegin = offsetof(JitContext, barrier) + offsetof(Heap::BarrierState, old_begin);
constexpr int32_t kOffCtxOldSpan = offsetof(JitContext, barrier) + offsetof(Heap::BarrierState, old_span);
constexpr int32_t kOffCtxTierCalls = offsetof(JitContext, tier_calls);
constexpr int32_t kOffCtxTierLoops = offsetof(JitContext, tier_loops);
constexpr int32_t kOffCtxT1Calls = offsetof(JitContext, t1_calls);
constexpr int32_t kOffCtxT1Loops = offsetof(JitContext, t1_loops);
constexpr int32_t kOffCtxCards = offsetof(JitContext, barrier) + offsetof(Heap::BarrierState, cards);
constexpr int32_t kOffAllocTop = offsetof(Heap::AllocState, top);
constexpr int32_t kOffAllocLimit = offsetof(Heap::AllocState, limit);
constexpr int32_t kOffAllocObjects = offsetof(Heap::AllocState, objects_allocated);
constexpr int32_t kOffMtParent = offsetof(MethodTableHeader, parent);
constexpr int32_t kOffMtVtableIds = offsetof(MethodTableHeader, vtable_ids);
constexpr int32_t kOffMtItablesFast = offsetof(MethodTableHeader, itables_fast);
constexpr int32_t kOffMtItablesCount = offsetof(MethodTableHeader, itables_count);
constexpr int32_t kOffIdIface = offsetof(InterfaceDispatch, iface);
constexpr int32_t kOffIdBodyIds = offsetof(InterfaceDispatch, body_ids);
constexpr int32_t kOffIdSize = sizeof(InterfaceDispatch);
constexpr int32_t kOffRecSavedRsp = offsetof(EntryRecord, saved_rsp);
constexpr int32_t kOffRecStatus = offsetof(EntryRecord, status);
constexpr int32_t kOffArrayLength = 16;   // ArrayObject::length (object.h)
constexpr int32_t kOffStringLength = 24;  // StringObject::byte_length (object.h)
constexpr int32_t kOffClosureBodyId = 16;   // ClosureObject::body_id (object.h)
constexpr int32_t kOffClosureNumCaps = 20;  // ClosureObject::num_captures (object.h)

const Gp kRegs = x86::rbx;
const Gp kCtx = x86::r12;
const Gp kTask = x86::r13;
const Gp kCode = x86::r14;
const Gp kFrame = x86::r15;

constexpr std::array<Gp, 6> kCacheRegs = {
    x86::r8, x86::r9, x86::r10, x86::rsi, x86::rdi, x86::r11,
};

class ErrorFlag : public ErrorHandler {
 public:
  void handle_error(Error err, const char* message, BaseEmitter*) override {
    if (!failed) std::fprintf(stderr, "kit: jit: asmjit error %u: %s\n", static_cast<unsigned>(err), message);
    failed = true;
  }
  bool failed = false;
};

x86::CondCode negate_cc(x86::CondCode cc) {
  switch (cc) {
    case x86::CondCode::kE: return x86::CondCode::kNE;
    case x86::CondCode::kNE: return x86::CondCode::kE;
    case x86::CondCode::kL: return x86::CondCode::kGE;
    case x86::CondCode::kGE: return x86::CondCode::kL;
    case x86::CondCode::kLE: return x86::CondCode::kG;
    case x86::CondCode::kG: return x86::CondCode::kLE;
    case x86::CondCode::kB: return x86::CondCode::kAE;
    case x86::CondCode::kAE: return x86::CondCode::kB;
    case x86::CondCode::kBE: return x86::CondCode::kA;
    case x86::CondCode::kA: return x86::CondCode::kBE;
    case x86::CondCode::kP: return x86::CondCode::kNP;
    case x86::CondCode::kNP: return x86::CondCode::kP;
    default: return cc;
  }
}

// Per block: 1 if some jump to it goes backwards (a loop header).
std::vector<uint8_t> loop_headers(const Function& fn) {
  std::vector<uint8_t> header(fn.blocks.size(), 0);
  for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi) {
    const Instr& term = fn.blocks[bi].instrs.back();
    if (term.op == Op::Jmp && term.b <= bi) header[term.b] = 1;
    else if (term.op == Op::Br) {
      if (term.b <= bi) header[term.b] = 1;
      if (term.c <= bi) header[term.c] = 1;
    } else if (term.op == Op::Switch) {
      const SwitchInfo& sw = fn.switches[static_cast<std::size_t>(term.imm)];
      if (sw.default_block <= bi) header[sw.default_block] = 1;
      for (const SwitchCase& c : sw.cases)
        if (c.target <= bi) header[c.target] = 1;
    }
  }
  return header;
}

class BodyCompiler {
 public:
  BodyCompiler(JitImpl& j, const FnBody& b, x86::Assembler& a, std::vector<Reloc>& relocs,
               std::vector<Label>& block_labels, int tier, const std::vector<DeoptPoint>* plan,
               std::vector<Label>* resume_labels)
      : relocs_(relocs),
        blocks_(block_labels),
        plan_(plan),
        resume_labels_(resume_labels),
        tier_(tier),
        counted_(tier < 2),
        profiled_(tier == 1),
        j_(j),
        b_(b),
        fn_(*b.fn),
        a_(a),
        nregs_(static_cast<int32_t>(b.fn->regs.size())),
        frame_slots_(static_cast<int32_t>(b.frame_slots)),
        non_null_(b.fn->regs.size(), 0) {
    if (tier == 3 && plan_) {
      for (const DeoptPoint& p : *plan_) {
        if (p.kind == DeoptPoint::Kind::Receiver) recv_bets_[(static_cast<uint64_t>(p.block) << 32) | p.index] = &p;
        else branch_bets_[p.block] = &p;
      }
    }
  }

  // Emits instructions `from`.. of block `bi`; the register cache is as it is.
  void emit_instrs(std::size_t bi, std::size_t from) {
    cur_block_ = bi;
    const Instr* code = b_.block_start[bi];
    const std::size_t ninstrs = fn_.blocks[bi].instrs.size();
    compute_block_uses(bi, code, ninstrs);
    for (std::size_t i = from; i < ninstrs; ++i) {
      cur_idx_ = static_cast<int32_t>(i);
      if (i + 2 == ninstrs && code[i + 1].op == Op::Br && can_fuse_br(code[i], code[i + 1], bi)) {
        emit_fused_br(code[i], code[i + 1], ninstrs);
        break;
      }
      emit(code[i]);
      if (active_region_ >= 0 && !is_terminator(code[i].op)) after_instr(code[i]);
    }
  }

  void run() {
    analyze();
    find_regions();
    blocks_.clear();
    for (std::size_t i = 0; i < fn_.blocks.size(); ++i) blocks_.push_back(a_.new_label());
    inner_.assign(fn_.blocks.size(), Label());
    for (const Region& r : regions_) inner_[r.header] = a_.new_label();
    prologue();
    for (std::size_t bi = 0; bi < fn_.blocks.size(); ++bi) {
      a_.bind(blocks_[bi]);
      enter_region(bi);
      if (!fell_through_) {
        cache_reset();
        std::fill(non_null_.begin(), non_null_.end(), 0);
      }
      fell_through_ = false;
      if (counted_ && is_header_[bi]) count_loop(static_cast<uint32_t>(bi));
      cur_block_ = bi;
      next_block_ = bi + 1;
      emit_instrs(bi, 0);
    }
    // Baseline entries for the bets of tier 3 code: the rest of a block, from an
    // instruction, with nothing in registers.
    if (tier_ == 2 && plan_) {
      resume_labels_->clear();
      for (const DeoptPoint& p : *plan_) {
        Label l = a_.new_label();
        resume_labels_->push_back(l);
        a_.bind(l);
        cache_reset();
        std::fill(non_null_.begin(), non_null_.end(), 0);
        fell_through_ = false;
        next_block_ = fn_.blocks.size() + 1;  // no falling through to a next block
        emit_instrs(p.resume_block, p.resume_index);
      }
    }
    // Out-of-line slow paths and error stubs.
    for (std::size_t i = 0; i < slow_.size(); ++i) slow_[i]();
    for (const Stub& s : stubs_) {
      a_.bind(s.label);
      if (leaf_no_frame_) {
        a_.sub(x86::rsp, 8);  // align rsp to 16 before helper call
        if (s.kind != kRaiseOverflow) {
          a_.lea(kFrame, x86::ptr(kFrame, kFrameSize));
          a_.lea(x86::rax, x86::ptr(kFrame, kFrameSize));
          a_.mov(x86::qword_ptr(kTask, kOffTaskFrameTop), x86::rax);
          emit_runtime_ptr(x86::rax, RelocKind::Body);
          a_.mov(x86::qword_ptr(kFrame, kOffFrameBody), x86::rax);
          a_.mov(x86::qword_ptr(kFrame, kOffFrameRegs), kRegs);
        }
      }
      a_.mov(x86::rdi, kCtx);
      a_.mov(x86::esi, s.kind);
      if (s.in) emit_pc(x86::rdx, s.in);
      else a_.xor_(x86::edx, x86::edx);
      call_helper(Helper::Raise);
      a_.int3();
    }
  }

 private:
  struct Stub {
    Label label;
    uint32_t kind;
    const Instr* in;
  };
  struct CacheEntry {
    Reg ir_reg = kNoReg;
    bool dirty = false;
    int32_t last_use = -1;
    uint32_t age = 0;
    bool pinned = false;  // a loop's register (see Region): never evicted, flushed or cleared inside the loop
  };

  static Mem slot(uint32_t r) { return x86::qword_ptr(kRegs, static_cast<int32_t>(r) * 8); }
  static Mem slot32(uint32_t r) { return x86::dword_ptr(kRegs, static_cast<int32_t>(r) * 8); }
  Mem callee_slot(std::size_t i) const { return x86::qword_ptr(kRegs, (frame_slots_ + static_cast<int32_t>(i)) * 8); }

  // The one place absolute addresses of runtime objects (Instrs, Functions,
  // RefMaps, bodies, MethodTables, string literals) enter the code; a
  // precompiled image would record a fixup here (docs/internals/jit.md).
  // The only way an address outside the code gets into it, so that precompiled
  // code can be relocated.
  void emit_runtime_ptr(const Gp& dst, RelocKind kind, uint32_t a = 0, uint32_t b = 0) {
    a_.movabs(dst, j_.reloc_value(b_, kind, a, b));
    relocs_.push_back({static_cast<uint32_t>(a_.offset() - 8), kind, a, b});
  }
  void emit_pc(const Gp& dst, const Instr* pc) {
    for (std::size_t bi = 0; bi < fn_.blocks.size(); ++bi) {
      const Instr* start = b_.block_start[bi];
      if (std::less_equal<>{}(start, pc) && std::less<>{}(pc, start + fn_.blocks[bi].instrs.size())) {
        emit_runtime_ptr(dst, RelocKind::Pc, static_cast<uint32_t>(bi), static_cast<uint32_t>(pc - start));
        return;
      }
    }
    assert(false && "pc outside the body");
  }
  void call_helper(Helper h) {
    emit_runtime_ptr(x86::r11, RelocKind::Helper, static_cast<uint32_t>(h));
    a_.call(x86::r11);
  }
  // Precompiled code allocates inline: a GC stress run does not load it.
  bool always_call_allocator() const { return !j_.precompiling && j_.vm.heap().stress(); }

  // GC barrier hooks (memory.md §5): every inline load / store of a ref from /
  // to a heap object goes through these. The load barrier is a no-op; the store
  // barrier marks the card of an old-generation slot, as Heap::store_ref does.
  // It clobbers rdx and the flags, so neither `slot` nor `value` may use rdx.
  void emit_load_barrier(const Gp& holder, const Mem& slot, const Gp& value) {
    (void)holder;
    (void)slot;
    (void)value;
  }
  void emit_store_barrier(const Gp& holder, const Mem& slot, const Gp& value) {
    (void)holder;
    (void)value;
    Label young = a_.new_label();
    a_.lea(x86::rdx, slot);
    a_.sub(x86::rdx, x86::qword_ptr(kCtx, kOffCtxOldBegin));
    a_.cmp(x86::rdx, x86::qword_ptr(kCtx, kOffCtxOldSpan));
    a_.jae(young);
    a_.shr(x86::rdx, kCardShift);
    a_.add(x86::rdx, x86::qword_ptr(kCtx, kOffCtxCards));
    a_.mov(x86::byte_ptr(x86::rdx), 1);
    a_.bind(young);
  }

  template <typename F>
  void for_each_read(const Instr& in, F&& f) const {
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

  void successors(const Block& b, std::vector<BlockId>& out) const {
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

  using Bits = std::vector<uint64_t>;
  static void bit_set(Bits& b, std::size_t r) { b[r / 64] |= uint64_t{1} << (r % 64); }
  static bool bit_test(const Bits& b, std::size_t r) { return ((b[r / 64] >> (r % 64)) & 1) != 0; }

  void analyze() {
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
    leaf_no_frame_ = !has_safepoint_ && !has_helper_ && !b_.has_loops && !b_.has_wide();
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

  void compute_block_uses(std::size_t bi, const Instr* code, std::size_t ninstrs) {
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

  // --- loop registers --------------------------------------------------------
  //
  // Tier 2/3 code keeps the hottest integer registers of an innermost loop without calls or
  // allocations (a Region) in machine registers for the whole loop, not just inside a block.
  // They are cache entries marked `pinned`, in the first entries of kCacheRegs. The slot of a
  // pinned register is always current (every definition is stored through, see after_instr),
  // so nothing that reads slots (error messages, deopt, the GC) can see a stale value, and
  // leaving the loop needs no code. Entering it loads them; the loop's back edges jump past
  // those loads (`target`).

  struct Region {
    uint32_t header = 0;
    std::vector<Reg> pins;  // pins[j] lives in kCacheRegs[j]
  };

  static bool int_kind(TypeKind k) {
    switch (k) {
      case TypeKind::I8: case TypeKind::U8: case TypeKind::I16: case TypeKind::U16: case TypeKind::I32:
      case TypeKind::U32: case TypeKind::I64: case TypeKind::U64: case TypeKind::Char: return true;
      default: return false;
    }
  }

  // Instructions whose templates only touch registers through the cache (checked by the tests
  // with every body compiled as tier 3), and which need no helper call.
  bool region_op_ok(const Instr& in) const {
    const OpInfo& info = op_info(in);
    switch (info.family) {
      case Family::ArrayLoad:
      case Family::ArrayStore:
      case Family::FieldLoad:
      case Family::FieldStore: {
        const TypeKind k = storage_kind(in);
        return int_kind(k) || k == TypeKind::Bool;
      }
      default: break;
    }
    switch (info.shape) {
      case Shape::Const: return int_kind(info.result) || info.result == TypeKind::Bool;
      case Shape::Mov: {
        const TypeKind k = fn_.regs[in.dst].type.kind;
        return int_kind(k) || k == TypeKind::Bool;
      }
      case Shape::Binary:
        if (!is_arithmetic(info.family) && !is_compare(info.family)) return false;  // division too: it only needs rax, rcx, rdx
        return int_kind(info.type) || info.type == TypeKind::Bool;
      case Shape::Br:
      case Shape::Switch:
      case Shape::Jmp: return true;
      default: return false;
    }
  }

  void find_regions() {
    regions_.clear();
    region_of_.clear();
    if (!j_.options.pin_loops || tier_ < 2 || (tier_ == 2 && plan_) || b_.has_wide()) return;
    const std::size_t nb = fn_.blocks.size();
    std::vector<std::vector<BlockId>> preds(nb);
    std::vector<BlockId> succ;
    for (std::size_t bi = 0; bi < nb; ++bi) {
      successors(fn_.blocks[bi], succ);
      for (BlockId s : succ) preds[s].push_back(static_cast<BlockId>(bi));
    }
    region_of_.assign(nb, -1);
    for (std::size_t h = 0; h < nb; ++h) {
      if (!is_header_[h]) continue;
      std::vector<uint8_t> in(nb, 0);
      std::vector<BlockId> work;
      in[h] = 1;
      bool back_edge = false;
      for (BlockId t : preds[h])
        if (t >= h) {
          back_edge = true;
          if (!in[t]) {
            in[t] = 1;
            work.push_back(t);
          }
        }
      if (!back_edge) continue;
      while (!work.empty()) {
        const BlockId x = work.back();
        work.pop_back();
        for (BlockId p : preds[x])
          if (!in[p]) {
            in[p] = 1;
            work.push_back(p);
          }
      }
      // One entry (the header), no loop inside, nothing that is not allowed, no overlap.
      bool ok = h == 0 || !in[0];
      bool stores = false;
      std::vector<uint32_t> weight(fn_.regs.size(), 0);
      for (std::size_t x = 0; ok && x < nb; ++x) {
        if (!in[x]) continue;
        if (region_of_[x] >= 0 || (x != h && is_header_[x])) ok = false;
        if (x != h)
          for (BlockId p : preds[x])
            if (!in[p]) ok = false;
        const Instr* code = b_.block_start[x];
        for (std::size_t i = 0; ok && i < fn_.blocks[x].instrs.size(); ++i) {
          if (!region_op_ok(code[i])) {
            ok = false;
            break;
          }
          const Shape sh = op_info(code[i]).shape;
          if (sh == Shape::Store || sh == Shape::FieldStore) stores = true;
          if (code[i].dst != kNoReg) ++weight[code[i].dst];
          for_each_read(code[i], [&](Reg r) { ++weight[r]; });
        }
      }
      if (!ok) continue;
      Region rg;
      rg.header = static_cast<uint32_t>(h);
      const std::size_t max_pins = stores ? 2 : 3;
      while (rg.pins.size() < max_pins) {
        Reg best = kNoReg;
        for (std::size_t r = 0; r < weight.size(); ++r)
          // Only values that come into the loop (carried around it, or read-only inputs): a
          // temporary of one iteration is better off in the block cache.
          if (weight[r] >= 2 && bit_test(live_in_[h], r) && int_kind(fn_.regs[r].type.kind) &&
              (best == kNoReg || weight[r] > weight[best]))
            best = static_cast<Reg>(r);
        if (best == kNoReg) break;
        rg.pins.push_back(best);
        weight[best] = 0;
      }
      if (rg.pins.empty()) continue;
      for (std::size_t x = 0; x < nb; ++x)
        if (in[x]) region_of_[x] = static_cast<int32_t>(regions_.size());
      regions_.push_back(std::move(rg));
    }
    j_.stats.pinned_loops += regions_.size();
    if (regions_.empty()) region_of_.clear();
  }

  // At the start of block `bi`: make the pinned registers those of its loop (or none), and at
  // the loop's header load them (the back edges jump to `inner_`, after the loads).
  void enter_region(std::size_t bi) {
    const int r = region_of_.empty() ? -1 : region_of_[bi];
    if (r != active_region_) {
      for (CacheEntry& e : cache_)
        if (e.pinned) e = {};
      active_region_ = r;
      if (r >= 0) {
        const Region& rg = regions_[static_cast<std::size_t>(r)];
        for (std::size_t j = 0; j < rg.pins.size(); ++j) cache_[j] = {rg.pins[j], false, -1, ++age_, true};
      }
    }
    if (r >= 0 && regions_[static_cast<std::size_t>(r)].header == bi) {
      const Region& rg = regions_[static_cast<std::size_t>(r)];
      for (std::size_t j = 0; j < rg.pins.size(); ++j) a_.mov(kCacheRegs[j], slot(rg.pins[j]));
      a_.align(AlignMode::kCode, 16);  // the back edge lands here every iteration
      a_.bind(inner_[bi]);
    }
  }

  // After an instruction inside a loop: a pinned register it defined is stored through.
  void after_instr(const Instr& in) {
    if (in.dst == kNoReg) return;
    const Region& rg = regions_[static_cast<std::size_t>(active_region_)];
    for (std::size_t j = 0; j < rg.pins.size(); ++j) {
      if (rg.pins[j] != in.dst) continue;
      CacheEntry& e = cache_[j];
      assert(e.pinned && e.ir_reg == in.dst);
      if (e.dirty) {
        a_.mov(slot(in.dst), kCacheRegs[j]);
        e.dirty = false;
      } else if (def_last_use_[static_cast<std::size_t>(cur_idx_)] != -1) {
        a_.mov(kCacheRegs[j], slot(in.dst));  // the template wrote only the slot
      }
      return;
    }
  }

  // --- intra-block GP register cache -----------------------------------------

  void cache_reset() {
    for (CacheEntry& e : cache_)
      if (!e.pinned) e = {};
  }

  int find_cache(Reg r) const {
    for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k)
      if (cache_[k].ir_reg == r) return k;
    return -1;
  }

  void kill_reg(Reg r) {
    // A pinned register keeps its entry: the definition it stands for is dead, so nobody reads it.
    if (int k = find_cache(r); k >= 0 && !cache_[k].pinned) cache_[k] = {};
  }

  int alloc_slot(Reg pin1, Reg pin2, int32_t min_live) {
    for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k)
      if (cache_[k].ir_reg == kNoReg && !cache_[k].pinned) return k;
    // Dead dirty slots cost zero stores and lose nothing.
    for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k) {
      const CacheEntry& e = cache_[k];
      if (!e.pinned && e.ir_reg != pin1 && e.ir_reg != pin2 && e.dirty && e.last_use < min_live) return k;
    }
    // LRU clean slot costs zero stores.
    int best_clean = -1;
    for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k) {
      const CacheEntry& e = cache_[k];
      if (!e.pinned && e.ir_reg != pin1 && e.ir_reg != pin2 && !e.dirty) {
        if (best_clean < 0 || e.age < cache_[best_clean].age) best_clean = k;
      }
    }
    if (best_clean >= 0) return best_clean;
    // LRU dirty slot.
    int best_dirty = -1;
    for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k) {
      const CacheEntry& e = cache_[k];
      if (!e.pinned && e.ir_reg != pin1 && e.ir_reg != pin2) {
        if (best_dirty < 0 || e.age < cache_[best_dirty].age) best_dirty = k;
      }
    }
    assert(best_dirty >= 0);
    const CacheEntry& victim = cache_[best_dirty];
    if (victim.dirty && victim.last_use >= min_live) a_.mov(slot(victim.ir_reg), kCacheRegs[best_dirty]);
    return best_dirty;
  }

  Gp get_reg(Reg r, Reg pin1 = kNoReg, Reg pin2 = kNoReg) {
    if (int k = find_cache(r); k >= 0) {
      cache_[k].age = ++age_;
      return kCacheRegs[k];
    }
    int k = alloc_slot(pin1, pin2, cur_idx_);
    Gp phys = kCacheRegs[k];
    a_.mov(phys, slot(r));
    cache_[k] = {r, false, cur_idx_, ++age_};
    return phys;
  }

  Gp def_reg(Reg dst, int32_t last_use, Reg pin1 = kNoReg, Reg pin2 = kNoReg) {
    if (int k = find_cache(dst); k >= 0) {
      cache_[k].dirty = true;
      cache_[k].last_use = last_use;
      cache_[k].age = ++age_;
      return kCacheRegs[k];
    }
    int k = alloc_slot(pin1, pin2, cur_idx_ + 1);
    Gp phys = kCacheRegs[k];
    cache_[k] = {dst, true, last_use, ++age_};
    return phys;
  }

  // Reuses `src_a`'s cache slot in-place when `src_a` is dirty and dead after
  // this instruction, avoiding an extra mov copy in linear chains.
  Gp def_reg_reuse(Reg dst, int32_t last_use, Reg src_a, Reg pin2 = kNoReg) {
    if (src_a != kNoReg && src_a != pin2) {
      int ks = find_cache(src_a);
      const int kd0 = find_cache(dst);
      if (ks >= 0 && !cache_[ks].pinned && (kd0 < 0 || !cache_[kd0].pinned) && cache_[ks].dirty &&
          cache_[ks].last_use == cur_idx_) {
        if (int kd = find_cache(dst); kd >= 0 && kd != ks) cache_[kd] = {};
        cache_[ks] = {dst, true, last_use, ++age_};
        return kCacheRegs[ks];
      }
    }
    return def_reg(dst, last_use, src_a, pin2);
  }

  void load_gp_no_alloc(const Gp& dst, Reg r) {
    if (int k = find_cache(r); k >= 0) {
      cache_[k].age = ++age_;
      if (dst != kCacheRegs[k]) a_.mov(dst, kCacheRegs[k]);
    } else {
      a_.mov(dst, slot(r));
    }
  }

  void load_gp32_no_alloc(const Gp& dst32, Reg r) {
    if (int k = find_cache(r); k >= 0) {
      cache_[k].age = ++age_;
      if (dst32.r64() != kCacheRegs[k]) a_.mov(dst32, kCacheRegs[k].r32());
    } else {
      a_.mov(dst32, slot32(r));
    }
  }

  // Emits ONLY mov instructions — preserves CPU flags across flush_all().
  void flush_all(int32_t min_live) {
    for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k) {
      const CacheEntry& e = cache_[k];
      if (e.pinned) continue;  // the slot is always current
      if (e.ir_reg != kNoReg && e.dirty && e.last_use >= min_live) a_.mov(slot(e.ir_reg), kCacheRegs[k]);
      cache_[k] = {};
    }
  }

  bool can_fallthrough_cache() const {
    // Not in baseline code with deopt entries: their copies of a block end jump to blocks, and
    // those must not expect registers inherited from their one predecessor.
    if (tier_ == 2 && plan_) return false;
    return next_block_ < fn_.blocks.size() && pred_count_[next_block_] == 1 && !is_header_[next_block_];
  }

  // Like flush_all, but keeps clean copies of registers live into `target_blk`
  // so a single-predecessor fallthrough block avoids reloading them.
  void flush_keep_clean(int32_t min_live, std::size_t target_blk) {
    for (int k = 0; k < static_cast<int>(kCacheRegs.size()); ++k) {
      CacheEntry& e = cache_[k];
      if (e.ir_reg == kNoReg || e.pinned) continue;
      if (e.dirty && e.last_use >= min_live) a_.mov(slot(e.ir_reg), kCacheRegs[k]);
      if (bit_test(live_in_[target_blk], e.ir_reg)) {
        e.dirty = false;
        e.last_use = -1;
      } else {
        e = {};
      }
    }
  }

  void load_f64(const x86::Vec& xmm, Reg r) {
    if (int k = find_cache(r); k >= 0) {
      cache_[k].age = ++age_;
      a_.movq(xmm, kCacheRegs[k]);
    } else {
      a_.movsd(xmm, slot(r));
    }
  }

  void store_f64(Reg dst, const x86::Vec& xmm) {
    kill_reg(dst);
    if (def_last_use_[cur_idx_] != -1) a_.movsd(slot(dst), xmm);
  }

  Label raise(uint32_t kind, const Instr* in) {
    Label l = a_.new_label();
    stubs_.push_back({l, kind, in});
    return l;
  }

  void prologue() {
    Label overflow = raise(kRaiseOverflow, nullptr);
    if (leaf_no_frame_) {
      a_.lea(x86::rax, x86::ptr(kFrame, kFrameSize));
      a_.cmp(x86::rax, x86::qword_ptr(kTask, kOffTaskFrameEnd));
      a_.jae(overflow);
      a_.lea(x86::rcx, x86::ptr(kRegs, frame_slots_ * 8));
      a_.cmp(x86::rcx, x86::qword_ptr(kCtx, kOffCtxSlotsEnd));
      a_.ja(overflow);
    } else {
      a_.push(kFrame);  // also aligns rsp to 16 for helper calls
      a_.lea(kFrame, x86::ptr(kFrame, kFrameSize));
      a_.cmp(kFrame, x86::qword_ptr(kTask, kOffTaskFrameEnd));
      a_.jae(overflow);
      a_.lea(x86::rcx, x86::ptr(kRegs, frame_slots_ * 8));
      a_.cmp(x86::rcx, x86::qword_ptr(kCtx, kOffCtxSlotsEnd));
      a_.ja(overflow);
      a_.lea(x86::rax, x86::ptr(kFrame, kFrameSize));
      a_.mov(x86::qword_ptr(kTask, kOffTaskFrameTop), x86::rax);
      emit_runtime_ptr(x86::rax, RelocKind::Body);
      a_.mov(x86::qword_ptr(kFrame, kOffFrameBody), x86::rax);
      a_.mov(x86::qword_ptr(kFrame, kOffFrameRegs), kRegs);
    }
    if (!zero_regs_.empty()) {
      if (zero_regs_.size() > 16 &&
          static_cast<std::size_t>(zero_regs_.back() - zero_regs_.front() + 1) == zero_regs_.size()) {
        a_.lea(x86::rdi, x86::ptr(kRegs, static_cast<int32_t>(zero_regs_.front()) * 8));
        a_.mov(x86::ecx, static_cast<uint32_t>(zero_regs_.size()));
        a_.xor_(x86::eax, x86::eax);
        a_.rep().stos(x86::qword_ptr(x86::rdi), x86::rax);
      } else {
        a_.xor_(x86::eax, x86::eax);
        for (Reg r : zero_regs_) a_.mov(slot(r), x86::rax);
      }
    }
    if (b_.has_wide()) prologue_wide();
    if (counted_ && !leaf_no_frame_) count_call();
  }

  // Tier 3: what failing the bet `p` does: tell the runtime, resume in baseline code.
  Label deopt_stub(const DeoptPoint& p) {
    Label l = a_.new_label();
    slow_.push_back([this, l, id = p.id] {
      a_.bind(l);
      a_.mov(x86::rdi, kCtx);
      emit_runtime_ptr(x86::rsi, RelocKind::Body);
      a_.mov(x86::edx, id);
      call_helper(Helper::Deopt);
      a_.jmp(x86::rax);
    });
    return l;
  }

  const DeoptPoint* receiver_bet() const {
    if (recv_bets_.empty()) return nullptr;
    auto it = recv_bets_.find((static_cast<uint64_t>(cur_block_) << 32) | static_cast<uint32_t>(cur_idx_));
    return it == recv_bets_.end() ? nullptr : it->second;
  }

  // Tier-up counters (docs/internals/jit.md). Both run with every IR value in its slot:
  // the prologue has only the arguments, and a loop header never inherits the
  // register cache (can_fallthrough_cache).
  void count_call() {
    Label hot = a_.new_label(), resume = a_.new_label();
    emit_runtime_ptr(x86::rax, RelocKind::Counters, static_cast<uint32_t>(tier_));
    a_.mov(x86::ecx, x86::dword_ptr(x86::rax, static_cast<int32_t>(offsetof(FnBody::Counters, calls))));
    a_.inc(x86::ecx);
    a_.mov(x86::dword_ptr(x86::rax, static_cast<int32_t>(offsetof(FnBody::Counters, calls))), x86::ecx);
    a_.cmp(x86::ecx, x86::dword_ptr(kCtx, tier_ == 0 ? kOffCtxTierCalls : kOffCtxT1Calls));
    a_.jae(hot);
    a_.bind(resume);
    slow_.push_back([this, hot, resume] {
      a_.bind(hot);
      call_hot(kNoBlock);
      a_.jmp(resume);
    });
  }

  void count_loop(uint32_t block) {
    Label hot = a_.new_label(), resume = a_.new_label();
    emit_runtime_ptr(x86::rax, RelocKind::Counters, static_cast<uint32_t>(tier_));
    a_.mov(x86::ecx, x86::dword_ptr(x86::rax, static_cast<int32_t>(offsetof(FnBody::Counters, loops))));
    a_.inc(x86::ecx);
    a_.mov(x86::dword_ptr(x86::rax, static_cast<int32_t>(offsetof(FnBody::Counters, loops))), x86::ecx);
    a_.cmp(x86::ecx, x86::dword_ptr(kCtx, tier_ == 0 ? kOffCtxTierLoops : kOffCtxT1Loops));
    a_.jae(hot);
    a_.bind(resume);
    slow_.push_back([this, hot, resume, block] {
      a_.bind(hot);
      call_hot(block);
      a_.test(x86::rax, x86::rax);
      a_.jz(resume);
      a_.jmp(x86::rax);  // the same block of the new code: same frame, same stack
    });
  }

  // taken += cond; total += 1. Clobbers rax, rcx and the flags: before the test of `br`.
  void profile_branch(const Instr& in) {
    emit_runtime_ptr(x86::rax, RelocKind::Branch, static_cast<uint32_t>(cur_block_));
    if (int k = find_cache(in.a); k >= 0) a_.mov(x86::ecx, kCacheRegs[k].r32());
    else a_.mov(x86::ecx, slot32(in.a));
    a_.add(x86::qword_ptr(x86::rax, static_cast<int32_t>(offsetof(BranchProfile, taken))), x86::rcx);
    a_.inc(x86::qword_ptr(x86::rax, static_cast<int32_t>(offsetof(BranchProfile, total))));
  }

  // Counts the class of the receiver, whose MethodTable is in rdx. Clobbers rax, rdi and the flags.
  void profile_receiver(std::size_t call_index) {
    Label done = a_.new_label();
    emit_runtime_ptr(x86::rdi, RelocKind::Receiver, static_cast<uint32_t>(call_index));
    for (int i = 0; i < ReceiverProfile::kEntries; ++i) {
      const int32_t at = static_cast<int32_t>(offsetof(ReceiverProfile, entries) + i * sizeof(ReceiverProfile::Entry));
      Label hit = a_.new_label(), next = a_.new_label();
      a_.mov(x86::rax, x86::qword_ptr(x86::rdi, at));
      a_.cmp(x86::rax, x86::rdx);
      a_.je(hit);
      a_.test(x86::rax, x86::rax);
      a_.jnz(next);
      a_.mov(x86::qword_ptr(x86::rdi, at), x86::rdx);  // a free entry: claim it
      a_.bind(hit);
      a_.inc(x86::qword_ptr(x86::rdi, at + static_cast<int32_t>(offsetof(ReceiverProfile::Entry, count))));
      a_.jmp(done);
      a_.bind(next);
    }
    a_.inc(x86::qword_ptr(x86::rdi, static_cast<int32_t>(offsetof(ReceiverProfile, other))));
    a_.bind(done);
  }

  void call_hot(uint32_t block) {
    a_.mov(x86::rdi, kCtx);
    emit_runtime_ptr(x86::rsi, RelocKind::Body);
    a_.mov(x86::edx, block);
    a_.mov(x86::ecx, static_cast<uint32_t>(tier_));
    call_helper(Helper::Hot);
  }

  void load_b_f64(const x86::Vec& dst, const Instr& in) {
    if (in.imm_b()) {
      a_.mov(x86::rax, static_cast<uint64_t>(fn_.const_value(in)));
      a_.movq(dst, x86::rax);
    } else {
      load_f64(dst, in.b);
    }
  }

  void null_check(const Gp& r, const Instr& in) {
    a_.test(r, r);
    a_.jz(raise(kRaiseNull, &in));
  }

  void set_return_pc(const Instr& in) {
    emit_pc(x86::rax, &in + 1);
    a_.mov(x86::qword_ptr(kFrame, kOffFramePc), x86::rax);
  }

  // Calls the body whose id is in rax (arguments already in the callee window).
  void call_body_in_rax() {
    a_.lea(kRegs, x86::ptr(kRegs, frame_slots_ * 8));
    a_.call(x86::qword_ptr(kCode, x86::rax, 3));
    a_.lea(kRegs, x86::ptr(kRegs, -frame_slots_ * 8));
  }

  void emit_call(const Instr& in) {
    const auto call_index = static_cast<std::size_t>(in.imm);
    const CallInfo& ci = fn_.calls[call_index];
    // A bet on the receiver: baseline code re-executes this instruction, so
    // everything it reads must be in its slot before the guard.
    const DeoptPoint* bet = receiver_bet();
    if (bet) flush_all(cur_idx_);
    for (std::size_t i = 0; i < ci.args.size(); ++i) pass_arg(ci.args[i], i);
    // call.t's virtual forms answer for the same reference and for null without a call.
    const bool is_t = in.op == Op::EqVirt || in.op == Op::HashVirt;
    bool recv_nn = (in.op != Op::Call && !ci.args.empty()) && (non_null_[ci.args[0]] != 0 || (in.flags & kNonNull));
    flush_all(cur_idx_ + 1);
    Label done = a_.new_label(), yes = a_.new_label(), no = a_.new_label();
    if (is_t) {
      a_.mov(x86::rax, callee_slot(0));
      if (in.op == Op::EqVirt) {
        a_.mov(x86::rcx, callee_slot(1));
        a_.cmp(x86::rax, x86::rcx);
        a_.je(yes);
        a_.test(x86::rcx, x86::rcx);
        a_.jz(no);
      }
      a_.test(x86::rax, x86::rax);
      a_.jz(no);
    }
    set_return_pc(in);
    if (in.op == Op::Call) {
      const FnBody* cb = b_.call_target[call_index];
      if (!cb) {
        auto res = j_.resolve_call(b_, call_index);
        if (!res) {
          a_.jmp(raise(kRaiseResolveCall, &in));
          return;
        }
        cb = *res;
      }
      a_.mov(x86::eax, cb->id);
    } else {
      a_.mov(x86::rsi, callee_slot(0));
      if (!recv_nn && !is_t) {
        null_check(x86::rsi, in);
        non_null_[ci.args[0]] = 1;
      }
      Label slow_disp = a_.new_label(), got_id = a_.new_label();
      a_.mov(x86::rdx, x86::qword_ptr(x86::rsi));  // recv->mt()
      if (profiled_ && !is_t) profile_receiver(call_index);
      if (bet) {
        emit_runtime_ptr(x86::rcx, RelocKind::SpecMt, bet->id);
        a_.cmp(x86::rdx, x86::rcx);
        a_.jne(deopt_stub(*bet));
        a_.mov(x86::eax, bet->target->id);
      } else if (in.op != Op::CallIface) {
        a_.mov(x86::rcx, x86::qword_ptr(x86::rdx, kOffMtVtableIds));
        a_.mov(x86::eax, x86::dword_ptr(x86::rcx, static_cast<int32_t>(ci.slot_index) * 4));
        a_.cmp(x86::eax, -1);
        a_.je(slow_disp);
      } else {
        Label loop_it = a_.new_label(), found_it = a_.new_label();
        a_.mov(x86::ecx, x86::dword_ptr(x86::rdx, kOffMtItablesCount));
        a_.test(x86::ecx, x86::ecx);
        a_.jz(slow_disp);
        a_.mov(x86::rdx, x86::qword_ptr(x86::rdx, kOffMtItablesFast));
        emit_runtime_ptr(x86::r8, RelocKind::CallIfaceMt, static_cast<uint32_t>(call_index));
        a_.bind(loop_it);
        a_.cmp(x86::qword_ptr(x86::rdx, kOffIdIface), x86::r8);
        a_.je(found_it);
        a_.add(x86::rdx, kOffIdSize);
        a_.dec(x86::ecx);
        a_.jnz(loop_it);
        a_.jmp(slow_disp);
        a_.bind(found_it);
        a_.mov(x86::rcx, x86::qword_ptr(x86::rdx, kOffIdBodyIds));
        a_.mov(x86::eax, x86::dword_ptr(x86::rcx, static_cast<int32_t>(ci.slot_index) * 4));
        a_.cmp(x86::eax, -1);
        a_.je(slow_disp);
      }
      a_.bind(got_id);
      if (!bet)
        slow_.push_back([this, slow_disp, got_id, call_index, &in] {
          a_.bind(slow_disp);
          a_.mov(x86::rdi, kCtx);
          // rsi holds recv.
          emit_runtime_ptr(x86::rdx, RelocKind::Body);
          a_.mov(x86::ecx, static_cast<uint32_t>(call_index));
          a_.mov(x86::r8d, static_cast<uint32_t>(in.op));
          call_helper(Helper::Dispatch);
          a_.test(x86::rax, x86::rax);
          a_.js(raise(kRaisePending, &in));
          a_.jmp(got_id);
        });
    }
    call_body_in_rax();
    if (is_t) {
      a_.jmp(done);
      a_.bind(yes);
      a_.mov(x86::eax, 1);
      a_.jmp(done);
      a_.bind(no);
      a_.xor_(x86::eax, x86::eax);
    }
    a_.bind(done);
    take_result(in);
  }

  // A scalar argument goes into the callee window; a struct or byref argument
  // is passed as the address of its storage, which the callee copies.
  void pass_arg(Reg r, std::size_t i) {
    if (is_wide_reg(r)) {
      a_.lea(x86::rax, wide_mem(r));
      a_.mov(callee_slot(i), x86::rax);
    } else if (int k = find_cache(r); k >= 0) {
      cache_[k].age = ++age_;
      a_.mov(callee_slot(i), kCacheRegs[k]);
    } else {
      a_.mov(x86::rax, slot(r));
      a_.mov(callee_slot(i), x86::rax);
    }
  }

  // The call's result in rax: a value, or for a struct the address of the
  // callee's storage, which nothing has touched since it returned.
  void take_result(const Instr& in) {
    if (in.dst == kNoReg) return;
    non_null_[in.dst] = 0;
    if (is_wide_reg(in.dst)) {
      a_.mov(x86::rcx, x86::rax);
      a_.lea(x86::rdx, wide_mem(in.dst));
      copy_bytes(x86::rcx, x86::rdx, wide_slots(in.dst) * 8);
      return;
    }
    if (def_last_use_[cur_idx_] != -1) {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rax);
    }
  }

  void emit_closure_call(const Instr& in) {
    const auto call_index = static_cast<std::size_t>(in.imm);
    const CallInfo& ci = fn_.calls[call_index];
    pass_arg(in.a, 0);
    for (std::size_t i = 0; i < ci.args.size(); ++i) pass_arg(ci.args[i], 1 + i);
    bool clo_nn = non_null_[in.a] != 0;
    flush_all(cur_idx_ + 1);
    set_return_pc(in);
    a_.mov(x86::rsi, callee_slot(0));
    if (!clo_nn) {
      null_check(x86::rsi, in);
      non_null_[in.a] = 1;
    }
    a_.mov(x86::eax, x86::dword_ptr(x86::rsi, kOffClosureBodyId));
    call_body_in_rax();
    take_result(in);
  }

  // True if `t` computes in a full 64-bit register.
  static bool is_wide(TypeKind t) { return t != TypeKind::I32 && t != TypeKind::U32; }
  static bool is_unsigned(TypeKind t) { return t == TypeKind::U32 || t == TypeKind::U64; }

  // Magic numbers for division by a constant (Hacker's Delight ch. 10; Granlund-Montgomery for unsigned).
  struct SMagic { int64_t m; int s; };
  template <typename T>  // T = uint32_t or uint64_t: the width of the dividend
  static SMagic signed_magic(int64_t sd) {
    constexpr int N = sizeof(T) * 8;
    const T two = T{1} << (N - 1);
    const T d = static_cast<T>(sd);
    const T ad = sd < 0 ? T{0} - d : d;
    const T t = two + (d >> (N - 1));
    const T anc = t - 1 - t % ad;
    int p = N - 1;
    T q1 = two / anc, r1 = two - q1 * anc, q2 = two / ad, r2 = two - q2 * ad, delta;
    do {
      ++p;
      q1 *= 2, r1 *= 2;
      if (r1 >= anc) ++q1, r1 -= anc;
      q2 *= 2, r2 *= 2;
      if (r2 >= ad) ++q2, r2 -= ad;
      delta = ad - r2;
    } while (q1 < delta || (q1 == delta && r1 == 0));
    T m = q2 + 1;
    if (sd < 0) m = T{0} - m;
    return {static_cast<int64_t>(static_cast<std::make_signed_t<T>>(m)), p - N};
  }

  // Division or remainder by the constant in `in`, result in rax. Returns false (and emits nothing)
  // for the divisors left to the generic code: 0 (raises), 1, -1 and the most negative value.
  bool emit_div_const(const Instr& in, const Gp& ga, bool wide, bool rem, bool uns) {
    const int N = wide ? 64 : 32;
    const int64_t val = fn_.const_value(in);
    int64_t sd = wide ? val : static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
    uint64_t ud = wide ? static_cast<uint64_t>(val) : static_cast<uint32_t>(in.imm);
    const Gp ax = wide ? x86::rax : x86::eax, dx = wide ? x86::rdx : x86::edx;
    const Gp x = wide ? ga : Gp(ga.r32());
    auto is_pow2 = [](uint64_t v) { return v != 0 && (v & (v - 1)) == 0; };
    auto and_imm = [&](const Gp& r, int64_t v) {  // r &= v (v sign-extended to the width)
      if (wide && (v < INT32_MIN || v > INT32_MAX)) {
        a_.mov(x86::rcx, static_cast<uint64_t>(v));
        a_.and_(r, x86::rcx);
      } else {
        a_.and_(r, Imm(static_cast<int32_t>(v)));
      }
    };
    auto imul_imm = [&](const Gp& r, int64_t v) {  // r *= v
      if (wide && (v < INT32_MIN || v > INT32_MAX)) {
        a_.mov(x86::rcx, static_cast<uint64_t>(v));
        a_.imul(r, x86::rcx);
      } else {
        a_.imul(r, r, Imm(static_cast<int32_t>(v)));
      }
    };
    if (uns) {
      if (ud < 2) return false;
    } else {
      const int64_t min = wide ? INT64_MIN : INT32_MIN;
      if (sd == 0 || sd == 1 || sd == -1 || sd == min) return false;
    }
    non_null_[in.dst] = 0;
    if (def_last_use_[cur_idx_] == -1) return true;  // cannot trap: nothing to do
    if (uns) {
      if (is_pow2(ud)) {
        const int k = std::countr_zero(ud);
        a_.mov(ax, x);
        if (rem) and_imm(ax, static_cast<int64_t>(ud - 1));
        else a_.shr(ax, k);
        return true;
      }
      const int L = 64 - std::countl_zero(ud - 1);  // ceil(log2 d)
      const uint64_t r = (L == 64 ? 0 : uint64_t{1} << L) - ud;  // 2^L - d, below d
      uint64_t m;
      if (!wide) {
        m = (r << 32) / ud + 1;
      } else {  // floor(r * 2^64 / d) by long division
        uint64_t rest = r, q = 0;
        for (int i = 0; i < 64; ++i) {
          const bool carry = (rest >> 63) != 0;
          rest <<= 1, q <<= 1;
          if (carry || rest >= ud) rest -= ud, q |= 1;
        }
        m = q + 1;
      }
      if (wide) a_.mov(x86::rax, Imm(m));
      else a_.mov(x86::eax, Imm(static_cast<uint32_t>(m)));
      a_.mul(dx, ax, x);  // dx = high half of m * x
      a_.mov(ax, x);
      a_.sub(ax, dx);
      a_.shr(ax, 1);
      a_.add(ax, dx);
      if (L > 1) a_.shr(ax, L - 1);
      if (rem) {
        imul_imm(ax, static_cast<int64_t>(ud));
        a_.mov(dx, x);
        a_.sub(dx, ax);
        a_.mov(ax, dx);
      }
      return true;
    }
    const uint64_t ad = sd < 0 ? 0 - static_cast<uint64_t>(sd) : static_cast<uint64_t>(sd);
    if (is_pow2(ad)) {
      const int k = std::countr_zero(ad);
      // ax = x + (x < 0 ? 2^k - 1 : 0)
      a_.mov(ax, x);
      a_.sar(ax, N - 1);
      a_.shr(ax, N - k);
      a_.add(ax, x);
      if (rem) {
        and_imm(ax, -static_cast<int64_t>(ad));
        a_.neg(ax);
        a_.add(ax, x);
      } else {
        a_.sar(ax, k);
        if (sd < 0) a_.neg(ax);
      }
      return true;
    }
    const SMagic mg = wide ? signed_magic<uint64_t>(sd) : signed_magic<uint32_t>(sd);
    if (wide) a_.mov(x86::rax, Imm(mg.m));
    else a_.mov(x86::eax, Imm(static_cast<int32_t>(mg.m)));
    a_.imul(dx, ax, x);  // dx = high half of m * x
    if (sd > 0 && mg.m < 0) a_.add(dx, x);
    if (sd < 0 && mg.m > 0) a_.sub(dx, x);
    if (mg.s > 0) a_.sar(dx, mg.s);
    a_.mov(ax, dx);
    a_.shr(ax, N - 1);
    a_.add(ax, dx);
    if (rem) {
      imul_imm(ax, sd);
      a_.mov(dx, x);
      a_.sub(dx, ax);
      a_.mov(ax, dx);
    }
    return true;
  }

  void emit_div(const Instr& in) {
    const OpInfo& info = op_info(in);
    const bool wide = is_wide(info.type), rem = info.family == Family::Rem;
    const Gp ax = wide ? x86::rax : x86::eax, cx = wide ? x86::rcx : x86::ecx, dx = wide ? x86::rdx : x86::edx;
    auto sized = [&](const Gp& r) -> Gp { return wide ? r : Gp(r.r32()); };
    Gp ga = get_reg(in.a);
    if (in.imm_b()) {
      const bool had_result = def_last_use_[cur_idx_] != -1;
      if (emit_div_const(in, ga, wide, rem, is_unsigned(info.type))) {
        if (had_result) {
          Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
          a_.mov(sized(gd), ax);
        } else {
          kill_reg(in.dst);
        }
        return;
      }
    }
    Label normal = a_.new_label(), store = a_.new_label();
    if (in.imm_b()) {
      if (wide) a_.mov(x86::rcx, static_cast<uint64_t>(fn_.const_value(in)));
      else a_.mov(x86::ecx, static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
    } else {
      Gp gb = get_reg(in.b, in.a);
      a_.mov(cx, sized(gb));
    }
    a_.mov(ax, sized(ga));
    a_.test(cx, cx);
    a_.jz(raise(kRaiseDivZero, &in));
    if (is_unsigned(info.type)) {
      a_.xor_(x86::edx, x86::edx);
      a_.div(dx, ax, cx);
    } else {
      a_.cmp(cx, -1);
      a_.jne(normal);
      if (rem) a_.xor_(x86::eax, x86::eax);
      else a_.neg(ax);  // MIN / -1 wraps to MIN
      a_.jmp(store);
      a_.bind(normal);
      if (wide) a_.cqo(x86::rdx, x86::rax);
      else a_.cdq(x86::edx, x86::eax);
      a_.idiv(dx, ax, cx);
    }
    if (rem) a_.mov(ax, dx);
    a_.bind(store);
    non_null_[in.dst] = 0;
    if (def_last_use_[cur_idx_] != -1) {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(sized(gd), ax);
    } else {
      kill_reg(in.dst);
    }
  }

  enum class Lea { None, Add, Sub };  // a three-operand form through `lea`, which leaves the flags alone

  template <typename F>
  void bin32(const Instr& in, F op, Lea lea = Lea::None) {
    non_null_[in.dst] = 0;
    Gp ga = get_reg(in.a);
    if (in.imm_b()) {
      if (def_last_use_[cur_idx_] == -1) {
        kill_reg(in.dst);
        return;
      }
      Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
      const auto c = static_cast<int32_t>(static_cast<uint32_t>(in.imm));
      if (gd != ga && lea != Lea::None) {
        a_.lea(gd.r32(), x86::ptr(ga, lea == Lea::Sub ? static_cast<int32_t>(0u - static_cast<uint32_t>(c)) : c));
        return;
      }
      if (gd != ga) a_.mov(gd.r32(), ga.r32());
      op(gd.r32(), Imm(c));
      return;
    }
    Gp gb = get_reg(in.b, in.a);
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    if (in.dst == in.b && in.dst != in.a) {
      a_.mov(x86::eax, ga.r32());
      op(x86::eax, gb.r32());
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd.r32(), x86::eax);
      return;
    }
    Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a, in.b == in.a ? kNoReg : in.b);
    if (gd != ga && lea == Lea::Add) {
      a_.lea(gd.r32(), x86::ptr(ga, gb));
      return;
    }
    if (gd != ga) a_.mov(gd.r32(), ga.r32());
    op(gd.r32(), gb.r32());
  }

  template <typename F>
  void bin64(const Instr& in, F op, Lea lea = Lea::None) {
    non_null_[in.dst] = 0;
    Gp ga = get_reg(in.a);
    if (in.imm_b()) {
      if (def_last_use_[cur_idx_] == -1) {
        kill_reg(in.dst);
        return;
      }
      const int64_t c = fn_.const_value(in);
      if (c >= INT32_MIN && c <= INT32_MAX) {
        Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
        if (gd != ga && lea != Lea::None && c != INT32_MIN) {
          a_.lea(gd, x86::ptr(ga, lea == Lea::Sub ? -static_cast<int32_t>(c) : static_cast<int32_t>(c)));
          return;
        }
        if (gd != ga) a_.mov(gd, ga);
        op(gd, Imm(c));
      } else {
        a_.mov(x86::rcx, static_cast<uint64_t>(c));
        Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
        if (gd != ga) a_.mov(gd, ga);
        op(gd, x86::rcx);
      }
      return;
    }
    Gp gb = get_reg(in.b, in.a);
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    if (in.dst == in.b && in.dst != in.a) {
      a_.mov(x86::rax, ga);
      op(x86::rax, gb);
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rax);
      return;
    }
    Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a, in.b == in.a ? kNoReg : in.b);
    if (gd != ga && lea == Lea::Add) {
      a_.lea(gd, x86::ptr(ga, gb));
      return;
    }
    if (gd != ga) a_.mov(gd, ga);
    op(gd, gb);
  }

  void shift(const Instr& in, InstId id, bool wide) {
    non_null_[in.dst] = 0;
    Gp ga = get_reg(in.a);
    if (!in.imm_b()) load_gp32_no_alloc(x86::ecx, in.b);
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
    const Gp d = wide ? gd : Gp(gd.r32());
    if (gd != ga) a_.mov(d, wide ? ga : Gp(ga.r32()));
    if (in.imm_b()) a_.emit(id, d, Imm(fn_.const_value(in) & (wide ? 63 : 31)));
    else a_.emit(id, d, x86::cl);
  }

  void cmp32_flags(const Instr& in) {
    Gp ga = get_reg(in.a);
    if (in.imm_b()) {
      if (static_cast<uint32_t>(in.imm) == 0) a_.test(ga.r32(), ga.r32());  // same flags as cmp with 0, shorter
      else a_.cmp(ga.r32(), static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
    } else {
      Gp gb = get_reg(in.b, in.a);
      a_.cmp(ga.r32(), gb.r32());
    }
  }

  void cmp64_flags(const Instr& in) {
    Gp ga = get_reg(in.a);
    if (in.imm_b()) {
      const int64_t c = fn_.const_value(in);
      if (c == 0) {
        a_.test(ga, ga);
      } else if (c >= INT32_MIN && c <= INT32_MAX) {
        a_.cmp(ga, static_cast<int32_t>(c));
      } else {
        a_.mov(x86::rdx, static_cast<uint64_t>(c));
        a_.cmp(ga, x86::rdx);
      }
    } else {
      Gp gb = get_reg(in.b, in.a);
      a_.cmp(ga, gb);
    }
  }

  x86::CondCode emit_gp_cmp_flags(const Instr& in) {
    const OpInfo& info = op_info(in);
    if (is_wide(info.type)) cmp64_flags(in);
    else cmp32_flags(in);
    const bool u = is_unsigned(info.type);
    using CC = x86::CondCode;
    switch (info.family) {
      case Family::Eq: return CC::kE;
      case Family::Ne: return CC::kNE;
      case Family::Lt: return u ? CC::kB : CC::kL;
      case Family::Le: return u ? CC::kBE : CC::kLE;
      case Family::Gt: return u ? CC::kA : CC::kG;
      default: return u ? CC::kAE : CC::kGE;  // Ge
    }
  }

  void store_cc(x86::CondCode cc, Reg dst) {
    non_null_[dst] = 0;
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(dst);
      return;
    }
    Gp gd = def_reg(dst, def_last_use_[cur_idx_]);
    a_.set(cc, x86::cl);
    a_.movzx(gd.r32(), x86::cl);
  }

  template <typename F>
  void binf64(const Instr& in, F op) {
    non_null_[in.dst] = 0;
    load_f64(x86::xmm0, in.a);
    load_b_f64(x86::xmm1, in);
    op(x86::xmm0, x86::xmm1);
    store_f64(in.dst, x86::xmm0);
  }

  // f64 comparisons: unordered (NaN) operands compare false, except `ne`.
  void cmpf64(const Instr& in) {
    non_null_[in.dst] = 0;
    load_f64(x86::xmm0, in.a);
    load_b_f64(x86::xmm1, in);
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    switch (op_family(in.op)) {
      case Family::Eq:
        a_.ucomisd(x86::xmm0, x86::xmm1);
        a_.setnp(x86::al);
        a_.sete(x86::cl);
        a_.and_(x86::cl, x86::al);
        break;
      case Family::Ne:
        a_.ucomisd(x86::xmm0, x86::xmm1);
        a_.setp(x86::al);
        a_.setne(x86::cl);
        a_.or_(x86::cl, x86::al);
        break;
      case Family::Lt: a_.ucomisd(x86::xmm1, x86::xmm0); a_.seta(x86::cl); break;
      case Family::Le: a_.ucomisd(x86::xmm1, x86::xmm0); a_.setae(x86::cl); break;
      case Family::Gt: a_.ucomisd(x86::xmm0, x86::xmm1); a_.seta(x86::cl); break;
      default: a_.ucomisd(x86::xmm0, x86::xmm1); a_.setae(x86::cl); break;  // Ge
    }
    Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
    a_.movzx(gd.r32(), x86::cl);
  }

  // f64 -> int: cvttsd2si, with a helper for NaN and out-of-range inputs
  // (where cvttsd2si returns the "integer indefinite" value).
  void f64_to_int(const Instr& in, bool wide) {
    non_null_[in.dst] = 0;
    load_f64(x86::xmm0, in.a);
    flush_all(cur_idx_ + 1);
    Label slow = a_.new_label(), done = a_.new_label();
    if (wide) {
      a_.cvttsd2si(x86::rax, x86::xmm0);
      a_.mov(x86::rcx, uint64_t{0x8000000000000000});
      a_.cmp(x86::rax, x86::rcx);
    } else {
      a_.cvttsd2si(x86::eax, x86::xmm0);
      a_.cmp(x86::eax, INT32_MIN);
    }
    a_.je(slow);
    a_.bind(done);
    if (def_last_use_[cur_idx_] != -1) {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(wide ? gd : gd.r32(), wide ? x86::rax : x86::eax);
    }
    slow_.push_back([this, slow, done, wide] {
      a_.bind(slow);
      call_helper(wide ? Helper::F64ToI64 : Helper::F64ToI32);
      a_.jmp(done);
    });
  }

  void u_to_f64(const Instr& in) {
    non_null_[in.dst] = 0;
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    load_gp_no_alloc(x86::rax, in.a);
    a_.xorps(x86::xmm0, x86::xmm0);
    if (in.op == Op::U32ToF64) {
      a_.mov(x86::eax, x86::eax);
      a_.cvtsi2sd(x86::xmm0, x86::rax);
    } else {
      // cvtsi2sd is signed: halve a value with the top bit set (keeping the
      // low bit, so rounding is right) and double the result.
      Label big = a_.new_label(), done = a_.new_label();
      a_.test(x86::rax, x86::rax);
      a_.js(big);
      a_.cvtsi2sd(x86::xmm0, x86::rax);
      a_.jmp(done);
      a_.bind(big);
      a_.mov(x86::rcx, x86::rax);
      a_.shr(x86::rcx, 1);
      a_.and_(x86::eax, 1);
      a_.or_(x86::rcx, x86::rax);
      a_.cvtsi2sd(x86::xmm0, x86::rcx);
      a_.addsd(x86::xmm0, x86::xmm0);
      a_.bind(done);
    }
    store_f64(in.dst, x86::xmm0);
  }

  void f64_to_uint(const Instr& in) {
    non_null_[in.dst] = 0;
    load_f64(x86::xmm0, in.a);
    flush_all(cur_idx_ + 1);
    call_helper(in.op == Op::F64ToU32 ? Helper::F64ToU32 : Helper::F64ToU64);
    if (def_last_use_[cur_idx_] != -1) {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rax);
    }
  }

  // Inline subtype check for a non-null object in `obj` against `target`.
  // Branches to `fail_lbl` if not a subtype; leaves `obj` untouched.
  void emit_subtype_check(const Gp& obj, uint32_t type_op, Label fail_lbl) {
    const MethodTable* target = b_.type_op_mt[type_op];
    if (target->is_any) return;  // every object is an Any
    // Closures and read-only array views are matched by their direct subtypes.
    if (target->kind == ObjectKind::Closure || (target->kind == ObjectKind::Array && target->is_abstract)) {
      emit_runtime_ptr(x86::rax, RelocKind::TypeOpMt, type_op);
      a_.mov(x86::rdx, x86::qword_ptr(obj));
      a_.cmp(x86::qword_ptr(x86::rdx, kOffMtParent), x86::rax);
      a_.jne(fail_lbl);
      return;
    }
    bool is_leaf_or_array =
        target->kind == ObjectKind::Array ||
        (!target->is_interface && (target->class_index == kNoClass || !j_.has_subclass[target->class_index]));
    if (is_leaf_or_array) {
      emit_runtime_ptr(x86::rax, RelocKind::TypeOpMt, type_op);
      a_.cmp(x86::qword_ptr(obj), x86::rax);
      a_.jne(fail_lbl);
      return;
    }
    if (!target->is_interface) {
      Label loop = a_.new_label(), ok = a_.new_label();
      emit_runtime_ptr(x86::rax, RelocKind::TypeOpMt, type_op);
      a_.mov(x86::rdx, x86::qword_ptr(obj));
      a_.bind(loop);
      a_.cmp(x86::rdx, x86::rax);
      a_.je(ok);
      a_.mov(x86::rdx, x86::qword_ptr(x86::rdx, kOffMtParent));
      a_.test(x86::rdx, x86::rdx);
      a_.jnz(loop);
      a_.jmp(fail_lbl);
      a_.bind(ok);
      return;
    }
    Label loop = a_.new_label(), ok = a_.new_label();
    a_.mov(x86::rdx, x86::qword_ptr(obj));
    a_.mov(x86::ecx, x86::dword_ptr(x86::rdx, kOffMtItablesCount));
    a_.test(x86::ecx, x86::ecx);
    a_.jz(fail_lbl);
    a_.mov(x86::rdx, x86::qword_ptr(x86::rdx, kOffMtItablesFast));
    emit_runtime_ptr(x86::rax, RelocKind::TypeOpMt, type_op);
    a_.bind(loop);
    a_.cmp(x86::qword_ptr(x86::rdx, kOffIdIface), x86::rax);
    a_.je(ok);
    a_.add(x86::rdx, kOffIdSize);
    a_.dec(x86::ecx);
    a_.jnz(loop);
    a_.jmp(fail_lbl);
    a_.bind(ok);
  }

  static bool is_gp_cmp(const Instr& in) { return is_compare(op_family(in.op)) && op_info(in).type != TypeKind::F64; }
  static bool is_f64_cmp(const Instr& in) { return is_compare(op_family(in.op)) && op_info(in).type == TypeKind::F64; }

  bool can_fuse_br(const Instr& cmp, const Instr& br, std::size_t bi) const {
    if (profiled_) return false;  // the branch profile needs the condition as a value
    if (branch_bets_.contains(static_cast<uint32_t>(bi))) return false;  // so does the guard
    if (cmp.dst != br.a) return false;
    if (is_gp_cmp(cmp)) return true;
    if (bit_test(live_out_[bi], cmp.dst)) return false;
    return is_f64_cmp(cmp) || cmp.op == Op::IsType || cmp.op == Op::Not;
  }

  // Where a jump from the current block to `to` goes: a loop's back edge skips the code that
  // loads its registers.
  Label target(BlockId to) const {
    const int r = region_of_.empty() ? -1 : region_of_[to];
    if (r >= 0 && regions_[static_cast<std::size_t>(r)].header == to && region_of_[cur_block_] == r) return inner_[to];
    return blocks_[to];
  }

  void emit_jcc_br(x86::CondCode cc, BlockId then_b, BlockId else_b) {
    if (else_b == next_block_) {
      a_.j(cc, target(then_b));
    } else if (then_b == next_block_) {
      a_.j(negate_cc(cc), target(else_b));
    } else {
      a_.j(cc, target(then_b));
      a_.jmp(target(else_b));
    }
  }

  void emit_switch(const Instr& in) {
    const SwitchInfo& sw = fn_.switches[static_cast<std::size_t>(in.imm)];
    const int32_t exit_live = static_cast<int32_t>(fn_.blocks[cur_block_].instrs.size());

    auto flush_before_branch = [&] {
      bool to_next = sw.default_block == next_block_;
      for (const SwitchCase& c : sw.cases)
        if (c.target == next_block_) to_next = true;
      if (to_next && can_fallthrough_cache()) {
        flush_keep_clean(exit_live, next_block_);
        fell_through_ = true;
      } else {
        flush_all(exit_live);
      }
    };

    if (sw.cases.empty()) {
      flush_before_branch();
      if (sw.default_block != next_block_) a_.jmp(target(sw.default_block));
      return;
    }

    load_gp32_no_alloc(x86::eax, in.a);
    flush_before_branch();

    const Label def_label = target(sw.default_block);
    int32_t min_val = sw.cases[0].value;
    int32_t max_val = sw.cases[0].value;
    for (const SwitchCase& c : sw.cases) {
      if (c.value < min_val) min_val = c.value;
      if (c.value > max_val) max_val = c.value;
    }
    const int64_t span = static_cast<int64_t>(max_val) - static_cast<int64_t>(min_val);

    if (sw.cases.size() >= 4 && span <= 255 && (span + 1) <= static_cast<int64_t>(sw.cases.size()) * 2) {
      if (min_val != 0) a_.sub(x86::eax, min_val);
      a_.cmp(x86::eax, static_cast<int32_t>(span));
      a_.ja(def_label);

      std::vector<Label> targets(static_cast<std::size_t>(span + 1), def_label);
      for (const SwitchCase& c : sw.cases) {
        const auto idx = static_cast<std::size_t>(static_cast<int64_t>(c.value) - static_cast<int64_t>(min_val));
        targets[idx] = target(c.target);
      }
      Label table_label = a_.new_label();
      a_.lea(x86::rcx, x86::ptr(table_label));
      a_.movsxd(x86::rdx, x86::dword_ptr(x86::rcx, x86::rax, 2));
      a_.add(x86::rcx, x86::rdx);
      a_.jmp(x86::rcx);

      slow_.push_back([this, table_label, targets = std::move(targets)] {
        a_.align(AlignMode::kData, 4);
        a_.bind(table_label);
        for (const Label& l : targets) a_.embed_label_delta(l, table_label, 4);
      });
      return;
    }

    std::vector<SwitchCase> sorted = sw.cases;
    std::sort(sorted.begin(), sorted.end(), [](const SwitchCase& x, const SwitchCase& y) { return x.value < y.value; });
    auto emit_bsearch = [&](auto& self, std::size_t lo, std::size_t hi) -> void {
      if (hi - lo <= 3) {
        for (std::size_t i = lo; i < hi; ++i) {
          a_.cmp(x86::eax, sorted[i].value);
          a_.je(target(sorted[i].target));
        }
        if (lo > 0 || sw.default_block != next_block_) a_.jmp(def_label);
        return;
      }
      const std::size_t mid = lo + (hi - lo) / 2;
      Label left = a_.new_label();
      a_.cmp(x86::eax, sorted[mid].value);
      a_.je(target(sorted[mid].target));
      a_.jl(left);
      self(self, mid + 1, hi);
      a_.bind(left);
      self(self, lo, mid);
    };
    emit_bsearch(emit_bsearch, 0, sorted.size());
  }

  void emit_fused_br(const Instr& cmp, const Instr& br, std::size_t ninstrs) {
    const int32_t exit_live = static_cast<int32_t>(ninstrs);
    auto finish_exit_flush = [&](BlockId then_b, BlockId else_b) {
      if ((then_b == next_block_ || else_b == next_block_) && can_fallthrough_cache()) {
        flush_keep_clean(exit_live, next_block_);
        fell_through_ = true;
      } else {
        flush_all(exit_live);
      }
    };
    cur_ = &cmp;
    if (is_gp_cmp(cmp)) {
      x86::CondCode cc = emit_gp_cmp_flags(cmp);
      non_null_[cmp.dst] = 0;
      if (bit_test(live_out_[cur_block_], cmp.dst)) {
        Gp gd = def_reg(cmp.dst, exit_live);
        a_.set(cc, x86::cl);
        a_.movzx(gd.r32(), x86::cl);
      } else {
        kill_reg(cmp.dst);
      }
      cur_ = &br;
      cur_idx_++;
      finish_exit_flush(br.b, br.c);
      emit_jcc_br(cc, br.b, br.c);
      return;
    }
    if (is_f64_cmp(cmp)) {
      load_f64(x86::xmm0, cmp.a);
      load_b_f64(x86::xmm1, cmp);
      kill_reg(cmp.dst);
      cur_ = &br;
      cur_idx_++;
      finish_exit_flush(br.b, br.c);
      switch (op_family(cmp.op)) {
        case Family::Lt:
          a_.ucomisd(x86::xmm1, x86::xmm0);
          emit_jcc_br(x86::CondCode::kA, br.b, br.c);
          break;
        case Family::Le:
          a_.ucomisd(x86::xmm1, x86::xmm0);
          emit_jcc_br(x86::CondCode::kAE, br.b, br.c);
          break;
        case Family::Gt:
          a_.ucomisd(x86::xmm0, x86::xmm1);
          emit_jcc_br(x86::CondCode::kA, br.b, br.c);
          break;
        case Family::Ge:
          a_.ucomisd(x86::xmm0, x86::xmm1);
          emit_jcc_br(x86::CondCode::kAE, br.b, br.c);
          break;
        case Family::Eq:
          a_.ucomisd(x86::xmm0, x86::xmm1);
          a_.jp(target(br.c));
          emit_jcc_br(x86::CondCode::kE, br.b, br.c);
          break;
        default:  // Ne
          a_.ucomisd(x86::xmm0, x86::xmm1);
          a_.jp(target(br.b));
          emit_jcc_br(x86::CondCode::kNE, br.b, br.c);
          break;
      }
      return;
    }
    if (cmp.op == Op::Not) {
      if (int k = find_cache(cmp.a); k >= 0) {
        cache_[k].age = ++age_;
        a_.test(kCacheRegs[k], kCacheRegs[k]);
      } else {
        a_.cmp(slot(cmp.a), 0);
      }
      kill_reg(cmp.dst);
      cur_ = &br;
      cur_idx_++;
      finish_exit_flush(br.b, br.c);
      emit_jcc_br(x86::CondCode::kE, br.b, br.c);
      return;
    }
    // IsType + Br (cmp.dst is dead).
    load_gp_no_alloc(x86::rax, cmp.a);
    kill_reg(cmp.dst);
    cur_ = &br;
    cur_idx_++;
    flush_all(exit_live);
    a_.mov(x86::rsi, x86::rax);
    if (!non_null_[cmp.a]) {
      a_.test(x86::rsi, x86::rsi);
      a_.jz(target(br.c));
    }
    emit_subtype_check(x86::rsi, static_cast<uint32_t>(cmp.imm), target(br.c));
    if (br.b != next_block_) a_.jmp(target(br.b));
  }

  // log2 of the bytes a field or element of storage type `t` takes.
  static uint32_t size_shift(TypeKind t) {
    switch (t) {
      case TypeKind::Bool:
      case TypeKind::I8:
      case TypeKind::U8: return 0;
      case TypeKind::I16:
      case TypeKind::U16: return 1;
      case TypeKind::I32: return 2;
      default: return 3;  // I64, F64, Ref
    }
  }

  static Mem elem_ptr(const Gp& arr, TypeKind t) {
    return x86::ptr(arr, x86::rcx, size_shift(t), kArrayDataOffset);
  }

  // Loads a non-ref value of storage type `t`, extending narrow ones.
  void load_scalar(const Gp& gd, const Mem& at, TypeKind t) {
    const Mem m = at.clone_resized(1u << size_shift(t));
    if (size_shift(t) == 3) a_.mov(gd, m);
    else if (size_shift(t) == 2) a_.mov(gd.r32(), m);
    else if (t == TypeKind::I8 || t == TypeKind::I16) a_.movsx(gd.r32(), m);
    else a_.movzx(gd.r32(), m);
  }

  // Stores `val` into storage of type `t` inside `holder` (with the GC barrier for refs).
  void store_scalar(const Gp& holder, const Mem& at, const Gp& val, TypeKind t) {
    const Mem m = at.clone_resized(1u << size_shift(t));
    if (t == TypeKind::Ref) emit_store_barrier(holder, m, val);
    switch (size_shift(t)) {
      case 0: a_.mov(m, val.r8()); break;
      case 1: a_.mov(m, val.r16()); break;
      case 2: a_.mov(m, val.r32()); break;
      default: a_.mov(m, val); break;
    }
  }

  void field_load(const Instr& in) {
    const int32_t off = static_cast<int32_t>(b_.member_offset[static_cast<std::size_t>(in.imm)]);
    Gp obj = get_reg(in.a);
    if (!non_null_[in.a] && !(in.flags & kNonNull)) {
      null_check(obj, in);
      non_null_[in.a] = 1;
    }
    non_null_[in.dst] = 0;
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    if (storage_kind(in) == TypeKind::Ref) {
      Mem m = x86::qword_ptr(obj, off);
      if (in.dst == in.a) {
        a_.mov(x86::rcx, m);
        emit_load_barrier(obj, m, x86::rcx);
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
        a_.mov(gd, x86::rcx);
      } else {
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_], in.a);
        a_.mov(gd, m);
        emit_load_barrier(obj, m, gd);
      }
      return;
    }
    Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
    load_scalar(gd, x86::ptr(obj, off), storage_kind(in));
  }

  void field_store(const Instr& in) {
    const int32_t off = static_cast<int32_t>(b_.member_offset[static_cast<std::size_t>(in.imm)]);
    Gp obj = get_reg(in.a);
    Gp val = get_reg(in.c, in.a);
    if (!non_null_[in.a] && !(in.flags & kNonNull)) {
      null_check(obj, in);
      non_null_[in.a] = 1;
    }
    store_scalar(obj, x86::ptr(obj, off), val, storage_kind(in));
  }

  // Returns `arr` in a GP reg; `ecx` holds bounds-checked index (zero-extended in rcx).
  Gp array_elem(const Instr& in) {
    Gp arr = get_reg(in.a);
    if (in.imm_b()) {
      a_.mov(x86::ecx, static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
    } else {
      load_gp32_no_alloc(x86::ecx, in.b);
    }
    if (!non_null_[in.a] && !(in.flags & kNonNull)) {
      null_check(arr, in);
    }
    non_null_[in.a] = 1;
    if (in.flags & kInBounds) return arr;
    Label bounds = a_.new_label();
    a_.cmp(x86::ecx, x86::dword_ptr(arr, kOffArrayLength));
    a_.jae(bounds);
    slow_.push_back([this, bounds, arr, &in] {
      a_.bind(bounds);
      a_.mov(slot(in.a), arr);
      if (!in.imm_b()) a_.mov(slot(in.b), x86::rcx);
      a_.jmp(raise(kRaiseBounds, &in));
    });
    return arr;
  }

  void array_load(const Instr& in) {
    Gp arr = array_elem(in);
    non_null_[in.dst] = 0;
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    if (storage_kind(in) == TypeKind::Ref) {
      Mem m = x86::qword_ptr(arr, x86::rcx, 3, kArrayDataOffset);
      if (in.dst == in.a) {
        a_.mov(x86::rdx, m);
        emit_load_barrier(arr, m, x86::rdx);
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
        a_.mov(gd, x86::rdx);
      } else {
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_], in.a);
        a_.mov(gd, m);
        emit_load_barrier(arr, m, gd);
      }
      return;
    }
    Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
    load_scalar(gd, elem_ptr(arr, storage_kind(in)), storage_kind(in));
  }

  void array_store(const Instr& in) {
    Gp arr = array_elem(in);
    Gp val = get_reg(in.c, in.a);
    store_scalar(arr, elem_ptr(arr, storage_kind(in)), val, storage_kind(in));
  }

  void emit_new(const Instr& in) {
    const MethodTable* mt = b_.member_mt[static_cast<std::size_t>(in.imm)];
    const uint32_t size = static_cast<uint32_t>(align8(mt->base_size));
    flush_all(cur_idx_ + 1);
    if (always_call_allocator() || size > 128) {
      a_.mov(x86::rdi, kCtx);
      emit_runtime_ptr(x86::rsi, RelocKind::MemberMt, static_cast<uint32_t>(in.imm));
      call_helper(Helper::New);
      a_.test(x86::rax, x86::rax);
      a_.jz(raise(kRaiseOom, &in));
    } else {
      Label slow_new = a_.new_label(), done_new = a_.new_label();
      a_.mov(x86::rdx, x86::qword_ptr(kCtx, kOffCtxAlloc));
      a_.mov(x86::rax, x86::qword_ptr(x86::rdx, kOffAllocTop));
      a_.lea(x86::rcx, x86::ptr(x86::rax, static_cast<int32_t>(size)));
      a_.cmp(x86::rcx, x86::qword_ptr(x86::rdx, kOffAllocLimit));
      a_.ja(slow_new);
      a_.mov(x86::qword_ptr(x86::rdx, kOffAllocTop), x86::rcx);
      a_.inc(x86::qword_ptr(x86::rdx, kOffAllocObjects));
      emit_runtime_ptr(x86::rcx, RelocKind::MemberMt, static_cast<uint32_t>(in.imm));
      a_.mov(x86::qword_ptr(x86::rax), x86::rcx);
      a_.mov(x86::qword_ptr(x86::rax, 8), 0);
      if (size > 16) {
        uint32_t off = 16;
        if (size >= 32) {
          a_.xorps(x86::xmm0, x86::xmm0);
          for (; off + 16 <= size; off += 16)
            a_.movups(x86::xmmword_ptr(x86::rax, static_cast<int32_t>(off)), x86::xmm0);
        }
        if (off < size) a_.mov(x86::qword_ptr(x86::rax, static_cast<int32_t>(off)), 0);
      }
      a_.bind(done_new);
      slow_.push_back([this, slow_new, done_new, &in] {
        a_.bind(slow_new);
        a_.mov(x86::rdi, kCtx);
        emit_runtime_ptr(x86::rsi, RelocKind::MemberMt, static_cast<uint32_t>(in.imm));
        call_helper(Helper::New);
        a_.test(x86::rax, x86::rax);
        a_.jz(raise(kRaiseOom, &in));
        a_.jmp(done_new);
      });
    }
    non_null_[in.dst] = 1;
    if (def_last_use_[cur_idx_] != -1) {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rax);
    }
  }

  void emit_closure_new(const Instr& in) {
    const auto call_index = static_cast<std::size_t>(in.imm);
    auto res = j_.resolve_closure(b_, call_index);
    if (!res) {
      a_.jmp(raise(kRaiseResolveClosure, &in));
      return;
    }
    const FnBody::ClosureSite* site = *res;
    if (site->singleton) {
      non_null_[in.dst] = 1;
      if (def_last_use_[cur_idx_] == -1) {
        kill_reg(in.dst);
      } else {
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
        emit_runtime_ptr(gd, RelocKind::ClosureSingleton, static_cast<uint32_t>(call_index));
      }
      return;
    }
    const CallInfo& ci = fn_.calls[call_index];
    const auto ncaps = site->body->capture_slots;  // the closure's 8-byte slots
    const auto size = static_cast<uint32_t>(align8(closure_size(ncaps)));
    const uint32_t body_id = site->body->id;
    // Flush dirty captures with last_use == cur_idx_ so GC updates them in place.
    flush_all(cur_idx_);
    if (always_call_allocator() || size > 128) {
      a_.mov(x86::rdi, kCtx);
      emit_runtime_ptr(x86::rsi, RelocKind::ClosureMt, static_cast<uint32_t>(call_index));
      a_.mov(x86::edx, body_id);
      a_.mov(x86::ecx, ncaps);
      call_helper(Helper::NewClosure);
      a_.test(x86::rax, x86::rax);
      a_.jz(raise(kRaiseOom, &in));
    } else {
      Label slow_clo = a_.new_label(), done_clo = a_.new_label();
      a_.mov(x86::rdx, x86::qword_ptr(kCtx, kOffCtxAlloc));
      a_.mov(x86::rax, x86::qword_ptr(x86::rdx, kOffAllocTop));
      a_.lea(x86::rcx, x86::ptr(x86::rax, static_cast<int32_t>(size)));
      a_.cmp(x86::rcx, x86::qword_ptr(x86::rdx, kOffAllocLimit));
      a_.ja(slow_clo);
      a_.mov(x86::qword_ptr(x86::rdx, kOffAllocTop), x86::rcx);
      a_.inc(x86::qword_ptr(x86::rdx, kOffAllocObjects));
      emit_runtime_ptr(x86::rcx, RelocKind::ClosureMt, static_cast<uint32_t>(call_index));
      a_.mov(x86::qword_ptr(x86::rax), x86::rcx);
      a_.mov(x86::qword_ptr(x86::rax, 8), 0);
      a_.mov(x86::dword_ptr(x86::rax, kOffClosureBodyId), body_id);
      a_.mov(x86::dword_ptr(x86::rax, kOffClosureNumCaps), ncaps);
      a_.bind(done_clo);
      slow_.push_back([this, slow_clo, done_clo, call_index, body_id, ncaps, &in] {
        a_.bind(slow_clo);
        a_.mov(x86::rdi, kCtx);
        emit_runtime_ptr(x86::rsi, RelocKind::ClosureMt, static_cast<uint32_t>(call_index));
        a_.mov(x86::edx, body_id);
        a_.mov(x86::ecx, ncaps);
        call_helper(Helper::NewClosure);
        a_.test(x86::rax, x86::rax);
        a_.jz(raise(kRaiseOom, &in));
        a_.jmp(done_clo);
      });
    }
    const auto& is_ref = site->body->capture_is_ref;
    for (uint32_t i = 0; i < ci.args.size(); ++i) {
      int32_t off = static_cast<int32_t>(kClosureDataOffset) + static_cast<int32_t>(site->body->capture_slot[i]) * 8;
      if (is_wide_reg(ci.args[i])) {
        for (uint32_t s = 0; s < wide_slots(ci.args[i]); ++s) {
          a_.mov(x86::rcx, wide_mem(ci.args[i], static_cast<int32_t>(s)));
          a_.mov(x86::qword_ptr(x86::rax, off + static_cast<int32_t>(s) * 8), x86::rcx);
        }
        continue;
      }
      a_.mov(x86::rcx, slot(ci.args[i]));
      Mem dst_slot = x86::qword_ptr(x86::rax, off);
      if (is_ref[i]) emit_store_barrier(x86::rax, dst_slot, x86::rcx);
      a_.mov(dst_slot, x86::rcx);
    }
    non_null_[in.dst] = 1;
    if (def_last_use_[cur_idx_] != -1) {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rax);
    }
  }

  void emit_closure_cap(const Instr& in) {
    const auto idx = static_cast<std::size_t>(in.imm);
    const int32_t off = static_cast<int32_t>(kClosureDataOffset) + static_cast<int32_t>(b_.capture_slot[idx]) * 8;
    Gp clo = get_reg(in.a);
    if (!non_null_[in.a]) {
      null_check(clo, in);
      non_null_[in.a] = 1;
    }
    if (is_wide_reg(in.dst)) {
      for (uint32_t s = 0; s < wide_slots(in.dst); ++s) {
        a_.mov(x86::rcx, x86::qword_ptr(clo, off + static_cast<int32_t>(s) * 8));
        a_.mov(wide_mem(in.dst, static_cast<int32_t>(s)), x86::rcx);
      }
      return;
    }
    non_null_[in.dst] = 0;
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    Mem m = x86::qword_ptr(clo, off);
    if (b_.capture_is_ref[idx]) {
      if (in.dst == in.a) {
        a_.mov(x86::rcx, m);
        emit_load_barrier(clo, m, x86::rcx);
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
        a_.mov(gd, x86::rcx);
      } else {
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_], in.a);
        a_.mov(gd, m);
        emit_load_barrier(clo, m, gd);
      }
      return;
    }
    Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
    a_.mov(gd, m);
  }

  void emit_array_new(const Instr& in) {
    load_gp32_no_alloc(x86::edx, in.a);
    flush_all(cur_idx_ + 1);
    Label neg_len = a_.new_label();
    a_.test(x86::edx, x86::edx);
    a_.js(neg_len);
    slow_.push_back([this, neg_len, &in] {
      a_.bind(neg_len);
      a_.mov(slot(in.a), x86::rdx);
      a_.jmp(raise(kRaiseNegLen, &in));
    });
    if (always_call_allocator() || storage_kind(in) == TypeKind::Param) {  // struct elements
      a_.mov(x86::rdi, kCtx);
      emit_runtime_ptr(x86::rsi, RelocKind::RegMt, in.dst);
      call_helper(Helper::NewArray);
      a_.test(x86::rax, x86::rax);
      a_.jz(raise(kRaiseOom, &in));
    } else {
      // rcx = allocation size, rounded up to 8 bytes.
      if (const uint32_t shift = size_shift(storage_kind(in)); shift == 3) {
        a_.mov(x86::ecx, x86::edx);
        a_.shl(x86::rcx, 3);
        a_.add(x86::rcx, 24);
      } else {
        a_.mov(x86::ecx, x86::edx);
        if (shift != 0) a_.shl(x86::rcx, shift);
        a_.add(x86::rcx, 31);
        a_.and_(x86::rcx, -8);
      }
      Label slow_arr = a_.new_label(), done_arr = a_.new_label(), zero_loop = a_.new_label();
      a_.cmp(x86::rcx, 2048);
      a_.ja(slow_arr);
      a_.mov(x86::rsi, x86::qword_ptr(kCtx, kOffCtxAlloc));
      a_.mov(x86::rax, x86::qword_ptr(x86::rsi, kOffAllocTop));
      a_.lea(x86::rdi, x86::ptr(x86::rax, x86::rcx));
      a_.cmp(x86::rdi, x86::qword_ptr(x86::rsi, kOffAllocLimit));
      a_.ja(slow_arr);
      a_.mov(x86::qword_ptr(x86::rsi, kOffAllocTop), x86::rdi);
      a_.inc(x86::qword_ptr(x86::rsi, kOffAllocObjects));
      emit_runtime_ptr(x86::rdi, RelocKind::RegMt, in.dst);
      a_.mov(x86::qword_ptr(x86::rax), x86::rdi);
      a_.mov(x86::qword_ptr(x86::rax, 8), 0);
      a_.mov(x86::qword_ptr(x86::rax, 16), x86::rdx);  // sets length (+16) and padding (+20) = 0
      a_.sub(x86::rcx, 24);
      a_.jz(done_arr);
      a_.shr(x86::rcx, 3);
      a_.lea(x86::rdi, x86::ptr(x86::rax, 24));
      a_.xor_(x86::esi, x86::esi);
      a_.bind(zero_loop);
      a_.mov(x86::qword_ptr(x86::rdi), x86::rsi);
      a_.add(x86::rdi, 8);
      a_.dec(x86::rcx);
      a_.jnz(zero_loop);
      a_.bind(done_arr);
      slow_.push_back([this, slow_arr, done_arr, &in] {
        a_.bind(slow_arr);
        a_.mov(x86::rdi, kCtx);
        emit_runtime_ptr(x86::rsi, RelocKind::RegMt, in.dst);
        // edx still holds length.
        call_helper(Helper::NewArray);
        a_.test(x86::rax, x86::rax);
        a_.jz(raise(kRaiseOom, &in));
        a_.jmp(done_arr);
      });
    }
    non_null_[in.dst] = 1;
    if (def_last_use_[cur_idx_] != -1) {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rax);
    }
  }

  uint32_t global_index(const Instr& in) const { return b_.global_index[static_cast<std::size_t>(in.imm)]; }

  // A global that is ready when its user is compiled stays ready.
  bool needs_init_check(const Instr& in) const {
    const Shape s = op_info(in).shape;
    if (s != Shape::GlobalLoad && s != Shape::GlobalStore) return false;
    return !j_.global_ready(global_index(in));
  }

  // Runs the global's initializer on its first access. The fast path is one
  // test; the slow path saves the register cache around the call and restores
  // it, so the code after the check does not depend on which path ran.
  void init_check(const Instr& in) {
    if (!needs_init_check(in)) return;
    const uint32_t gi = global_index(in);
    const bool load = op_info(in).shape == Shape::GlobalLoad;
    Label slow = a_.new_label(), done = a_.new_label();
    a_.mov(x86::rax, x86::qword_ptr(kCtx, kOffCtxGlobalReady));
    a_.cmp(x86::byte_ptr(x86::rax, static_cast<int32_t>(gi)), 0);
    a_.je(slow);
    a_.bind(done);
    std::array<Reg, kCacheRegs.size()> cached;
    for (std::size_t k = 0; k < cached.size(); ++k) cached[k] = cache_[k].ir_reg;
    slow_.push_back([this, &in, gi, load, cached, slow, done] {
      a_.bind(slow);
      for (std::size_t k = 0; k < cached.size(); ++k)
        if (cached[k] != kNoReg) a_.mov(this->slot(cached[k]), kCacheRegs[k]);
      set_return_pc(in);
      Label ask = a_.new_label(), go = a_.new_label();
      a_.bind(ask);
      a_.mov(x86::rdi, kCtx);
      a_.mov(x86::esi, gi);
      a_.mov(x86::edx, load ? 1 : 0);
      call_helper(Helper::Global);
      a_.cmp(x86::rax, -1);
      a_.je(go);
      a_.jl(raise(kRaisePending, &in));
      call_body_in_rax();  // the initializer
      a_.jmp(ask);
      a_.bind(go);
      for (std::size_t k = 0; k < cached.size(); ++k)
        if (cached[k] != kNoReg) a_.mov(kCacheRegs[k], this->slot(cached[k]));
      a_.jmp(done);
    });
  }

  Mem global(const Instr& in) {
    a_.mov(x86::rax, x86::qword_ptr(kCtx, kOffCtxGlobals));
    return x86::qword_ptr(x86::rax, static_cast<int32_t>(b_.global_index[static_cast<std::size_t>(in.imm)]) * 8);
  }

  // x * c for c = 2^k (a shift) and c = 3, 5, 9 (one `lea`). False (and nothing emitted) for any other c.
  bool mul_const(const Instr& in, bool wide) {
    const int64_t c = wide ? fn_.const_value(in) : static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
    int shift = -1, scale = -1;
    if (c > 0 && (c & (c - 1)) == 0) shift = std::countr_zero(static_cast<uint64_t>(c));
    else if (c == 3 || c == 5 || c == 9) scale = c == 3 ? 1 : c == 5 ? 2 : 3;
    else return false;
    non_null_[in.dst] = 0;
    Gp ga = get_reg(in.a);
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return true;
    }
    Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
    const Gp d = wide ? gd : Gp(gd.r32());
    if (shift >= 0) {
      if (gd != ga) a_.mov(d, wide ? ga : Gp(ga.r32()));
      if (shift > 0) a_.shl(d, shift);
    } else {
      a_.lea(d, x86::ptr(ga, ga, scale));
    }
    return true;
  }

  // add..neg, and.bool etc.: one case per operation, the width picks the registers.
  // hash.T (u64 result; 32-bit writes zero-extend): mixers for 32/64-bit values and bool, helpers for f64 and
  // references (the latter is the heap's identity hash).
  void emit_hash(const Instr& in) {
    const TypeKind k = op_info(in).type;
    if (k == TypeKind::I32) {
      non_null_[in.dst] = 0;
      Gp ga = get_reg(in.a);
      if (def_last_use_[cur_idx_] == -1) {
        kill_reg(in.dst);
        return;
      }
      a_.mov(x86::eax, ga.r32());
      a_.mov(x86::ecx, x86::eax);
      a_.shr(x86::ecx, 16);
      a_.xor_(x86::eax, x86::ecx);
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rax);
      return;
    }
    if (k == TypeKind::I64) {
      non_null_[in.dst] = 0;
      Gp ga = get_reg(in.a);
      if (def_last_use_[cur_idx_] == -1) {
        kill_reg(in.dst);
        return;
      }
      a_.mov(x86::rax, ga);
      a_.mov(x86::rcx, x86::rax);
      a_.shr(x86::rcx, 32);
      a_.xor_(x86::rax, x86::rcx);
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rax);
      return;
    }
    if (k == TypeKind::Bool) {
      non_null_[in.dst] = 0;
      Gp ga = get_reg(in.a);
      if (def_last_use_[cur_idx_] == -1) {
        kill_reg(in.dst);
        return;
      }
      a_.test(ga, ga);
      a_.mov(x86::eax, 1237);
      a_.mov(x86::ecx, 1231);
      a_.cmovne(x86::eax, x86::ecx);
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rax);
      return;
    }
    non_null_[in.dst] = 0;
    if (k == TypeKind::F64) {
      load_f64(x86::xmm0, in.a);
      flush_all(cur_idx_ + 1);
      call_helper(Helper::HashF64);
    } else {
      load_gp_no_alloc(x86::rcx, in.a);
      flush_all(cur_idx_ + 1);
      a_.mov(x86::rdi, kCtx);
      a_.mov(x86::rsi, x86::rcx);
      call_helper(Helper::HashRef);
    }
    if (def_last_use_[cur_idx_] != -1) {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rax);
    }
  }

  void emit_arithmetic(const Instr& in) {
    const OpInfo& info = op_info(in);
    const Family f = info.family;
    const bool wide = is_wide(info.type);
    if (info.type == TypeKind::F64 && f != Family::Neg) {
      if (f == Family::Rem) {
        non_null_[in.dst] = 0;
        load_f64(x86::xmm0, in.a);
        load_b_f64(x86::xmm1, in);
        flush_all(cur_idx_ + 1);
        call_helper(Helper::Fmod);
        if (def_last_use_[cur_idx_] != -1) a_.movsd(slot(in.dst), x86::xmm0);
        return;
      }
      binf64(in, [&](auto d, auto s) {
        if (f == Family::Add) a_.addsd(d, s);
        else if (f == Family::Sub) a_.subsd(d, s);
        else if (f == Family::Mul) a_.mulsd(d, s);
        else a_.divsd(d, s);
      });
      return;
    }
    auto alu = [&](auto op, Lea lea = Lea::None) {
      if (wide) bin64(in, op, lea);
      else bin32(in, op, lea);
    };
    switch (f) {
      case Family::Add: alu([&](auto d, auto s) { a_.add(d, s); }, Lea::Add); break;
      case Family::Sub: alu([&](auto d, auto s) { a_.sub(d, s); }, Lea::Sub); break;
      case Family::Mul:
        if (!(in.imm_b() && mul_const(in, wide))) alu([&](auto d, auto s) { a_.imul(d, s); });
        break;
      case Family::And: alu([&](auto d, auto s) { a_.and_(d, s); }); break;
      case Family::Or: alu([&](auto d, auto s) { a_.or_(d, s); }); break;
      case Family::Xor: alu([&](auto d, auto s) { a_.xor_(d, s); }); break;
      case Family::Div:
      case Family::Rem: emit_div(in); break;
      case Family::Shl: shift(in, x86::Inst::kIdShl, wide); break;
      case Family::Shr: shift(in, is_unsigned(info.type) ? x86::Inst::kIdShr : x86::Inst::kIdSar, wide); break;
      case Family::Ushr: shift(in, x86::Inst::kIdShr, wide); break;
      default: {  // Neg
        non_null_[in.dst] = 0;
        Gp ga = get_reg(in.a);
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
          break;
        }
        Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
        const Gp d = wide ? gd : Gp(gd.r32());
        if (gd != ga) a_.mov(d, wide ? ga : Gp(ga.r32()));
        if (info.type == TypeKind::F64) a_.btc(d, 63);
        else a_.neg(d);
        break;
      }
    }
  }

  void global_load(const Instr& in) {
    init_check(in);  // before the cache changes, and even if the result is unused
    non_null_[in.dst] = 0;
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    Mem g = global(in);
    Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
    if (storage_kind(in) == TypeKind::U8) a_.movzx(gd.r32(), g.clone_resized(1));
    else a_.mov(gd, g);
  }

  // A global is a whole slot, so a narrow value is extended before the store.
  void global_store(const Instr& in) {
    init_check(in);  // before the cache changes
    Gp ga = get_reg(in.a);
    Mem g = global(in);
    switch (storage_kind(in)) {
      case TypeKind::I32: a_.mov(x86::ecx, ga.r32()); break;
      case TypeKind::Bool:
        a_.test(ga, ga);
        a_.setne(x86::cl);
        a_.movzx(x86::ecx, x86::cl);
        break;
      case TypeKind::I8: a_.movsx(x86::ecx, ga.r8()); break;
      case TypeKind::U8: a_.movzx(x86::ecx, ga.r8()); break;
      case TypeKind::I16: a_.movsx(x86::ecx, ga.r16()); break;
      case TypeKind::U16: a_.movzx(x86::ecx, ga.r16()); break;
      default: a_.mov(g, ga); return;  // I64, F64, Ref
    }
    a_.mov(g, x86::rcx);
  }

  // --- structs and byrefs (docs/internals/ir.md "Structs") ------------------------------
  //
  // Their registers live in the frame past the scalar slots (FrameBody::wide_offset)
  // and never enter the register cache. rax, rcx and rdx are free scratch here.

  // The closed type (`fn_`'s is open in a generic body).
  Type reg_type(Reg r) const { return b_.reg_types[r]; }
  bool is_wide_reg(Reg r) const { return r != kNoReg && b_.has_wide() && b_.wide_offset[r] != 0; }
  uint32_t wide_slots(Reg r) const {
    const Type t = reg_type(r);
    return t.is_byref() ? 2 : (struct_size(t) + 7) / 8;
  }
  uint32_t struct_size(Type t) const { return j_.vm.types().struct_size(t); }
  Mem wide_mem(Reg r, int32_t slot_index = 0) const {
    return x86::qword_ptr(kRegs, (static_cast<int32_t>(b_.wide_offset[r]) + slot_index) * 8);
  }

  // Copies `n` bytes from [src] to [dst] through rax.
  void copy_bytes(const Gp& src, const Gp& dst, uint32_t n) {
    uint32_t off = 0;
    for (; off + 8 <= n; off += 8) {
      a_.mov(x86::rax, x86::qword_ptr(src, static_cast<int32_t>(off)));
      a_.mov(x86::qword_ptr(dst, static_cast<int32_t>(off)), x86::rax);
    }
    if (off + 4 <= n) {
      a_.mov(x86::eax, x86::dword_ptr(src, static_cast<int32_t>(off)));
      a_.mov(x86::dword_ptr(dst, static_cast<int32_t>(off)), x86::eax);
      off += 4;
    }
    if (off + 2 <= n) {
      a_.mov(x86::ax, x86::word_ptr(src, static_cast<int32_t>(off)));
      a_.mov(x86::word_ptr(dst, static_cast<int32_t>(off)), x86::ax);
      off += 2;
    }
    if (off < n) {
      a_.mov(x86::al, x86::byte_ptr(src, static_cast<int32_t>(off)));
      a_.mov(x86::byte_ptr(dst, static_cast<int32_t>(off)), x86::al);
    }
  }

  // Zeroes struct and byref storage (the GC scans byref bases) and copies the
  // struct and byref parameters out of the caller's storage.
  void prologue_wide() {
    a_.xor_(x86::eax, x86::eax);
    for (int32_t s = nregs_; s < frame_slots_; ++s) a_.mov(slot(static_cast<uint32_t>(s)), x86::rax);
    for (Reg r = 0; r < fn_.num_params; ++r) {
      if (!is_wide_reg(r)) continue;
      a_.mov(x86::rcx, slot(r));
      a_.lea(x86::rdx, wide_mem(r));
      copy_bytes(x86::rcx, x86::rdx, wide_slots(r) * 8);
    }
  }

  // dst = the byref's address (base + offset).
  void byref_address(const Gp& dst, Reg r) {
    a_.mov(dst, wide_mem(r, 0));
    a_.add(dst, wide_mem(r, 1));
  }

  // Writes the byref register `r` from a base (object or null) and an offset.
  void set_byref(Reg r, const Gp& base, const Gp& offset) {
    a_.mov(wide_mem(r, 0), base);
    a_.mov(wide_mem(r, 1), offset);
  }

  // Array element pointer arithmetic: rcx (a checked index) becomes the byte
  // offset of the element from the array object.
  void element_offset(Type elem) {
    const uint32_t size = elem.is_struct() ? struct_size(elem) : storage_size(elem);
    a_.imul(x86::rcx, x86::rcx, static_cast<int32_t>(size));
    a_.add(x86::rcx, static_cast<int32_t>(kArrayDataOffset));
  }

  // The class field's object, null checked; rcx = the field's address.
  void field_address(const Instr& in) {
    Gp obj = get_reg(in.a);
    if (!non_null_[in.a] && !(in.flags & kNonNull)) {
      null_check(obj, in);
      non_null_[in.a] = 1;
    }
    a_.lea(x86::rcx, x86::ptr(obj, static_cast<int32_t>(b_.member_offset[static_cast<std::size_t>(in.imm)])));
  }

  // Emits `in` if it works on a struct or byref; false otherwise.
  bool emit_wide(const Instr& in) {
    const Family fam = op_family(in.op);
    switch (in.op) {
      case Op::RefLocal:
        a_.lea(x86::rax, wide_mem(in.a));
        a_.xor_(x86::ecx, x86::ecx);
        set_byref(in.dst, x86::rcx, x86::rax);
        return true;
      case Op::RefField: {
        const int32_t off = static_cast<int32_t>(b_.member_offset[static_cast<std::size_t>(in.imm)]);
        if (reg_type(in.a).is_byref()) {
          a_.mov(x86::rax, wide_mem(in.a, 0));
          a_.mov(x86::rcx, wide_mem(in.a, 1));
          a_.add(x86::rcx, off);
          set_byref(in.dst, x86::rax, x86::rcx);
        } else {
          Gp obj = get_reg(in.a);
          if (!non_null_[in.a] && !(in.flags & kNonNull)) {
            null_check(obj, in);
            non_null_[in.a] = 1;
          }
          a_.mov(x86::eax, static_cast<uint32_t>(off));
          set_byref(in.dst, obj, x86::rax);
        }
        return true;
      }
      case Op::RefElem: {
        Gp arr = array_elem(in);
        element_offset(reg_type(in.a).element());
        set_byref(in.dst, arr, x86::rcx);
        return true;
      }
      case Op::RefView: {
        Gp arr = get_reg(in.a);
        if (in.imm_b()) a_.mov(x86::ecx, static_cast<int32_t>(in.imm));
        else load_gp32_no_alloc(x86::ecx, in.b);
        if (!non_null_[in.a] && !(in.flags & kNonNull)) null_check(arr, in);
        non_null_[in.a] = 1;
        // A negative offset is huge as an unsigned one.
        const uint32_t size = struct_size(reg_type(in.dst).byref_elem());
        a_.lea(x86::rax, x86::ptr(x86::rcx, static_cast<int32_t>(size)));
        a_.mov(x86::edx, x86::dword_ptr(arr, kOffArrayLength));
        Label bad = a_.new_label();
        a_.cmp(x86::rax, x86::rdx);
        a_.ja(bad);
        slow_.push_back([this, bad, arr, &in] {
          a_.bind(bad);
          a_.mov(slot(in.a), arr);
          if (!in.imm_b()) a_.mov(slot(in.b), x86::rcx);
          a_.jmp(raise(kRaiseViewBounds, &in));
        });
        a_.add(x86::rcx, static_cast<int32_t>(kArrayDataOffset));
        set_byref(in.dst, arr, x86::rcx);
        return true;
      }
      case Op::Ret:
        if (!is_wide_reg(in.a)) return false;
        a_.lea(x86::rax, wide_mem(in.a));
        cache_reset();
        a_.mov(x86::qword_ptr(kTask, kOffTaskFrameTop), kFrame);
        a_.pop(kFrame);
        a_.ret();
        return true;
      case Op::Mov:
        if (!is_wide_reg(in.dst)) return false;
        a_.lea(x86::rcx, wide_mem(in.a));
        a_.lea(x86::rdx, wide_mem(in.dst));
        copy_bytes(x86::rcx, x86::rdx, wide_slots(in.dst) * 8);
        return true;
      case Op::Default:
        if (!is_wide_reg(in.dst)) return false;
        a_.xor_(x86::eax, x86::eax);
        for (uint32_t s = 0; s < wide_slots(in.dst); ++s) a_.mov(wide_mem(in.dst, static_cast<int32_t>(s)), x86::rax);
        return true;
      default: break;
    }
    if (fam == Family::RefLoad) {
      const TypeKind kind = storage_kind(in);
      if (kind == TypeKind::Param) {  // a whole struct
        byref_address(x86::rcx, in.a);
        a_.lea(x86::rdx, wide_mem(in.dst));
        copy_bytes(x86::rcx, x86::rdx, struct_size(reg_type(in.dst)));
        return true;
      }
      non_null_[in.dst] = 0;
      if (def_last_use_[cur_idx_] == -1) {
        kill_reg(in.dst);
        return true;
      }
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      byref_address(x86::rax, in.a);
      load_scalar(gd, x86::ptr(x86::rax), kind);
      if (kind == TypeKind::Bool) {  // bytes seen through a view may be any value
        a_.test(gd.r32(), gd.r32());
        a_.setne(gd.r8());
        a_.movzx(gd.r32(), gd.r8());
      }
      return true;
    }
    if (fam == Family::RefStore) {
      const TypeKind kind = storage_kind(in);
      if (kind == TypeKind::Param) {
        a_.lea(x86::rcx, wide_mem(in.c));
        byref_address(x86::rdx, in.a);
        copy_bytes(x86::rcx, x86::rdx, struct_size(reg_type(in.c)));
        return true;
      }
      Gp val = get_reg(in.c);
      byref_address(x86::rax, in.a);
      store_scalar(x86::rax, x86::ptr(x86::rax), val, kind);
      return true;
    }
    if (!is_t_op(in)) return false;
    if (fam == Family::FieldLoad && is_wide_reg(in.dst)) {
      field_address(in);
      a_.lea(x86::rdx, wide_mem(in.dst));
      copy_bytes(x86::rcx, x86::rdx, struct_size(reg_type(in.dst)));
      return true;
    }
    if (fam == Family::FieldStore && is_wide_reg(in.c)) {
      field_address(in);
      a_.mov(x86::rdx, x86::rcx);
      a_.lea(x86::rcx, wide_mem(in.c));
      copy_bytes(x86::rcx, x86::rdx, struct_size(reg_type(in.c)));
      return true;
    }
    if (fam == Family::ArrayLoad && is_wide_reg(in.dst)) {
      Gp arr = array_elem(in);
      element_offset(reg_type(in.dst));
      a_.add(x86::rcx, arr);
      a_.lea(x86::rdx, wide_mem(in.dst));
      copy_bytes(x86::rcx, x86::rdx, struct_size(reg_type(in.dst)));
      return true;
    }
    if (fam == Family::ArrayStore && is_wide_reg(in.c)) {
      Gp arr = array_elem(in);
      element_offset(reg_type(in.c));
      a_.add(x86::rcx, arr);
      a_.mov(x86::rdx, x86::rcx);
      a_.lea(x86::rcx, wide_mem(in.c));
      copy_bytes(x86::rcx, x86::rdx, struct_size(reg_type(in.c)));
      return true;
    }
    if (fam == Family::ArrayNew) {
      emit_array_new(in);
      return true;
    }
    return false;
  }

  void emit(const Instr& in) {
    cur_ = &in;
    const Family family = op_family(in.op);
    if (emit_wide(in)) return;
    if (is_arithmetic(family)) {
      emit_arithmetic(in);
      return;
    }
    if (is_gp_cmp(in)) {
      store_cc(emit_gp_cmp_flags(in), in.dst);
      return;
    }
    if (is_f64_cmp(in)) {
      cmpf64(in);
      return;
    }
    if (family == Family::Print) {
      load_gp_no_alloc(x86::rcx, in.a);
      flush_all(cur_idx_ + 1);
      a_.mov(x86::rdi, kCtx);
      a_.mov(x86::esi, static_cast<uint32_t>(in.mod));
      a_.mov(x86::rdx, x86::rcx);
      call_helper(Helper::Print);
      return;
    }
    if (family == Family::Hash) {
      emit_hash(in);
      return;
    }
    if (!is_t_op(in)) {  // the `.t` forms are quickened before compiling
      switch (family) {
        case Family::FieldLoad: field_load(in); return;
        case Family::FieldStore: field_store(in); return;
        case Family::ArrayNew: emit_array_new(in); return;
        case Family::ArrayLoad: array_load(in); return;
        case Family::ArrayStore: array_store(in); return;
        case Family::GlobalLoad: global_load(in); return;
        case Family::GlobalStore: global_store(in); return;
        default: break;
      }
    }
    switch (in.op) {
      // constants & moves
      case Op::ConstI32:
      case Op::ConstBool:
        non_null_[in.dst] = 0;
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
        } else {
          Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
          if (in.imm == 0) a_.xor_(gd.r32(), gd.r32());
          else a_.mov(gd.r32(), static_cast<uint32_t>(in.imm));
        }
        break;
      case Op::ConstI64:
      case Op::ConstF64:
      case Op::ConstNull:
      case Op::Default:
        non_null_[in.dst] = 0;
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
        } else {
          Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
          uint64_t v = in.op == Op::Default ? 0 : static_cast<uint64_t>(fn_.const_value(in));
          if (v == 0) a_.xor_(gd.r32(), gd.r32());
          else if (v <= UINT32_MAX) a_.mov(gd.r32(), static_cast<uint32_t>(v));
          else a_.mov(gd, v);
        }
        break;
      case Op::Mov: {
        Gp ga = get_reg(in.a);
        non_null_[in.dst] = non_null_[in.a];
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
          break;
        }
        if (in.dst == in.a) {
          if (int k = find_cache(in.a); k >= 0) cache_[k].last_use = def_last_use_[cur_idx_];
          break;
        }
        Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
        if (gd != ga) a_.mov(gd, ga);
        break;
      }
      // bool
      case Op::Not: {
        non_null_[in.dst] = 0;
        Gp ga = get_reg(in.a);
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
          break;
        }
        Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
        if (gd != ga) a_.mov(gd.r32(), ga.r32());
        a_.xor_(gd.r32(), 1);
        break;
      }
      // conversions
      case Op::I32ToI64: {
        non_null_[in.dst] = 0;
        Gp ga = get_reg(in.a);
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
          break;
        }
        Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
        a_.movsxd(gd, ga.r32());
        break;
      }
      case Op::I64ToI32: {
        non_null_[in.dst] = 0;
        Gp ga = get_reg(in.a);
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
          break;
        }
        Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
        a_.mov(gd.r32(), ga.r32());
        break;
      }
      case Op::I32ToI8:
      case Op::I32ToU8:
      case Op::I32ToI16:
      case Op::I32ToU16:
      case Op::I32ToChar:
      case Op::I32ToU32:
      case Op::U32ToI32:
      case Op::I64ToU64:
      case Op::U64ToI64:
      case Op::U32ToI64:
      case Op::U32ToU64:
      case Op::U64ToU32: {
        non_null_[in.dst] = 0;
        Gp ga = get_reg(in.a);
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
          break;
        }
        Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
        switch (in.op) {
          case Op::I32ToI8: a_.movsx(gd.r32(), ga.r8()); break;
          case Op::I32ToU8: a_.movzx(gd.r32(), ga.r8()); break;
          case Op::I32ToI16: a_.movsx(gd.r32(), ga.r16()); break;
          case Op::I32ToU16: a_.movzx(gd.r32(), ga.r16()); break;
          case Op::I64ToU64:
          case Op::U64ToI64:
            if (gd != ga) a_.mov(gd, ga);
            break;
          default: a_.mov(gd.r32(), ga.r32()); break;
        }
        break;
      }
      case Op::I32ToF64:
        non_null_[in.dst] = 0;
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
          break;
        }
        a_.xorps(x86::xmm0, x86::xmm0);
        if (int k = find_cache(in.a); k >= 0) {
          cache_[k].age = ++age_;
          a_.cvtsi2sd(x86::xmm0, kCacheRegs[k].r32());
        } else {
          a_.cvtsi2sd(x86::xmm0, slot32(in.a));
        }
        store_f64(in.dst, x86::xmm0);
        break;
      case Op::I64ToF64:
        non_null_[in.dst] = 0;
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
          break;
        }
        a_.xorps(x86::xmm0, x86::xmm0);
        if (int k = find_cache(in.a); k >= 0) {
          cache_[k].age = ++age_;
          a_.cvtsi2sd(x86::xmm0, kCacheRegs[k]);
        } else {
          a_.cvtsi2sd(x86::xmm0, slot(in.a));
        }
        store_f64(in.dst, x86::xmm0);
        break;
      case Op::U32ToF64:
      case Op::U64ToF64: u_to_f64(in); break;
      case Op::F64ToU32:
      case Op::F64ToU64: f64_to_uint(in); break;
      case Op::F64ToI32: f64_to_int(in, false); break;
      case Op::F64ToI64: f64_to_int(in, true); break;

      // calls & control flow
      case Op::Call:
      case Op::CallVirt:
      case Op::CallIface:
      case Op::EqVirt:
      case Op::HashVirt: emit_call(in); break;
      case Op::CallT: a_.jmp(raise(kRaiseNotQuickened, &in)); break;
      case Op::EqF64Same:
        non_null_[in.dst] = 0;
        load_f64(x86::xmm0, in.a);
        load_b_f64(x86::xmm1, in);
        flush_all(cur_idx_ + 1);
        call_helper(Helper::EqF64Same);
        if (def_last_use_[cur_idx_] != -1) {
          Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
          a_.mov(gd.r32(), x86::eax);
        }
        break;
      case Op::EqStruct:
      case Op::HashStruct:
        non_null_[in.dst] = 0;
        flush_all(cur_idx_ + 1);
        a_.mov(x86::rdi, kCtx);
        a_.lea(x86::rsi, wide_mem(in.a));
        a_.lea(x86::rdx, wide_mem(in.op == Op::EqStruct ? in.b : in.a));
        a_.mov(x86::ecx, static_cast<uint32_t>(in.imm));
        call_helper(in.op == Op::EqStruct ? Helper::EqStruct : Helper::HashStruct);
        if (def_last_use_[cur_idx_] != -1) {
          Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
          a_.mov(gd, x86::rax);
        }
        break;
      case Op::ClosureCall: emit_closure_call(in); break;
      case Op::Ret:
        if (in.a != kNoReg) load_gp_no_alloc(x86::rax, in.a);
        else a_.xor_(x86::eax, x86::eax);
        cache_reset();
        if (!leaf_no_frame_) {
          a_.mov(x86::qword_ptr(kTask, kOffTaskFrameTop), kFrame);
          a_.pop(kFrame);
        }
        a_.ret();
        break;
      case Op::Trap:
        cache_reset();
        a_.jmp(raise(kRaiseTrap, &in));
        break;
      case Op::Jmp: {
        int32_t exit_live = static_cast<int32_t>(fn_.blocks[cur_block_].instrs.size());
        if (in.b == next_block_ && can_fallthrough_cache()) {
          flush_keep_clean(exit_live, next_block_);
          fell_through_ = true;
        } else {
          flush_all(exit_live);
          a_.jmp(target(in.b));
        }
        break;
      }
      case Op::Br: {
        if (profiled_) profile_branch(in);
        if (int k = find_cache(in.a); k >= 0) {
          cache_[k].age = ++age_;
          a_.test(kCacheRegs[k], kCacheRegs[k]);
        } else {
          a_.cmp(slot(in.a), 0);
        }
        int32_t exit_live = static_cast<int32_t>(fn_.blocks[cur_block_].instrs.size());
        if (auto bt = branch_bets_.find(static_cast<uint32_t>(cur_block_)); bt != branch_bets_.end()) {
          // Bet: one edge is never taken. Leaving through it is a deopt.
          const DeoptPoint& p = *bt->second;
          flush_all(exit_live);
          a_.j(p.cold_then ? x86::CondCode::kNE : x86::CondCode::kE, deopt_stub(p));
          const BlockId hot = p.cold_then ? in.c : in.b;
          if (hot != next_block_) a_.jmp(target(hot));
          break;
        }
        if ((in.b == next_block_ || in.c == next_block_) && can_fallthrough_cache()) {
          flush_keep_clean(exit_live, next_block_);
          fell_through_ = true;
        } else {
          flush_all(exit_live);
        }
        emit_jcc_br(x86::CondCode::kNE, in.b, in.c);
        break;
      }
      case Op::Switch:
        emit_switch(in);
        break;

      // heap
      case Op::ConstStr:
        non_null_[in.dst] = 1;
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
        } else {
          Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
          emit_runtime_ptr(gd, RelocKind::String, static_cast<uint32_t>(in.imm));
        }
        break;
      case Op::New: emit_new(in); break;
      case Op::ClosureNew: emit_closure_new(in); break;
      case Op::ClosureCap: emit_closure_cap(in); break;
      case Op::IsType: {
        non_null_[in.dst] = 0;
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
          break;
        }
        Label fail = a_.new_label(), done = a_.new_label();
        Gp obj = get_reg(in.a);
        if (!non_null_[in.a]) {
          a_.test(obj, obj);
          a_.jz(fail);
        }
        emit_subtype_check(obj, static_cast<uint32_t>(in.imm), fail);
        a_.mov(x86::eax, 1);
        a_.jmp(done);
        a_.bind(fail);
        a_.xor_(x86::eax, x86::eax);
        a_.bind(done);
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
        a_.mov(gd.r32(), x86::eax);
        break;
      }
      case Op::Cast: {
        Label ok = a_.new_label(), bad = a_.new_label();
        Gp obj = get_reg(in.a);
        if (!non_null_[in.a]) {
          a_.test(obj, obj);
          a_.jz(ok);
        }
        emit_subtype_check(obj, static_cast<uint32_t>(in.imm), bad);
        a_.bind(ok);
        non_null_[in.dst] = non_null_[in.a];
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
        } else if (in.dst == in.a) {
          if (int k = find_cache(in.a); k >= 0) cache_[k].last_use = def_last_use_[cur_idx_];
        } else {
          Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
          if (gd != obj) a_.mov(gd, obj);
        }
        slow_.push_back([this, bad, obj, &in] {
          a_.bind(bad);
          a_.mov(slot(in.a), obj);
          a_.jmp(raise(kRaiseCast, &in));
        });
        break;
      }
      case Op::NonNull: {
        Gp ga = get_reg(in.a);
        if (!non_null_[in.a]) {
          null_check(ga, in);
          non_null_[in.a] = 1;
        }
        non_null_[in.dst] = 1;
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
        } else if (in.dst == in.a) {
          if (int k = find_cache(in.a); k >= 0) cache_[k].last_use = def_last_use_[cur_idx_];
        } else {
          Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
          if (gd != ga) a_.mov(gd, ga);
        }
        break;
      }
      case Op::ArrayFreeze: {
        Gp arr = get_reg(in.a);
        if (!non_null_[in.a]) {
          null_check(arr, in);
          non_null_[in.a] = 1;
        }
        emit_runtime_ptr(x86::rax, RelocKind::RegMt, in.dst);
        a_.mov(x86::qword_ptr(arr), x86::rax);  // the header write: do it even if %d is dead
        non_null_[in.dst] = 1;
        if (def_last_use_[cur_idx_] == -1) {
          kill_reg(in.dst);
        } else if (in.dst == in.a) {
          if (int k = find_cache(in.a); k >= 0) cache_[k].last_use = def_last_use_[cur_idx_];
        } else {
          Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
          if (gd != arr) a_.mov(gd, arr);
        }
        break;
      }
      case Op::ArrayLen: {
        non_null_[in.dst] = 0;
        Gp arr = get_reg(in.a);
        if (!non_null_[in.a] && !(in.flags & kNonNull)) null_check(arr, in);
        non_null_[in.a] = 1;
        if (def_last_use_[cur_idx_] != -1) {
          Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
          a_.mov(gd.r32(), x86::dword_ptr(arr, kOffArrayLength));
        } else {
          kill_reg(in.dst);
        }
        break;
      }
      case Op::StringLen: {
        non_null_[in.dst] = 0;
        Gp str = get_reg(in.a);
        if (!non_null_[in.a]) {
          null_check(str, in);
          non_null_[in.a] = 1;
        }
        if (def_last_use_[cur_idx_] != -1) {
          Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
          a_.mov(gd.r32(), x86::dword_ptr(str, kOffStringLength));
        } else {
          kill_reg(in.dst);
        }
        break;
      }

      default: std::abort();  // an opcode no case above handles
    }
  }

  std::vector<Reloc>& relocs_;
  std::vector<Label>& blocks_;
  // Tier 3: the bets (a guard for each). Tier 2 with a plan: the baseline entries
  // for them, whose labels go to `resume_labels_`.
  const std::vector<DeoptPoint>* plan_;
  std::unordered_map<uint64_t, const DeoptPoint*> recv_bets_;  // tier 3: by (block, instruction)
  std::unordered_map<uint32_t, const DeoptPoint*> branch_bets_;  // tier 3: by block
  std::vector<Label>* resume_labels_;
  const int tier_;
  const bool counted_;   // counts calls and loop-header entries (tiers 0 and 1)
  const bool profiled_;  // records branches and receivers (tier 1)
  JitImpl& j_;
  const FnBody& b_;
  const Function& fn_;
  x86::Assembler& a_;
  const int32_t nregs_;
  const int32_t frame_slots_;  // registers plus the storage of struct and byref registers
  const Instr* cur_ = nullptr;
  std::size_t cur_block_ = 0;
  std::size_t next_block_ = 0;
  int32_t cur_idx_ = 0;
  bool has_safepoint_ = false;
  bool has_helper_ = false;
  bool leaf_no_frame_ = false;
  bool fell_through_ = false;
  std::vector<Reg> zero_regs_;
  std::vector<uint32_t> pred_count_;
  std::vector<Region> regions_;
  std::vector<int32_t> region_of_;  // per block: its loop in regions_, or -1 (empty: no loops)
  std::vector<Label> inner_;        // per loop header: after the loads of its registers
  int active_region_ = -1;
  std::vector<uint8_t> is_header_;  // per block: target of a back edge
  std::vector<Bits> live_in_;
  std::vector<Bits> live_out_;
  std::vector<int32_t> def_last_use_;
  std::vector<uint8_t> non_null_;
  std::array<CacheEntry, 6> cache_{};
  uint32_t age_ = 0;
  std::vector<Stub> stubs_;
  std::vector<std::function<void()>> slow_;
};
