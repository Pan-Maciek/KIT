#include "jit/support.h"

TEST(jit_switch) {
  const auto kSwitchSrc = [] {
    return kit::test::fixture([](Module& m) {
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "dense";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}};
        fn.blocks = {{"entry", {{.op = Op::Switch, .a = 0}}},
                     {"m2", {{.op = Op::ConstI32, .dst = 1, .imm = 100}, {.op = Op::Ret, .a = 1}}},
                     {"m1", {{.op = Op::ConstI32, .dst = 1, .imm = 200}, {.op = Op::Ret, .a = 1}}},
                     {"z", {{.op = Op::ConstI32, .dst = 1, .imm = 300}, {.op = Op::Ret, .a = 1}}},
                     {"p1", {{.op = Op::ConstI32, .dst = 1, .imm = 400}, {.op = Op::Ret, .a = 1}}},
                     {"p2", {{.op = Op::ConstI32, .dst = 1, .imm = 500}, {.op = Op::Ret, .a = 1}}},
                     {"p4", {{.op = Op::ConstI32, .dst = 1, .imm = 600}, {.op = Op::Ret, .a = 1}}},
                     {"def", {{.op = Op::ConstI32, .dst = 1, .imm = -99}, {.op = Op::Ret, .a = 1}}}};
        fn.switches = {{.default_block = 7,
                        .cases = {{.value = -2, .target = 1},
                                  {.value = -1, .target = 2},
                                  {.target = 3},
                                  {.value = 1, .target = 4},
                                  {.value = 2, .target = 5},
                                  {.value = 4, .target = 6}}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "sparse";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}};
        fn.blocks = {{"entry", {{.op = Op::Switch, .a = 0}}},
                     {"min", {{.op = Op::ConstI32, .dst = 1, .imm = 1}, {.op = Op::Ret, .a = 1}}},
                     {"neg", {{.op = Op::ConstI32, .dst = 1, .imm = 2}, {.op = Op::Ret, .a = 1}}},
                     {"zero", {{.op = Op::ConstI32, .dst = 1, .imm = 3}, {.op = Op::Ret, .a = 1}}},
                     {"mid", {{.op = Op::ConstI32, .dst = 1, .imm = 4}, {.op = Op::Ret, .a = 1}}},
                     {"pos", {{.op = Op::ConstI32, .dst = 1, .imm = 5}, {.op = Op::Ret, .a = 1}}},
                     {"max", {{.op = Op::ConstI32, .dst = 1, .imm = 6}, {.op = Op::Ret, .a = 1}}},
                     {"def", {{.op = Op::ConstI32, .dst = 1, .imm = -1}, {.op = Op::Ret, .a = 1}}}};
        fn.switches = {{.default_block = 7,
                        .cases = {{.value = -2147483648, .target = 1},
                                  {.value = -100000, .target = 2},
                                  {.target = 3},
                                  {.value = 42, .target = 4},
                                  {.value = 100000, .target = 5},
                                  {.value = 2147483647, .target = 6}}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "empty_sw";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}};
        fn.blocks = {
            {"entry", {{.op = Op::Switch, .a = 0}}},
            {"def",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 7},
              {.op = Op::Ret, .a = 1}}}};
        fn.switches = {{.default_block = 1, .cases = {}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "narrow";
        fn.ret = Type::i32();
        fn.num_params = 4;
        fn.regs = {{"a", Type::i8()},   {"b", Type::u8()},   {"c", Type::char_()}, {"d", Type::u32()},
                   {"r1", Type::i32()}, {"r2", Type::i32()}, {"r3", Type::i32()},  {"r4", Type::i32()}};
        fn.blocks = {{"entry", {{.op = Op::Switch, .a = 0}}},
                     {"a_neg", {{.op = Op::ConstI32, .dst = 4, .imm = 1}, {.op = Op::Jmp, .b = 4}}},
                     {"a_pos", {{.op = Op::ConstI32, .dst = 4, .imm = 2}, {.op = Op::Jmp, .b = 4}}},
                     {"d1", {{.op = Op::ConstI32, .dst = 4, .imm = 3}, {.op = Op::Jmp, .b = 4}}},
                     {"s2", {{.op = Op::Switch, .a = 1, .imm = 1}}},
                     {"b_max", {{.op = Op::ConstI32, .dst = 5, .imm = 10}, {.op = Op::Jmp, .b = 8}}},
                     {"b_zero", {{.op = Op::ConstI32, .dst = 5, .imm = 20}, {.op = Op::Jmp, .b = 8}}},
                     {"d2", {{.op = Op::ConstI32, .dst = 5, .imm = 30}, {.op = Op::Jmp, .b = 8}}},
                     {"s3", {{.op = Op::Switch, .a = 2, .imm = 2}}},
                     {"c_a", {{.op = Op::ConstI32, .dst = 6, .imm = 100}, {.op = Op::Jmp, .b = 12}}},
                     {"c_la", {{.op = Op::ConstI32, .dst = 6, .imm = 200}, {.op = Op::Jmp, .b = 12}}},
                     {"d3", {{.op = Op::ConstI32, .dst = 6, .imm = 300}, {.op = Op::Jmp, .b = 12}}},
                     {"s4", {{.op = Op::Switch, .a = 3, .imm = 3}}},
                     {"u_max", {{.op = Op::ConstI32, .dst = 7, .imm = 1000}, {.op = Op::Jmp, .b = 16}}},
                     {"u_zero", {{.op = Op::ConstI32, .dst = 7, .imm = 2000}, {.op = Op::Jmp, .b = 16}}},
                     {"d4", {{.op = Op::ConstI32, .dst = 7, .imm = 3000}, {.op = Op::Jmp, .b = 16}}},
                     {"done",
                      {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 5},
                       {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 6},
                       {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 7},
                       {.op = Op::Ret, .a = 4}}}};
        fn.switches = {{.default_block = 3, .cases = {{.value = -1, .target = 1}, {.value = 10, .target = 2}}},
                       {.default_block = 7, .cases = {{.value = 255, .target = 5}, {.target = 6}}},
                       {.default_block = 11, .cases = {{.value = 65, .target = 9}, {.value = 97, .target = 10}}},
                       {.default_block = 15, .cases = {{.value = -1, .target = 13}, {.target = 14}}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "shared_phis";
        fn.ret = Type::i32();
        fn.num_params = 2;
        fn.regs = {{"x", Type::i32()}, {"y", Type::i32()}, {"v", Type::i32()}, {"w", Type::i32()}};
        fn.blocks = {
            {"entry",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 5},
              {.op = Op::ConstI32, .dst = 3, .imm = 2},
              {.op = Op::Switch, .a = 0}}},
            {"arm1",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 10},
              {.op = Op::ConstI32, .dst = 3, .imm = 1},
              {.op = Op::Jmp, .b = 5}}},
            {"arm3",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 30},
              {.op = Op::ConstI32, .dst = 3, .imm = 3},
              {.op = Op::Jmp, .b = 4}}},
            {"def",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 99},
              {.op = Op::ConstI32, .dst = 3, .imm = 9},
              {.op = Op::Jmp, .b = 5}}},
            {"join_a",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
              {.op = Op::Jmp, .b = 6}}},
            {"join_b",
             {{.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
              {.op = Op::Jmp, .b = 6}}},
            {"exit", {{.op = Op::Ret, .a = 2}}}};
        fn.switches = {{.default_block = 3,
                        .cases = {{.target = 4},
                                  {.value = 1, .target = 1},
                                  {.value = 2, .target = 4},
                                  {.value = 3, .target = 2},
                                  {.value = 4, .target = 5},
                                  {.value = 5, .target = 5}}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "id_i32";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"v", Type::i32()}};
        fn.blocks = {{"entry", {{.op = Op::Ret, .a = 0}}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "shared_phis_live";
        fn.ret = Type::i32();
        fn.num_params = 2;
        fn.regs = {{"x", Type::i32()}, {"y", Type::i32()}, {"a", Type::i32()}, {"b", Type::i32()}};
        fn.blocks = {
            {"entry",
             {{.op = Op::Call, .dst = 2},
              {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
              {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1, .imm = 2},
              {.op = Op::Switch, .a = 0}}},
            {"arm1",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 100},
              {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 10},
              {.op = Op::Jmp, .b = 3}}},
            {"arm2",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 200},
              {.op = Op::Jmp, .b = 3}}},
            {"join",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 2, .b = 3},
              {.op = Op::Ret, .a = 2}}}};
        fn.calls = {{.callee = "id_i32", .args = {1}}};
        fn.switches = {
            {.default_block = 3,
             .cases = {
                 {.target = 3}, {.value = 1, .target = 1}, {.value = 2, .target = 2}, {.value = 3, .target = 3}}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "fold_const_switch";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"y", Type::i32()}, {"c1", Type::i32()}, {"k", Type::i32()}, {"r", Type::i32()}};
        fn.blocks = {
            {"entry",
             {{.op = Op::ConstI32, .dst = 1, .imm = 1},
              {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 1, .imm = 2},
              {.op = Op::Switch, .a = 2}}},
            {"b0",
             {{.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 0},
              {.op = Op::Jmp, .b = 5}}},
            {"b3",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 0, .imm = 42},
              {.op = Op::Jmp, .b = 5}}},
            {"b5",
             {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 0, .imm = 1},
              {.op = Op::Jmp, .b = 5}}},
            {"def", {{.op = Op::ConstI32, .dst = 3}, {.op = Op::Jmp, .b = 5}}},
            {"join", {{.op = Op::Ret, .a = 3}}}};
        fn.switches = {
            {.default_block = 4, .cases = {{.target = 1}, {.value = 3, .target = 2}, {.value = 5, .target = 3}}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "fold_const_default";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"y", Type::i32()}, {"k", Type::i32()}, {"r", Type::i32()}};
        fn.blocks = {
            {"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 99}, {.op = Op::Switch, .a = 1}}},
            {"b0", {{.op = Op::ConstI32, .dst = 2, .imm = 10}, {.op = Op::Jmp, .b = 4}}},
            {"b1", {{.op = Op::ConstI32, .dst = 2, .imm = 20}, {.op = Op::Jmp, .b = 4}}},
            {"def",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0, .imm = 7},
              {.op = Op::Jmp, .b = 4}}},
            {"join", {{.op = Op::Ret, .a = 2}}}};
        fn.switches = {{.default_block = 3, .cases = {{.target = 1}, {.value = 1, .target = 2}}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "callee_sw";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}};
        fn.blocks = {{"entry", {{.op = Op::Switch, .a = 0}}},
                     {"a", {{.op = Op::ConstI32, .dst = 1, .imm = 1}, {.op = Op::Ret, .a = 1}}},
                     {"b", {{.op = Op::ConstI32, .dst = 1, .imm = 2}, {.op = Op::Ret, .a = 1}}},
                     {"c", {{.op = Op::ConstI32, .dst = 1, .imm = 3}, {.op = Op::Ret, .a = 1}}},
                     {"d", {{.op = Op::ConstI32, .dst = 1, .imm = 4}, {.op = Op::Ret, .a = 1}}},
                     {"def", {{.op = Op::ConstI32, .dst = 1, .imm = -1}, {.op = Op::Ret, .a = 1}}}};
        fn.switches = {{.default_block = 5,
                        .cases = {{.value = 10, .target = 1},
                                  {.value = 20, .target = 2},
                                  {.value = 30, .target = 3},
                                  {.value = 40, .target = 4}}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "caller_sw";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}};
        fn.blocks = {
            {"entry",
             {{.op = Op::Call, .dst = 1},
              {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 100},
              {.op = Op::Ret, .a = 1}}}};
        fn.calls = {{.callee = "callee_sw", .args = {0}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "loop_sw";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {
            {"n", Type::i32()}, {"i", Type::i32()}, {"acc", Type::i32()}, {"m", Type::i32()}, {"c", Type::bool_()}};
        fn.blocks = {
            {"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 1}}},
            {"head",
             {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 1, .b = 0},
              {.op = Op::Br, .a = 4, .b = 2, .c = 9}}},
            {"body",
             {{.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1, .imm = 5},
              {.op = Op::Switch, .a = 3}}},
            {"c0",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
              {.op = Op::Jmp, .b = 8}}},
            {"c1",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 2},
              {.op = Op::Jmp, .b = 8}}},
            {"c2",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 3},
              {.op = Op::Jmp, .b = 8}}},
            {"c3",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 4},
              {.op = Op::Jmp, .b = 8}}},
            {"c_def",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 5},
              {.op = Op::Jmp, .b = 8}}},
            {"step",
             {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
              {.op = Op::Jmp, .b = 1}}},
            {"done", {{.op = Op::Ret, .a = 2}}}};
        fn.switches = {
            {.default_block = 7,
             .cases = {
                 {.target = 3}, {.value = 1, .target = 4}, {.value = 2, .target = 5}, {.value = 3, .target = 6}}}};
      }
      {
        auto& fn = m.functions.emplace_back();
        fn.name = "main";
        fn.ret = Type::i32();
        fn.num_params = 1;
        fn.regs = {{"x", Type::i32()}, {"a", Type::i32()}, {"b", Type::i32()}};
        fn.blocks = {{"entry",
                      {{.op = Op::Call, .dst = 1},
                       {.op = Op::Call, .dst = 2, .imm = 1},
                       {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 2},
                       {.op = Op::Ret, .a = 1}}}};
        fn.calls = {{.callee = "dense", .args = {0}}, {.callee = "sparse", .args = {0}}};
      }
    });
  };

  Module m = kSwitchSrc();

  // Run at baseline, SSA+inlining+pinning (T2/T3), and tier-up.
  auto check_vm = [&](const JitOptions& opts) {
    Vm vm(m, {}, opts);
    auto call1 = [&](std::string_view name, Value a) { return vm.call(name, std::vector{a}); };
    auto call2 = [&](std::string_view name, Value a, Value b) { return vm.call(name, std::vector{a, b}); };
    // Dense switch.
    CHECK_EQ(call1("dense", Value::of_i32(-3))->as_i32(), -99);
    CHECK_EQ(call1("dense", Value::of_i32(-2))->as_i32(), 100);
    CHECK_EQ(call1("dense", Value::of_i32(-1))->as_i32(), 200);
    CHECK_EQ(call1("dense", Value::of_i32(0))->as_i32(), 300);
    CHECK_EQ(call1("dense", Value::of_i32(1))->as_i32(), 400);
    CHECK_EQ(call1("dense", Value::of_i32(2))->as_i32(), 500);
    CHECK_EQ(call1("dense", Value::of_i32(3))->as_i32(), -99);
    CHECK_EQ(call1("dense", Value::of_i32(4))->as_i32(), 600);
    CHECK_EQ(call1("dense", Value::of_i32(5))->as_i32(), -99);
    CHECK_EQ(call1("dense", Value::of_i32(std::numeric_limits<int32_t>::min()))->as_i32(), -99);
    CHECK_EQ(call1("dense", Value::of_i32(std::numeric_limits<int32_t>::max()))->as_i32(), -99);

    // Sparse switch with INT32_MIN / INT32_MAX.
    CHECK_EQ(call1("sparse", Value::of_i32(std::numeric_limits<int32_t>::min()))->as_i32(), 1);
    CHECK_EQ(call1("sparse", Value::of_i32(-100000))->as_i32(), 2);
    CHECK_EQ(call1("sparse", Value::of_i32(0))->as_i32(), 3);
    CHECK_EQ(call1("sparse", Value::of_i32(42))->as_i32(), 4);
    CHECK_EQ(call1("sparse", Value::of_i32(100000))->as_i32(), 5);
    CHECK_EQ(call1("sparse", Value::of_i32(std::numeric_limits<int32_t>::max()))->as_i32(), 6);
    CHECK_EQ(call1("sparse", Value::of_i32(-1))->as_i32(), -1);
    CHECK_EQ(call1("sparse", Value::of_i32(41))->as_i32(), -1);

    // Empty switch.
    CHECK_EQ(call1("empty_sw", Value::of_i32(35))->as_i32(), 42);

    // Narrow / unsigned / char scrutinees.
    CHECK_EQ(vm.call("narrow", std::vector<Value>{Value{Type::i8(), static_cast<uint64_t>(static_cast<int32_t>(-1))},
                                                  Value{Type::u8(), 255}, Value{Type::char_(), 65},
                                                  Value{Type::u32(), 0xFFFFFFFFu}})
                 ->as_i32(),
             1 + 10 + 100 + 1000);
    CHECK_EQ(vm.call("narrow", std::vector<Value>{Value{Type::i8(), 10}, Value{Type::u8(), 0}, Value{Type::char_(), 97},
                                                  Value{Type::u32(), 0}})
                 ->as_i32(),
             2 + 20 + 200 + 2000);
    CHECK_EQ(vm.call("narrow", std::vector<Value>{Value{Type::i8(), 5}, Value{Type::u8(), 1}, Value{Type::char_(), 66},
                                                  Value{Type::u32(), 7}})
                 ->as_i32(),
             3 + 30 + 300 + 3000);

    // Shared target phis / critical edges.
    CHECK_EQ(call2("shared_phis", Value::of_i32(0), Value::of_i32(5))->as_i32(), 12);
    CHECK_EQ(call2("shared_phis", Value::of_i32(1), Value::of_i32(5))->as_i32(), 15);
    CHECK_EQ(call2("shared_phis", Value::of_i32(2), Value::of_i32(5))->as_i32(), 12);
    CHECK_EQ(call2("shared_phis", Value::of_i32(3), Value::of_i32(5))->as_i32(), 38);
    CHECK_EQ(call2("shared_phis", Value::of_i32(4), Value::of_i32(5))->as_i32(), 20);
    CHECK_EQ(call2("shared_phis", Value::of_i32(99), Value::of_i32(5))->as_i32(), 936);

    CHECK_EQ(call2("shared_phis_live", Value::of_i32(0), Value::of_i32(10))->as_i32(), 11 + 20);
    CHECK_EQ(call2("shared_phis_live", Value::of_i32(1), Value::of_i32(10))->as_i32(), 111 + 30);
    CHECK_EQ(call2("shared_phis_live", Value::of_i32(2), Value::of_i32(10))->as_i32(), 211 + 20);
    CHECK_EQ(call2("shared_phis_live", Value::of_i32(3), Value::of_i32(10))->as_i32(), 11 + 20);
    CHECK_EQ(call2("shared_phis_live", Value::of_i32(9), Value::of_i32(10))->as_i32(), 11 + 20);

    // Constant-folded switches.
    CHECK_EQ(call1("fold_const_switch", Value::of_i32(8))->as_i32(), 50);
    CHECK_EQ(call1("fold_const_default", Value::of_i32(8))->as_i32(), 15);

    // Inlining a callee with switch.
    CHECK_EQ(call1("caller_sw", Value::of_i32(20))->as_i32(), 102);
    CHECK_EQ(call1("caller_sw", Value::of_i32(99))->as_i32(), 99);

    // Loop + switch (tier-up & OSR).
    for (int r = 0; r < 4; ++r) CHECK_EQ(call1("loop_sw", Value::of_i32(100))->as_i32(), 20 * (1 + 2 + 3 + 4 + 5));
  };

  check_vm({});  // default tiering
  {
    JitOptions tier_fast;
    tier_fast.tier_calls = 1;
    tier_fast.tier_loops = 5;
    tier_fast.t1_calls = 2;
    tier_fast.t1_loops = 10;
    tier_fast.inlining = true;
    tier_fast.ssa = true;
    tier_fast.pin_loops = true;
    check_vm(tier_fast);
  }

  // Verify SSA constant folding directly folds switch to jmp and prunes unreachable blocks.
  for (std::string_view name : {"fold_const_switch", "fold_const_default"}) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    CHECK_EQ(ssa->blocks[0].instrs.back().in.op, Op::Jmp);
    std::size_t reachable = 0;
    for (const SsaBlock& b : ssa->blocks) reachable += b.reachable;
    CHECK_EQ(reachable, 3u);  // entry, taken arm, join
  }

  // Verify ssa_view runs on shared_phis_live (critical edge splitting).
  {
    // Trigger ssa_view on shared_phis_live via tier-up (inlining=false so shared_phis_live keeps its call & frame).
    JitOptions o;
    o.tier_calls = 0;
    o.t1_calls = 1;
    o.inlining = false;
    o.ssa = true;
    Vm vm2(m, {}, o);
    for (int i = 0; i < 4; ++i)
      CHECK_EQ(vm2.call("shared_phis_live", std::vector{Value::of_i32(i % 4), Value::of_i32(7)})->as_i32(),
               i % 4 == 1   ? 8 + 100 + 14 + 10
               : i % 4 == 2 ? 8 + 200 + 14
                            : 8 + 14);
    CHECK(vm2.jit().stats().ssa_views > 0);
  }

  // Precompiled code test (position-independent jump tables & binary search).
  {
    std::vector<uint8_t> code;
    {
      Vm builder(m);
      code = builder.jit().precompile();
    }
    JitOptions o;
    o.precompiled = code;
    Vm vm(m, {}, o);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(-2)})->as_i32(), 100 - 1);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(0)})->as_i32(), 300 + 3);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(4)})->as_i32(), 600 - 1);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(42)})->as_i32(), -99 + 4);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(std::numeric_limits<int32_t>::min())})->as_i32(), -99 + 1);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(std::numeric_limits<int32_t>::max())})->as_i32(), -99 + 6);
    if (!vm.heap().stress()) CHECK_EQ(vm.jit().stats().compiled, 0u);
  }
}
