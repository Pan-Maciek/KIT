// JitImpl construction, stubs, tiering, precompile, enter, and errors.
// Included only from jit.cpp (same translation unit).

JitImpl::JitImpl(Vm& in, JitOptions opts) : vm(in), task(*in.task_), options(std::move(opts)) {
#if !defined(__x86_64__) && !defined(_M_X64)
  fatal("the JIT only has an x86-64 backend; this host cannot run kit programs yet");
#endif
  MethodTable dummy_mt;
  assert(reinterpret_cast<const char*>(&dummy_mt.fast) == reinterpret_cast<const char*>(&dummy_mt));
  (void)dummy_mt;

  void* table = ::mmap(nullptr, kCodeTableCapacity * sizeof(void*), PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (table == MAP_FAILED) {
    fatal("cannot reserve the code table");
  }
  code_table = static_cast<void**>(table);
  table = ::mmap(nullptr, kCodeTableCapacity * sizeof(void*), PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (table == MAP_FAILED) {
    fatal("cannot reserve the body table");
  }
  body_table = static_cast<const FnBody**>(table);
  ctx.bodies = body_table;
  ctx.mt_base = in.types_.mt_base();
  ctx.task = &task;
  ctx.code_table = code_table;
  ctx.globals = in.globals_.data();
  ctx.global_ready = in.global_ready_.data();
  ctx.slots_end = task.slots + task.slot_capacity;
  ctx.impl = this;
  ctx.entry = nullptr;
  ctx.alloc = &in.heap_.alloc_;
  ctx.barrier = in.heap_.barrier();
  ctx.tier_calls = options.tier_calls;
  ctx.tier_loops = options.tier_loops;
  ctx.t1_calls = options.t1_calls;
  ctx.t1_loops = options.t1_loops;

  has_subclass.assign(in.module_.classes.size(), 0);
  for (const ClassInfo& c : in.module_.classes)
    if (!c.is_interface && c.parent_index < has_subclass.size()) has_subclass[c.parent_index] = 1;

  // Stubs: the entry trampoline (with the unwind target) and the slow-call stub.
  CodeHolder code;
  code.init(rt.environment(), rt.cpu_features());
  ErrorFlag errors;
  code.set_error_handler(&errors);
  x86::Assembler a(&code);
  Label entry = a.new_label(), exit = a.new_label(), unwind = a.new_label(), slow = a.new_label();

  // EntryResult entry(JitContext* ctx, void* code, uint64_t* regs, EntryRecord* rec, uint32_t body_id)
  a.bind(entry);
  a.push(x86::rbp);
  a.push(x86::rbx);
  a.push(x86::r12);
  a.push(x86::r13);
  a.push(x86::r14);
  a.push(x86::r15);
  a.sub(x86::rsp, 8);  // 16-byte alignment at the call below
  a.mov(x86::qword_ptr(x86::rcx, kOffRecSavedRsp), x86::rsp);
  a.mov(kCtx, x86::rdi);
  a.mov(kTask, x86::qword_ptr(x86::rdi, kOffCtxTask));
  a.mov(kCode, x86::qword_ptr(x86::rdi, kOffCtxCodeTable));
  a.mov(kRegs, x86::rdx);
  a.mov(kFrame, x86::qword_ptr(kTask, kOffTaskFrameTop));
  a.sub(kFrame, kFrameSize);
  a.mov(x86::eax, x86::r8d);  // every body is entered with its id in eax
  a.call(x86::rsi);
  a.xor_(x86::edx, x86::edx);  // kStatusOk
  a.bind(exit);
  a.add(x86::rsp, 8);
  a.pop(x86::r15);
  a.pop(x86::r14);
  a.pop(x86::r13);
  a.pop(x86::r12);
  a.pop(x86::rbx);
  a.pop(x86::rbp);
  a.ret();

  // void unwind(EntryRecord* rec): back into the trampoline that pushed rec.
  a.bind(unwind);
  a.mov(x86::rsp, x86::qword_ptr(x86::rdi, kOffRecSavedRsp));
  a.mov(x86::rdx, x86::qword_ptr(x86::rdi, kOffRecStatus));
  a.xor_(x86::eax, x86::eax);
  a.jmp(exit);

  // The code table entry of every body that is not compiled: eax = body id,
  // rbx = the body's window with the arguments.
  Label ret_value = a.new_label(), raise_pending = a.new_label();
  a.bind(slow);
  a.sub(x86::rsp, 8);
  a.mov(x86::rdi, kCtx);
  a.mov(x86::esi, x86::eax);
  a.mov(x86::rdx, kRegs);
  a.mov(x86::r11, fn_addr(&JitImpl::h_slow_call));
  a.call(x86::r11);
  a.add(x86::rsp, 8);
  a.test(x86::rdx, x86::rdx);
  a.jz(ret_value);
  a.cmp(x86::rdx, 1);
  a.je(raise_pending);
  a.jmp(x86::rdx);  // compiled just now: run it as if called directly
  a.bind(ret_value);
  a.ret();
  a.bind(raise_pending);
  a.sub(x86::rsp, 8);
  a.mov(x86::rdi, kCtx);
  a.mov(x86::esi, kRaisePending);
  a.xor_(x86::edx, x86::edx);
  a.mov(x86::r11, fn_addr(&JitImpl::h_raise));
  a.call(x86::r11);
  a.int3();

  void* base = nullptr;
  if (errors.failed || rt.add(&base, &code) != Error::kOk) fatal("cannot generate the runtime stubs");
  auto at = [&](Label l) { return static_cast<char*>(base) + code.label_offset(l); };
  entry_fn = reinterpret_cast<EntryResult (*)(JitContext*, void*, uint64_t*, EntryRecord*, uint32_t)>(at(entry));
  unwind_fn = reinterpret_cast<void (*)(EntryRecord*)>(at(unwind));
  slow_stub = at(slow);
}

JitImpl::~JitImpl() {
  ::munmap(code_table, kCodeTableCapacity * sizeof(void*));
  ::munmap(body_table, kCodeTableCapacity * sizeof(void*));
}

// "name" or "name<T, U>": the function and the element types of this instance.
std::string JitImpl::body_name(const FnBody& b) const {
  std::string what = b.fn->name;
  if (!b.inst.empty()) {
    what += '<';
    for (std::size_t i = 0; i < b.inst.size(); ++i) what += (i ? ", " : "") + element_spelling(b.inst[i]);
    what += '>';
  }
  return what;
}

void JitImpl::compile(const FnBody& b, int tier) {
  build(b, tier, nullptr);
  install(b, tier);
}

void* JitImpl::build(const FnBody& b, int tier, const std::vector<DeoptPoint>* plan, const FnBody* view) {
  const FnBody& code_body = view ? *view : b;
  const Function& fn = *code_body.fn;
  const uint64_t pinned_before = stats.pinned_loops;
  CodeHolder code;
  code.init(rt.environment(), rt.cpu_features());
  ErrorFlag errors;
  code.set_error_handler(&errors);
  StringLogger logger;
  bool dump = !options.dump.empty() && (options.dump == "*" || options.dump == fn.name);
  if (dump) code.set_logger(&logger);
  std::vector<Reloc> relocs;
  std::vector<Label> block_labels, resume_labels;
  if (tier == 1 && !b.profile) b.profile = std::make_unique<Profile>(fn.blocks.size(), fn.calls.size());
  // A generic body is compiled so that another instantiation may run the code.
  const bool share = shares(b);
  std::vector<PoolSlot> slots;
  generate(code_body, code, relocs, block_labels, tier, plan, &resume_labels, share ? &slots : nullptr);
  if (errors.failed) fatal(std::format("cannot compile '{}'", fn.name));
  // Where this compilation's loop headers and resume points are: the same in an identical one.
  std::vector<uint32_t> osr(tier > 0 ? fn.blocks.size() : 0, kNoOffset);
  if (tier > 0) {
    const std::vector<uint8_t> header = loop_headers(fn);
    for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi)
      if (header[bi] && !(view && view->renumbered && !view->osr_map.contains(static_cast<uint32_t>(bi))))
        osr[bi] = static_cast<uint32_t>(code.label_offset(block_labels[bi]));
  }
  std::string key;
  void* fnptr = nullptr;
  bool same = false;
  const uint64_t* pool = nullptr;
  if (share) {
    const CodeBuffer& buffer = code.text_section()->buffer();
    key = shared_key(b, tier, slots, {buffer.data(), buffer.size()});
    if (auto it = shared_code.find(key); it != shared_code.end()) {
      fnptr = it->second;
      same = true;
    }
    pool = fill_pool(b, code_body, tier, slots);
  }
  if (!same && rt.add(&fnptr, &code) != Error::kOk) fatal(std::format("cannot compile '{}'", fn.name));
  if (share && !same) shared_code.emplace(std::move(key), fnptr);
  if (dump) std::fprintf(stderr, "jit: %s (%zu bytes)\n%s\n", body_name(b).c_str(), code.code_size(), logger.data());
  if (options.log) {
    std::string notes;
    if (stats.pinned_loops > pinned_before)
      notes += std::format(", {} loop(s) in registers", stats.pinned_loops - pinned_before);
    if (view && view->elided_checks) notes += std::format(", {} null/bounds check(s) elided", view->elided_checks);
    if (tier == 2 && plan) notes += ", resume target of failed bets";
    if (tier == 3) notes += std::format(", {} bet(s)", plan ? plan->size() : 0);
    if (same) notes += ", shared";
    log::write("jit", "compile {} tier {} ({} bytes{})", body_name(b), tier, code.code_size(), notes);
  }
  ++stats.compiled;
  if (tier > 0) ++stats.tiered;
  if (same) {
    ++stats.shared;
    if (tier >= 2) ++stats.shared_hot;
  } else {
    stats.code_bytes += code.code_size();
  }
  b.tier_code[tier] = fnptr;
  b.tier_view[tier] = view;
  if (tier > 0) {
    b.osr_entries[tier].assign(fn.blocks.size(), nullptr);
    for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi)
      if (osr[bi] != kNoOffset) b.osr_entries[tier][bi] = static_cast<char*>(fnptr) + osr[bi];
  }
  if (tier == 2 && plan) {
    b.deopt_pools.resize(b.deopts.size(), nullptr);
    for (std::size_t i = 0; i < plan->size(); ++i) {
      b.deopt_entries[(*plan)[i].id] = static_cast<char*>(fnptr) + code.label_offset(resume_labels[i]);
      b.deopt_pools[(*plan)[i].id] = pool;
    }
  }
  return fnptr;
}

