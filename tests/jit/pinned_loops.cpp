#include "compiler/support.h"
#include "jit/support.h"

// Tier 2/3 code keeps the hottest integer registers of a loop in machine registers (docs/internals/jit.md,
// "Loop registers"): results, errors inside the loop and the values after it do not change.
const auto kPinned = [] {
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Acc", .fields = {{"n", Type::i32()}, {"w", Type::i64()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "make";
      fn.ret = Type::ref_array(Type::i32());
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"a", Type::ref_array(Type::i32())},
                 {"i", Type::i32()},
                 {"c", Type::bool_()},
                 {"t", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0},
                     {.op = Op::ConstI32, .dst = 2},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 2, .imm = 7},
                     {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I32), .a = 1, .b = 2, .c = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "sum";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"k", Type::i32()},
                 {"i", Type::i32()},
                 {"s", Type::i32()},
                 {"c", Type::bool_()},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::ConstI32, .dst = 3}, {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 1},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 0, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 5},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 3}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "branchy";
      fn.ret = Type::i64();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},   {"i", Type::i32()}, {"s", Type::i64()}, {"odd", Type::i32()},
                 {"c", Type::bool_()}, {"b", Type::i32()}, {"w", Type::i64()}, {"r", Type::i64()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI64, .dst = 2},
                     {.op = Op::ConstI32, .dst = 3},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 6}}},
                   {"body",
                    {{.op = Op::And, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 1, .imm = 1},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 5},
                     {.op = Op::Br, .a = 4, .b = 3, .c = 4}}},
                   {"even",
                    {{.op = Op::ConstI64, .dst = 6, .imm = 1},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 2, .a = 2, .b = 6},
                     {.op = Op::Jmp, .b = 5}}},
                   {"oddb",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
                     {.op = Op::ConstI64, .dst = 6, .imm = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 2, .a = 2, .b = 6},
                     {.op = Op::Jmp, .b = 5}}},
                   {"next",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done",
                    {{.op = Op::ConstI64, .dst = 7, .imm = 3},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::I64), .dst = 2, .a = 2, .b = 7},
                     {.op = Op::ConstI64, .dst = 6},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 2, .a = 2, .b = 6},
                     {.op = Op::Ret, .a = 2}}}};
      fn.consts = {0, 3, -1, 1000};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "fields";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"o", Type::ref_class("Acc")},
                 {"n", Type::i32()},
                 {"i", Type::i32()},
                 {"c", Type::bool_()},
                 {"t", Type::i32()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 1},
            {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
          {"body",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 4, .b = 2},
            {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 0}, {.op = Op::Ret, .a = 4}}}};
      fn.members = {{.cls = "Acc", .field = "n"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "nested";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"i", Type::i32()},   {"j", Type::i32()},
                 {"s", Type::i32()}, {"c", Type::bool_()}, {"d", Type::bool_()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::ConstI32, .dst = 3}, {.op = Op::Jmp, .b = 1}}},
                   {"outer",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 1, .b = 0},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 6}}},
                   {"inner_init", {{.op = Op::ConstI32, .dst = 2}, {.op = Op::Jmp, .b = 3}}},
                   {"inner",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 2, .b = 1},
                     {.op = Op::Br, .a = 5, .b = 4, .c = 5}}},
                   {"inner_body",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 2},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 3}}},
                   {"outer_next",
                    {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 3}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "divides";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()}, {"k", Type::i32()}, {"i", Type::i32()}, {"s", Type::i32()},  {"c", Type::bool_()},
                 {"d", Type::i32()}, {"q", Type::i32()}, {"r", Type::i32()}, {"big", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 2},
                     {.op = Op::ConstI32, .dst = 3},
                     {.op = Op::ConstI32, .dst = 8, .imm = 1000},
                     {.op = Op::Jmp, .b = 1}}},
                   {"head",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 4, .a = 2, .b = 0},
                     {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .dst = 5, .a = 2, .b = 1},
                     {.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .dst = 6, .a = 8, .b = 5},
                     {.op = Op::Rem, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 7, .a = 3, .imm = 7},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 6},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 3, .b = 7},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 2, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::Ret, .a = 3}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "run";
      fn.ret = Type::i64();
      fn.num_params = 2;
      fn.regs = {{"n", Type::i32()},
                 {"k", Type::i32()},
                 {"a", Type::ref_array(Type::i32())},
                 {"o", Type::ref_class("Acc")},
                 {"x", Type::i32()},
                 {"y", Type::i64()},
                 {"z", Type::i32()},
                 {"r", Type::i64()},
                 {"w", Type::i64()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Call, .dst = 2},
                     {.op = Op::New, .dst = 3},
                     {.op = Op::Call, .dst = 4, .imm = 1},
                     {.op = Op::Call, .dst = 5, .imm = 2},
                     {.op = Op::Call, .dst = 6, .imm = 3},
                     {.op = Op::ConstI64, .dst = 8},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 7, .a = 5, .b = 8},
                     {.op = Op::Call, .dst = 6, .imm = 4},
                     {.op = Op::Ret, .a = 7}}}};
      fn.calls = {{.callee = "make", .args = {0}},
                  {.callee = "sum", .args = {2, 1}},
                  {.callee = "branchy", .args = {0}},
                  {.callee = "fields", .args = {3, 0}},
                  {.callee = "nested", .args = {0}}};
      fn.members = {{.cls = "Acc", .field = ""}};
      fn.consts = {0};
    }
  });
};

