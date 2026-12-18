#include "jit/support.h"
#include "ir/successors.h"

// SSA construction (jit/ssa.h): phis where values meet, only for registers that are live there.
TEST(ssa_construction) {
  Module m = kit::test::fixture([](Module& m) {
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "loop";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"i", Type::i32()}, {"s", Type::i32()}, {"c", Type::bool_()}, {"t", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 1, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "diamond";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}, {"c", Type::bool_()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0},
                     {.op = Op::Br, .a = 2, .b = 1, .c = 2}}},
                   {"neg",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 1},
                     {.op = Op::Jmp, .b = 3}}},
                   {"pos",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 1},
                     {.op = Op::Jmp, .b = 3}}},
                   {"join", {{.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "reads_zero";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()}, {"u", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1}, {.op = Op::Ret, .a = 2}}}};
    }
  });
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
    Module mm = kit::test::fixture([](Module& m) {
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "copies";
        fn.ret = Type::i32();
        fn.num_params = 2;
        fn.regs = {{"x", Type::i32()}, {"y", Type::i32()}, {"a", Type::i32()},
                   {"b", Type::i32()}, {"r", Type::i32()}, {"dead", Type::i32()}};
        fn.blocks = {{"entry",
                      {{.op = Op::Mov, .dst = 2, .a = 0},
                       {.op = Op::Mov, .dst = 3, .a = 2},
                       {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 3, .b = 1},
                       {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 3, .b = 1},
                       {.op = Op::Ret, .a = 4}}}};
      }
    });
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
  Module m = kit::test::fixture([](Module& m) {
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "folded";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()}, {"a", Type::i32()}, {"b", Type::i32()},
                 {"c", Type::i32()}, {"d", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1, .imm = 6},
                     {.op = Op::ConstI32, .dst = 2, .imm = 7},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 1, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 0},
                     {.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 4, .b = 3},
                     {.op = Op::Ret, .a = 5}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "traps";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()}, {"z", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1},
                     {.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "stepper";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},    {"total", Type::i32()}, {"d", Type::i32()}, {"step", Type::i32()},
                 {"last", Type::i32()}, {"c", Type::bool_()},   {"k", Type::i32()}, {"i", Type::i32()},
                 {"t", Type::bool_()},  {"q", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 1},
            {.op = Op::ConstI32, .dst = 2, .imm = 4},
            {.op = Op::ConstI32, .dst = 3, .imm = 2},
            {.op = Op::Mov, .dst = 4, .a = 0},
            {.op = Op::Gt, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 3},
            {.op = Op::Br, .a = 5, .b = 2, .c = 1}}},
          {"bad",
           {{.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 9, .a = 3},
            {.op = Op::Jmp, .b = 2}}},
          {"head",
           {{.op = Op::Le, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 2, .b = 4},
            {.op = Op::Br, .a = 5, .b = 3, .c = 6}}},
          {"body",
           {{.op = Op::Shl, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 2, .b = 3},
            {.op = Op::ConstI32, .dst = 7},
            {.op = Op::Jmp, .b = 4}}},
          {"inner",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 6},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 7, .a = 7, .imm = 1},
            {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 7, .b = 6},
            {.op = Op::Br, .a = 8, .b = 4, .c = 5}}},
          {"next",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3}, {.op = Op::Jmp, .b = 2}}},
          {"done", {{.op = Op::Ret, .a = 1}}}};
    }
  });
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
    for (const SsaInstr& si : ssa.blocks[0].instrs)
      div |= !si.dead && si.in.op == Op::Div && si.in.mod == static_cast<uint8_t>(TypeKind::I32);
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
      for (auto [calls, loops, t1_calls, t1_loops] :
           {Thresholds{0, 0, 0, 0}, {1, 2, 1, 2}, {3, 7, 5, 11}, {0, 3, 4000, 4000}}) {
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
  Module m = kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Pair", .fields = {{"x", Type::i32()}, {"y", Type::i32()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "twice";
      fn.ret = Type::i32();
      fn.num_params = 3;
      fn.regs = {{"p", Type::ref_class("Pair")},
                 {"a", Type::ref_array(Type::i32())},
                 {"i", Type::i32()},
                 {"x", Type::i32()},
                 {"y", Type::i32()},
                 {"u", Type::i32()},
                 {"v", Type::i32()},
                 {"s", Type::i32()},
                 {"t", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0},
                     {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 1, .b = 2},
                     {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 1, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 3, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 8, .a = 4, .b = 6},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 8},
                     {.op = Op::Ret, .a = 7}}}};
      fn.members = {{.cls = "Pair", .field = "x"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "mutate";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"p", Type::ref_class("Pair")}, {"i", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Pair", .field = "x"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "barriers";
      fn.ret = Type::i32();
      fn.num_params = 4;
      fn.regs = {{"p", Type::ref_class("Pair")},
                 {"q", Type::ref_class("Pair")},
                 {"a", Type::ref_array(Type::i32())},
                 {"b", Type::ref_array(Type::i32())},
                 {"x", Type::i32()},
                 {"y", Type::i32()},
                 {"z", Type::i32()},
                 {"n", Type::i32()},
                 {"m", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ArrayLen, .dst = 7, .a = 2},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .imm = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 5},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0},
                     {.op = Op::Call, .dst = 6},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0},
                     {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 2},
                     {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .a = 3, .c = 5},
                     {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 2},
                     {.op = Op::ArrayLen, .dst = 8, .a = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 7, .b = 8},
                     {.op = Op::Ret, .a = 6}}}};
      fn.calls = {{.callee = "mutate", .args = {1, 4}}};
      fn.members = {{.cls = "Pair", .field = "x"}, {.cls = "Pair", .field = "y"}};
    }
  });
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

