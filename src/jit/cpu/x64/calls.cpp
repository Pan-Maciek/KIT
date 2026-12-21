#include "jit/cpu/x64/body_compiler.h"

namespace kit::x64 {

// Call sequences and return-address bookkeeping.

// The frame's pc while `in` calls out: the instruction itself, whose source position a stack trace reports.
void BodyCompiler::set_return_pc(const Instr& in) {
  emit_pc(x86::rax, &in);
  a_.mov(x86::qword_ptr(kFrame, kOffFramePc), x86::rax);
}

// Calls the body whose id is in rax (arguments already in the callee window).
void BodyCompiler::call_body_in_rax() {
  a_.lea(kRegs, x86::ptr(kRegs, frame_slots_ * 8));
  a_.call(x86::qword_ptr(kCode, x86::rax, 3));
  a_.lea(kRegs, x86::ptr(kRegs, -frame_slots_ * 8));
}

// A trait accessor that every implementor backs with a stored field at one offset (JitImpl::analyze_interfaces):
// the call is the field's load or store, as field.load / field.store of the receiver would be. It checks what the
// getter did (a lateinit property that is still null), and a ref store marks its card as any store does.
void BodyCompiler::emit_uniform_accessor(const Instr& in, const CallInfo& ci, const JitImpl::UniformAccessor& u) {
  using Trap = JitImpl::UniformAccessor::Trap;
  ++j_.stats.uniform_accessors;
  const Reg objr = ci.args[0];
  const int32_t off = static_cast<int32_t>(u.offset);
  if (u.setter) {
    Gp obj = get_reg(objr);
    Gp val = get_reg(ci.args[1], objr);
    if (!non_null_[objr] && !(in.flags & kNonNull)) {
      null_check(obj, in);
      non_null_[objr] = 1;
    }
    store_scalar(obj, x86::ptr(obj, off), val, u.kind);
    return;
  }
  Gp obj = get_reg(objr);
  if (!non_null_[objr] && !(in.flags & kNonNull)) {
    null_check(obj, in);
    non_null_[objr] = 1;
  }
  const bool ref = u.kind == TypeKind::Ref;
  const bool checked = ref && u.trap != Trap::None;
  auto trap_if_null = [&](const auto& what) {
    if (u.trap == Trap::Null) {
      if constexpr (std::is_same_v<std::decay_t<decltype(what)>, Mem>) a_.cmp(what, 0);
      else a_.test(what, what);
      a_.jz(raise(kRaiseNull, &in));
    } else {
      check_loaded(what, in);
    }
  };
  if (in.dst != kNoReg) non_null_[in.dst] = 0;
  if (in.dst == kNoReg || def_last_use_[cur_idx_] == -1) {
    if (checked) trap_if_null(x86::qword_ptr(obj, off));
    if (in.dst != kNoReg) kill_reg(in.dst);
    return;
  }
  if (ref) {
    Mem m = x86::qword_ptr(obj, off);
    if (in.dst == objr) {
      a_.mov(x86::rcx, m);
      emit_load_barrier(obj, m, x86::rcx);
      if (checked) trap_if_null(x86::rcx);
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rcx);
    } else {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_], objr);
      a_.mov(gd, m);
      emit_load_barrier(obj, m, gd);
      if (checked) trap_if_null(gd);
    }
    non_null_[in.dst] = checked;
    return;
  }
  Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], objr);
  load_scalar(gd, x86::ptr(obj, off), u.kind);
}

