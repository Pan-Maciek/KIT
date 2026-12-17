#include "jit/support.h"

TEST(jit_64bit_consts_ssa_and_inlining) {
  Module m = kit::test::fixture([](Module& m) {
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "callee";
      fn.ret = Type::i64();
      fn.num_params = 2;
      fn.regs = {{"x", Type::i64()}, {"y", Type::f64()},    {"a", Type::i64()}, {"u", Type::u64()},
                 {"f", Type::f64()}, {"ok", Type::bool_()}, {"r", Type::i64()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI64, .dst = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 2, .a = 2, .b = 0},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::I64ToU64, .dst = 3, .a = 2},
                     {.op = Op::Xor, .mod = kit::test::mod(TypeKind::U64), .flags = kImmB, .dst = 3, .a = 3, .imm = 2},
                     {.op = Op::ConstF64, .dst = 4, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::F64), .dst = 4, .a = 4, .b = 1},
                     {.op = Op::Gt, .mod = kit::test::mod(TypeKind::F64), .flags = kImmB, .dst = 5, .a = 4, .imm = 4},
                     {.op = Op::Br, .a = 5, .b = 1, .c = 2}}},
                   {"t", {{.op = Op::U64ToI64, .dst = 6, .a = 3}, {.op = Op::Ret, .a = 6}}},
                   {"f", {{.op = Op::Ret, .a = 2}}}};
      fn.consts = {7000000000000, -3000000000000, INT64_MIN, 4609434218613702656, 4613937818241073152};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "caller";
      fn.ret = Type::i64();
      fn.num_params = 3;
      fn.regs = {{"n", Type::i64()}, {"x", Type::i64()},   {"y", Type::f64()}, {"acc", Type::i64()},
                 {"i", Type::i64()}, {"c", Type::bool_()}, {"v", Type::i64()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI64, .dst = 3}, {.op = Op::ConstI64, .dst = 4, .imm = 1}, {.op = Op::Jmp, .b = 1}}},
          {"loop",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I64), .dst = 5, .a = 4, .b = 0},
            {.op = Op::Br, .a = 5, .b = 2, .c = 3}}},
          {"body",
           {{.op = Op::Call, .dst = 6},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 3, .a = 3, .b = 6},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 3, .a = 3, .imm = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 4, .imm = 3},
            {.op = Op::Jmp, .b = 1}}},
          {"done", {{.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "callee", .args = {1, 2}}};
      fn.consts = {1000000000000, 0, 5000000000000, 1};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "fold64";
      fn.ret = Type::i64();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i64()}, {"a", Type::i64()}, {"b", Type::i64()}, {"c", Type::i64()}, {"r", Type::i64()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI64, .dst = 1},
                     {.op = Op::ConstI64, .dst = 2, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 3, .a = 1, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 0, .b = 3},
                     {.op = Op::Ret, .a = 4}}}};
      fn.consts = {3000000000000, 4000000000000};
    }
  });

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
