#include "jit/support.h"

TEST(jit_trap) {
  const auto kTrapSrc = [] {
    return kit::test::fixture([](Module& m) {
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "direct_trap";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"x", Type::i32()}, {"y", Type::i32()}};
        fn.blocks = {
            {"entry", {{.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 0}, {.op = Op::Jmp, .b = 1}}},
            {"boom", {{.op = Op::Trap}}}};
        fn.strings = {"direct boom"};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "leaf_trap";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"fail", Type::bool_()}, {"r", Type::i32()}};
        fn.blocks = {{"entry", {{.op = Op::Br, .a = 0, .b = 1, .c = 2}}},
                     {"boom", {{.op = Op::Trap}}},
                     {"ok", {{.op = Op::ConstI32, .dst = 1, .imm = 42}, {.op = Op::Ret, .a = 1}}}};
        fn.strings = {"leaf boom"};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "call_leaf";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"fail", Type::bool_()}, {"r", Type::i32()}};
        fn.blocks = {{"entry", {{.op = Op::Call, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
        fn.calls = {{.callee = "leaf_trap", .args = {0}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "callee_trap";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"fail", Type::bool_()}, {"r", Type::i32()}};
        fn.blocks = {{"entry", {{.op = Op::Br, .a = 0, .b = 1, .c = 2}}},
                     {"boom", {{.op = Op::Trap}}},
                     {"ok", {{.op = Op::ConstI32, .dst = 1, .imm = 7}, {.op = Op::Ret, .a = 1}}}};
        fn.strings = {"callee boom"};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "caller_inlined";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"fail", Type::bool_()}, {"s", Type::ref_string()}, {"r", Type::i32()}};
        fn.blocks = {
            {"entry",
             {{.op = Op::ConstStr, .dst = 1},
              {.op = Op::Call, .dst = 2},
              {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
              {.op = Op::Ret, .a = 2}}}};
        fn.calls = {{.callee = "callee_trap", .args = {0}}};
        fn.strings = {"caller msg"};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "callee_always_traps";
        fn.ret = Type::i32();
        fn.blocks = {{"entry", {{.op = Op::Trap}}}};
        fn.strings = {"always boom"};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "caller_always_traps";
        fn.ret = Type::i32();
        fn.regs = {{"r", Type::i32()}};
        fn.blocks = {{"entry", {{.op = Op::Call, .dst = 0}, {.op = Op::Ret, .a = 0}}}};
        fn.calls = {{.callee = "callee_always_traps", .args = {}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "const_br_trap";
        fn.ret = Type::i32();
        fn.regs = {{"c", Type::bool_()}, {"r", Type::i32()}};
        fn.blocks = {{"entry",
                      {{.op = Op::ConstI32, .dst = 1},
                       {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 1},
                       {.op = Op::ConstBool, .dst = 0},
                       {.op = Op::Br, .a = 0, .b = 1, .c = 2}}},
                     {"ok", {{.op = Op::ConstI32, .dst = 1, .imm = 1}, {.op = Op::Ret, .a = 1}}},
                     {"boom", {{.op = Op::Trap}}}};
        fn.strings = {"const br boom"};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "main";
        fn.ret = Type::i32();
        fn.num_params = 2;
        fn.regs = {{"which", Type::i32()}, {"fail", Type::bool_()}, {"c", Type::bool_()}, {"r", Type::i32()}};
        fn.blocks = {{"entry",
                      {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0},
                       {.op = Op::Br, .a = 2, .b = 1, .c = 2}}},
                     {"b0", {{.op = Op::Call, .dst = 3}, {.op = Op::Ret, .a = 3}}},
                     {"t1",
                      {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 1},
                       {.op = Op::Br, .a = 2, .b = 3, .c = 4}}},
                     {"b1", {{.op = Op::Call, .dst = 3, .imm = 1}, {.op = Op::Ret, .a = 3}}},
                     {"t2",
                      {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 2},
                       {.op = Op::Br, .a = 2, .b = 5, .c = 6}}},
                     {"b2", {{.op = Op::Call, .dst = 3, .imm = 2}, {.op = Op::Ret, .a = 3}}},
                     {"t3",
                      {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 3},
                       {.op = Op::Br, .a = 2, .b = 7, .c = 8}}},
                     {"b3", {{.op = Op::Call, .dst = 3, .imm = 3}, {.op = Op::Ret, .a = 3}}},
                     {"t4",
                      {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 4},
                       {.op = Op::Br, .a = 2, .b = 9, .c = 10}}},
                     {"b4", {{.op = Op::Call, .dst = 3, .imm = 4}, {.op = Op::Ret, .a = 3}}},
                     {"b5", {{.op = Op::Call, .dst = 3, .imm = 5}, {.op = Op::Ret, .a = 3}}}};
        fn.calls = {{.callee = "direct_trap", .args = {0}},        {.callee = "leaf_trap", .args = {1}},
                    {.callee = "call_leaf", .args = {1}},          {.callee = "caller_inlined", .args = {1}},
                    {.callee = "caller_always_traps", .args = {}}, {.callee = "const_br_trap", .args = {}}};
      }
    });
  };
  Module m = kTrapSrc();
  m.entry = "main";

  // 1 & 2: Direct trap and leaf_no_frame trap (plus caller -> leaf_no_frame).
  {
    Vm vm(m);
    std::string out;
    vm.capture_output = &out;
    auto r0 = vm.call("direct_trap", std::vector{Value::of_i32(12)});
    REQUIRE(!r0.has_value());
    CHECK_EQ(out, "12\n");
    CHECK_EQ(r0.error(), "direct boom\n  at direct_trap (block 'boom')");

    auto ok = vm.call("leaf_trap", std::vector{Value::of_bool(false)});
    REQUIRE(ok.has_value());
    CHECK_EQ(ok->as_i32(), 42);

    auto r1 = vm.call("leaf_trap", std::vector{Value::of_bool(true)});
    REQUIRE(!r1.has_value());
    CHECK_EQ(r1.error(), "leaf boom\n  at leaf_trap (block 'boom')");

    auto r2 = vm.call("call_leaf", std::vector{Value::of_bool(true)});
    REQUIRE(!r2.has_value());
    CHECK_EQ(r2.error(), "leaf boom\n  at leaf_trap (block 'boom')\n  at call_leaf (block 'entry')");
  }

  // 3: Inlined callee with string-table remapping, and Trap-only callee (both ssa=false and ssa=true).
  for (bool use_ssa : {false, true}) {
    JitOptions o;
    o.tier_calls = 0;
    o.t1_calls = 1;
    o.inlining = true;
    o.ssa = use_ssa;
    Vm vm(m, {}, o);
    // Warm up caller_inlined through tier 0 -> tier 1 -> tier 2 (inlined).
    for (int i = 0; i < 2; ++i) {
      auto r = vm.call("caller_inlined", std::vector{Value::of_bool(false)});
      REQUIRE(r.has_value());
      CHECK_EQ(r->as_i32(), 8);
    }
    CHECK(vm.jit().stats().inlined > 0);
    if (use_ssa) CHECK(vm.jit().stats().ssa_views > 0);
    auto r = vm.call("caller_inlined", std::vector{Value::of_bool(true)});
    REQUIRE(!r.has_value());
    CHECK_EQ(r.error(), "callee boom\n  at callee_trap (block 'boom')\n  at caller_inlined (block 'entry')");

    // Also promote caller_always_traps (callee has no `ret`, only `trap`).
    for (int i = 0; i < 3; ++i) {
      auto rt = vm.call("caller_always_traps", {});
      REQUIRE(!rt.has_value());
      CHECK_EQ(rt.error(),
               "always boom\n  at callee_always_traps (block 'entry')\n  at caller_always_traps (block 'entry')");
    }
  }

  // 4: SSA unit verification (Trap is never dead-code-eliminated) and SSA-view JIT execution.
  for (std::string_view name : {"leaf_trap", "direct_trap", "const_br_trap"}) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    bool found_live_trap = false;
    for (const SsaBlock& blk : ssa->blocks) {
      if (!blk.reachable) continue;
      for (const SsaInstr& si : blk.instrs) {
        if (!si.dead && si.in.op == Op::Trap) found_live_trap = true;
      }
    }
    CHECK(found_live_trap);
  }
  {
    JitOptions o;
    o.tier_calls = 0;
    o.t1_calls = 1;
    o.inlining = false;
    o.ssa = true;
    Vm vm(m, {}, o);
    std::string out;
    vm.capture_output = &out;
    for (int i = 0; i < 3; ++i) {
      auto r = vm.call("const_br_trap", {});
      REQUIRE(!r.has_value());
      CHECK_EQ(r.error(), "const br boom\n  at const_br_trap (block 'boom')");
    }
    CHECK_EQ(out, "0\n0\n0\n");
    CHECK(vm.jit().stats().ssa_views > 0);
  }

  // 5: Precompiled code in a fresh VM (relocated Pc / Body / Helper).
  {
    std::vector<uint8_t> code;
    {
      Vm builder(m);
      code = builder.jit().precompile();
    }
    JitOptions o;
    o.precompiled = code;
    Vm vm(m, {}, o);

    std::string out;
    vm.capture_output = &out;
    auto r0 = vm.call("direct_trap", std::vector{Value::of_i32(99)});
    REQUIRE(!r0.has_value());
    CHECK_EQ(out, "99\n");
    CHECK_EQ(r0.error(), "direct boom\n  at direct_trap (block 'boom')");

    auto r1 = vm.call("leaf_trap", std::vector{Value::of_bool(true)});
    REQUIRE(!r1.has_value());
    CHECK_EQ(r1.error(), "leaf boom\n  at leaf_trap (block 'boom')");

    auto r2 = vm.call("call_leaf", std::vector{Value::of_bool(true)});
    REQUIRE(!r2.has_value());
    CHECK_EQ(r2.error(), "leaf boom\n  at leaf_trap (block 'boom')\n  at call_leaf (block 'entry')");

    auto r3 = vm.call("caller_inlined", std::vector{Value::of_bool(true)});
    REQUIRE(!r3.has_value());
    CHECK_EQ(r3.error(), "callee boom\n  at callee_trap (block 'boom')\n  at caller_inlined (block 'entry')");

    auto r4 = vm.call("caller_always_traps", {});
    REQUIRE(!r4.has_value());
    CHECK_EQ(r4.error(),
             "always boom\n  at callee_always_traps (block 'entry')\n  at caller_always_traps (block 'entry')");

    if (Vm(m).heap().stress()) {
      CHECK_EQ(vm.jit().stats().precompiled, 0u);
    } else {
      CHECK(vm.jit().stats().precompiled > 0);
      CHECK_EQ(vm.jit().stats().compiled, 0u);
    }
  }
}
