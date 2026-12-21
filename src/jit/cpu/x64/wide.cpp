#include "jit/cpu/x64/body_compiler.h"

namespace kit::x64 {

// Multi-slot (struct and byref) values.

uint32_t BodyCompiler::wide_slots(Reg r) const {
  const Type t = reg_type(r);
  return t.is_byref() ? 2 : (struct_size(t) + 7) / 8;
}

Mem BodyCompiler::wide_mem(Reg r, int32_t slot_index) const {
  return x86::qword_ptr(kRegs, (static_cast<int32_t>(b_.wide_offset[r]) + slot_index) * 8);
}

// Copies `n` bytes from [src] to [dst] through rax.
void BodyCompiler::copy_bytes(const Gp& src, const Gp& dst, uint32_t n) {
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

void BodyCompiler::struct_store_barrier(Type t) {
  const ValueLayout* v = j_.vm.types().value_layout(t);
  if (!v || !v->has_refs()) return;
  a_.mov(x86::rcx, x86::rdx);
  for (const GcRun& run : v->ref_runs)
    for (uint32_t k = 0; k < run.count; ++k)
      emit_store_barrier(x86::rcx, x86::qword_ptr(x86::rcx, static_cast<int32_t>(run.offset + 8 * k)), x86::rcx);
}

// Zeroes struct and byref storage (the GC scans byref bases) and copies the
// struct and byref parameters out of the caller's storage.
void BodyCompiler::prologue_wide() {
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
void BodyCompiler::byref_address(const Gp& dst, Reg r) {
  a_.mov(dst, wide_mem(r, 0));
  a_.add(dst, wide_mem(r, 1));
}

// Writes the byref register `r` from a base (object or null) and an offset.
void BodyCompiler::set_byref(Reg r, const Gp& base, const Gp& offset) {
  a_.mov(wide_mem(r, 0), base);
  a_.mov(wide_mem(r, 1), offset);
}

// Array element pointer arithmetic: rcx (a checked index) becomes the byte
// offset of the element from the array object.
void BodyCompiler::element_offset(Type elem) {
  const uint32_t size = elem.is_struct() ? struct_size(elem) : storage_size(elem);
  a_.imul(x86::rcx, x86::rcx, static_cast<int32_t>(size));
  a_.add(x86::rcx, static_cast<int32_t>(kArrayDataOffset));
}

// The class field's object, null checked; rcx = the field's address.
void BodyCompiler::field_address(const Instr& in) {
  Gp obj = get_reg(in.a);
  if (!non_null_[in.a] && !(in.flags & kNonNull)) {
    null_check(obj, in);
    non_null_[in.a] = 1;
  }
  a_.lea(x86::rcx, x86::ptr(obj, static_cast<int32_t>(b_.member_offset[static_cast<std::size_t>(in.imm)])));
}

Mem BodyCompiler::flag_mem(Reg r) {
  return wide_mem(r).clone_adjusted(j_.vm.types().flag_offset(reg_type(r))).clone_resized(1);
}

// `a` and `b` (`b` = `a` for a hash) are `struct<S>?`. Leaves the answer in rax and jumps to `done` unless
// both are present, when the caller's code after this computes it from the two structs.
void BodyCompiler::opt_struct_guard(Reg a, Reg b, bool eq, const asmjit::Label& done) {
  const asmjit::Label both = a_.new_label();
  const asmjit::Label differ = a_.new_label();
  // Presence is a boolean: any nonzero byte means present (as other readers treat it).
  a_.movzx(x86::eax, flag_mem(a));
  a_.test(x86::al, x86::al);
  a_.setne(x86::al);
  if (eq) {
    a_.movzx(x86::ecx, flag_mem(b));
    a_.test(x86::cl, x86::cl);
    a_.setne(x86::cl);
    a_.cmp(x86::al, x86::cl);
    a_.jne(differ);
  }
  a_.test(x86::al, x86::al);
  a_.jnz(both);
  a_.mov(x86::eax, eq ? 1 : 0);  // both absent: equal; an absent value hashes to 0
  a_.jmp(done);
  if (eq) {
    a_.bind(differ);
    a_.xor_(x86::eax, x86::eax);
    a_.jmp(done);
  }
  a_.bind(both);
}

// The optional ops. On a reference, absence is null and lifting changes no bits.
// An optional value is a wide register: a primitive is a presence byte then the payload, a struct is the
// struct with a presence byte in it or after it (OptStructLayout).
void BodyCompiler::emit_opt(const Instr& in) {
  const bool wide_dst = is_wide_reg(in.dst);
  auto zero_dst = [&] {
    a_.xor_(x86::eax, x86::eax);
    for (uint32_t s = 0; s < wide_slots(in.dst); ++s) a_.mov(wide_mem(in.dst, static_cast<int32_t>(s)), x86::rax);
  };
  // %dst = rax
  auto set_scalar = [&] {
    non_null_[in.dst] = 0;
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
    a_.mov(gd, x86::rax);
  };
  if (in.op == Op::OptNone) {
    if (wide_dst) return zero_dst();
    a_.xor_(x86::eax, x86::eax);
    return set_scalar();
  }
  if (in.op == Op::OptLift) {
    if (is_wide_reg(in.a) && reg_type(in.a).is_opt_value()) {  // already optional
      a_.lea(x86::rcx, wide_mem(in.a));
      a_.lea(x86::rdx, wide_mem(in.dst));
      copy_bytes(x86::rcx, x86::rdx, wide_slots(in.dst) * 8);
      return;
    }
    if (is_wide_reg(in.a)) {  // a struct: copy it, then set the flag
      zero_dst();
      a_.lea(x86::rcx, wide_mem(in.a));
      a_.lea(x86::rdx, wide_mem(in.dst));
      copy_bytes(x86::rcx, x86::rdx, struct_size(reg_type(in.a)));
      a_.mov(flag_mem(in.dst), 1);
      return;
    }
    if (!wide_dst) {  // a reference
      load_gp_no_alloc(x86::rax, in.a);
      return set_scalar();
    }
    zero_dst();
    load_gp_no_alloc(x86::rcx, in.a);
    const uint32_t size = struct_size(reg_type(in.dst)) / 2;
    Mem at = wide_mem(in.dst).clone_adjusted(size);
    a_.mov(wide_mem(in.dst).clone_resized(1), 1);
    if (size == 8) a_.mov(at, x86::rcx);
    else if (size == 4) a_.mov(at.clone_resized(4), x86::ecx);
    else if (size == 2) a_.mov(at.clone_resized(2), x86::cx);
    else a_.mov(at.clone_resized(1), x86::cl);
    return;
  }
  // `T?` of an already optional T is that T: unwrapping still traps on absence.
  const bool keeps_optional = in.op == Op::OptUnwrap && wide_dst && reg_type(in.dst).is_opt_value();
  if (is_wide_reg(in.a)) a_.movzx(x86::eax, flag_mem(in.a));
  else load_gp_no_alloc(x86::rax, in.a);
  if (in.op == Op::OptIsNone) {
    a_.test(x86::rax, x86::rax);
    a_.sete(x86::al);
    a_.movzx(x86::eax, x86::al);
    return set_scalar();
  }
  a_.test(x86::rax, x86::rax);
  a_.jz(raise(kRaiseNull, &in));
  if (!is_wide_reg(in.a)) return set_scalar();
  if (keeps_optional) {
    a_.lea(x86::rcx, wide_mem(in.a));
    a_.lea(x86::rdx, wide_mem(in.dst));
    copy_bytes(x86::rcx, x86::rdx, wide_slots(in.dst) * 8);
    return;
  }
  if (reg_type(in.a).is_struct()) {
    const uint32_t size = struct_size(reg_type(in.dst));
    a_.lea(x86::rcx, wide_mem(in.a));
    a_.lea(x86::rdx, wide_mem(in.dst));
    copy_bytes(x86::rcx, x86::rdx, size);
    // A flag kept in the struct's padding does not belong to the unwrapped value.
    const uint32_t flag = j_.vm.types().flag_offset(reg_type(in.a));
    if (flag < size) a_.mov(wide_mem(in.dst).clone_adjusted(flag).clone_resized(1), 0);
    return;
  }
  const uint32_t size = struct_size(reg_type(in.a)) / 2;
  const TypeKind kind = access_kind(reg_type(in.a).kind);
  load_scalar(x86::rax, wide_mem(in.a).clone_adjusted(size), kind);
  if (kind == TypeKind::Bool) {  // raw bytes may be any nonzero value
    a_.test(x86::eax, x86::eax);
    a_.setne(x86::al);
    a_.movzx(x86::eax, x86::al);
  }
  set_scalar();
}

// Emits `in` if it works on a struct, byref or optional; false otherwise.
bool BodyCompiler::emit_wide(const Instr& in) {
  const Family fam = op_family(in.op);
  switch (in.op) {
    case Op::OptNone:
    case Op::OptLift:
    case Op::OptIsNone:
    case Op::OptUnwrap: emit_opt(in); return true;
    case Op::PtrLocal: {
      if (def_last_use_[cur_idx_] == -1) {
        kill_reg(in.dst);
        return true;
      }
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
      a_.lea(gd, wide_mem(in.a));
      non_null_[in.dst] = 1;
      return true;
    }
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
      } else if (reg_type(in.a).is_ptr()) {
        // A pointer is not a GC object: the byref has no base, the address is its offset.
        Gp p = get_reg(in.a);
        a_.lea(x86::rcx, x86::ptr(p.r64(), off));
        a_.xor_(x86::eax, x86::eax);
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
      if (fn_.fallible) a_.xor_(x86::edx, x86::edx);
      emit_return();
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
    const bool checked = kind == TypeKind::Ref && must_check_load(in.dst);
    non_null_[in.dst] = 0;
    if (def_last_use_[cur_idx_] == -1) {
      if (checked) {
        byref_address(x86::rax, in.a);
        check_loaded(x86::qword_ptr(x86::rax), in);
      }
      kill_reg(in.dst);
      return true;
    }
    Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
    byref_address(x86::rax, in.a);
    load_scalar(gd, x86::ptr(x86::rax), kind);
    if (checked) check_loaded(gd, in);
    non_null_[in.dst] = checked;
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
      struct_store_barrier(reg_type(in.c));  // the byref may point into the heap
      return true;
    }
    Gp val = get_reg(in.c);
    byref_address(x86::rax, in.a);
    store_scalar(x86::rax, x86::ptr(x86::rax), val, kind);  // includes the ref barrier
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
    if (!reg_type(in.a).is_ptr()) struct_store_barrier(reg_type(in.c));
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
    struct_store_barrier(reg_type(in.c));
    return true;
  }
  if (fam == Family::ArrayNew) {
    emit_array_new(in);
    return true;
  }
  return false;
}

}  // namespace kit::x64
