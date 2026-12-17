#include "jit/support.h"
#include "fused_and_cache_module.h"

TEST(jit_fused_branch_and_regcache) {
  Module m = kFusedAndCache();
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
  same(m, "cmp_branches", {Value::of_i32(3), Value::of_i32(5), Value::of_f64(1.0), Value::of_f64(2.0)});
  same(m, "cmp_branches", {Value::of_i32(5), Value::of_i32(3), Value::of_f64(2.0), Value::of_f64(2.0)});
  same(m, "cmp_branches", {Value::of_i32(5), Value::of_i32(5), Value::of_f64(kNan), Value::of_f64(2.0)});
  same(m, "cmp_branches", {Value::of_i32(5), Value::of_i32(5), Value::of_f64(2.0), Value::of_f64(kNan)});

  same(m, "cache_stress", {Value::of_i32(10), Value::of_i32(-7)});
  same(m, "cache_stress", {Value::of_i32(10), Value::of_i32(12345)});

  CHECK_EQ(same(m, "unassigned_zero", {Value::of_bool(false)}).value.as_i32(), 1000);
  CHECK_EQ(same(m, "unassigned_zero", {Value::of_bool(true)}).value.as_i32(), 2130);

  CHECK_EQ(same(m, "dirty_bounds", {Value::of_i32(5)}).error,
           "array index 9 out of bounds for length 3\n  at dirty_bounds (block 'entry')");

  // leaf_no_frame top-level fault and nested fault traces must be exact.
  CHECK_EQ(same(m, "leaf_fault", {Value::null(), Value::of_i32(0)}).error,
           "null reference in 'field.load.i32'\n  at leaf_fault (block 'do_null')");
  CHECK_EQ(same(m, "leaf_fault", {Value::null(), Value::of_i32(7)}).error,
           "division by zero\n  at leaf_fault (block 'do_div')");
  CHECK_EQ(
      same(m, "leaf_caller", {Value::of_i32(3), Value::of_i32(0)}).error,
      "null reference in 'field.load.i32'\n  at leaf_fault (block 'do_null')\n  at leaf_caller (block 'at_bottom')\n"
      "  at leaf_caller (block 'recurse')\n  at leaf_caller (block 'recurse')\n  at leaf_caller (block 'recurse')");

  // leaf_no_frame stack overflow check at exact max_frames limit (both in leaf_fault itself and caller).
  Outcome ov_leaf = same(m, "leaf_caller", {Value::of_i32(9), Value::of_i32(0)}, Cfg{.max_frames = 10, .repeat = 2});
  CHECK(ov_leaf.error.starts_with("stack overflow (more than 10 frames)\n  at leaf_caller (block 'at_bottom')\n"));
  CHECK_EQ(std::count(ov_leaf.error.begin(), ov_leaf.error.end(), '\n'), 10);
  Outcome ov = same(m, "leaf_caller", {Value::of_i32(20), Value::of_i32(0)}, Cfg{.max_frames = 10, .repeat = 2});
  CHECK(ov.error.starts_with("stack overflow (more than 10 frames)\n"));
  CHECK_EQ(std::count(ov.error.begin(), ov.error.end(), '\n'), 10);
}

TEST(jit_scheduled_compare_and_pinned_overwrite) {
  Module m = kit::test::fixture([](Module& m) {
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "loop";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"i", Type::i32()}, {"s", Type::i32()}, {"c", Type::bool_()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 1, .b = 0},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 3},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 5},
                     {.op = Op::Mov, .dst = 2, .a = 2},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 2}}}};
    }
  });
  const std::vector<Value> args{Value::of_i32(100)};
  const auto base = run_all(m, "loop", args, {}, {});
  REQUIRE(base[0].ok);
  for (bool ssa : {false, true}) {
    JitOptions o;
    o.ssa = ssa;
    o.tier_loops = o.t1_loops = 3;
    o.bet_samples = 1;
    JitStats stats;
    const auto got = run_all(m, "loop", args, o, {}, &stats);
    for (std::size_t i = 0; i < base.size(); ++i) CHECK_EQ(got[i].show(), base[i].show());
    CHECK(stats.deopts > 0);                    // the loop eventually takes the cold exit
    if (ssa) CHECK(stats.fused_branches >= 2);  // resume code and guarded code
    CHECK(stats.skipped_pin_stores > 0);
  }
}