void JitImpl::install(const FnBody& b, int tier) {
  b.jit_code = b.tier_code[tier];
  code_table[b.id] = b.jit_code;
  b.tier = static_cast<uint8_t>(tier);
}

std::vector<DeoptPoint> JitImpl::plan_bets(const FnBody& b) {
  std::vector<DeoptPoint> plan;
  if (!b.profile) return plan;
  const Function& fn = *b.fn;
  const uint64_t need = std::max<uint64_t>(options.bet_samples, 1);
  for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi) {
    const std::vector<Instr>& instrs = fn.blocks[bi].instrs;
    const Instr* code = b.block_start[bi];
    for (std::size_t i = 0; i < instrs.size(); ++i) {
      const Instr& in = code[i];
      if (in.op == Op::CallVirt || in.op == Op::CallIface) {
        const auto call_index = static_cast<uint32_t>(in.imm);
        if (b.no_bets.contains((static_cast<uint64_t>(DeoptPoint::Kind::Receiver) << 32) | call_index)) continue;
        const ReceiverProfile& rp = b.profile->receivers.at(call_index);
        if (rp.other != 0 || rp.total() < need || !rp.entries[0].mt || rp.entries[1].mt) continue;
        auto target = vm.dispatch(b, call_index, in.op, rp.entries[0].mt);
        if (!target) continue;
        DeoptPoint p;
        p.kind = DeoptPoint::Kind::Receiver;
        p.block = p.resume_block = static_cast<uint32_t>(bi);
        p.index = p.resume_index = static_cast<uint32_t>(i);
        p.key = call_index;
        p.mt = rp.entries[0].mt;
        p.target = *target;
        plan.push_back(p);
      } else if (in.op == Op::Br && i + 1 == instrs.size() && in.b != in.c) {
        if (b.no_bets.contains((static_cast<uint64_t>(DeoptPoint::Kind::Branch) << 32) | bi)) continue;
        const BranchProfile& bp = b.profile->branches.at(bi);
        if (bp.total < need || (bp.taken != 0 && bp.taken != bp.total)) continue;
        DeoptPoint p;
        p.kind = DeoptPoint::Kind::Branch;
        p.cold_then = bp.taken == 0;
        p.block = p.index = static_cast<uint32_t>(bi);
        p.index = static_cast<uint32_t>(i);
        p.key = static_cast<uint32_t>(bi);
        p.resume_block = p.cold_then ? in.b : in.c;
        p.resume_index = 0;
        plan.push_back(p);
      }
    }
  }
  return plan;
}

