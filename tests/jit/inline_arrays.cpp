#include "jit/support.h"

// Classes with a trailing inline array (`new.inline`, `field.array.*`): every tier computes the same results and
// raises the same traps, and the loops that stay in range lose their bounds checks.
namespace {

const auto kModule = [] {
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Buf",
                         .fields = {{"tag", Type::i64()},
                                    {.name = "data", .type = Type::ref_array(Type::i32()), .inline_array = true}}});
    m.classes.push_back({.name = "Bytes",
                         .fields = {{.name = "data",
                                     .type = Type::ref_array(Type::u8(), ArrayKind::Immutable),
                                     .readonly = true,
                                     .inline_array = true}}});
    m.classes.push_back(
        {.name = "Doubles",
         .fields = {{"n", Type::i32()}, {.name = "data", .type = Type::ref_array(Type::f64()), .inline_array = true}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "make";
      fn.ret = Type::ref_class("Buf");
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"b", Type::ref_class("Buf")},
                 {"i", Type::i32()},
                 {"c", Type::bool_()},
                 {"t", Type::i64()}};
      fn.blocks = {{"entry",
                    {{.op = Op::NewInline, .dst = 1, .a = 0},
                     {.op = Op::ConstI64, .dst = 4},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I64), .a = 1, .c = 4},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::FieldArrayStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .b = 2, .c = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "Buf", .field = "tag"}};
      fn.consts = {7};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "for_sum";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"b", Type::ref_class("Buf")}, {"s", Type::i32()}, {"i", Type::i32()}, {"n", Type::i32()},
                 {"c", Type::bool_()},          {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::FieldArrayLen, .dst = 3, .a = 0},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::FieldArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "le_sum";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"b", Type::ref_class("Buf")}, {"s", Type::i32()}, {"i", Type::i32()}, {"n", Type::i32()},
                 {"c", Type::bool_()},          {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::FieldArrayLen, .dst = 3, .a = 0},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Le, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 3},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::FieldArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 1, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "at";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"b", Type::ref_class("Buf")}, {"i", Type::i32()}, {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::FieldArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1},
                     {.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "bytes";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"b", Type::ref_class("Bytes")},
                 {"i", Type::i32()}, {"c", Type::bool_()},
                 {"v", Type::u8()},  {"w", Type::i32()},
                 {"s", Type::i32()}, {"len", Type::i32()}};
      fn.blocks = {
          {"entry", {{.op = Op::NewInline, .dst = 1, .a = 0}, {.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 0},
            {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
          {"body",
           {{.op = Op::I32ToU8, .dst = 4, .a = 2},
            {.op = Op::FieldArrayStore, .mod = kit::test::mod(TypeKind::U8), .a = 1, .b = 2, .c = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"sum",
           {{.op = Op::ConstI32, .dst = 6},
            {.op = Op::ConstI32, .dst = 2},
            {.op = Op::FieldArrayLen, .dst = 7, .a = 1},
            {.op = Op::Jmp, .b = 4}}},
          {"head2",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 7},
            {.op = Op::Br, .a = 3, .b = 5, .c = 6}}},
          {"body2",
           {{.op = Op::FieldArrayLoad, .mod = kit::test::mod(TypeKind::U8), .dst = 5, .a = 1, .b = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 5},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
            {.op = Op::Jmp, .b = 4}}},
          {"done",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 7}, {.op = Op::Ret, .a = 6}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "doubles";
      fn.ret = Type::f64();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},  {"d", Type::ref_class("Doubles")},
                 {"i", Type::i32()},  {"c", Type::bool_()},
                 {"x", Type::f64()},  {"s", Type::f64()},
                 {"len", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::NewInline, .dst = 1, .a = 0},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .c = 0},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::ConstF64, .dst = 5},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::FieldArrayLen, .dst = 6, .a = 1},
                     {.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 6},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::I32ToF64, .dst = 4, .a = 2},
                     {.op = Op::FieldArrayStore, .mod = kit::test::mod(TypeKind::F64), .a = 1, .b = 2, .c = 4},
                     {.op = Op::FieldArrayLoad, .mod = kit::test::mod(TypeKind::F64), .dst = 4, .a = 1, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::F64), .dst = 5, .a = 5, .b = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 5}}}};
      fn.members = {{.cls = "Doubles", .field = "n"}};
      fn.consts = {0};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "churn";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {
          {"rounds", Type::i32()},       {"n", Type::i32()}, {"i", Type::i32()},   {"c", Type::bool_()},
          {"b", Type::ref_class("Buf")}, {"r", Type::i32()}, {"acc", Type::i32()}, {"last", Type::ref_class("Buf")}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 2},
                     {.op = Op::ConstI32, .dst = 6},
                     {.op = Op::Call, .dst = 7},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Call, .dst = 4, .imm = 1},
                     {.op = Op::Call, .dst = 5, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done",
                    {{.op = Op::Call, .dst = 5, .imm = 3},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 6, .b = 5},
                     {.op = Op::Ret, .a = 6}}}};
      fn.calls = {{.callee = "make", .args = {1}},
                  {.callee = "make", .args = {1}},
                  {.callee = "for_sum", .args = {4}},
                  {.callee = "for_sum", .args = {7}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "run";
      fn.ret = Type::i32();
      fn.num_params = 3;
      fn.regs = {{"which", Type::i32()}, {"n", Type::i32()},   {"x", Type::i32()}, {"b", Type::ref_class("Buf")},
                 {"r", Type::i32()},     {"c", Type::bool_()}, {"f", Type::f64()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Call, .dst = 3},
            {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 0},
            {.op = Op::Br, .a = 5, .b = 1, .c = 2}}},
          {"c0", {{.op = Op::Call, .dst = 4, .imm = 1}, {.op = Op::Ret, .a = 4}}},
          {"t1",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 0, .imm = 1},
            {.op = Op::Br, .a = 5, .b = 3, .c = 4}}},
          {"c1", {{.op = Op::Call, .dst = 4, .imm = 2}, {.op = Op::Ret, .a = 4}}},
          {"t2",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 0, .imm = 2},
            {.op = Op::Br, .a = 5, .b = 5, .c = 6}}},
          {"c2", {{.op = Op::Call, .dst = 4, .imm = 3}, {.op = Op::Ret, .a = 4}}},
          {"t3",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 0, .imm = 3},
            {.op = Op::Br, .a = 5, .b = 7, .c = 8}}},
          {"c3", {{.op = Op::Call, .dst = 4, .imm = 4}, {.op = Op::Ret, .a = 4}}},
          {"t4",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 0, .imm = 4},
            {.op = Op::Br, .a = 5, .b = 9, .c = 10}}},
          {"c4",
           {{.op = Op::Call, .dst = 6, .imm = 5}, {.op = Op::F64ToI32, .dst = 4, .a = 6}, {.op = Op::Ret, .a = 4}}},
          {"t5", {{.op = Op::Call, .dst = 4, .imm = 6}, {.op = Op::Ret, .a = 4}}}};
      fn.calls = {{.callee = "make", .args = {1}},    {.callee = "for_sum", .args = {3}},
                  {.callee = "le_sum", .args = {3}},  {.callee = "at", .args = {3, 2}},
                  {.callee = "bytes", .args = {1}},   {.callee = "doubles", .args = {1}},
                  {.callee = "churn", .args = {2, 1}}};
    }
  });
};

}  // namespace

