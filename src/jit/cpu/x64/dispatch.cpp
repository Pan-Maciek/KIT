#include "jit/cpu/x64/body_compiler.h"

namespace kit::x64 {

// The opcode switch that dispatches each instruction to its emitter.

void BodyCompiler::emit(const Instr& in) {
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
    case Op::PtrFrom:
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
        case Op::PtrFrom:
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
    case Op::CallIface:
    case Op::EqVirt:
    case Op::HashVirt:
    case Op::CallTry:
    case Op::CallIfaceTry: emit_call(in); break;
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
      {
        const bool eq = in.op == Op::EqStruct;
        const asmjit::Label done = a_.new_label();
        if (is_opt_struct(in.a)) opt_struct_guard(in.a, eq ? in.b : in.a, eq, done);
        a_.mov(x86::rdi, kCtx);
        a_.lea(x86::rsi, wide_mem(in.a));
        a_.lea(x86::rdx, wide_mem(eq ? in.b : in.a));
        a_.mov(x86::ecx, static_cast<uint32_t>(in.imm));
        call_helper(eq ? Helper::EqStruct : Helper::HashStruct);
        a_.bind(done);
      }
      if (def_last_use_[cur_idx_] != -1) {
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
        a_.mov(gd, x86::rax);
      }
      break;
    case Op::ClosureCall:
    case Op::ClosureCallTry: emit_closure_call(in); break;
    case Op::Ret:
      if (in.a != kNoReg) load_gp_no_alloc(x86::rax, in.a);
      else a_.xor_(x86::eax, x86::eax);
      // A fallible function returns its error in rdx: null here.
      if (fn_.fallible) a_.xor_(x86::edx, x86::edx);
      emit_return();
      break;
    case Op::RetErr:
      load_gp_no_alloc(x86::rdx, in.a);
      a_.xor_(x86::eax, x86::eax);
      emit_return();
      break;
    case Op::Throw:
      // h_throw does not return: it resumes in a handler, or unwinds.
      load_gp_no_alloc(x86::rax, in.a);
      flush_all(cur_idx_ + 1);  // what a handler of this function reads
      a_.mov(x86::rsi, x86::rax);
      a_.mov(x86::rdi, kCtx);
      emit_site(x86::edx, &in);
      call_helper(Helper::Throw);
      a_.int3();
      break;
    case Op::Trap:
      cache_reset();
      a_.jmp(raise(kRaiseTrap, &in));
      break;
    case Op::Jmp: {
      int32_t exit_live = static_cast<int32_t>(fn_.blocks[cur_block_].instrs.size());
      if (in.b == next_block_ && can_fallthrough_cache()) {
        flush_keep_clean(exit_live, next_block_);
        if (leaving_region(in.b)) flush_pinned(active_region_);
        fell_through_ = true;
      } else {
        flush_all(exit_live);
        if (leaving_region(in.b)) flush_pinned(active_region_);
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
        emit_runtime_ptr(gd, ValueKind::String, static_cast<uint32_t>(in.imm));
      }
      break;
    case Op::New: emit_new(in); break;
    case Op::ConstObj:
    case Op::ConstEntries: const_immortal(in); break;
    case Op::ClosureNew: emit_closure_new(in); break;
    case Op::ClosureCap: emit_closure_cap(in); break;
    case Op::IsType: {
      non_null_[in.dst] = 0;
      if (def_last_use_[cur_idx_] == -1) {
        kill_reg(in.dst);
        break;
      }
      const uint32_t type_op = static_cast<uint32_t>(in.imm);
      const MethodTable* target = b_.type_op_mt[type_op];
      Gp obj = get_reg(in.a);
      if (target->is_any) {
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
        if (non_null_[in.a]) {
          a_.mov(gd.r32(), 1);
        } else {
          a_.test(obj, obj);
          a_.setne(x86::cl);
          a_.movzx(gd.r32(), x86::cl);
        }
        break;
      }
      if (const uint32_t cls = singleton_target(type_op); cls != kUnresolved) {
        emit_runtime_ptr(x86::rax, ValueKind::ImmortalInstance, cls);
        a_.cmp(obj, x86::rax);
        a_.sete(x86::cl);
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
        a_.movzx(gd.r32(), x86::cl);
        break;
      }
      if (non_null_[in.a] && !target->is_interface) {
        emit_runtime_ptr(x86::rax, ValueKind::TypeOpMtOff, type_op);
        if (target->kind == ObjectKind::Closure || (target->kind == ObjectKind::Array && target->has_no_instances)) {
          load_mt(x86::rdx, obj);
          a_.cmp(x86::dword_ptr(x86::rdx, kOffMtSupertypeOff), x86::eax);
        } else {
          a_.cmp(x86::dword_ptr(obj), x86::eax);
        }
        a_.sete(x86::cl);
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
        a_.movzx(gd.r32(), x86::cl);
        break;
      }
      Label fail = a_.new_label(), done = a_.new_label();
      if (!non_null_[in.a]) {
        a_.test(obj, obj);
        a_.jz(fail);
      }
      emit_subtype_check(obj, type_op, fail);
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
      emit_runtime_ptr(x86::rax, ValueKind::RegMtOff, in.dst);
      a_.mov(x86::dword_ptr(arr), x86::eax);  // the header write (flags stay): do it even if %d is dead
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
    case Op::NewInline: emit_new_inline(in); break;
    case Op::FieldArrayLen: field_array_len(in); break;
    case Op::StringLen: {
      non_null_[in.dst] = 0;
      Gp str = get_reg(in.a);
      if (!non_null_[in.a] && !(in.flags & kNonNull)) {
        null_check(str, in);
      }
      non_null_[in.a] = 1;
      if (def_last_use_[cur_idx_] != -1) {
        Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
        a_.mov(gd.r32(), x86::dword_ptr(str, static_cast<int32_t>(j_.vm.types().string_mt()->inline_len_off)));
      } else {
        kill_reg(in.dst);
      }
      break;
    }

    default: std::abort();  // an opcode no case above handles
  }
}

}  // namespace kit::x64