void JitImpl::promote(const FnBody& b) {
  std::vector<DeoptPoint> plan;
  if (b.deopt_count < options.max_deopts) plan = plan_bets(b);
  // Inlining and SSA make views: the body with its small callees merged in, and its code
  // through SSA and back, which tier 2 and 3 code run as. The bets were planned on `b`, so
  // they move to where their instructions are.
  const FnBody* view = nullptr;
  std::vector<std::vector<std::pair<uint32_t, uint32_t>>> where;  // per block and instruction of b
  auto compose = [&](std::vector<std::vector<std::pair<uint32_t, uint32_t>>> next) {
    if (where.empty()) {
      where = std::move(next);
      return;
    }
    for (auto& block : where)
      for (auto& at : block) at = next.at(at.first).at(at.second);
  };
  if (options.inlining) {
    InlineOptions io;
    io.max_callee_instrs = options.inline_max_instrs;
    io.max_total_instrs = options.inline_max_total;
    auto inl = inline_calls(b, io, [this](const FnBody& caller, std::size_t i) -> const FnBody* {
      auto r = resolve_call(caller, i);
      return r ? *r : nullptr;
    });
    if (inl) {
      compose(std::move(inl->where));
      view = inl->view.get();
      b.views.push_back(std::move(inl->view));
      ++stats.inlined;
      if (options.log)
        log::write("jit", "inline {}: calls merged into a view of {} instructions", body_name(b),
                   [&] { std::size_t n = 0; for (const auto& bl : view->fn->blocks) n += bl.instrs.size(); return n; }());
    }
  }
  if (options.ssa) {
    if (auto ssa = ssa_view(view ? *view : b)) {
      compose(std::move(ssa->where));
      stats.ssa_regs_in += (view ? view : &b)->fn->regs.size();
      stats.ssa_regs_out += ssa->view->fn->regs.size();
      stats.checks_elided += ssa->view->elided_checks;
      view = ssa->view.get();
      b.views.push_back(std::move(ssa->view));
      ++stats.ssa_views;
    }
  }
  if (view) {
    for (DeoptPoint& p : plan) {
      auto [block, index] = where.at(p.block).at(p.index);
      p.block = block;
      p.index = index;
      if (p.kind == DeoptPoint::Kind::Receiver) {
        p.resume_block = block;
        p.resume_index = index;
      }
    }
  }
  if (plan.empty()) {
    build(b, 2, nullptr, view);
    install(b, 2);
    return;
  }
  const uint32_t version = ++b.t2_version;
  for (DeoptPoint& p : plan) {
    p.id = static_cast<uint32_t>(b.deopts.size());
    p.version = version;
    b.deopts.push_back(p);
  }
  b.deopt_entries.resize(b.deopts.size(), nullptr);
  build(b, 2, &plan, view);  // where failed bets resume
  build(b, 3, &plan, view);
  install(b, 3);
  ++stats.t2_compiled;
}