TEST(jit_pinned_loops) {
  Module m = kPinned();
  struct Case {
    std::string fn;
    std::vector<Value> args;
  };
  std::vector<Case> cases;
  for (int n : {0, 1, 5, 60})
    for (int k : {0, 3, 60, 1000}) cases.push_back({"run", {Value::of_i32(n), Value::of_i32(k)}});
  for (int n : {0, 7, 100}) {
    cases.push_back({"branchy", {Value::of_i32(n)}});
    cases.push_back({"nested", {Value::of_i32(n)}});
    for (int k : {-1, 3, 1000}) cases.push_back({"divides", {Value::of_i32(n), Value::of_i32(k)}});
  }
  uint64_t tiered = 0, pinned = 0;
  for (const Case& c : cases) {
    const std::vector<Outcome> base = run_all(m, c.fn, c.args, {}, {});
    struct Thresholds {
      uint32_t calls, loops, t1_calls, t1_loops, bet_samples;
    };
    for (auto [calls, loops, t1_calls, t1_loops, bets] :
         {Thresholds{0, 0, 0, 0, 1}, {1, 2, 1, 2, 1}, {3, 7, 5, 11, 2}, {0, 3, 4000, 4000, 1}, {2, 5, 2, 6, 500}}) {
      for (int mode = 0; mode < 4; ++mode) {  // pinning and SSA on and off
        JitOptions o;
        o.tier_calls = calls;
        o.tier_loops = loops;
        o.t1_calls = t1_calls;
        o.t1_loops = t1_loops;
        o.bet_samples = bets;
        o.pin_loops = (mode & 1) != 0;
        o.ssa = (mode & 2) != 0;
        JitStats stats;
        const std::vector<Outcome> got = run_all(m, c.fn, c.args, o, {}, &stats);
        tiered += stats.t2_compiled;
        if ((mode & 1) == 0) CHECK_EQ(stats.pinned_loops, 0u);
        pinned += stats.pinned_loops;
        for (std::size_t i = 0; i < base.size(); ++i) {
          if (got[i].show() != base[i].show()) {
            std::println(stderr, "  {}(tier {}/{}/{}/{}, bets {}, pin {}, ssa {}, call {}):\n  base: {}\n  got:  {}",
                         c.fn, calls, loops, t1_calls, t1_loops, bets, (mode & 1) != 0, (mode & 2) != 0, i,
                         base[i].show(), got[i].show());
            CHECK(false);
          }
        }
      }
    }
  }
  CHECK(tiered > 0);
  CHECK(pinned > 0);
}