TEST(jit_inline_arrays) {
  Module m = kModule();
  for (int which = 0; which <= 5; ++which) {
    for (int n : {0, 1, 5, 40}) {
      for (int x : {-1, 0, 2, 4, 5, 39, 40, 200}) {
        std::vector<Value> args{Value::of_i32(which), Value::of_i32(n), Value::of_i32(x)};
        const std::vector<Outcome> base = run_all(m, "run", args, {}, {});
        struct Thresholds {
          uint32_t calls, loops, t1_calls, t1_loops;
        };
        for (auto [calls, loops, t1_calls, t1_loops] :
             {Thresholds{0, 0, 0, 0}, {1, 2, 1, 2}, {0, 3, 4000, 4000}, {3, 5, 6, 9}}) {
          for (bool inlining : {true, false}) {
            JitOptions o;
            o.tier_calls = calls;
            o.tier_loops = loops;
            o.t1_calls = t1_calls;
            o.t1_loops = t1_loops;
            o.ssa = true;
            o.inlining = inlining;
            const std::vector<Outcome> got = run_all(m, "run", args, o, {}, nullptr);
            for (std::size_t i = 0; i < base.size(); ++i) {
              if (got[i].show() != base[i].show()) {
                std::println(stderr, "  run({}, {}, {}) tier {}/{}/{}/{} inlining {}:\n  base: {}\n  got:  {}", which,
                             n, x, calls, loops, t1_calls, t1_loops, inlining, base[i].show(), got[i].show());
                CHECK(false);
              }
            }
          }
        }
      }
    }
  }

  // Known answers (the first tier-0 outcome is the reference above; these pin it down).
  auto run1 = [&](int which, int n, int x) {
    auto all = run_all(m, "run", {Value::of_i32(which), Value::of_i32(n), Value::of_i32(x)}, {}, {});
    return all[0];
  };
  CHECK_EQ(run1(0, 5, 0).show(), run1(0, 5, 1).show());  // the sum of 0..4 whatever x is
  CHECK(run1(0, 5, 0).ok);
  CHECK(!run1(1, 5, 0).ok);  // index n is out of bounds
  CHECK(!run1(2, 5, 5).ok);
  CHECK(!run1(2, 5, -1).ok);
  CHECK(run1(2, 5, 4).ok);
  CHECK(run1(5, 40, 200).ok);  // 200 objects of 40 ints: scavenges between the allocations

  // The loop over the length loses its checks; the one that runs one past the end keeps its bounds check.
  auto count = [&](std::string_view name) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    const uint32_t n = elide_checks(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    return n;
  };
  CHECK_EQ(count("for_sum"), 2u);  // null and bounds
  CHECK_EQ(count("le_sum"), 1u);   // only the null check
  CHECK_EQ(count("at"), 0u);
}