void* JitImpl::deopt(const FnBody& made_from, uint32_t id) {
  const FnBody& b = made_from.origin ? *made_from.origin : made_from;
  ++stats.deopts;
  ++b.deopt_count;
  const DeoptPoint& p = b.deopts.at(id);
  if (options.log)
    log::write("jit", "deopt {} (bet {} failed, {} so far{})", body_name(b), id, b.deopt_count,
               b.tier == 3 && p.version == b.t2_version ? "; back to tier 1" : "");
  b.no_bets.insert(p.assumption());
  if (b.tier == 3 && p.version == b.t2_version) {
    // Back to tier 1: later calls profile again, with this bet excluded. Running
    // activations of the tier 3 code stay valid, since every bet is checked.
    b.counters[1] = {};
    b.profile->clear();
    install(b, 1);
    ++stats.invalidated;
  }
  // The resume code is another compilation; a body running shared code has a frame.
  if (id < b.deopt_pools.size() && b.deopt_pools[id]) (task.frame_top - 1)->pool = b.deopt_pools[id];
  return b.deopt_entries.at(id);
}

void* JitImpl::hot(const FnBody& b, uint32_t block, uint32_t from) {
  if (b.tier == from && from < 2) {
    if (from == 0) compile(b, 1);
    else promote(b);
  }
  if (b.tier <= from || block == kNoBlock || block >= b.osr_entries[b.tier].size() || !b.osr_entries[b.tier][block])
    return nullptr;
  if (const FnBody* view = b.tier_view[b.tier]) {
    // The code runs on the view's frame, which has more registers: the activation
    // becomes one of the view's (its callee registers start out zero).
    Task::Frame& top = *(task.frame_top - 1);
    const std::size_t have = b.fn->regs.size(), want = view->fn->regs.size();
    if (top.regs + want + 64 > ctx.slots_end) return nullptr;
    if (view->renumbered) {
      const std::vector<uint64_t> old(top.regs, top.regs + have);
      std::fill(top.regs, top.regs + want, uint64_t{0});
      for (auto [to, from_reg] : view->osr_map.at(block)) top.regs[to] = old[from_reg];
    } else {
      std::fill(top.regs + have, top.regs + want, uint64_t{0});
    }
    top.body = view;
  }
  if (b.entry_pool[b.tier]) (task.frame_top - 1)->pool = b.entry_pool[b.tier];
  ++stats.osr_entries;
  if (options.log) log::write("jit", "osr {} block {}: tier {} -> {}", body_name(b), block, from, int{b.tier});
  return b.osr_entries[b.tier][block];
}

