#include "jit/cpu/x64/body_compiler.h"

namespace kit::x64 {

// Integer, float and division arithmetic.

namespace {

struct SMagic { int64_t m; int s; };

template <typename T>  // T = uint32_t or uint64_t: the width of the dividend
SMagic signed_magic(int64_t sd) {
  constexpr int N = sizeof(T) * 8;
  const T two = T{1} << (N - 1);
  const T d = static_cast<T>(sd);
  const T ad = sd < 0 ? T{0} - d : d;
  const T t = two + (d >> (N - 1));
  const T anc = t - 1 - t % ad;
  int p = N - 1;
  T q1 = two / anc, r1 = two - q1 * anc, q2 = two / ad, r2 = two - q2 * ad, delta;
  do {
    ++p;
    q1 *= 2, r1 *= 2;
    if (r1 >= anc) ++q1, r1 -= anc;
    q2 *= 2, r2 *= 2;
    if (r2 >= ad) ++q2, r2 -= ad;
    delta = ad - r2;
  } while (q1 < delta || (q1 == delta && r1 == 0));
  T m = q2 + 1;
  if (sd < 0) m = T{0} - m;
  return {static_cast<int64_t>(static_cast<std::make_signed_t<T>>(m)), p - N};
}

}  // namespace

void BodyCompiler::load_b_f64(const x86::Vec& dst, const Instr& in) {
  if (in.imm_b()) {
    a_.mov(x86::rax, static_cast<uint64_t>(fn_.const_value(in)));
    a_.movq(dst, x86::rax);
  } else {
    load_f64(dst, in.b);
  }
}

// Division or remainder by the constant in `in`, result in rax. Returns false (and emits nothing)
// for the divisors left to the generic code: 0 (raises), 1, -1 and the most negative value.
bool BodyCompiler::emit_div_const(const Instr& in, const Gp& ga, bool wide, bool rem, bool uns) {
  const int N = wide ? 64 : 32;
  const int64_t val = fn_.const_value(in);
  int64_t sd = wide ? val : static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
  uint64_t ud = wide ? static_cast<uint64_t>(val) : static_cast<uint32_t>(in.imm);
  const Gp ax = wide ? x86::rax : x86::eax, dx = wide ? x86::rdx : x86::edx;
  const Gp x = wide ? ga : Gp(ga.r32());
  auto is_pow2 = [](uint64_t v) { return v != 0 && (v & (v - 1)) == 0; };
  auto and_imm = [&](const Gp& r, int64_t v) {  // r &= v (v sign-extended to the width)
    if (wide && (v < INT32_MIN || v > INT32_MAX)) {
      a_.mov(x86::rcx, static_cast<uint64_t>(v));
      a_.and_(r, x86::rcx);
    } else {
      a_.and_(r, Imm(static_cast<int32_t>(v)));
    }
  };
  auto imul_imm = [&](const Gp& r, int64_t v) {  // r *= v
    if (wide && (v < INT32_MIN || v > INT32_MAX)) {
      a_.mov(x86::rcx, static_cast<uint64_t>(v));
      a_.imul(r, x86::rcx);
    } else {
      a_.imul(r, r, Imm(static_cast<int32_t>(v)));
    }
  };
  if (uns) {
    if (ud == 0) return false;
    if (ud == 1) {
      non_null_[in.dst] = 0;
      if (def_last_use_[cur_idx_] == -1) return true;
      if (rem) a_.xor_(x86::eax, x86::eax);
      else a_.mov(ax, x);
      return true;
    }
  } else {
    const int64_t min = wide ? INT64_MIN : INT32_MIN;
    if (sd == 0 || sd == min) return false;
    if (sd == 1 || sd == -1) {
      non_null_[in.dst] = 0;
      if (def_last_use_[cur_idx_] == -1) return true;
      if (rem) {
        a_.xor_(x86::eax, x86::eax);
      } else {
        a_.mov(ax, x);
        if (sd == -1) a_.neg(ax);  // MIN / -1 wraps to MIN
      }
      return true;
    }
  }
  non_null_[in.dst] = 0;
  if (def_last_use_[cur_idx_] == -1) return true;  // cannot trap: nothing to do
  if (uns) {
    if (is_pow2(ud)) {
      const int k = std::countr_zero(ud);
      a_.mov(ax, x);
      if (rem) and_imm(ax, static_cast<int64_t>(ud - 1));
      else a_.shr(ax, k);
      return true;
    }
    const int L = 64 - std::countl_zero(ud - 1);  // ceil(log2 d)
    const uint64_t r = (L == 64 ? 0 : uint64_t{1} << L) - ud;  // 2^L - d, below d
    uint64_t m;
    if (!wide) {
      m = (r << 32) / ud + 1;
    } else {  // floor(r * 2^64 / d) by long division
      uint64_t rest = r, q = 0;
      for (int i = 0; i < 64; ++i) {
        const bool carry = (rest >> 63) != 0;
        rest <<= 1, q <<= 1;
        if (carry || rest >= ud) rest -= ud, q |= 1;
      }
      m = q + 1;
    }
    if (wide) a_.mov(x86::rax, Imm(m));
    else a_.mov(x86::eax, Imm(static_cast<uint32_t>(m)));
    a_.mul(dx, ax, x);  // dx = high half of m * x
    a_.mov(ax, x);
    a_.sub(ax, dx);
    a_.shr(ax, 1);
    a_.add(ax, dx);
    if (L > 1) a_.shr(ax, L - 1);
    if (rem) {
      imul_imm(ax, static_cast<int64_t>(ud));
      a_.mov(dx, x);
      a_.sub(dx, ax);
      a_.mov(ax, dx);
    }
    return true;
  }
  const uint64_t ad = sd < 0 ? 0 - static_cast<uint64_t>(sd) : static_cast<uint64_t>(sd);
  if (is_pow2(ad)) {
    const int k = std::countr_zero(ad);
    // ax = x + (x < 0 ? 2^k - 1 : 0)
    a_.mov(ax, x);
    a_.sar(ax, N - 1);
    a_.shr(ax, N - k);
    a_.add(ax, x);
    if (rem) {
      and_imm(ax, -static_cast<int64_t>(ad));
      a_.neg(ax);
      a_.add(ax, x);
    } else {
      a_.sar(ax, k);
      if (sd < 0) a_.neg(ax);
    }
    return true;
  }
  const SMagic mg = wide ? signed_magic<uint64_t>(sd) : signed_magic<uint32_t>(sd);
  if (wide) a_.mov(x86::rax, Imm(mg.m));
  else a_.mov(x86::eax, Imm(static_cast<int32_t>(mg.m)));
  a_.imul(dx, ax, x);  // dx = high half of m * x
  if (sd > 0 && mg.m < 0) a_.add(dx, x);
  if (sd < 0 && mg.m > 0) a_.sub(dx, x);
  if (mg.s > 0) a_.sar(dx, mg.s);
  a_.mov(ax, dx);
  a_.shr(ax, N - 1);
  a_.add(ax, dx);
  if (rem) {
    imul_imm(ax, sd);
    a_.mov(dx, x);
    a_.sub(dx, ax);
    a_.mov(ax, dx);
  }
  return true;
}

void BodyCompiler::emit_div(const Instr& in) {
  const OpInfo& info = op_info(in);
  const bool wide = is_wide(info.type), rem = info.family == Family::Rem;
  const Gp ax = wide ? x86::rax : x86::eax, cx = wide ? x86::rcx : x86::ecx, dx = wide ? x86::rdx : x86::edx;
  auto sized = [&](const Gp& r) -> Gp { return wide ? r : Gp(r.r32()); };
  Gp ga = get_reg(in.a);
  if (in.imm_b()) {
    const bool had_result = def_last_use_[cur_idx_] != -1;
    if (emit_div_const(in, ga, wide, rem, is_unsigned(info.type))) {
      if (had_result) {
        Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
        a_.mov(sized(gd), ax);
      } else {
        kill_reg(in.dst);
      }
      return;
    }
  }
  Label normal = a_.new_label(), store = a_.new_label();
  if (in.imm_b()) {
    if (wide) a_.mov(x86::rcx, static_cast<uint64_t>(fn_.const_value(in)));
    else a_.mov(x86::ecx, static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
  } else {
    Gp gb = get_reg(in.b, in.a);
    a_.mov(cx, sized(gb));
  }
  a_.mov(ax, sized(ga));
  a_.test(cx, cx);
  a_.jz(raise(kRaiseDivZero, &in));
  if (is_unsigned(info.type)) {
    a_.xor_(x86::edx, x86::edx);
    a_.div(dx, ax, cx);
  } else {
    a_.cmp(cx, -1);
    a_.jne(normal);
    if (rem) a_.xor_(x86::eax, x86::eax);
    else a_.neg(ax);  // MIN / -1 wraps to MIN
    a_.jmp(store);
    a_.bind(normal);
    if (wide) a_.cqo(x86::rdx, x86::rax);
    else a_.cdq(x86::edx, x86::eax);
    a_.idiv(dx, ax, cx);
  }
  if (rem) a_.mov(ax, dx);
  a_.bind(store);
  non_null_[in.dst] = 0;
  if (def_last_use_[cur_idx_] != -1) {
    Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
    a_.mov(sized(gd), ax);
  } else {
    kill_reg(in.dst);
  }
}

template <typename F>
void BodyCompiler::bin32(const Instr& in, F op, Lea lea, bool commutative) {
  non_null_[in.dst] = 0;
  Gp ga = get_reg(in.a);
  if (in.imm_b()) {
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
    const auto c = static_cast<int32_t>(static_cast<uint32_t>(in.imm));
    if (gd != ga && lea != Lea::None) {
      a_.lea(gd.r32(), x86::ptr(ga, lea == Lea::Sub ? static_cast<int32_t>(0u - static_cast<uint32_t>(c)) : c));
      return;
    }
    if (gd != ga) a_.mov(gd.r32(), ga.r32());
    op(gd.r32(), Imm(c));
    return;
  }
  Gp gb = get_reg(in.b, in.a);
  if (def_last_use_[cur_idx_] == -1) {
    kill_reg(in.dst);
    return;
  }
  if (in.dst == in.b && in.dst != in.a) {
    if (commutative) {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_], in.a);
      op(gd.r32(), ga.r32());
      return;
    }
    a_.mov(x86::eax, ga.r32());
    op(x86::eax, gb.r32());
    Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
    a_.mov(gd.r32(), x86::eax);
    return;
  }
  Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a, in.b == in.a ? kNoReg : in.b);
  if (gd != ga && lea == Lea::Add) {
    a_.lea(gd.r32(), x86::ptr(ga, gb));
    return;
  }
  if (gd != ga) a_.mov(gd.r32(), ga.r32());
  op(gd.r32(), gb.r32());
}

