// IR → x86-64 code generation (BodyCompiler and asmjit glue).
// Included only from jit.cpp (same translation unit).

static_assert(std::is_standard_layout_v<Task::Frame>);
static_assert(std::is_standard_layout_v<Heap::AllocState>);
static_assert(std::is_standard_layout_v<Heap::BarrierState>);
static_assert(std::is_standard_layout_v<MetaSpan<InterfaceDispatch>>);
static_assert(std::is_standard_layout_v<InterfaceDispatch>);
static_assert(std::is_standard_layout_v<EntryRecord>);
static_assert(std::is_standard_layout_v<JitContext>);
constexpr int32_t kFrameSize = sizeof(Task::Frame);
constexpr int32_t kOffFrameBody = offsetof(Task::Frame, body);
constexpr int32_t kOffFramePc = offsetof(Task::Frame, pc);
constexpr int32_t kOffFrameRegs = offsetof(Task::Frame, regs);
constexpr int32_t kOffFramePool = offsetof(Task::Frame, pool);
constexpr int32_t kOffTaskFrameTop = offsetof(Task, frame_top);
constexpr int32_t kOffTaskFrameEnd = offsetof(Task, frame_end);
constexpr int32_t kOffCtxTask = offsetof(JitContext, task);
constexpr int32_t kOffCtxCodeTable = offsetof(JitContext, code_table);
constexpr int32_t kOffCtxGlobals = offsetof(JitContext, globals);
constexpr int32_t kOffCtxBodies = offsetof(JitContext, bodies);
constexpr int32_t kOffCtxSlotsEnd = offsetof(JitContext, slots_end);
constexpr int32_t kOffCtxAlloc = offsetof(JitContext, alloc);
constexpr int32_t kOffCtxGlobalReady = offsetof(JitContext, global_ready);
constexpr int32_t kOffCtxMtBase = offsetof(JitContext, mt_base);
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
// MethodTable fields named `..Off`, and InterfaceDispatch's, hold 32-bit arena offsets (from JitContext::mt_base).
constexpr int32_t kOffMtParentOff = offsetof(MethodTable, parent_off);
constexpr int32_t kOffMtVtableIdsOff = offsetof(MethodTable, vtable_ids_off);
constexpr int32_t kOffMtItablesOff =
    offsetof(MethodTable, itables_fast) + offsetof(MetaSpan<InterfaceDispatch>, off);
constexpr int32_t kOffMtItablesCount =
    offsetof(MethodTable, itables_fast) + offsetof(MetaSpan<InterfaceDispatch>, count);