void BodyCompiler::emit_call(const Instr& in) {
  const auto call_index = static_cast<std::size_t>(in.imm);
  const CallInfo& ci = fn_.calls[call_index];
  const Op kind = plain_call(in.op);  // which call, whether or not it can fail
  // A bet on the receiver: baseline code re-executes this instruction, so
  // everything it reads must be in its slot before the guard.
  const DeoptPoint* bet = receiver_bet();
  if (kind == Op::CallIface && in.op == Op::CallIface && !bet && b_.call_gvm[call_index] == kNoGvm) {
    const JitImpl::UniformAccessor* u = j_.uniform_accessor(ci.callee_index, ci.slot_index);
    if (u && ci.args.size() == (u->setter ? 2u : 1u)) {
      emit_uniform_accessor(in, ci, *u);
      return;
    }
  }
  // An exact receiver: the method is known, with nothing to guard but null. (Only in the optimizing tiers, so
  // that precompiling resolves nothing the walk did not.)
  const uint32_t exact =
      tier_ >= 2 && kind == Op::CallIface ? j_.exact_receiver_class(b_, call_index) : kUnresolved;
  const FnBody* direct = nullptr;
  if (exact != kUnresolved) {
    auto res = j_.dispatch_exact(b_, call_index, exact);
    if (res) direct = *res;
  }
  if (direct) {
    bet = nullptr;
    ++j_.stats.devirtualized;
  }
  if (bet) flush_all(cur_idx_);
  for (std::size_t i = 0; i < ci.args.size(); ++i) pass_arg(ci.args[i], i);
  // call.t's virtual forms answer for the same reference and for null without a call.
  const bool is_t = in.op == Op::EqVirt || in.op == Op::HashVirt;
  bool recv_nn = (kind != Op::Call && !ci.args.empty()) && (non_null_[ci.args[0]] != 0 || (in.flags & kNonNull));
  const int recv_k = (kind != Op::Call && !ci.args.empty()) ? find_cache(ci.args[0]) : -1;
  flush_all(cur_idx_ + 1);
  // Resolve a direct target before emitting any labels a guard could jump to:
  // a resolution failure becomes a raise at this instruction, not an unbound
  // label at compile time.
  const FnBody* call_target = nullptr;
  if (kind == Op::Call) {
    call_target = b_.call_target[call_index];
    if (!call_target) {
      auto res = j_.resolve_call(b_, call_index);
      if (!res) {
        a_.jmp(raise(kRaiseResolveCall, &in));
        return;
      }
      call_target = *res;
    }
  }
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
  if (in.op == Op::Call && !ci.method.empty() && !ci.args.empty() && is_opt_struct(ci.args[0]))
    opt_struct_guard(ci.args[0], ci.args.back(), ci.method == "equals", done);
  set_return_pc(in);
  if (kind == Op::Call) {
    if (slots_) emit_runtime_ptr(x86::rax, RelocKind::CalleeId, static_cast<uint32_t>(call_index));
    else a_.mov(x86::eax, call_target->id);
  } else {
    if (!(direct && recv_nn)) {
      if (recv_k >= 0) {
        if (kCacheRegs[recv_k] != x86::rsi) a_.mov(x86::rsi, kCacheRegs[recv_k]);
      } else {
        a_.mov(x86::rsi, callee_slot(0));
      }
    }
    if (!recv_nn && !is_t) {
      null_check(x86::rsi, in);
      non_null_[ci.args[0]] = 1;
    }
    Label slow_disp = a_.new_label(), got_id = a_.new_label();
    if (!bet && !direct) load_mt(x86::rdx, x86::rsi);
    if (profiled_ && !is_t) profile_receiver(call_index);
    if (direct) {
      if (slots_) emit_runtime_ptr(x86::rax, RelocKind::ExactCalleeId, static_cast<uint32_t>(call_index), exact);
      else a_.mov(x86::eax, direct->id);
    } else if (bet) {
      // An exact class test: the header's offset alone, without the table.
      emit_runtime_ptr(x86::rcx, RelocKind::SpecMtOff, bet->id);
      a_.cmp(x86::dword_ptr(x86::rsi), x86::ecx);
      a_.jne(deopt_stub(*bet));
      if (slots_) emit_runtime_ptr(x86::rax, RelocKind::SpecCalleeId, bet->id);
      else a_.mov(x86::eax, bet->target->id);
    } else if (b_.call_gvm[call_index] != kNoGvm) {
      // A generic method: the receiver's table, by the number of (method, type arguments).
      emit_runtime_ptr(x86::rax, RelocKind::GvmId, static_cast<uint32_t>(call_index));
      a_.cmp(x86::eax, x86::dword_ptr(x86::rdx, kOffMtGvmCount));
      a_.jae(slow_disp);
      a_.mov(x86::rcx, x86::qword_ptr(x86::rdx, kOffMtGvmIds));
      a_.mov(x86::eax, x86::dword_ptr(x86::rcx, x86::rax, 2));
      a_.cmp(x86::eax, -1);
      a_.je(slow_disp);
    } else if (ci.color != kNoColor) {
      // Selector coloring: the receiver's table of interface slots, by the slot's color (link_dispatch).
      a_.mov(x86::ecx, x86::dword_ptr(x86::rdx, kOffMtDispatchIdsOff));
      add_mt_base(x86::rcx);
      a_.mov(x86::eax, x86::dword_ptr(x86::rcx, static_cast<int32_t>(ci.color) * 4));
      a_.cmp(x86::eax, -1);
      a_.je(slow_disp);
    } else {
      // An uncolored selector (an interface a class lists twice): search the receiver's interface table.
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
    if (!bet && !direct)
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