template <typename F>
void BodyCompiler::bin64(const Instr& in, F op, Lea lea, bool commutative) {
  non_null_[in.dst] = 0;
  Gp ga = get_reg(in.a);
  if (in.imm_b()) {
    if (def_last_use_[cur_idx_] == -1) {
      kill_reg(in.dst);
      return;
    }
    const int64_t c = fn_.const_value(in);
    if (c >= INT32_MIN && c <= INT32_MAX) {
      Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
      if (gd != ga && lea != Lea::None && c != INT32_MIN) {
        a_.lea(gd, x86::ptr(ga, lea == Lea::Sub ? -static_cast<int32_t>(c) : static_cast<int32_t>(c)));
        return;
      }
      if (gd != ga) a_.mov(gd, ga);
      op(gd, Imm(c));
    } else {
      a_.mov(x86::rcx, static_cast<uint64_t>(c));
      Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
      if (gd != ga) a_.mov(gd, ga);
      op(gd, x86::rcx);
    }
    return;
  }
  Gp gb = get_reg(in.b, in.a);
  if (def_last_use_[cur_idx_] == -1) {
    kill_reg(in.dst);
    return;
  }
  if (in.dst == in.b && in.dst != in.a) {
    if (commutative) {
      Gp gd = def_reg(in.dst, def_last_use_[cur_idx_], in.a);
      op(gd, ga);
      return;
    }
    a_.mov(x86::rax, ga);
    op(x86::rax, gb);
    Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
    a_.mov(gd, x86::rax);
    return;
  }
  Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a, in.b == in.a ? kNoReg : in.b);
  if (gd != ga && lea == Lea::Add) {
    a_.lea(gd, x86::ptr(ga, gb));
    return;
  }
  if (gd != ga) a_.mov(gd, ga);
  op(gd, gb);
}

