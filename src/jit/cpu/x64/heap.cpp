#include "jit/cpu/x64/body_compiler.h"

namespace kit::x64 {

// Allocation, field and array access, null and init checks.

void BodyCompiler::null_check(const Gp& r, const Instr& in) {
  a_.test(r, r);
  a_.jz(raise(kRaiseNull, &in));
}

// Storage starts zeroed, so a slot of a non-null type may not have been written
// yet. Every load into a non-null register checks what it read, also when the
// result is unused (docs/internals/ir.md "Nullability").
void BodyCompiler::check_loaded(const Gp& value, const Instr& in) {
  a_.test(value, value);
  a_.jz(raise(kRaiseUninitialized, &in));
}

void BodyCompiler::check_loaded(const Mem& at, const Instr& in) {
  a_.cmp(at, 0);
  a_.jz(raise(kRaiseUninitialized, &in));
}

// log2 of the bytes a field or element of storage type `t` takes.
uint32_t BodyCompiler::size_shift(TypeKind t) {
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

bool BodyCompiler::fits_imm_index(const Instr& in, TypeKind t, int32_t data_off) {
  if (!in.imm_b()) return false;
  const int32_t idx = static_cast<int32_t>(static_cast<uint32_t>(in.imm));
  if (idx < 0) return false;
  const int64_t off = static_cast<int64_t>(data_off) + (static_cast<int64_t>(idx) << size_shift(t));
  return off >= INT32_MIN && off <= INT32_MAX;
}

Mem BodyCompiler::elem_ptr(const Gp& arr, TypeKind t, int32_t data_off) {
  return x86::ptr(arr, x86::rcx, size_shift(t), data_off);
}

Mem BodyCompiler::elem_ptr(const Gp& arr, const Instr& in, TypeKind t, int32_t data_off) {
  if (fits_imm_index(in, t, data_off)) {
    const int32_t idx = static_cast<int32_t>(static_cast<uint32_t>(in.imm));
    const int32_t off = data_off + static_cast<int32_t>(static_cast<int64_t>(idx) << size_shift(t));
    return x86::ptr(arr, off);
  }
  return elem_ptr(arr, t, data_off);
}

BodyCompiler::ArrayShape BodyCompiler::array_shape(const Instr& in) const {
  if (in.op != Op::FieldArrayLoad && in.op != Op::FieldArrayStore)
    return {kOffArrayLength, static_cast<int32_t>(kArrayDataOffset)};
  const MethodTable* mt = b_.reg_mt.at(in.a);
  return {static_cast<int32_t>(mt->inline_len_off), static_cast<int32_t>(mt->base_size)};
}

// Loads a non-ref value of storage type `t`, extending narrow ones.
void BodyCompiler::load_scalar(const Gp& gd, const Mem& at, TypeKind t) {
  const Mem m = at.clone_resized(1u << size_shift(t));
  if (size_shift(t) == 3) a_.mov(gd, m);
  else if (size_shift(t) == 2) a_.mov(gd.r32(), m);
  else if (t == TypeKind::I8 || t == TypeKind::I16) a_.movsx(gd.r32(), m);
  else a_.movzx(gd.r32(), m);
}

// Stores `val` into storage of type `t` inside `holder` (with the GC barrier for refs).
void BodyCompiler::store_scalar(const Gp& holder, const Mem& at, const Gp& val, TypeKind t) {
  const Mem m = at.clone_resized(1u << size_shift(t));
  if (t == TypeKind::Ref) emit_store_barrier(holder, m, val);
  switch (size_shift(t)) {
    case 0: a_.mov(m, val.r8()); break;
    case 1: a_.mov(m, val.r16()); break;
    case 2: a_.mov(m, val.r32()); break;
    default: a_.mov(m, val); break;
  }
}

void BodyCompiler::field_load(const Instr& in) {
  const int32_t off = static_cast<int32_t>(b_.member_offset[static_cast<std::size_t>(in.imm)]);
  Gp obj = get_reg(in.a);
  if (!non_null_[in.a] && !(in.flags & kNonNull)) {
    null_check(obj, in);
    non_null_[in.a] = 1;
  }
  const bool checked = storage_kind(in) == TypeKind::Ref && must_check_load(in.dst);
  non_null_[in.dst] = 0;
  if (def_last_use_[cur_idx_] == -1) {
    if (checked) check_loaded(x86::qword_ptr(obj, off), in);
    kill_reg(in.dst);
    return;
  }
  if (storage_kind(in) == TypeKind::Ref) {
    Mem m = x86::qword_ptr(obj, off);
    if (in.dst == in.a) {
      a_.mov(x86::rcx, m);
      emit_load_barrier(obj, m, x86::rcx);
      if (checked) check_loaded(x86::rcx, in);
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rcx);
    } else {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_], in.a);
      a_.mov(gd, m);
      emit_load_barrier(obj, m, gd);
      if (checked) check_loaded(gd, in);
    }
    non_null_[in.dst] = checked;
    return;
  }
  Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
  load_scalar(gd, x86::ptr(obj, off), storage_kind(in));
}

