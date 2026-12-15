// BodyCompiler: the driver and the code every emitter uses.

#include "jit/cpu/x64/body_compiler.h"

namespace kit::x64 {

BodyCompiler::BodyCompiler(JitImpl& j, const FnBody& b, asmjit::x86::Assembler& a, std::vector<Reloc>& relocs,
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

void BodyCompiler::emit_instrs(std::size_t bi, std::size_t from) {
  cur_block_ = bi;
  const Instr* code = b_.block_start[bi];
  const std::size_t ninstrs = fn_.blocks[bi].instrs.size();
  compute_block_uses(bi, code, ninstrs);
  for (std::size_t i = from; i < ninstrs; ++i) {
    cur_idx_ = static_cast<int32_t>(i);
    // Any instruction of a covered block may be left for a handler (a fault does so from the
    // middle of its code): what the handlers read is in its slot before it.
    if (!handler_live_.empty()) write_back(handler_live_[bi]);
    if (i + 2 == ninstrs && code[i + 1].op == Op::Br && can_fuse_br(code[i], code[i + 1], bi)) {
      emit_fused_br(code[i], code[i + 1], ninstrs);
      break;
    }
    emit(code[i]);
    if (active_region_ >= 0 && !is_terminator(code[i].op)) after_instr(code[i]);
  }
}

void BodyCompiler::run() {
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

// Leaves the frame and returns, with the result already in its registers.
void BodyCompiler::emit_return() {
  cache_reset();
  if (!leaf_no_frame_) {
    a_.mov(x86::qword_ptr(kTask, kOffTaskFrameTop), kFrame);
    a_.pop(kFrame);
  } else if (slots_) {
    a_.add(x86::rsp, 16);  // the body and the pool the prologue pushed
  }
  a_.ret();
}

void BodyCompiler::emit_runtime_ptr(const Gp& dst, RelocKind kind, uint32_t a, uint32_t b) {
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
void BodyCompiler::emit_pc(const Gp& dst, const Instr* pc) {
  for (std::size_t bi = 0; bi < fn_.blocks.size(); ++bi) {
    const Instr* start = b_.block_start[bi];
    if (std::less_equal<>{}(start, pc) && std::less<>{}(pc, start + fn_.blocks[bi].instrs.size())) {
      emit_runtime_ptr(dst, RelocKind::Pc, static_cast<uint32_t>(bi), static_cast<uint32_t>(pc - start));
      return;
    }
  }
  assert(false && "pc outside the body");
}
void BodyCompiler::call_helper(Helper h) {
  emit_runtime_ptr(x86::r11, RelocKind::Helper, static_cast<uint32_t>(h));
  a_.call(x86::r11);
}

void BodyCompiler::emit_store_barrier(const Gp& holder, const Mem& slot, const Gp& value) {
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

void BodyCompiler::analyze() {
  BodyAnalysis a = analyze_body(j_, b_, slots_ != nullptr, plan_ != nullptr);
  has_safepoint_ = a.has_safepoint;
  has_helper_ = a.has_helper;
  leaf_no_frame_ = a.leaf_no_frame;
  is_header_ = std::move(a.is_header);
  zero_regs_ = std::move(a.zero_regs);
  pred_count_ = std::move(a.pred_count);
  live_in_ = std::move(a.live_in);
  live_out_ = std::move(a.live_out);
  handler_live_ = std::move(a.handler_live);
  is_handler_ = std::move(a.is_handler);
}

void BodyCompiler::compute_block_uses(std::size_t bi, const Instr* code, std::size_t ninstrs) {
  kit::compute_block_uses(fn_, live_out_[bi], handler_live_.empty() ? nullptr : &handler_live_[bi], code, ninstrs,
                          def_last_use_);
}

}  // namespace kit::x64
