#include "jit/support.h"

// SSA construction (jit/ssa.h): phis where values meet, only for registers that are live there.
TEST(ssa_construction) {
  Module m = load(R"(
fun loop(%n: i32): i32
  regs %i: i32, %s: i32, %c: bool, %t: i32
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = mul.i32 %i, 2
  %s = add.i32 %s, %t
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun diamond(%x: i32): i32
  regs %r: i32, %c: bool
entry:
  %c = lt.i32 %x, 0
  br %c, neg, pos
neg:
  %r = sub.i32 %x, 1
  jmp join
pos:
  %r = add.i32 %x, 1
  jmp join
join:
  ret %r
end

fun reads_zero(%x: i32): i32
  regs %u: i32, %r: i32
entry:
  %r = add.i32 %x, %u
  ret %r
end
)");
  auto build = [&](std::string_view name) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    CHECK_EQ(verify_ssa(*ssa), std::string());
    return std::move(*ssa);
  };
  auto phis_in = [&](const Ssa& ssa, std::string_view label) {
    for (std::size_t bi = 0; bi < ssa.blocks.size(); ++bi)
      if (ssa.fn->blocks[bi].label == label) return ssa.blocks[bi].phis.size();
    return std::size_t{999};
  };
  // %i and %s are live around the loop, %c and %t are not: two phis, at the head only.
  Ssa loop = build("loop");
  CHECK_EQ(phis_in(loop, "head"), 2u);
  CHECK_EQ(phis_in(loop, "body"), 0u);
  CHECK_EQ(phis_in(loop, "done"), 0u);
  // %r is defined on both sides of the diamond: one phi at the join with two arguments.
  Ssa diamond = build("diamond");
  CHECK_EQ(phis_in(diamond, "join"), 1u);
  for (const SsaBlock& b : diamond.blocks)
    for (const SsaPhi& p : b.phis) CHECK_EQ(p.args.size(), 2u);
  // Copies and merged phis are gone after optimize_ssa; the loop keeps its two phis.
  {
    Module mm = load(R"(
fun copies(%x: i32, %y: i32): i32
  regs %a: i32, %b: i32, %r: i32, %dead: i32
entry:
  %a = mov %x
  %b = mov %a
  %dead = add.i32 %b, %y
  %r = add.i32 %b, %y
  ret %r
end
)");
    const Function& fn = *mm.find("copies");
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    std::size_t live = 0;
    for (const SsaInstr& si : ssa->blocks[0].instrs) live += !si.dead;
    CHECK_EQ(live, 2u);  // the add of %r and the ret
  }
  Ssa opt_loop = build("loop");
  optimize_ssa(opt_loop);
  CHECK_EQ(verify_ssa(opt_loop), std::string());
  CHECK_EQ(phis_in(opt_loop, "head"), 2u);
  // A register read before it is written is the zero of the entry.
  Ssa zero = build("reads_zero");
  std::size_t zeros = 0;
  for (const SsaValue& v : zero.values) zeros += v.def == SsaValue::Def::Zero;
  CHECK_EQ(zeros, 1u);
}

