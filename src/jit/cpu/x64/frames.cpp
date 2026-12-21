#include "jit/cpu/x64/body_compiler.h"

namespace kit::x64 {

// Stubs, frame setup and the raise paths.

Label BodyCompiler::raise(uint32_t kind, const Instr* in) {
  Label l = a_.new_label();
  stubs_.push_back({l, kind, in});
  return l;
}

// The body being entered, whose id the caller left in eax (shared code).
void BodyCompiler::load_entry(const Gp& dst) {
  a_.mov(dst, x86::qword_ptr(kCtx, kOffCtxBodies));
  a_.mov(dst, x86::qword_ptr(dst, x86::rax, 3));
}

// FrameBody is the (only) base of FnBody, at offset 0.
int32_t BodyCompiler::entry_frame_offset() const {
  return static_cast<int32_t>(offsetof(FrameBody, entry_frame) + static_cast<std::size_t>(tier_) * sizeof(void*));
}

int32_t BodyCompiler::entry_pool_offset() const {
  return static_cast<int32_t>(offsetof(FrameBody, entry_pool) + static_cast<std::size_t>(tier_) * sizeof(void*));
}

void BodyCompiler::prologue() {
  Label overflow = raise(kRaiseOverflow, nullptr);
  if (leaf_no_frame_) {
    if (slots_) {  // keep the body and the pool: there is no frame to hold them
      load_entry(x86::rcx);
      a_.push(x86::qword_ptr(x86::rcx, entry_frame_offset()));
      a_.push(x86::qword_ptr(x86::rcx, entry_pool_offset()));
    }
    a_.lea(x86::rax, x86::ptr(kFrame, kFrameSize));
    a_.cmp(x86::rax, x86::qword_ptr(kTask, kOffTaskFrameEnd));
    a_.jae(overflow);
    a_.lea(x86::rcx, x86::ptr(kRegs, frame_slots_ * 8));
    a_.cmp(x86::rcx, x86::qword_ptr(kCtx, kOffCtxSlotsEnd));
    a_.ja(overflow);
  } else {
    a_.push(kFrame);  // also aligns rsp to 16 for helper calls
    if (slots_) {
      load_entry(x86::rsi);
      a_.mov(x86::rdx, x86::qword_ptr(x86::rsi, entry_frame_offset()));
      a_.mov(x86::rsi, x86::qword_ptr(x86::rsi, entry_pool_offset()));
    }
    a_.lea(kFrame, x86::ptr(kFrame, kFrameSize));
    a_.cmp(kFrame, x86::qword_ptr(kTask, kOffTaskFrameEnd));
    a_.jae(overflow);
    a_.lea(x86::rcx, x86::ptr(kRegs, frame_slots_ * 8));
    a_.cmp(x86::rcx, x86::qword_ptr(kCtx, kOffCtxSlotsEnd));
    a_.ja(overflow);
    a_.lea(x86::rax, x86::ptr(kFrame, kFrameSize));
    a_.mov(x86::qword_ptr(kTask, kOffTaskFrameTop), x86::rax);
    if (slots_) {
      a_.mov(x86::qword_ptr(kFrame, kOffFrameBody), x86::rdx);
      a_.mov(x86::qword_ptr(kFrame, kOffFramePool), x86::rsi);
    } else {
      emit_runtime_ptr(x86::rax, RelocKind::Body);
      a_.mov(x86::qword_ptr(kFrame, kOffFrameBody), x86::rax);
    }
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
Label BodyCompiler::deopt_stub(const DeoptPoint& p) {
  Label l = a_.new_label();
  const int r = active_region_;
  slow_.push_back([this, l, r, id = p.id] {
    a_.bind(l);
    flush_pinned(r);
    a_.mov(x86::rdi, kCtx);
    emit_runtime_ptr(x86::rsi, RelocKind::Body);
    a_.mov(x86::edx, id);
    // Inlining can remove the last ordinary call. A frameless leaf
    // skipped the prologue push, so align just for this runtime call.
    if (leaf_no_frame_) a_.sub(x86::rsp, 8);
    call_helper(Helper::Deopt);
    if (leaf_no_frame_) a_.add(x86::rsp, 8);
    a_.jmp(x86::rax);
  });
  return l;
}

// Tier-up counters (docs/internals/jit.md). Both run with every IR value in its slot:
// the prologue has only the arguments, and a loop header never inherits the
// register cache (can_fallthrough_cache).
void BodyCompiler::count_call() {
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

void BodyCompiler::count_loop(uint32_t block) {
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
void BodyCompiler::profile_branch(const Instr& in) {
  emit_runtime_ptr(x86::rax, RelocKind::Branch, static_cast<uint32_t>(cur_block_));
  if (int k = find_cache(in.a); k >= 0) a_.mov(x86::ecx, kCacheRegs[k].r32());
  else a_.mov(x86::ecx, slot32(in.a));
  a_.add(x86::qword_ptr(x86::rax, static_cast<int32_t>(offsetof(BranchProfile, taken))), x86::rcx);
  a_.inc(x86::qword_ptr(x86::rax, static_cast<int32_t>(offsetof(BranchProfile, total))));
}

// Counts the class of the receiver, whose MethodTable is in rdx. Clobbers rax, rdi and the flags.
void BodyCompiler::profile_receiver(std::size_t call_index) {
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

void BodyCompiler::call_hot(uint32_t block) {
  a_.mov(x86::rdi, kCtx);
  emit_runtime_ptr(x86::rsi, RelocKind::Body);
  a_.mov(x86::edx, block);
  a_.mov(x86::ecx, static_cast<uint32_t>(tier_));
  call_helper(Helper::Hot);
}

}  // namespace kit::x64