void JitImpl::generate(const FnBody& b, CodeHolder& code, std::vector<Reloc>& relocs,
                       std::vector<Label>& block_labels, int tier, const std::vector<DeoptPoint>* plan,
                       std::vector<Label>* resume_labels, std::vector<PoolSlot>* slots) {
  x86::Assembler a(&code);
  BodyCompiler(*this, b, a, relocs, block_labels, tier, plan, resume_labels, slots).run();
}

std::string JitImpl::shared_key(const FnBody& b, int tier, std::span<const PoolSlot> slots,
                                std::span<const uint8_t> code) {
  std::string key;
  key.reserve((3 + 3 * slots.size()) * sizeof(uint32_t) + code.size());
  auto put = [&](uint32_t v) { key.append(reinterpret_cast<const char*>(&v), sizeof v); };
  put(b.fn_index);
  put(static_cast<uint32_t>(tier));
  put(static_cast<uint32_t>(slots.size()));
  for (const PoolSlot& s : slots) {
    put(static_cast<uint32_t>(s.kind));
    put(s.a);
    put(s.b);
  }
  key.append(reinterpret_cast<const char*>(code.data()), code.size());
  return key;
}

const uint64_t* JitImpl::fill_pool(const FnBody& b, const FnBody& as, int tier, std::span<const PoolSlot> slots) {
  auto pool = std::make_unique<uint64_t[]>(std::max<std::size_t>(slots.size(), 1));
  for (std::size_t i = 0; i < slots.size(); ++i) pool[i] = reloc_value(as, slots[i].kind, slots[i].a, slots[i].b);
  b.entry_frame[tier] = &as;
  b.entry_pool[tier] = pool.get();
  b.pools.push_back(std::move(pool));
  return b.entry_pool[tier];
}

uint64_t JitImpl::helper_address(Helper h) const {
  switch (h) {
    case Helper::Raise: return fn_addr(&JitImpl::h_raise);
    case Helper::New: return fn_addr(&JitImpl::h_new);
    case Helper::NewArray: return fn_addr(&JitImpl::h_new_array);
    case Helper::NewClosure: return fn_addr(&JitImpl::h_new_closure);
    case Helper::Dispatch: return fn_addr(&JitImpl::h_dispatch);
    case Helper::Print: return fn_addr(&JitImpl::h_print);
    case Helper::Global: return fn_addr(&JitImpl::h_global);
    case Helper::Hot: return fn_addr(&JitImpl::h_hot);
    case Helper::Deopt: return fn_addr(&JitImpl::h_deopt);
    case Helper::Fmod: return fn_addr(&jit_fmod);
    case Helper::F64ToI32: return fn_addr(&jit_f64_to_i32);
    case Helper::F64ToI64: return fn_addr(&jit_f64_to_i64);
    case Helper::F64ToU32: return fn_addr(&jit_f64_to_u32);
    case Helper::F64ToU64: return fn_addr(&jit_f64_to_u64);
    case Helper::EqF64Same: return fn_addr(&jit_eq_f64_same);
    case Helper::HashF64: return fn_addr(&jit_hash_f64);
    case Helper::EqStruct: return fn_addr(&JitImpl::h_eq_struct);
    case Helper::HashStruct: return fn_addr(&JitImpl::h_hash_struct);
  }
  fatal("unknown helper");
}