void BodyCompiler::field_store(const Instr& in) {
  const int32_t off = static_cast<int32_t>(b_.member_offset[static_cast<std::size_t>(in.imm)]);
  Gp obj = get_reg(in.a);
  Gp val = get_reg(in.c, in.a);
  if (!non_null_[in.a] && !(in.flags & kNonNull)) {
    null_check(obj, in);
    non_null_[in.a] = 1;
  }
  const Mem at = x86::ptr(obj, off);
  if (reg_type(in.a).is_ptr() && storage_kind(in) == TypeKind::Ref) {  // not a heap object: no barrier
    a_.mov(at.clone_resized(8), val);
    return;
  }
  store_scalar(obj, at, val, storage_kind(in));
}

// Returns `arr` in a GP reg; `ecx` holds bounds-checked index (zero-extended in rcx).
Gp BodyCompiler::array_elem(const Instr& in, int32_t len_off, bool use_imm_disp) {
  const TypeKind ek = storage_kind(in);
  const int32_t data_off = (in.op != Op::FieldArrayLoad && in.op != Op::FieldArrayStore)
                               ? static_cast<int32_t>(kArrayDataOffset)
                               : static_cast<int32_t>(b_.reg_mt.at(in.a)->base_size);
  const bool imm_disp = use_imm_disp && fits_imm_index(in, ek, data_off);
  Gp arr = get_reg(in.a);
  if (!imm_disp) {
    if (in.imm_b()) {
      a_.mov(x86::ecx, static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
    } else {
      load_gp32_no_alloc(x86::ecx, in.b);
    }
  }
  if (!non_null_[in.a] && !(in.flags & kNonNull)) {
    null_check(arr, in);
  }
  non_null_[in.a] = 1;
  if (in.flags & kInBounds) return arr;
  Label bounds = a_.new_label();
  if (imm_disp) {
    a_.cmp(x86::dword_ptr(arr, len_off), static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
    a_.jbe(bounds);
  } else {
    a_.cmp(x86::ecx, x86::dword_ptr(arr, len_off));
    a_.jae(bounds);
  }
  slow_.push_back([this, bounds, arr, &in] {
    a_.bind(bounds);
    a_.mov(slot(in.a), arr);
    if (!in.imm_b()) a_.mov(slot(in.b), x86::rcx);
    a_.jmp(raise(kRaiseBounds, &in));
  });
  return arr;
}

void BodyCompiler::array_load(const Instr& in) {
  const ArrayShape shape = array_shape(in);
  Gp arr = array_elem(in, shape.len_off, true);
  const bool checked = storage_kind(in) == TypeKind::Ref && must_check_load(in.dst);
  non_null_[in.dst] = 0;
  if (def_last_use_[cur_idx_] == -1) {
    if (checked) check_loaded(elem_ptr(arr, in, TypeKind::Ref, shape.data_off).clone_resized(8), in);
    kill_reg(in.dst);
    return;
  }
  if (storage_kind(in) == TypeKind::Ref) {
    Mem m = elem_ptr(arr, in, TypeKind::Ref, shape.data_off).clone_resized(8);
    if (in.dst == in.a) {
      a_.mov(x86::rdx, m);
      emit_load_barrier(arr, m, x86::rdx);
      if (checked) check_loaded(x86::rdx, in);
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.mov(gd, x86::rdx);
    } else {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_], in.a);
      a_.mov(gd, m);
      emit_load_barrier(arr, m, gd);
      if (checked) check_loaded(gd, in);
    }
    non_null_[in.dst] = checked;
    return;
  }
  Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
  load_scalar(gd, elem_ptr(arr, in, storage_kind(in), shape.data_off), storage_kind(in));
}