// Constant folding in optimize_ssa: operations on constants disappear, a constant operand becomes an immediate.
TEST(jit_ssa_fold) {
  Module m = load(R"(
fun folded(%x: i32): i32
  regs %a: i32, %b: i32, %c: i32, %d: i32, %r: i32
entry:
  %a = const.i32 6
  %b = const.i32 7
  %c = mul.i32 %a, %b
  %d = add.i32 %x, 0
  %r = div.i32 %d, %c
  ret %r
end

fun traps(%x: i32): i32
  regs %z: i32, %r: i32
entry:
  %z = const.i32 0
  %r = div.i32 %x, %z
  ret %r
end

fun stepper(%n: i32): i32
  regs %total: i32, %d: i32, %step: i32, %last: i32, %c: bool, %k: i32, %i: i32, %t: bool, %q: i32
entry:
  %total = const.i32 0
  %d = const.i32 4
  %step = const.i32 2
  %last = mov %n
  %c = gt.i32 %step, 0
  br %c, head, bad
bad:
  %q = div.i32 %step, 0
  jmp head
head:
  %c = le.i32 %d, %last
  br %c, body, done
body:
  %k = shl.i32 %d, %step
  %i = const.i32 0
  jmp inner
inner:
  %total = add.i32 %total, %k
  %i = add.i32 %i, 1
  %t = lt.i32 %i, %k
  br %t, inner, next
next:
  %d = add.i32 %d, %step
  jmp head
done:
  ret %total
end
)");
  auto optimized = [&](std::string_view name) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    return std::move(*ssa);
  };
  {
    Ssa ssa = optimized("folded");
    std::vector<const SsaInstr*> live;
    for (const SsaInstr& si : ssa.blocks[0].instrs)
      if (!si.dead) live.push_back(&si);
    REQUIRE(live.size() == 2u);  // div x, 42 and the ret: the constants and the copy are gone
    CHECK(live[0]->in.op == Op::Div);
    CHECK(live[0]->in.mod == static_cast<uint8_t>(TypeKind::I32));
    CHECK(live[0]->in.imm_b());
    CHECK_EQ(live[0]->in.imm, 42);
  }
  {
    Ssa ssa = optimized("traps");  // a division by a constant zero is not folded: it must still raise
    bool div = false;
    for (const SsaInstr& si : ssa.blocks[0].instrs) div |= !si.dead && si.in.op == Op::Div && si.in.mod == static_cast<uint8_t>(TypeKind::I32);
    CHECK(div);
  }
  {
    // `br %c` on a constant true: the `bad` block is unreachable and `head` loses a predecessor.
    Ssa ssa = optimized("stepper");
    std::size_t reachable = 0;
    for (const SsaBlock& blk : ssa.blocks) reachable += blk.reachable;
    CHECK_EQ(reachable, ssa.blocks.size() - 1);
    CHECK(!ssa.blocks[1].reachable);
    CHECK(ssa.blocks[0].instrs.back().in.op == Op::Jmp);
  }
  uint64_t osr = 0;
  for (int n : {0, 3, 4, 5, 12, 25}) {
    for (const char* fn : {"folded", "traps", "stepper"}) {
      const std::vector<Outcome> base = run_all(m, fn, {Value::of_i32(n * 100 + 7)}, {}, {});
      struct Thresholds {
        uint32_t calls, loops, t1_calls, t1_loops;
      };
      for (auto [calls, loops, t1_calls, t1_loops] : {Thresholds{0, 0, 0, 0}, {1, 2, 1, 2}, {3, 7, 5, 11}, {0, 3, 4000, 4000}}) {
        JitOptions o;
        o.tier_calls = calls;
        o.tier_loops = loops;
        o.t1_calls = t1_calls;
        o.t1_loops = t1_loops;
        o.ssa = true;
        JitStats stats;
        const std::vector<Outcome> got = run_all(m, fn, {Value::of_i32(n * 100 + 7)}, o, {}, &stats);
        osr += stats.osr_entries;
        for (std::size_t i = 0; i < base.size(); ++i) CHECK_EQ(got[i].show(), base[i].show());
      }
    }
  }
  CHECK(osr > 0);
}

TEST(jit_ssa_local_value_numbering) {
  Module m = load(R"(
class Pair
  field x: i32
  field y: i32
end

fun twice(%p: ref<Pair>, %a: ref<Array<i32>>, %i: i32): i32
  regs %x: i32, %y: i32, %u: i32, %v: i32, %s: i32, %t: i32
entry:
  %x = field.load.i32 %p, Pair::x
  %y = field.load.i32 %p, Pair::x
  %u = array.load.i32 %a, %i
  %v = array.load.i32 %a, %i
  %s = add.i32 %x, %u
  %t = add.i32 %y, %v
  %s = mul.i32 %s, %t
  ret %s
end

fun mutate(%p: ref<Pair>, %i: i32): i32
entry:
  field.store.i32 %p, Pair::x, %i
  ret %i
end

fun barriers(%p: ref<Pair>, %q: ref<Pair>, %a: ref<Array<i32>>, %b: ref<Array<i32>>): i32
  regs %x: i32, %y: i32, %z: i32, %n: i32, %m: i32
entry:
  %n = array.len %a
  %x = field.load.i32 %p, Pair::x
  %y = field.load.i32 %p, Pair::y
  field.store.i32 %q, Pair::x, %y
  %x = field.load.i32 %p, Pair::x
  %z = call mutate(%q, %x)
  %y = field.load.i32 %p, Pair::x
  %x = array.load.i32 %a, 0
  array.store.i32 %b, 0, %y
  %y = array.load.i32 %a, 0
  %m = array.len %a
  %z = add.i32 %n, %m
  ret %z
end
)");
  auto optimized = [&](std::string_view name) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    return std::move(*ssa);
  };
  const Ssa twice = optimized("twice");
  CHECK_EQ(twice.reused_loads, 2u);
  CHECK_EQ(twice.reused_exprs, 1u);
  const auto& code = twice.blocks[0].instrs;
  CHECK(!code[0].dead && !code[2].dead);  // first dereferences still trap
  CHECK_EQ(code[6].a, code[6].b);
  const Ssa barriers = optimized("barriers");
  CHECK_EQ(barriers.reused_loads, 1u);  // only the immutable length survives the barriers
  CHECK(barriers.blocks[0].instrs[10].dead);
}