TEST(jit_ssa_store_to_load_forwarding) {
  Module m = kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Pair", .fields = {{"x", Type::i32()}, {"y", Type::i32()}}});
    auto& fn = m.functions.emplace_back();
    fn.name = "forward";
    fn.ret = Type::i32();
    fn.num_params = 3;
    fn.regs = {{"p", Type::ref_class("Pair")}, {"q", Type::ref_class("Pair")}, {"v", Type::i32()},
               {"a", Type::i32()},             {"b", Type::i32()},             {"c", Type::i32()},
               {"d", Type::i32()}};
    // p.x = v; p.y = v; a = p.x (forwarded: a different field's store does not touch it);
    // q.x = v; b = p.x (reloaded: q may be p); c = p.y (forwarded); call; d = p.y (reloaded).
    fn.blocks = {{"entry",
                  {{.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 2},
                   {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 2, .imm = 1},
                   {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 0},
                   {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 2},
                   {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0},
                   {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .imm = 1},
                   {.op = Op::Call, .dst = 6},
                   {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 0, .imm = 1},
                   {.op = Op::Ret, .a = 6}}}};
    fn.calls = {{.callee = "forward", .args = {}}};
    fn.members = {{.cls = "Pair", .field = "x"}, {.cls = "Pair", .field = "y"}};
  });
  const Function& fn = *m.find("forward");
  std::vector<std::span<const Instr>> code;
  for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
  auto ssa = build_ssa(fn, code);
  REQUIRE(ssa.has_value());
  optimize_ssa(*ssa);
  CHECK_EQ(verify_ssa(*ssa), std::string());
  const auto& instrs = ssa->blocks[0].instrs;
  CHECK(instrs[2].dead);   // p.x after p.x = v
  CHECK(!instrs[4].dead);  // p.x after q.x = v
  CHECK(instrs[5].dead);   // p.y after p.y = v, across the store to x
  CHECK(!instrs[7].dead);  // p.y after a call
  CHECK_EQ(ssa->reused_loads, 2u);
}

TEST(jit_ssa_loop_invariants) {
  Module m = kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Scale", .fields = {{"factor", Type::i32()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "sum";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()},
                 {"x", Type::i32()},
                 {"o", Type::ref_class("Scale")},
                 {"a", Type::ref_array(Type::i32())},
                 {"i", Type::i32()},
                 {"s", Type::i32()},
                 {"c", Type::bool_()},
                 {"v", Type::i32()},
                 {"len", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 2},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 2, .c = 1, .imm = 1},
                     {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 0},
                     {.op = Op::ConstI32, .dst = 4},
                     {.op = Op::ConstI32, .dst = 5},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 4, .b = 0},
                     {.op = Op::Br, .a = 6, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 2, .imm = 1},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 7, .a = 7, .imm = 13},
                     {.op = Op::ArrayLen, .dst = 8, .a = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 8},
                     {.op = Op::Xor, .mod = kit::test::mod(TypeKind::I32), .dst = 7, .a = 7, .b = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 5, .b = 7},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 4, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 5}}}};
      fn.members = {{.cls = "Scale", .field = ""}, {.cls = "Scale", .field = "factor"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "wide";
      fn.ret = Type::i64();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()}, {"x", Type::i64()},   {"i", Type::i32()},
                 {"s", Type::i64()}, {"c", Type::bool_()}, {"v", Type::i64()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::ConstI64, .dst = 3}, {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Mul, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 5, .a = 1, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 3, .a = 3, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 3}}}};
      fn.consts = {0, 3000000000};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "changing";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()}, {"x", Type::i32()}, {"o", Type::ref_class("Scale")},
                 {"i", Type::i32()}, {"s", Type::i32()}, {"c", Type::bool_()},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 2},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 2, .c = 1, .imm = 1},
                     {.op = Op::ConstI32, .dst = 3},
                     {.op = Op::ConstI32, .dst = 4},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 3, .b = 0},
                     {.op = Op::Br, .a = 5, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 2, .imm = 1},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 2, .c = 3, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 6},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 4}}}};
      fn.members = {{.cls = "Scale", .field = ""}, {.cls = "Scale", .field = "factor"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "conditional";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()}, {"x", Type::i32()},   {"a", Type::ref_array(Type::i32()).or_null()},
                 {"i", Type::i32()}, {"c", Type::bool_()}, {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstNull, .dst = 2},
                     {.op = Op::ConstI32, .dst = 3},
                     {.op = Op::ConstI32, .dst = 5},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 3, .b = 0},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 1, .b = 1},
                     {.op = Op::ArrayLen, .dst = 5, .a = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 5}}}};
    }
  });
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

TEST(ssa_successor_edges) {
  Function fn;
  auto& call = fn.calls.emplace_back();
  call.ok_block = call.err_block = 1;
  call.err_reg = 3;
  const Instr term{.op = Op::CallTry, .dst = 2, .imm = 0};
  std::vector<Reg> defs;
  for_each_successor(fn, term, [&](BlockId target, Reg def) {
    CHECK_EQ(target, 1);
    defs.push_back(def);
  });
  REQUIRE(defs.size() == 2);
  CHECK_EQ(defs[0], 2);
  CHECK_EQ(defs[1], 3);
}
