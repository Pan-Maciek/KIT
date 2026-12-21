#include "jit/cpu/x64/body_compiler.h"

namespace kit::x64 {

// Compare-and-branch lowering and subtype checks.

namespace {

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

}  // namespace

// Inline subtype check for a non-null object in `obj` against `target`.
// Branches to `fail_lbl` if not a subtype; leaves `obj` untouched.
void BodyCompiler::emit_subtype_check(const Gp& obj, uint32_t type_op, Label fail_lbl) {
  const MethodTable* target = b_.type_op_mt[type_op];
  if (target->is_any) return;  // every object is an Any
  // A singleton has one instance, at a known address: no load from the object.
  if (const uint32_t cls = singleton_target(type_op); cls != kUnresolved) {
    emit_runtime_ptr(x86::rax, RelocKind::ImmortalInstance, cls);
    a_.cmp(obj, x86::rax);
    a_.jne(fail_lbl);
    return;
  }
  // Closures and read-only array views are matched by their direct subtypes.
  if (target->kind == ObjectKind::Closure || (target->kind == ObjectKind::Array && target->has_no_instances)) {
    emit_runtime_ptr(x86::rax, RelocKind::TypeOpMtOff, type_op);
    load_mt(x86::rdx, obj);
    a_.cmp(x86::dword_ptr(x86::rdx, kOffMtSupertypeOff), x86::eax);
    a_.jne(fail_lbl);
    return;
  }
  // A concrete class (or an array type) has no subtypes: one compare of the header's table.
  if (!target->is_interface) {
    emit_runtime_ptr(x86::rax, RelocKind::TypeOpMtOff, type_op);
    a_.cmp(x86::dword_ptr(obj), x86::eax);
    a_.jne(fail_lbl);
    return;
  }
  Label loop = a_.new_label(), ok = a_.new_label();
  load_mt(x86::rdx, obj);
  a_.mov(x86::ecx, x86::dword_ptr(x86::rdx, kOffMtItablesCount));
  a_.test(x86::ecx, x86::ecx);
  a_.jz(fail_lbl);
  a_.mov(x86::edx, x86::dword_ptr(x86::rdx, kOffMtItablesOff));
  add_mt_base(x86::rdx);
  emit_runtime_ptr(x86::rax, RelocKind::TypeOpMtOff, type_op);
  a_.bind(loop);
  a_.cmp(x86::dword_ptr(x86::rdx, kOffIdIfaceOff), x86::eax);
  a_.je(ok);
  a_.add(x86::rdx, kOffIdSize);
  a_.dec(x86::ecx);
  a_.jnz(loop);
  a_.jmp(fail_lbl);
  a_.bind(ok);
}

uint32_t BodyCompiler::singleton_target(uint32_t type_op) const {
  const MethodTable* target = b_.type_op_mt[type_op];
  if (target->kind != ObjectKind::Class || target->is_interface || target->class_index == kNoClass) return kUnresolved;
  return j_.vm.module().classes[target->class_index].is_singleton() ? target->class_index : kUnresolved;
}

bool BodyCompiler::can_fuse_br(const Instr& cmp, const Instr& br, std::size_t bi) const {
  if (profiled_) return false;  // the branch profile needs the condition as a value
  if (cmp.dst != br.a) return false;
  if (is_gp_cmp(cmp)) return true;  // a guard can consume integer flags directly
  if (branch_bets_.contains(static_cast<uint32_t>(bi))) return false;
  if (bit_test(live_out_[bi], cmp.dst)) return false;
  return is_f64_cmp(cmp) || cmp.op == Op::IsType || cmp.op == Op::Not;
}

// Where a jump from the current block to `to` goes: a loop's back edge skips the code that
// loads its registers.
Label BodyCompiler::target(BlockId to) const {
  const int r = region_of_.empty() ? -1 : region_of_[to];
  if (r >= 0 && regions_[static_cast<std::size_t>(r)].header == to && region_of_[cur_block_] == r) return inner_[to];
  return blocks_[to];
}

void BodyCompiler::emit_jcc_br(x86::CondCode cc, BlockId then_b, BlockId else_b) {
  if (auto bt = branch_bets_.find(static_cast<uint32_t>(cur_block_)); bt != branch_bets_.end()) {
    // The cold edge deoptimizes. Both fused and materialized conditions arrive
    // with live slots flushed and the flags still describing the true edge.
    const DeoptPoint& p = *bt->second;
    a_.j(p.cold_then ? cc : negate_cc(cc), deopt_stub(p));
    const BlockId hot = p.cold_then ? else_b : then_b;
    if (leaving_region(hot)) flush_pinned(active_region_);
    if (hot != next_block_) a_.jmp(target(hot));
  } else {
    const bool then_out = leaving_region(then_b);
    const bool else_out = leaving_region(else_b);
    if (then_out && else_out) flush_pinned(active_region_);
    if (else_b == next_block_) {
      a_.j(cc, then_out && !else_out ? region_exit_stub(then_b) : target(then_b));
      if (!then_out && else_out) flush_pinned(active_region_);
    } else if (then_b == next_block_) {
      a_.j(negate_cc(cc), !then_out && else_out ? region_exit_stub(else_b) : target(else_b));
      if (then_out && !else_out) flush_pinned(active_region_);
    } else if (!then_out && else_out) {
      a_.j(cc, target(then_b));
      flush_pinned(active_region_);
      a_.jmp(target(else_b));
    } else if (then_out && !else_out) {
      a_.j(negate_cc(cc), target(else_b));
      flush_pinned(active_region_);
      a_.jmp(target(then_b));
    } else {
      a_.j(cc, target(then_b));
      a_.jmp(target(else_b));
    }
  }
}

void BodyCompiler::emit_switch(const Instr& in) {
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
    if (leaving_region(sw.default_block)) flush_pinned(active_region_);
    if (sw.default_block != next_block_) a_.jmp(target(sw.default_block));
    return;
  }

  load_gp32_no_alloc(x86::eax, in.a);
  flush_before_branch();
  bool any_out = leaving_region(sw.default_block);
  for (const SwitchCase& c : sw.cases)
    if (leaving_region(c.target)) any_out = true;
  if (any_out) flush_pinned(active_region_);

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

void BodyCompiler::emit_fused_br(const Instr& cmp, const Instr& br, std::size_t ninstrs) {
  ++j_.stats.fused_branches;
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
  if (!non_null_[cmp.a] && singleton_target(static_cast<uint32_t>(cmp.imm)) == kUnresolved) {
    a_.test(x86::rsi, x86::rsi);
    a_.jz(target(br.c));
  }
  emit_subtype_check(x86::rsi, static_cast<uint32_t>(cmp.imm), target(br.c));
  if (br.b != next_block_) a_.jmp(target(br.b));
}

}  // namespace kit::x64