TEST(jit_ssa_loop_invariants) {
  Module m = load(R"(
class Scale
  field factor: i32
end

fun sum(%n: i32, %x: i32): i32
  regs %o: ref<Scale>, %a: ref<Array<i32>>, %i: i32, %s: i32, %c: bool, %v: i32, %len: i32
entry:
  %o = new Scale
  field.store.i32 %o, Scale::factor, %x
  %a = array.new.i32 %n
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = field.load.i32 %o, Scale::factor
  %v = mul.i32 %v, 13
  %len = array.len %a
  %v = add.i32 %v, %len
  %v = xor.i32 %v, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun wide(%n: i32, %x: i64): i64
  regs %i: i32, %s: i64, %c: bool, %v: i64
entry:
  %i = const.i32 0
  %s = const.i64 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = mul.i64 %x, 3000000000
  %s = add.i64 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun changing(%n: i32, %x: i32): i32
  regs %o: ref<Scale>, %i: i32, %s: i32, %c: bool, %v: i32
entry:
  %o = new Scale
  field.store.i32 %o, Scale::factor, %x
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = field.load.i32 %o, Scale::factor
  field.store.i32 %o, Scale::factor, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun conditional(%n: i32, %x: i32): i32
  regs %a: ref<Array<i32>?>, %i: i32, %c: bool, %v: i32
entry:
  %a = const.null
  %i = const.i32 0
  %v = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = div.i32 %x, %x
  %v = array.len %a
  %i = add.i32 %i, 1
  jmp head
done:
  ret %v
end
)");
  JitOptions fast;
  fast.tier_loops = fast.t1_loops = 2;
  fast.bet_samples = 1;
  {
    const std::vector<Value> args{Value::of_i32(100), Value::of_i64(-9000000000LL)};
    const auto base = run_all(m, "wide", args, {}, {});
    JitStats stats;
    const auto got = run_all(m, "wide", args, fast, {}, &stats);
    for (std::size_t i = 0; i < base.size(); ++i) CHECK_EQ(got[i].show(), base[i].show());
    CHECK(stats.hoisted > 0);
    CHECK(stats.osr_entries >= 2);
  }
  for (const char* name : {"sum", "changing", "conditional"}) {
    for (int n : {0, 1, 100}) {
      for (int x : {0, -7, 1000000000}) {
        const std::vector<Value> args{Value::of_i32(n), Value::of_i32(x)};
        const auto base = run_all(m, name, args, {}, {});
        JitStats stats;
        auto options = fast;
        if (n != 100 || std::string_view(name) == "conditional") options.tier_calls = options.t1_calls = 0;
        const auto got = run_all(m, name, args, options, {}, &stats);
        for (std::size_t i = 0; i < base.size(); ++i) CHECK_EQ(got[i].show(), base[i].show());
        if (std::string_view(name) == "sum" && n == 100) {
          CHECK(stats.hoisted >= 4);
          CHECK(stats.osr_entries >= 2);
        } else if (std::string_view(name) != "sum") {
          CHECK_EQ(stats.hoisted, 0u);
        }
      }
    }
  }
}