void BodyCompiler::array_store(const Instr& in) {
  const ArrayShape shape = array_shape(in);
  Gp arr = array_elem(in, shape.len_off, true);
  Gp val = get_reg(in.c, in.a);
  const Mem at = elem_ptr(arr, in, storage_kind(in), shape.data_off);
  if (reg_type(in.a).is_ptr() && storage_kind(in) == TypeKind::Ref) {  // not a heap object: no barrier
    a_.mov(at.clone_resized(8), val);
    return;
  }
  store_scalar(arr, at, val, storage_kind(in));
}

void BodyCompiler::emit_new(const Instr& in) {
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
    emit_runtime_ptr(x86::rcx, RelocKind::MemberMtOff, static_cast<uint32_t>(in.imm));
    a_.mov(x86::qword_ptr(x86::rax), x86::rcx);  // the whole header: flags = 0
    uint32_t off = kObjectHeaderSize;
    if (size - off >= 16) {
      a_.xorps(x86::xmm0, x86::xmm0);
      for (; off + 16 <= size; off += 16) a_.movups(x86::xmmword_ptr(x86::rax, static_cast<int32_t>(off)), x86::xmm0);
    }
    if (off < size) a_.mov(x86::qword_ptr(x86::rax, static_cast<int32_t>(off)), 0);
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

void BodyCompiler::emit_closure_new(const Instr& in) {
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
  auto emit_body_id = [this, body_id, call_index](const Gp& dst) {
    if (slots_) emit_runtime_ptr(dst, RelocKind::ClosureBodyId, static_cast<uint32_t>(call_index));
    else a_.mov(dst.r32(), body_id);
  };
  // Flush dirty captures with last_use == cur_idx_ so GC updates them in place.
  flush_all(cur_idx_);
  if (always_call_allocator() || size > 128) {
    a_.mov(x86::rdi, kCtx);
    emit_runtime_ptr(x86::rsi, RelocKind::ClosureMt, static_cast<uint32_t>(call_index));
    emit_body_id(x86::rdx);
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
    emit_runtime_ptr(x86::rcx, RelocKind::ClosureMtOff, static_cast<uint32_t>(call_index));
    a_.mov(x86::qword_ptr(x86::rax), x86::rcx);  // the whole header: flags = 0
    if (slots_) {
      emit_body_id(x86::rcx);
      a_.mov(x86::dword_ptr(x86::rax, kOffClosureBodyId), x86::ecx);
    } else {
      a_.mov(x86::dword_ptr(x86::rax, kOffClosureBodyId), body_id);
    }
    a_.mov(x86::dword_ptr(x86::rax, kOffClosureNumCaps), ncaps);
    a_.bind(done_clo);
    slow_.push_back([this, slow_clo, done_clo, call_index, emit_body_id, ncaps, &in] {
      a_.bind(slow_clo);
      a_.mov(x86::rdi, kCtx);
      emit_runtime_ptr(x86::rsi, RelocKind::ClosureMt, static_cast<uint32_t>(call_index));
      emit_body_id(x86::rdx);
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
      if (const ValueLayout* v = j_.vm.types().value_layout(reg_type(ci.args[i])))  // references inside a struct
        for (const GcRun& run : v->ref_runs)
          for (uint32_t k = 0; k < run.count; ++k)
            emit_store_barrier(x86::rax, x86::qword_ptr(x86::rax, off + static_cast<int32_t>(run.offset + 8 * k)),
                               x86::rcx);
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

void BodyCompiler::emit_closure_cap(const Instr& in) {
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

void BodyCompiler::emit_array_new(const Instr& in) {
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
      a_.add(x86::rcx, static_cast<int32_t>(kArrayDataOffset));
    } else {
      a_.mov(x86::ecx, x86::edx);
      if (shift != 0) a_.shl(x86::rcx, shift);
      a_.add(x86::rcx, static_cast<int32_t>(kArrayDataOffset + 7));
      a_.and_(x86::rcx, -8);
    }
    Label slow_arr = a_.new_label(), done_arr = a_.new_label(), zero_loop = a_.new_label(),
          zero_tail = a_.new_label();
    a_.cmp(x86::rcx, 2048);
    a_.ja(slow_arr);
    a_.mov(x86::rsi, x86::qword_ptr(kCtx, kOffCtxAlloc));
    a_.mov(x86::rax, x86::qword_ptr(x86::rsi, kOffAllocTop));
    a_.lea(x86::rdi, x86::ptr(x86::rax, x86::rcx));
    a_.cmp(x86::rdi, x86::qword_ptr(x86::rsi, kOffAllocLimit));
    a_.ja(slow_arr);
    a_.mov(x86::qword_ptr(x86::rsi, kOffAllocTop), x86::rdi);
    a_.inc(x86::qword_ptr(x86::rsi, kOffAllocObjects));
    emit_runtime_ptr(x86::rdi, RelocKind::RegMtOff, in.dst);
    a_.mov(x86::qword_ptr(x86::rax), x86::rdi);  // the whole header: flags = 0
    a_.mov(x86::qword_ptr(x86::rax, kOffArrayLength), x86::rdx);  // the length, and padding = 0
    a_.sub(x86::rcx, static_cast<int32_t>(kArrayDataOffset));
    a_.jz(done_arr);
    a_.lea(x86::rdi, x86::ptr(x86::rax, static_cast<int32_t>(kArrayDataOffset)));
    a_.xorps(x86::xmm0, x86::xmm0);
    a_.mov(x86::rsi, x86::rcx);
    a_.shr(x86::rsi, 4);
    a_.jz(zero_tail);
    a_.bind(zero_loop);
    a_.movups(x86::xmmword_ptr(x86::rdi), x86::xmm0);
    a_.add(x86::rdi, 16);
    a_.dec(x86::rsi);
    a_.jnz(zero_loop);
    a_.bind(zero_tail);
    a_.test(x86::ecx, 8);
    a_.jz(done_arr);
    a_.xor_(x86::esi, x86::esi);
    a_.mov(x86::qword_ptr(x86::rdi), x86::rsi);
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

// new.inline: the allocation of emit_array_new, for the class of %dst. The fixed fields, the u32 count at
// `inline_len_off` and the elements are one object of align8(base_size + count << shift) bytes. The count is
// stored as a dword: the elements may start right after it.
void BodyCompiler::emit_new_inline(const Instr& in) {
  const MethodTable* mt = b_.reg_mt.at(in.dst);
  const int32_t len_off = static_cast<int32_t>(mt->inline_len_off);
  const uint32_t shift = static_cast<uint32_t>(std::countr_zero(mt->component_size));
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
  if (always_call_allocator()) {
    a_.mov(x86::rdi, kCtx);
    emit_runtime_ptr(x86::rsi, RelocKind::RegMt, in.dst);
    call_helper(Helper::NewInline);
    a_.test(x86::rax, x86::rax);
    a_.jz(raise(kRaiseOom, &in));
  } else {
    // rcx = allocation size, rounded up to 8 bytes.
    a_.mov(x86::ecx, x86::edx);
    if (shift != 0) a_.shl(x86::rcx, shift);
    a_.add(x86::rcx, static_cast<int32_t>(mt->base_size + 7));
    a_.and_(x86::rcx, -8);
    Label slow_inl = a_.new_label(), done_inl = a_.new_label(), zero_loop = a_.new_label(),
          zero_tail = a_.new_label(), zero_done = a_.new_label();
    a_.cmp(x86::rcx, 2048);
    a_.ja(slow_inl);
    a_.mov(x86::rsi, x86::qword_ptr(kCtx, kOffCtxAlloc));
    a_.mov(x86::rax, x86::qword_ptr(x86::rsi, kOffAllocTop));
    a_.lea(x86::rdi, x86::ptr(x86::rax, x86::rcx));
    a_.cmp(x86::rdi, x86::qword_ptr(x86::rsi, kOffAllocLimit));
    a_.ja(slow_inl);
    a_.mov(x86::qword_ptr(x86::rsi, kOffAllocTop), x86::rdi);
    a_.inc(x86::qword_ptr(x86::rsi, kOffAllocObjects));
    // Zero everything after the header (at least one word: the count), then the header and the count.
    a_.sub(x86::rcx, static_cast<int32_t>(kObjectHeaderSize));
    a_.lea(x86::rdi, x86::ptr(x86::rax, static_cast<int32_t>(kObjectHeaderSize)));
    a_.xorps(x86::xmm0, x86::xmm0);
    a_.mov(x86::rsi, x86::rcx);
    a_.shr(x86::rsi, 4);
    a_.jz(zero_tail);
    a_.bind(zero_loop);
    a_.movups(x86::xmmword_ptr(x86::rdi), x86::xmm0);
    a_.add(x86::rdi, 16);
    a_.dec(x86::rsi);
    a_.jnz(zero_loop);
    a_.bind(zero_tail);
    a_.test(x86::ecx, 8);
    a_.jz(zero_done);
    a_.xor_(x86::esi, x86::esi);
    a_.mov(x86::qword_ptr(x86::rdi), x86::rsi);
    a_.bind(zero_done);
    emit_runtime_ptr(x86::rdi, RelocKind::RegMtOff, in.dst);
    a_.mov(x86::qword_ptr(x86::rax), x86::rdi);  // the whole header: flags = 0
    a_.mov(x86::dword_ptr(x86::rax, len_off), x86::edx);
    a_.bind(done_inl);
    slow_.push_back([this, slow_inl, done_inl, &in] {
      a_.bind(slow_inl);
      a_.mov(x86::rdi, kCtx);
      emit_runtime_ptr(x86::rsi, RelocKind::RegMt, in.dst);
      // edx still holds length.
      call_helper(Helper::NewInline);
      a_.test(x86::rax, x86::rax);
      a_.jz(raise(kRaiseOom, &in));
      a_.jmp(done_inl);
    });
  }
  non_null_[in.dst] = 1;
  if (def_last_use_[cur_idx_] != -1) {
    Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
    a_.mov(gd, x86::rax);
  }
}

void BodyCompiler::field_array_len(const Instr& in) {
  const MethodTable* mt = b_.reg_mt.at(in.a);
  non_null_[in.dst] = 0;
  Gp obj = get_reg(in.a);
  if (!non_null_[in.a] && !(in.flags & kNonNull)) null_check(obj, in);
  non_null_[in.a] = 1;
  if (def_last_use_[cur_idx_] != -1) {
    Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
    a_.mov(gd.r32(), x86::dword_ptr(obj, static_cast<int32_t>(mt->inline_len_off)));
  } else {
    kill_reg(in.dst);
  }
}

// A global that is ready when its user is compiled stays ready.
bool BodyCompiler::needs_init_check(const Instr& in) const {
  return kit::needs_init_check(j_, b_, in);
}

// Runs the global's initializer on its first access. The fast path is one
// test; the slow path saves the register cache around the call and restores
// it, so the code after the check does not depend on which path ran.
void BodyCompiler::init_check(const Instr& in) {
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

// As init_check, for the initializer of an immortal class, which takes the instance (or, for more than one, the
// entries) and runs while the class is marked as initializing.
void BodyCompiler::immortal_check(const Instr& in, uint32_t class_index) {
  if (!needs_init_check(in)) return;
  const bool many = j_.vm.module().classes[class_index].immortal_count > 1;
  Label slow = a_.new_label(), done = a_.new_label();
  a_.mov(x86::rax, x86::qword_ptr(kCtx, kOffCtxImmortalReady));
  a_.cmp(x86::byte_ptr(x86::rax, static_cast<int32_t>(class_index)), 1);
  a_.jne(slow);
  a_.bind(done);
  std::array<Reg, kCacheRegs.size()> cached;
  for (std::size_t k = 0; k < cached.size(); ++k) cached[k] = cache_[k].ir_reg;
  slow_.push_back([this, &in, class_index, many, cached, slow, done] {
    a_.bind(slow);
    for (std::size_t k = 0; k < cached.size(); ++k)
      if (cached[k] != kNoReg) a_.mov(this->slot(cached[k]), kCacheRegs[k]);
    set_return_pc(in);
    Label go = a_.new_label();
    a_.mov(x86::rdi, kCtx);
    a_.mov(x86::esi, class_index);
    a_.xor_(x86::edx, x86::edx);
    call_helper(Helper::ImmortalInit);
    a_.cmp(x86::rax, -1);
    a_.je(go);
    a_.jl(raise(kRaisePending, &in));
    emit_runtime_ptr(x86::rcx, many ? RelocKind::ImmortalEntries : RelocKind::ImmortalInstance, class_index);
    a_.mov(callee_slot(0), x86::rcx);
    call_body_in_rax();  // the initializer
    a_.mov(x86::rdi, kCtx);
    a_.mov(x86::esi, class_index);
    a_.mov(x86::edx, 1);
    call_helper(Helper::ImmortalInit);
    a_.bind(go);
    for (std::size_t k = 0; k < cached.size(); ++k)
      if (cached[k] != kNoReg) a_.mov(kCacheRegs[k], this->slot(cached[k]));
    a_.jmp(done);
  });
}

void BodyCompiler::const_immortal(const Instr& in) {
  const uint32_t class_index = fn_.members[static_cast<std::size_t>(in.imm)].class_index;
  immortal_check(in, class_index);  // before the cache changes, and even if the result is unused
  non_null_[in.dst] = 1;
  if (def_last_use_[cur_idx_] == -1) {
    kill_reg(in.dst);
    return;
  }
  Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
  if (in.op == Op::ConstEntries) emit_runtime_ptr(gd, RelocKind::ImmortalEntries, class_index);
  else emit_runtime_ptr(gd, RelocKind::ImmortalInstance, class_index, in.a);
}

Mem BodyCompiler::global(const Instr& in) {
  a_.mov(x86::rax, x86::qword_ptr(kCtx, kOffCtxGlobals));
  return x86::qword_ptr(x86::rax, static_cast<int32_t>(b_.global_index[static_cast<std::size_t>(in.imm)]) * 8);
}

// add..neg, and.bool etc.: one case per operation, the width picks the registers.
// hash.T (u64 result; 32-bit writes zero-extend): mixers for 32/64-bit values and bool, helpers for f64 and
// references (the latter is the heap's identity hash).
void BodyCompiler::emit_hash(const Instr& in) {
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
  non_null_[in.dst] = 0;  // f64
  load_f64(x86::xmm0, in.a);
  flush_all(cur_idx_ + 1);
  call_helper(Helper::HashF64);
  if (def_last_use_[cur_idx_] != -1) {
    Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
    a_.mov(gd, x86::rax);
  }
}

void BodyCompiler::global_load(const Instr& in) {
  init_check(in);  // before the cache changes, and even if the result is unused
  const bool checked = storage_kind(in) == TypeKind::Ref && must_check_load(in.dst);
  non_null_[in.dst] = 0;
  if (def_last_use_[cur_idx_] == -1) {
    if (checked) check_loaded(global(in), in);
    kill_reg(in.dst);
    return;
  }
  Mem g = global(in);
  Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
  if (storage_kind(in) == TypeKind::U8) a_.movzx(gd.r32(), g.clone_resized(1));
  else a_.mov(gd, g);
  if (checked) check_loaded(gd, in);
  non_null_[in.dst] = checked;
}

// A global is a whole slot, so a narrow value is extended before the store.
void BodyCompiler::global_store(const Instr& in) {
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

}  // namespace kit::x64