void BodyCompiler::shift(const Instr& in, InstId id, bool wide) {
  non_null_[in.dst] = 0;
  Gp ga = get_reg(in.a);
  if (!in.imm_b()) load_gp32_no_alloc(x86::ecx, in.b);
  if (def_last_use_[cur_idx_] == -1) {
    kill_reg(in.dst);
    return;
  }
  Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
  const Gp d = wide ? gd : Gp(gd.r32());
  if (gd != ga) a_.mov(d, wide ? ga : Gp(ga.r32()));
  if (in.imm_b()) a_.emit(id, d, Imm(fn_.const_value(in) & (wide ? 63 : 31)));
  else a_.emit(id, d, x86::cl);
}

void BodyCompiler::cmp32_flags(const Instr& in) {
  Gp ga = get_reg(in.a);
  if (in.imm_b()) {
    if (static_cast<uint32_t>(in.imm) == 0) a_.test(ga.r32(), ga.r32());  // same flags as cmp with 0, shorter
    else a_.cmp(ga.r32(), static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
  } else {
    Gp gb = get_reg(in.b, in.a);
    a_.cmp(ga.r32(), gb.r32());
  }
}

void BodyCompiler::cmp64_flags(const Instr& in) {
  Gp ga = get_reg(in.a);
  if (in.imm_b()) {
    const int64_t c = fn_.const_value(in);
    if (c == 0) {
      a_.test(ga, ga);
    } else if (c >= INT32_MIN && c <= INT32_MAX) {
      a_.cmp(ga, static_cast<int32_t>(c));
    } else {
      a_.mov(x86::rdx, static_cast<uint64_t>(c));
      a_.cmp(ga, x86::rdx);
    }
  } else {
    Gp gb = get_reg(in.b, in.a);
    a_.cmp(ga, gb);
  }
}

x86::CondCode BodyCompiler::emit_gp_cmp_flags(const Instr& in) {
  const OpInfo& info = op_info(in);
  if (is_wide(info.type)) cmp64_flags(in);
  else cmp32_flags(in);
  const bool u = is_unsigned(info.type);
  using CC = x86::CondCode;
  switch (info.family) {
    case Family::Eq: return CC::kE;
    case Family::Ne: return CC::kNE;
    case Family::Lt: return u ? CC::kB : CC::kL;
    case Family::Le: return u ? CC::kBE : CC::kLE;
    case Family::Gt: return u ? CC::kA : CC::kG;
    default: return u ? CC::kAE : CC::kGE;  // Ge
  }
}

void BodyCompiler::store_cc(x86::CondCode cc, Reg dst) {
  non_null_[dst] = 0;
  if (def_last_use_[cur_idx_] == -1) {
    kill_reg(dst);
    return;
  }
  Gp gd = def_reg(dst, def_last_use_[cur_idx_]);
  a_.set(cc, x86::cl);
  a_.movzx(gd.r32(), x86::cl);
}

template <typename F>
void BodyCompiler::binf64(const Instr& in, F op) {
  non_null_[in.dst] = 0;
  load_f64(x86::xmm0, in.a);
  load_b_f64(x86::xmm1, in);
  op(x86::xmm0, x86::xmm1);
  store_f64(in.dst, x86::xmm0);
}

// f64 comparisons: unordered (NaN) operands compare false, except `ne`.
void BodyCompiler::cmpf64(const Instr& in) {
  non_null_[in.dst] = 0;
  load_f64(x86::xmm0, in.a);
  load_b_f64(x86::xmm1, in);
  if (def_last_use_[cur_idx_] == -1) {
    kill_reg(in.dst);
    return;
  }
  switch (op_family(in.op)) {
    case Family::Eq:
      a_.ucomisd(x86::xmm0, x86::xmm1);
      a_.setnp(x86::al);
      a_.sete(x86::cl);
      a_.and_(x86::cl, x86::al);
      break;
    case Family::Ne:
      a_.ucomisd(x86::xmm0, x86::xmm1);
      a_.setp(x86::al);
      a_.setne(x86::cl);
      a_.or_(x86::cl, x86::al);
      break;
    case Family::Lt: a_.ucomisd(x86::xmm1, x86::xmm0); a_.seta(x86::cl); break;
    case Family::Le: a_.ucomisd(x86::xmm1, x86::xmm0); a_.setae(x86::cl); break;
    case Family::Gt: a_.ucomisd(x86::xmm0, x86::xmm1); a_.seta(x86::cl); break;
    default: a_.ucomisd(x86::xmm0, x86::xmm1); a_.setae(x86::cl); break;  // Ge
  }
  Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
  a_.movzx(gd.r32(), x86::cl);
}

// f64 -> int: cvttsd2si, with a helper for NaN and out-of-range inputs
// (where cvttsd2si returns the "integer indefinite" value).
void BodyCompiler::f64_to_int(const Instr& in, bool wide) {
  non_null_[in.dst] = 0;
  load_f64(x86::xmm0, in.a);
  flush_all(cur_idx_ + 1);
  Label slow = a_.new_label(), done = a_.new_label();
  if (wide) {
    a_.cvttsd2si(x86::rax, x86::xmm0);
    a_.mov(x86::rcx, uint64_t{0x8000000000000000});
    a_.cmp(x86::rax, x86::rcx);
  } else {
    a_.cvttsd2si(x86::eax, x86::xmm0);
    a_.cmp(x86::eax, INT32_MIN);
  }
  a_.je(slow);
  a_.bind(done);
  if (def_last_use_[cur_idx_] != -1) {
    Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
    a_.mov(wide ? gd : gd.r32(), wide ? x86::rax : x86::eax);
  }
  slow_.push_back([this, slow, done, wide] {
    a_.bind(slow);
    call_helper(wide ? Helper::F64ToI64 : Helper::F64ToI32);
    a_.jmp(done);
  });
}

void BodyCompiler::u_to_f64(const Instr& in) {
  non_null_[in.dst] = 0;
  if (def_last_use_[cur_idx_] == -1) {
    kill_reg(in.dst);
    return;
  }
  load_gp_no_alloc(x86::rax, in.a);
  a_.xorps(x86::xmm0, x86::xmm0);
  if (in.op == Op::U32ToF64) {
    a_.mov(x86::eax, x86::eax);
    a_.cvtsi2sd(x86::xmm0, x86::rax);
  } else {
    // cvtsi2sd is signed: halve a value with the top bit set (keeping the
    // low bit, so rounding is right) and double the result.
    Label big = a_.new_label(), done = a_.new_label();
    a_.test(x86::rax, x86::rax);
    a_.js(big);
    a_.cvtsi2sd(x86::xmm0, x86::rax);
    a_.jmp(done);
    a_.bind(big);
    a_.mov(x86::rcx, x86::rax);
    a_.shr(x86::rcx, 1);
    a_.and_(x86::eax, 1);
    a_.or_(x86::rcx, x86::rax);
    a_.cvtsi2sd(x86::xmm0, x86::rcx);
    a_.addsd(x86::xmm0, x86::xmm0);
    a_.bind(done);
  }
  store_f64(in.dst, x86::xmm0);
}

void BodyCompiler::f64_to_uint(const Instr& in) {
  non_null_[in.dst] = 0;
  load_f64(x86::xmm0, in.a);
  flush_all(cur_idx_ + 1);
  call_helper(in.op == Op::F64ToU32 ? Helper::F64ToU32 : Helper::F64ToU64);
  if (def_last_use_[cur_idx_] != -1) {
    Gp gd = def_reg(in.dst, def_last_use_[cur_idx_]);
    a_.mov(gd, x86::rax);
  }
}

// x * c for c = 2^k (a shift) and c = 3, 5, 9 (one `lea`). False (and nothing emitted) for any other c.
bool BodyCompiler::mul_const(const Instr& in, bool wide) {
  const int64_t c = wide ? fn_.const_value(in) : static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(in.imm)));
  int shift = -1, scale = -1;
  if (c > 0 && (c & (c - 1)) == 0) shift = std::countr_zero(static_cast<uint64_t>(c));
  else if (c == 3 || c == 5 || c == 9) scale = c == 3 ? 1 : c == 5 ? 2 : 3;
  else return false;
  non_null_[in.dst] = 0;
  Gp ga = get_reg(in.a);
  if (def_last_use_[cur_idx_] == -1) {
    kill_reg(in.dst);
    return true;
  }
  Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
  const Gp d = wide ? gd : Gp(gd.r32());
  if (shift >= 0) {
    if (gd != ga) a_.mov(d, wide ? ga : Gp(ga.r32()));
    if (shift > 0) a_.shl(d, shift);
  } else {
    a_.lea(d, x86::ptr(ga, ga, scale));
  }
  return true;
}