constexpr int32_t kOffMtGvmCount = offsetof(MethodTable, gvm_count);
constexpr int32_t kOffMtGvmIds = offsetof(MethodTable, gvm_ids);
constexpr int32_t kOffIdIfaceOff = offsetof(InterfaceDispatch, iface_off);
constexpr int32_t kOffIdBodyIdsOff = offsetof(InterfaceDispatch, body_ids_off);
constexpr int32_t kOffIdSize = sizeof(InterfaceDispatch);
constexpr int32_t kOffRecSavedRsp = offsetof(EntryRecord, saved_rsp);
constexpr int32_t kOffRecStatus = offsetof(EntryRecord, status);
constexpr int32_t kOffArrayLength = 8;    // ArrayObject::length (object.h)
constexpr int32_t kOffStringLength = 16;  // StringObject::byte_length (object.h)
constexpr int32_t kOffClosureBodyId = 8;    // ClosureObject::body_id (object.h)
constexpr int32_t kOffClosureNumCaps = 12;  // ClosureObject::num_captures (object.h)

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
               std::vector<Label>* resume_labels, std::vector<PoolSlot>* slots)
      : relocs_(relocs),
        slots_(slots),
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
      in_leaf_stub_ = false;
      if (leaf_no_frame_) {
        if (slots_) {  // what the prologue pushed
          a_.pop(x86::rsi);
          a_.pop(x86::rcx);
        }
        a_.sub(x86::rsp, 8);  // align rsp to 16 before helper call
        if (s.kind != kRaiseOverflow) {
          a_.lea(kFrame, x86::ptr(kFrame, kFrameSize));
          a_.lea(x86::rax, x86::ptr(kFrame, kFrameSize));
          a_.mov(x86::qword_ptr(kTask, kOffTaskFrameTop), x86::rax);
          if (slots_) {
            a_.mov(x86::qword_ptr(kFrame, kOffFrameBody), x86::rcx);
            a_.mov(x86::qword_ptr(kFrame, kOffFramePool), x86::rsi);
          } else {
            emit_runtime_ptr(x86::rax, RelocKind::Body);
            a_.mov(x86::qword_ptr(kFrame, kOffFrameBody), x86::rax);
          }
          a_.mov(x86::qword_ptr(kFrame, kOffFrameRegs), kRegs);
          in_leaf_stub_ = true;  // the body is in the frame now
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
  //
  // Shared code (`slots_` set) holds only helper addresses: everything else is
  // read from the activation's pool, so instantiations can run the same bytes.
  // Clobbers `dst` only, and leaves the flags alone.
  void emit_runtime_ptr(const Gp& dst, RelocKind kind, uint32_t a = 0, uint32_t b = 0) {
    if (slots_ && kind != RelocKind::Helper) {
      // In the frame; a leaf without one has them on the machine stack.
      const bool stacked = leaf_no_frame_ && !in_leaf_stub_;
      if (kind == RelocKind::Body) {
        a_.mov(dst, stacked ? x86::qword_ptr(x86::rsp, 8) : x86::qword_ptr(kFrame, kOffFrameBody));
        return;
      }
      std::size_t i = 0;
      while (i < slots_->size() && !((*slots_)[i].kind == kind && (*slots_)[i].a == a && (*slots_)[i].b == b)) ++i;
      if (i == slots_->size()) slots_->push_back({kind, a, b});
      a_.mov(dst, stacked ? x86::qword_ptr(x86::rsp) : x86::qword_ptr(kFrame, kOffFramePool));
      a_.mov(dst, x86::qword_ptr(dst, static_cast<int32_t>(i) * 8));
      return;
    }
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

  // dst (64-bit) = the MethodTable of the object in `obj` (not null): mt_base plus the header's low half. Clobbers
  // the flags.
  void load_mt(const Gp& dst, const Gp& obj) {
    a_.mov(dst.r32(), x86::dword_ptr(obj));
    add_mt_base(dst);
  }

  // Turns the arena offset in `reg` (zero-extended) into an address. Clobbers the flags.
  void add_mt_base(const Gp& reg) { a_.add(reg, x86::qword_ptr(kCtx, kOffCtxMtBase)); }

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
  void for_each_read(const Instr& in, F&& f) const;
  void successors(const Block& b, std::vector<BlockId>& out) const;

  using Bits = std::vector<uint64_t>;
  static void bit_set(Bits& b, std::size_t r) { b[r / 64] |= uint64_t{1} << (r % 64); }
  static bool bit_test(const Bits& b, std::size_t r) { return ((b[r / 64] >> (r % 64)) & 1) != 0; }

  void analyze();
  void compute_block_uses(std::size_t bi, const Instr* code, std::size_t ninstrs);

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

  static bool int_kind(TypeKind k);
  bool region_op_ok(const Instr& in) const;
  void find_regions();
  void enter_region(std::size_t bi);
  void after_instr(const Instr& in);

  // --- intra-block GP register cache -----------------------------------------

  void cache_reset();
  int find_cache(Reg r) const;
  void kill_reg(Reg r);
  int alloc_slot(Reg pin1, Reg pin2, int32_t min_live);
  Gp get_reg(Reg r, Reg pin1 = kNoReg, Reg pin2 = kNoReg);
  Gp def_reg(Reg dst, int32_t last_use, Reg pin1 = kNoReg, Reg pin2 = kNoReg);
  Gp def_reg_reuse(Reg dst, int32_t last_use, Reg src_a, Reg pin2 = kNoReg);
  void load_gp_no_alloc(const Gp& dst, Reg r);
  void load_gp32_no_alloc(const Gp& dst32, Reg r);
  void flush_all(int32_t min_live);
  bool can_fallthrough_cache() const;
  void flush_keep_clean(int32_t min_live, std::size_t target_blk);
  void load_f64(const x86::Vec& xmm, Reg r);
  void store_f64(Reg dst, const x86::Vec& xmm);
  Label raise(uint32_t kind, const Instr* in);
  void prologue();
  void load_entry(const Gp& dst);
  int32_t entry_frame_offset() const;
  int32_t entry_pool_offset() const;
  Label deopt_stub(const DeoptPoint& p);

  const DeoptPoint* receiver_bet() const {
    if (recv_bets_.empty()) return nullptr;
    auto it = recv_bets_.find((static_cast<uint64_t>(cur_block_) << 32) | static_cast<uint32_t>(cur_idx_));
    return it == recv_bets_.end() ? nullptr : it->second;
  }

  void count_call();
  void count_loop(uint32_t block);
  void profile_branch(const Instr& in);
  void profile_receiver(std::size_t call_index);
  void call_hot(uint32_t block);
  void load_b_f64(const x86::Vec& dst, const Instr& in);
  void null_check(const Gp& r, const Instr& in);
  void set_return_pc(const Instr& in);
  void call_body_in_rax();
  void emit_call(const Instr& in);
  void pass_arg(Reg r, std::size_t i);
  void take_result(const Instr& in);
  void emit_closure_call(const Instr& in);

  // True if `t` computes in a full 64-bit register.
  static bool is_wide(TypeKind t) { return t != TypeKind::I32 && t != TypeKind::U32; }
  static bool is_unsigned(TypeKind t) { return t == TypeKind::U32 || t == TypeKind::U64; }

  // Magic numbers for division by a constant (Hacker's Delight ch. 10; Granlund-Montgomery for unsigned).
  struct SMagic { int64_t m; int s; };
  template <typename T>
  static SMagic signed_magic(int64_t sd);
  bool emit_div_const(const Instr& in, const Gp& ga, bool wide, bool rem, bool uns);
  void emit_div(const Instr& in);

  enum class Lea { None, Add, Sub };  // a three-operand form through `lea`, which leaves the flags alone

  template <typename F>
  void bin32(const Instr& in, F op, Lea lea = Lea::None);

  template <typename F>
  void bin64(const Instr& in, F op, Lea lea = Lea::None);
  void shift(const Instr& in, InstId id, bool wide);
  void cmp32_flags(const Instr& in);
  void cmp64_flags(const Instr& in);
  x86::CondCode emit_gp_cmp_flags(const Instr& in);
  void store_cc(x86::CondCode cc, Reg dst);

  template <typename F>
  void binf64(const Instr& in, F op);
  void cmpf64(const Instr& in);
  void f64_to_int(const Instr& in, bool wide);
  void u_to_f64(const Instr& in);
  void f64_to_uint(const Instr& in);
  void emit_subtype_check(const Gp& obj, uint32_t type_op, Label fail_lbl);

  static bool is_gp_cmp(const Instr& in) { return is_compare(op_family(in.op)) && op_info(in).type != TypeKind::F64; }
  static bool is_f64_cmp(const Instr& in) { return is_compare(op_family(in.op)) && op_info(in).type == TypeKind::F64; }

  bool can_fuse_br(const Instr& cmp, const Instr& br, std::size_t bi) const;
  Label target(BlockId to) const;
  void emit_jcc_br(x86::CondCode cc, BlockId then_b, BlockId else_b);
  void emit_switch(const Instr& in);
  void emit_fused_br(const Instr& cmp, const Instr& br, std::size_t ninstrs);
  static uint32_t size_shift(TypeKind t);
  static Mem elem_ptr(const Gp& arr, TypeKind t);
  void load_scalar(const Gp& gd, const Mem& at, TypeKind t);
  void store_scalar(const Gp& holder, const Mem& at, const Gp& val, TypeKind t);
  bool must_check_load(Reg dst) const { return reg_type(dst).is_ref() && !reg_type(dst).is_nullable(); }
  void check_loaded(const Gp& value, const Instr& in);
  void check_loaded(const Mem& at, const Instr& in);
  void field_load(const Instr& in);
  void field_store(const Instr& in);
  Gp array_elem(const Instr& in);
  void array_load(const Instr& in);
  void array_store(const Instr& in);
  void emit_new(const Instr& in);
  void emit_closure_new(const Instr& in);
  void emit_closure_cap(const Instr& in);
  void emit_array_new(const Instr& in);

  uint32_t global_index(const Instr& in) const { return b_.global_index[static_cast<std::size_t>(in.imm)]; }

  bool needs_init_check(const Instr& in) const;
  void init_check(const Instr& in);
  Mem global(const Instr& in);
  bool mul_const(const Instr& in, bool wide);
  void emit_hash(const Instr& in);
  void emit_arithmetic(const Instr& in);
  void global_load(const Instr& in);
  void global_store(const Instr& in);

  // --- structs and byrefs (docs/internals/ir.md "Structs") ------------------------------
  //
  // Their registers live in the frame past the scalar slots (FrameBody::wide_offset)
  // and never enter the register cache. rax, rcx and rdx are free scratch here.

  // The closed type (`fn_`'s is open in a generic body).
  Type reg_type(Reg r) const { return b_.reg_types[r]; }
  bool is_wide_reg(Reg r) const { return r != kNoReg && b_.has_wide() && b_.wide_offset[r] != 0; }
  uint32_t wide_slots(Reg r) const;
  uint32_t struct_size(Type t) const { return j_.vm.types().struct_size(t); }
  Mem wide_mem(Reg r, int32_t slot_index = 0) const;
  void copy_bytes(const Gp& src, const Gp& dst, uint32_t n);
  // After a whole struct of type `t` was copied to [rdx], marks the cards of its reference slots (a no-op for a
  // reference-free struct, or one stored outside the old generation). Clobbers rcx and rdx.
  void struct_store_barrier(Type t);
  void prologue_wide();
  void byref_address(const Gp& dst, Reg r);
  void set_byref(Reg r, const Gp& base, const Gp& offset);
  void element_offset(Type elem);
  void field_address(const Instr& in);
  bool emit_wide(const Instr& in);
  void emit_opt(const Instr& in);
  Mem flag_mem(Reg r);  // the presence byte of an optional value
  void opt_struct_guard(Reg a, Reg b, bool eq, const asmjit::Label& done);
  // Whether `r` holds a `struct<S>?`.
  bool is_opt_struct(Reg r) const { return reg_type(r).is_struct() && reg_type(r).is_opt_value(); }
  void emit(const Instr& in);

  std::vector<Reloc>& relocs_;
  std::vector<PoolSlot>* const slots_;  // set: compile shared code, listing what it reads from the body
  bool in_leaf_stub_ = false;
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

#include "jit/codegen/liveness.inc"
#include "jit/codegen/registers.inc"
#include "jit/codegen/frames.inc"
#include "jit/codegen/calls.inc"
#include "jit/codegen/arithmetic.inc"
#include "jit/codegen/branches.inc"
#include "jit/codegen/heap.inc"
#include "jit/codegen/wide.inc"
#include "jit/codegen/dispatch.inc"