// A list-like loop reads a nullable backing array. Its cold call reads the running sum
// after leaving the loop. A null backing array must still fault at the assertion.
TEST(jit_pinned_reference_load) {
  Module m = kit::test::fixture([](Module& m) {
    const Type array = Type::ref_array(Type::i32());
    m.classes.push_back({.name = "List", .fields = {{"data", array.or_null()}}});
    auto& cold = m.functions.emplace_back();
    cold.name = "cold";
    cold.ret = Type::i32();
    cold.num_params = 1;
    cold.regs = {{"sum", Type::i32()}};
    cold.blocks = {{"entry", {{.op = Op::Ret, .a = 0}}}};

    auto& fn = m.functions.emplace_back();
    fn.name = "scan";
    fn.ret = Type::i32();
    fn.num_params = 2;
    fn.regs = {{"n", Type::i32()}, {"init", Type::bool_()}, {"list", Type::ref_class("List")},
               {"data", array.or_null()}, {"a", array}, {"i", Type::i32()}, {"sum", Type::i32()},
               {"cond", Type::bool_()}, {"x", Type::i32()}};
    const auto i32 = kit::test::mod(TypeKind::I32);
    const auto ref = kit::test::mod(TypeKind::Ref);
    fn.blocks = {
        {"entry", {{.op = Op::New, .dst = 2}, {.op = Op::ConstI32, .dst = 5}, {.op = Op::ConstI32, .dst = 6},
                   {.op = Op::Br, .a = 1, .b = 1, .c = 2}}},
        {"init", {{.op = Op::ArrayNew, .mod = i32, .dst = 4, .a = 0},
                  {.op = Op::FieldStore, .mod = ref, .a = 2, .c = 4, .imm = 1}, {.op = Op::Jmp, .b = 2}}},
        {"head", {{.op = Op::Lt, .mod = i32, .dst = 7, .a = 5, .b = 0}, {.op = Op::Br, .a = 7, .b = 3, .c = 4}}},
        {"body", {{.op = Op::FieldLoad, .mod = ref, .dst = 3, .a = 2, .imm = 1},
                  {.op = Op::NonNull, .dst = 4, .a = 3},
                  {.op = Op::ArrayStore, .mod = i32, .a = 4, .b = 5, .c = 5},
                  {.op = Op::ArrayLoad, .mod = i32, .dst = 8, .a = 4, .b = 5},
                  {.op = Op::Add, .mod = i32, .dst = 6, .a = 6, .b = 8},
                  {.op = Op::Add, .mod = i32, .flags = kImmB, .dst = 5, .a = 5, .imm = 1},
                  {.op = Op::Jmp, .b = 2}}},
        {"exit", {{.op = Op::Call, .dst = 8}, {.op = Op::Ret, .a = 8}}}};
    fn.members = {{.cls = "List", .field = ""}, {.cls = "List", .field = "data"}};
    fn.calls = {{.callee = "cold", .args = {6}}};
  });
  JitOptions o;
  o.tier_calls = o.t1_calls = 0;
  o.tier_loops = o.t1_loops = 0;
  o.inlining = false;
  for (bool init : {true, false}) {
    const std::vector<Value> args{Value::of_i32(100), Value::of_bool(init)};
    JitStats stats;
    auto got = run_all(m, "scan", args, o, {}, &stats);
    CHECK(stats.pinned_loops > 0);
    auto base = run_all(m, "scan", args, {}, {});
    for (std::size_t i = 0; i < got.size(); ++i) {
      CHECK_EQ(got[i].show(), base[i].show());
      if (init) CHECK_EQ(got[i].as_i32(), 4950);
      else CHECK(!got[i].ok);
    }
  }
}

TEST(jit_pinned_reference_stores) {
  Module m = compile_ok(R"kit(import kit.core.*;
    class Item(val n: Int)
    class Box(var item: Item?)
    fun fill(a: Array<Item?>, box: Box, x: Item): Int {
      var i = 0
      var count = 0
      while (i < a.size) {
        a[i] = x
        box.item = x
        if (a[i] !== null && box.item === x) count++
        i++
      }
      return count
    }
    fun main(): Int {
      val a = arrayOf<Item?>(null, null, null)
      val box = Box(null)
      val count = fill(a, box, Item(7))
      val other = Item(1)
      return count * 100 + a[2]!!.n * 10 + box.item!!.n + other.n
    }
  )kit");
  JitOptions o;
  o.tier_calls = o.t1_calls = o.tier_loops = o.t1_loops = 0;
  o.inlining = o.ssa = false;
  for (bool pin : {false, true}) {
    o.pin_loops = pin;
    JitStats stats;
    const Cfg cfg{.heap = HeapOptions{.initial_size = 4096, .stress = true, .verify = true}, .repeat = 3};
    auto got = run_all(m, "main", {}, o, cfg, &stats);
    for (const Outcome& each : got) CHECK_EQ(each.as_i32(), 378);
    CHECK_EQ(stats.pinned_loops > 0, pin);
  }
}