void BodyCompiler::emit_arithmetic(const Instr& in) {
  const OpInfo& info = op_info(in);
  const Family f = info.family;
  const bool wide = is_wide(info.type);
  if (info.type == TypeKind::F64 && f != Family::Neg) {
    if (f == Family::Rem) {
      non_null_[in.dst] = 0;
      load_f64(x86::xmm0, in.a);
      load_b_f64(x86::xmm1, in);
      flush_all(cur_idx_ + 1);
      call_helper(Helper::Fmod);
      if (def_last_use_[cur_idx_] != -1) a_.movsd(slot(in.dst), x86::xmm0);
      return;
    }
    binf64(in, [&](auto d, auto s) {
      if (f == Family::Add) a_.addsd(d, s);
      else if (f == Family::Sub) a_.subsd(d, s);
      else if (f == Family::Mul) a_.mulsd(d, s);
      else a_.divsd(d, s);
    });
    return;
  }
  auto alu = [&](auto op, Lea lea = Lea::None, bool commutative = false) {
    if (wide) bin64(in, op, lea, commutative);
    else bin32(in, op, lea, commutative);
  };
  switch (f) {
    case Family::Add: alu([&](auto d, auto s) { a_.add(d, s); }, Lea::Add, true); break;
    case Family::Sub: alu([&](auto d, auto s) { a_.sub(d, s); }, Lea::Sub, false); break;
    case Family::Mul:
      if (!(in.imm_b() && mul_const(in, wide))) alu([&](auto d, auto s) { a_.imul(d, s); }, Lea::None, true);
      break;
    case Family::And: alu([&](auto d, auto s) { a_.and_(d, s); }, Lea::None, true); break;
    case Family::Or: alu([&](auto d, auto s) { a_.or_(d, s); }, Lea::None, true); break;
    case Family::Xor: alu([&](auto d, auto s) { a_.xor_(d, s); }, Lea::None, true); break;
    case Family::Div:
    case Family::Rem: emit_div(in); break;
    case Family::Shl: shift(in, x86::Inst::kIdShl, wide); break;
    case Family::Shr: shift(in, is_unsigned(info.type) ? x86::Inst::kIdShr : x86::Inst::kIdSar, wide); break;
    case Family::Ushr: shift(in, x86::Inst::kIdShr, wide); break;
    default: {  // Neg
      non_null_[in.dst] = 0;
      Gp ga = get_reg(in.a);
      if (def_last_use_[cur_idx_] == -1) {
        kill_reg(in.dst);
        break;
      }
      Gp gd = def_reg_reuse(in.dst, def_last_use_[cur_idx_], in.a);
      const Gp d = wide ? gd : Gp(gd.r32());
      if (gd != ga) a_.mov(d, wide ? ga : Gp(ga.r32()));
      if (info.type == TypeKind::F64) a_.btc(d, 63);
      else a_.neg(d);
      break;
    }
  }
}

}  // namespace kit::x64
