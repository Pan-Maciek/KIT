#include "jit/support.h"

TEST(jit_64bit_consts_ssa_and_inlining) {
  Module m = load(R"(
fun callee(%x: i64, %y: f64): i64
  regs %a: i64, %u: u64, %f: f64, %ok: bool, %r: i64
entry:
  %a = const.i64 7000000000000
  %a = add.i64 %a, %x
  %a = sub.i64 %a, -3000000000000
  %u = i64.to.u64 %a
  %u = xor.u64 %u, 9223372036854775808
  %f = const.f64 1.5
  %f = add.f64 %f, %y
  %ok = gt.f64 %f, 3.0
  br %ok, t, f
t:
  %r = u64.to.i64 %u
  ret %r
f:
  ret %a
end

fun caller(%n: i64, %x: i64, %y: f64): i64
  regs %acc: i64, %i: i64, %c: bool, %v: i64
entry:
  %acc = const.i64 1000000000000
  %i = const.i64 0
  jmp loop
loop:
  %c = lt.i64 %i, %n
  br %c, body, done
body:
  %v = call callee(%x, %y)
  %acc = add.i64 %acc, %v
  %acc = add.i64 %acc, 5000000000000
  %i = add.i64 %i, 1
  jmp loop
done:
  ret %acc
end

fun fold64(%x: i64): i64
  regs %a: i64, %b: i64, %c: i64, %r: i64
entry:
  %a = const.i64 3000000000000
  %b = const.i64 4000000000000
  %c = add.i64 %a, %b
  %r = add.i64 %x, %c
  ret %r
end
)");

  // SSA constant folding folds 64-bit constants into the SSA const pool.
  {
    const Function& fn = *m.find("fold64");
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    std::vector<const SsaInstr*> live;
    for (const SsaInstr& si : ssa->blocks[0].instrs)
      if (!si.dead) live.push_back(&si);
    REQUIRE(live.size() == 2u);
    CHECK(live[0]->in.op == Op::Add);
    CHECK(live[0]->in.mod == static_cast<uint8_t>(TypeKind::I64));
    CHECK(live[0]->in.imm_b());
    CHECK_EQ(ssa->const_value(live[0]->in), 7000000000000LL);
  }

  // Run caller and fold64 across baseline, tiered JIT + inlining + SSA.
  const Cfg cfg{.repeat = 3};
  const std::vector<Outcome> base_caller =
      run_all(m, "caller", {Value::of_i64(10), Value::of_i64(2000000000000LL), Value::of_f64(2.25)}, {}, cfg);
  const std::vector<Outcome> base_fold = run_all(m, "fold64", {Value::of_i64(1234567890123LL)}, {}, cfg);
  JitOptions o;
  o.tier_calls = 0;
  o.tier_loops = 0;
  o.t1_calls = 0;
  o.t1_loops = 0;
  o.inlining = true;
  o.ssa = true;
  JitStats stats;
  const std::vector<Outcome> opt_caller =
      run_all(m, "caller", {Value::of_i64(10), Value::of_i64(2000000000000LL), Value::of_f64(2.25)}, o, cfg, &stats);
  const std::vector<Outcome> opt_fold = run_all(m, "fold64", {Value::of_i64(1234567890123LL)}, o, cfg);
  CHECK(stats.inlined > 0);
  CHECK(stats.ssa_views > 0);
  for (std::size_t i = 0; i < base_caller.size(); ++i) CHECK_EQ(opt_caller[i].show(), base_caller[i].show());
  for (std::size_t i = 0; i < base_fold.size(); ++i) CHECK_EQ(opt_fold[i].show(), base_fold[i].show());
}