uint64_t JitImpl::reloc_value(const FnBody& b, RelocKind kind, uint32_t a, uint32_t bb) {
  auto address = [](const void* p) { return reinterpret_cast<uint64_t>(p); };
  auto offset = [](const MethodTable* mt) { return uint64_t{mt ? mt->mt_off : 0}; };
  switch (kind) {
    case RelocKind::Body: return address(&b);
    case RelocKind::SpecMtOff: return offset((b.origin ? *b.origin : b).deopts.at(a).mt);
    case RelocKind::Counters: return address(&b.counters[a]);
    case RelocKind::Branch: return address(&b.profile->branches.at(a));
    case RelocKind::Receiver: return address(&b.profile->receivers.at(a));
    case RelocKind::Pc: return address(b.block_start.at(a) + bb);
    case RelocKind::MemberMt: return address(b.member_mt.at(a));
    case RelocKind::MemberMtOff: return offset(b.member_mt.at(a));
    case RelocKind::CallIfaceMt: return address(b.call_iface_mt.at(a));
    case RelocKind::GvmId: return b.call_gvm.at(a);
    case RelocKind::TypeOpMt: return address(b.type_op_mt.at(a));
    case RelocKind::TypeOpMtOff: return offset(b.type_op_mt.at(a));
    case RelocKind::RegMt: return address(b.reg_mt.at(a));
    case RelocKind::RegMtOff: return offset(b.reg_mt.at(a));
    case RelocKind::ClosureMt: return address(b.closure_sites.at(a).mt);
    case RelocKind::ClosureMtOff: return offset(b.closure_sites.at(a).mt);
    case RelocKind::ClosureSingleton: return address(b.closure_sites.at(a).singleton);
    case RelocKind::String: return address(b.strings->at(a));
    case RelocKind::CalleeId: {
      const FnBody* callee = b.call_target.at(a);
      if (!callee) {
        auto r = vm.resolve_call(b, a);
        if (!r) fatal(r.error());
        callee = *r;
      }
      return callee->id;
    }
    case RelocKind::ClosureBodyId: return b.closure_sites.at(a).body->id;
    case RelocKind::SpecCalleeId: return (b.origin ? *b.origin : b).deopts.at(a).target->id;
    case RelocKind::Helper: return helper_address(static_cast<Helper>(a));
  }
  fatal("unknown relocation");
}

std::vector<uint8_t> JitImpl::precompile() {
  const std::vector<uint8_t> scanned = vm.load_reachable();
  precompiling = true;
  CodeSection out;
  std::unordered_map<std::string, uint32_t> shared_blocks;
  for (std::size_t id = 0; id < scanned.size(); ++id) {
    const FnBody& b = *vm.bodies_[id];
    CompiledBody& c = out.bodies.emplace_back(CompiledBody{b.fn_index, {}, kNoCode, {}});
    c.args.reserve(b.inst.size());
    for (Type t : b.inst) c.args.push_back(element_spelling(t));
    if (!scanned[id] || b.fn->is_extern || b.fn->blocks.empty()) continue;
    CodeHolder code;
    code.init(rt.environment(), rt.cpu_features());
    ErrorFlag errors;
    code.set_error_handler(&errors);
    std::vector<Label> block_labels;
    CodeBlock block;
    const bool share = shares(b);
    generate(b, code, block.relocs, block_labels, 0, nullptr, nullptr, share ? &c.slots : nullptr);
    if (errors.failed) fatal(std::format("cannot compile '{}'", b.fn->name));
    const CodeBuffer& buffer = code.text_section()->buffer();
    block.code.assign(buffer.data(), buffer.data() + buffer.size());
    c.block = static_cast<uint32_t>(out.blocks.size());
    if (share) {
      auto [it, added] = shared_blocks.emplace(shared_key(b, 0, c.slots, block.code), c.block);
      if (!added) {
        c.block = it->second;
        continue;
      }
    }
    out.blocks.push_back(std::move(block));
  }
  precompiling = false;
  // Code refers to bodies by id, so it may only mention bodies the walk made.
  if (vm.bodies_.size() != scanned.size()) fatal("precompiling reached a body the walk missed");
  return write_code(out);
}

