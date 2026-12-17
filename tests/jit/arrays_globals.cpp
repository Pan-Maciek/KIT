#include "jit/support.h"
#include "lazy_init_module.h"

TEST(jit_array_freeze_and_views) {
  Module m = kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Any", .fields = {}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "show";
      fn.num_params = 1;
      fn.regs = {{"o", Type::ref_class("Any")}, {"b", Type::bool_()}};
      fn.blocks = {{"entry",
                    {{.op = Op::IsType, .dst = 1, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 1},
                     {.op = Op::IsType, .dst = 1, .a = 0, .imm = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 1},
                     {.op = Op::IsType, .dst = 1, .a = 0, .imm = 2},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 1},
                     {.op = Op::IsType, .dst = 1, .a = 0, .imm = 3},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 1},
                     {.op = Op::Ret}}}};
      fn.type_ops = {Type::ref_array(Type::i32()), Type::ref_array(Type::i32(), ArrayKind::Immutable),
                     Type::ref_array(Type::i32(), ArrayKind::ReadOnly),
                     Type::ref_array(Type::i64(), ArrayKind::ReadOnly)};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "main";
      fn.ret = Type::i32();
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"s", Type::ref_array(Type::i32(), ArrayKind::Immutable)},
                 {"o", Type::ref_class("Any")},
                 {"r", Type::ref_array(Type::i32(), ArrayKind::ReadOnly)},
                 {"x", Type::i32()},
                 {"v", Type::i32()},
                 {"n", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ConstI32, .dst = 6, .imm = 3},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 0, .a = 6},
            {.op = Op::ConstI32, .dst = 5, .imm = 7},
            {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .a = 0, .c = 5, .imm = 1},
            {.op = Op::Mov, .dst = 2, .a = 0},
            {.op = Op::Call},
            {.op = Op::ArrayFreeze, .dst = 1, .a = 0},
            {.op = Op::Mov, .dst = 2, .a = 1},
            {.op = Op::Call, .imm = 1},
            {.op = Op::Cast, .dst = 3, .a = 2},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 4, .a = 3, .imm = 1},
            {.op = Op::Ret, .a = 4}}}};
      fn.calls = {{.callee = "show", .args = {2}}, {.callee = "show", .args = {2}}};
      fn.type_ops = {Type::ref_array(Type::i32(), ArrayKind::ReadOnly)};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "launder";
      fn.ret = Type::i32();
      fn.regs = {{"a", Type::ref_array(Type::i32())},
                 {"s", Type::ref_array(Type::i32(), ArrayKind::Immutable)},
                 {"o", Type::ref_class("Any")},
                 {"x", Type::i32()},
                 {"n", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 4, .imm = 1},
                     {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 0, .a = 4},
                     {.op = Op::ArrayFreeze, .dst = 1, .a = 0},
                     {.op = Op::Mov, .dst = 2, .a = 1},
                     {.op = Op::Cast, .dst = 0, .a = 2},
                     {.op = Op::ArrayLen, .dst = 3, .a = 0},
                     {.op = Op::Ret, .a = 3}}}};
      fn.type_ops = {Type::ref_array(Type::i32())};
    }
  });
  Outcome o = same(m, "main");
  CHECK(o.ok);
  CHECK_EQ(o.value.as_i32(), 7);
  CHECK_EQ(o.out, std::string("true\nfalse\ntrue\nfalse\nfalse\ntrue\ntrue\nfalse\n"));
  CHECK(!same(m, "launder").ok);
}

// The initializer of a lazy global runs inside whatever block first touches it:
// the values that block holds in registers must survive the call and the
// collections in it.

TEST(jit_lazy_global_init) {
  Module m = kLazyInit();
  Cfg once{.repeat = 1};
  CHECK_EQ(same(m, "live_across", {Value::of_i32(7)}, once).value.as_i32(), 7 + 107 + 5);
  Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  CHECK_EQ(same(m, "live_across", {Value::of_i32(7)}, stress).value.as_i32(), 7 + 107 + 5);
  CHECK_EQ(same(m, "unused_load", {}, once).out, "1\n");
  CHECK_EQ(same(m, "cycle", {}, once).error,
           "cyclic initialization: 'early' is used before its initializer 'init_cycle' has set it"
           "\n  at init_cycle (block 'entry')\n  at cycle (block 'entry')");

  // Every function is compiled, including those touching uninitialized globals.
  Vm vm(m);
  REQUIRE(vm.call("live_across", std::vector{Value::of_i32(1)}).has_value());
  CHECK_EQ(vm.jit().stats().compiled - vm.jit().stats().tiered, 2u);  // live_across and init_value
}
