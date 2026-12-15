#include "jit/cpu/x64/body_compiler.h"

namespace kit::x64 {

// Call sequences and return-address bookkeeping.

void BodyCompiler::set_return_pc(const Instr& in) {
  // (A fallible call ends its block, so there the call itself stands for the return address.)
  emit_pc(x86::rax, is_try_call(in.op) ? &in : &in + 1);
  a_.mov(x86::qword_ptr(kFrame, kOffFramePc), x86::rax);
}

// Calls the body whose id is in rax (arguments already in the callee window).
void BodyCompiler::call_body_in_rax() {
  a_.lea(kRegs, x86::ptr(kRegs, frame_slots_ * 8));
  a_.call(x86::qword_ptr(kCode, x86::rax, 3));
  a_.lea(kRegs, x86::ptr(kRegs, -frame_slots_ * 8));
}

void BodyCompiler::emit_call(const Instr& in) {
  const auto call_index = static_cast<std::size_t>(in.imm);
  const CallInfo& ci = fn_.calls[call_index];
  const Op kind = plain_call(in.op);  // which call, whether or not it can fail
  // A bet on the receiver: baseline code re-executes this instruction, so
  // everything it reads must be in its slot before the guard.
  const DeoptPoint* bet = receiver_bet();
  if (bet) flush_all(cur_idx_);
  for (std::size_t i = 0; i < ci.args.size(); ++i) pass_arg(ci.args[i], i);
  // call.t's virtual forms answer for the same reference and for null without a call.
  const bool is_t = in.op == Op::EqVirt || in.op == Op::HashVirt;
  bool recv_nn = (kind != Op::Call && !ci.args.empty()) && (non_null_[ci.args[0]] != 0 || (in.flags & kNonNull));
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
  // call.t on `struct<S>?` with the struct's own equals / hash: absent values answer without it.
  // Its struct parameter copies from the start of the optional, where the struct is.
  if (in.op == Op::Call && !ci.method.empty() && is_opt_struct(ci.args[0]))
    opt_struct_guard(ci.args[0], ci.args.back(), ci.method == "equals", done);
  set_return_pc(in);
  if (kind == Op::Call) {
    const FnBody* cb = b_.call_target[call_index];
    if (!cb) {
      auto res = j_.resolve_call(b_, call_index);
      if (!res) {
        a_.jmp(raise(kRaiseResolveCall, &in));
        return;
      }
      cb = *res;
    }
    if (slots_) emit_runtime_ptr(x86::rax, RelocKind::CalleeId, static_cast<uint32_t>(call_index));
    else a_.mov(x86::eax, cb->id);
  } else {
    a_.mov(x86::rsi, callee_slot(0));
    if (!recv_nn && !is_t) {
      null_check(x86::rsi, in);
      non_null_[ci.args[0]] = 1;
    }
    Label slow_disp = a_.new_label(), got_id = a_.new_label();
    if (!bet) load_mt(x86::rdx, x86::rsi);
    if (profiled_ && !is_t) profile_receiver(call_index);
    if (bet) {
      // An exact class test: the header's offset alone, without the table.
      emit_runtime_ptr(x86::rcx, RelocKind::SpecMtOff, bet->id);
      a_.cmp(x86::dword_ptr(x86::rsi), x86::ecx);
      a_.jne(deopt_stub(*bet));
      if (slots_) emit_runtime_ptr(x86::rax, RelocKind::SpecCalleeId, bet->id);
      else a_.mov(x86::eax, bet->target->id);
    } else if (b_.call_gvm[call_index] != kNoGvm) {
      // A generic method: the receiver's table, by the number of (method, type arguments). Virtual and interface
      // calls are alike here.
      emit_runtime_ptr(x86::rax, RelocKind::GvmId, static_cast<uint32_t>(call_index));
      a_.cmp(x86::eax, x86::dword_ptr(x86::rdx, kOffMtGvmCount));
      a_.jae(slow_disp);
      a_.mov(x86::rcx, x86::qword_ptr(x86::rdx, kOffMtGvmIds));
      a_.mov(x86::eax, x86::dword_ptr(x86::rcx, x86::rax, 2));
      a_.cmp(x86::eax, -1);
      a_.je(slow_disp);
    } else if (kind != Op::CallIface) {
      a_.mov(x86::ecx, x86::dword_ptr(x86::rdx, kOffMtVtableIdsOff));
      add_mt_base(x86::rcx);
      a_.mov(x86::eax, x86::dword_ptr(x86::rcx, static_cast<int32_t>(ci.slot_index) * 4));
      a_.cmp(x86::eax, -1);
      a_.je(slow_disp);
    } else {
      Label loop_it = a_.new_label(), found_it = a_.new_label();
      a_.mov(x86::ecx, x86::dword_ptr(x86::rdx, kOffMtItablesCount));
      a_.test(x86::ecx, x86::ecx);
      a_.jz(slow_disp);
      a_.mov(x86::edx, x86::dword_ptr(x86::rdx, kOffMtItablesOff));
      add_mt_base(x86::rdx);
      emit_runtime_ptr(x86::r8, RelocKind::CallIfaceMtOff, static_cast<uint32_t>(call_index));
      a_.bind(loop_it);
      a_.cmp(x86::dword_ptr(x86::rdx, kOffIdIfaceOff), x86::r8d);
      a_.je(found_it);
      a_.add(x86::rdx, kOffIdSize);
      a_.dec(x86::ecx);
      a_.jnz(loop_it);
      a_.jmp(slow_disp);
      a_.bind(found_it);
      a_.mov(x86::ecx, x86::dword_ptr(x86::rdx, kOffIdBodyIdsOff));
      add_mt_base(x86::rcx);
      a_.mov(x86::eax, x86::dword_ptr(x86::rcx, static_cast<int32_t>(ci.slot_index) * 4));
      a_.cmp(x86::eax, -1);
      a_.je(slow_disp);
    }
    a_.bind(got_id);
    if (!bet)
      slow_.push_back([this, slow_disp, got_id, call_index, kind, &in] {
        a_.bind(slow_disp);
        a_.mov(x86::rdi, kCtx);
        // rsi holds recv.
        emit_runtime_ptr(x86::rdx, RelocKind::Body);
        a_.mov(x86::ecx, static_cast<uint32_t>(call_index));
        a_.mov(x86::r8d, static_cast<uint32_t>(kind));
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
  if (is_try_call(in.op)) finish_try_call(in, ci);
  else take_result(in);
}

// A fallible callee returns a null rdx, or the error in it (docs/internals/jit.md). This ends the
// block: the result goes on to the ok block, an error out of line to the error block.
void BodyCompiler::finish_try_call(const Instr& in, const CallInfo& ci) {
  const Label failed = a_.new_label();
  a_.test(x86::rdx, x86::rdx);  // before take_result, which may use rdx
  a_.jnz(failed);
  take_result(in);
  const int32_t exit_live = static_cast<int32_t>(fn_.blocks[cur_block_].instrs.size());
  if (ci.ok_block == next_block_ && can_fallthrough_cache()) {
    flush_keep_clean(exit_live, next_block_);
    fell_through_ = true;
  } else {
    flush_all(exit_live);
    a_.jmp(target(ci.ok_block));
  }
  // The error goes to its slot first, where the collector sees it.
  slow_.push_back([this, failed, err = ci.err_reg, to = target(ci.err_block)] {
    a_.bind(failed);
    a_.mov(slot(err), x86::rdx);
    a_.jmp(to);
  });
}

// A scalar argument goes into the callee window; a struct or byref argument
// is passed as the address of its storage, which the callee copies.
void BodyCompiler::pass_arg(Reg r, std::size_t i) {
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
void BodyCompiler::take_result(const Instr& in) {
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

void BodyCompiler::emit_closure_call(const Instr& in) {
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
  if (is_try_call(in.op)) finish_try_call(in, ci);
  else take_result(in);
}

}  // namespace kit::x64