void JitImpl::load_precompiled(std::span<const uint8_t> bytes) {
  auto section = read_code(bytes);
  if (!section) fatal(section.error());
  const std::size_t made = vm.load_reachable().size();
  bool same = made == section->bodies.size();
  for (std::size_t id = 0; same && id < made; ++id) {
    const FnBody& b = *vm.bodies_[id];
    const CompiledBody& c = section->bodies[id];
    same = b.fn_index == c.fn_index && b.inst.size() == c.args.size();
    for (std::size_t i = 0; same && i < b.inst.size(); ++i) same = element_spelling(b.inst[i]) == c.args[i];
  }
  if (!same) fatal("the precompiled code does not match the module");

  // Every block, patched, in one piece. A block with several users only has
  // helper addresses to patch, so which of them patches it does not matter.
  std::vector<uint8_t> all;
  std::vector<std::size_t> starts(section->blocks.size(), SIZE_MAX);
  for (std::size_t id = 0; id < made; ++id) {
    const CompiledBody& c = section->bodies[id];
    if (c.block == kNoCode || starts[c.block] != SIZE_MAX) continue;
    CodeBlock& block = section->blocks[c.block];
    for (const Reloc& r : block.relocs) {
      const uint64_t value = reloc_value(*vm.bodies_[id], r.kind, r.a, r.b);
      std::memcpy(block.code.data() + r.offset, &value, sizeof value);
    }
    all.resize((all.size() + 15) / 16 * 16, 0xCC);
    starts[c.block] = all.size();
    all.insert(all.end(), block.code.begin(), block.code.end());
  }
  if (all.empty()) return;
  CodeHolder code;
  code.init(rt.environment(), rt.cpu_features());
  ErrorFlag errors;
  code.set_error_handler(&errors);
  x86::Assembler a(&code);
  a.embed(all.data(), all.size());
  void* base = nullptr;
  if (errors.failed || rt.add(&base, &code) != Error::kOk) fatal("cannot load the precompiled code");
  std::vector<uint8_t> used(section->blocks.size(), 0);
  uint64_t loaded = 0;
  for (std::size_t id = 0; id < made; ++id) {
    const CompiledBody& c = section->bodies[id];
    if (c.block == kNoCode) continue;
    const FnBody& b = *vm.bodies_[id];
    void* entry = static_cast<char*>(base) + starts[c.block];
    if (shares(b) || !c.slots.empty()) fill_pool(b, b, 0, c.slots);
    b.jit_code = entry;
    b.tier_code[0] = entry;
    code_table[id] = entry;
    if (used[c.block]) ++stats.shared;
    used[c.block] = 1;
    ++loaded;
  }
  stats.precompiled += loaded;
  if (options.log) log::write("jit", "loaded {} precompiled bodies ({} shared)", loaded, stats.shared);
}

std::expected<std::optional<uint64_t>, std::string> JitImpl::enter(const FnBody& b, uint64_t* regs) {
  EntryRecord rec{ctx.entry, 0, kStatusOk, task.frame_top};
  ctx.entry = &rec;
  EntryResult r = entry_fn(&ctx, b.jit_code, regs, &rec, b.id);
  ctx.entry = rec.prev;
  if (r.status == kStatusOk) return r.value;
  if (r.status == kStatusExit) return std::nullopt;
  return std::unexpected(std::move(error));
}

std::string JitImpl::message(uint32_t kind, const Instr* in) {
  const Task::Frame& top = task.top();
  const uint64_t* regs = top.regs;
  const FnBody& body = *static_cast<const FnBody*>(top.body);
  switch (kind) {
    case kRaiseNull: return std::format("null reference in '{}'", op_name(*in));
    case kRaiseUninitialized: return std::format("uninitialized non-null value in '{}'", op_name(*in));
    case kRaiseDivZero: return "division by zero";
    case kRaiseBounds: {
      auto* arr = reinterpret_cast<const ArrayObject*>(regs[in->a]);
      int32_t idx = in->imm_b() ? static_cast<int32_t>(in->imm) : as_i32(regs[in->b]);
      return std::format("array index {} out of bounds for length {}", idx, arr->length);
    }
    case kRaiseNegLen: return std::format("negative array length {}", as_i32(regs[in->a]));
    case kRaiseCast: {
      auto* o = reinterpret_cast<const Object*>(regs[in->a]);
      const MethodTable* target = body.type_op_mt[static_cast<std::size_t>(in->imm)];
      // A box goes by the name of the value it holds (its source name, if the IR has it).
      auto shown = [&](std::string_view name) -> std::string {
        const ClassInfo* c = vm.module().find_class(name);
        if (!c || !c->is_box()) return std::string(name);
        if (!c->meta.owner.empty()) return c->meta.owner;
        return c->box_of.is_struct() ? c->box_of.struct_name() : to_string(c->box_of);
      };
      return std::format("cannot cast {} to {}", shown(o->mt(vm.types().mt_base())->name), shown(target->name));
    }
    case kRaiseOom:
      return std::format("out of memory (live data exceeds the heap limit of {} bytes)",
                         vm.heap_.options().max_size);
    case kRaiseOverflow: return std::format("stack overflow (more than {} frames)", vm.max_frames);
    case kRaiseNotQuickened: return std::format("internal error: '{}' was not quickened", op_name(*in));
    case kRaiseResolveCall: {
      auto r = vm.resolve_call(body, static_cast<std::size_t>(in->imm));
      return r ? std::string("internal error: call resolution changed") : std::move(r.error());
    }
    case kRaiseResolveClosure: {
      auto r = vm.resolve_closure(body, static_cast<std::size_t>(in->imm));
      return r ? std::string("internal error: closure resolution changed") : std::move(r.error());
    }
    case kRaiseTrap:
      return std::string(body.strings->at(static_cast<std::size_t>(in->imm))->view());
    case kRaiseViewBounds: {
      auto* arr = reinterpret_cast<const ArrayObject*>(regs[in->a]);
      int32_t off = in->imm_b() ? static_cast<int32_t>(in->imm) : as_i32(regs[in->b]);
      return std::format("byte view of {} bytes at offset {} is out of bounds for length {}",
                         vm.types().struct_size(body.reg_types[in->dst].byref_elem()), off, arr->length);
    }
    default: return std::move(pending);  // kRaisePending
  }
}

void JitImpl::prepare_raise(uint32_t kind, const Instr* in) {
  EntryRecord* rec = ctx.entry;
  if (kind == kRaisePending && pending_exit) {
    pending_exit = false;
    rec->status = kStatusExit;
    task.frame_top = rec->frame_base;
    return;
  }
  // The top frame is the one that faulted (or, for a stack overflow in a
  // prologue and for errors coming back through the slow-call stub, the
  // caller, whose pc is the call's return pc: the same block).
  if (in) task.top().pc = in;
  std::string msg = message(kind, in);
  for (const Task::Frame* f = task.frame_top; f-- > rec->frame_base;) {
    auto* fb = static_cast<const FnBody*>(f->body);
    const std::size_t bi = fb->block_index(f->pc);
    if (bi < fb->block_scope.size() && fb->block_scope[bi] >= 0) {
      // Inlined code: the callee and its caller are frames of their own in a trace.
      const FnBody::InlineScope& sc = fb->scopes[static_cast<std::size_t>(fb->block_scope[bi])];
      msg += std::format("\n  at {} (block '{}')", sc.callee->name, fb->fn->blocks[bi].label);
      msg += std::format("\n  at {} (block '{}')", fb->fn->name, sc.caller_label);
    } else {
      msg += std::format("\n  at {} (block '{}')", fb->fn->name, fb->block_label(f->pc));
    }
  }
  error = std::move(msg);
  rec->status = kStatusError;
  task.frame_top = rec->frame_base;
}

void JitImpl::unwind() {
#if defined(__SANITIZE_ADDRESS__)
  __asan_handle_no_return();
#endif
  unwind_fn(ctx.entry);
  __builtin_unreachable();
}

SlowResult JitImpl::slow_call(uint32_t id, uint64_t* regs) {
  const FnBody& b = *vm.bodies_[id];
  const Function& fn = *b.fn;
  if (fn.is_extern) {
    std::vector<Value> args;
    args.reserve(fn.num_params);
    for (std::size_t i = 0; i < fn.num_params; ++i) args.push_back(Value{fn.regs[i].type, regs[i]});
    auto res = vm.call_extern(fn, args);
    if (!res) {
      pending = std::move(res.error());
      return {0, 1};
    }
    if (vm.exit_code_) {
      pending_exit = true;
      return {0, 1};
    }
    return {res->bits, 0};
  }
  // First call: compile it, and run it as if called directly.
  compile(b);
  return {b.id, reinterpret_cast<uint64_t>(b.jit_code)};  // the id goes back into eax
}
