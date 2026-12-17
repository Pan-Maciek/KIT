#include "jit/support.h"
#include "inline_dispatch_module.h"

namespace {

const auto kInlineAlloc = [] {
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "C16", .fields = {}});
    m.classes.push_back({.name = "C24", .fields = {{"a", Type::i32()}}});
    m.classes.push_back({.name = "C32", .fields = {{"a", Type::i64()}, {"b", Type::i64()}, {"c", Type::i64()}}});
    m.classes.push_back(
        {.name = "C48", .fields = {{"a", Type::i64()}, {"b", Type::i64()}, {"c", Type::i64()}, {"d", Type::i64()}}});
    m.classes.push_back({.name = "C64",
                         .fields = {{"a", Type::i64()},
                                    {"b", Type::i64()},
                                    {"c", Type::i64()},
                                    {"d", Type::i64()},
                                    {"e", Type::i64()},
                                    {"f", Type::i64()}}});
    m.classes.push_back({.name = "C160",
                         .fields = {{"f0", Type::i64()},
                                    {"f1", Type::i64()},
                                    {"f2", Type::i64()},
                                    {"f3", Type::i64()},
                                    {"f4", Type::i64()},
                                    {"f5", Type::i64()},
                                    {"f6", Type::i64()},
                                    {"f7", Type::i64()},
                                    {"f8", Type::i64()},
                                    {"f9", Type::i64()},
                                    {"f10", Type::i64()},
                                    {"f11", Type::i64()},
                                    {"f12", Type::i64()},
                                    {"f13", Type::i64()},
                                    {"f14", Type::i64()},
                                    {"f15", Type::i64()},
                                    {"f16", Type::i64()},
                                    {"f17", Type::i64()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "alloc_all";
      fn.ret = Type::i64();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"i", Type::i32()},
                 {"c", Type::bool_()},
                 {"tb", Type::bool_()},
                 {"sum", Type::i64()},
                 {"x16", Type::ref_class("C16")},
                 {"x24", Type::ref_class("C24")},
                 {"x32", Type::ref_class("C32")},
                 {"x48", Type::ref_class("C48")},
                 {"x64", Type::ref_class("C64")},
                 {"x160", Type::ref_class("C160")},
                 {"au8", Type::ref_array(Type::u8())},
                 {"ab", Type::ref_array(Type::bool_())},
                 {"ai32", Type::ref_array(Type::i32())},
                 {"ai64", Type::ref_array(Type::i64())},
                 {"af64", Type::ref_array(Type::f64())},
                 {"aref", Type::ref_array(Type::ref_class("C16").or_null())},
                 {"big", Type::ref_array(Type::i64())},
                 {"t32", Type::i32()},
                 {"t64", Type::i64()},
                 {"len", Type::i32()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstI32, .dst = 1}, {.op = Op::ConstI64, .dst = 4}, {.op = Op::Jmp, .b = 1}}},
          {"loop",
           {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 1, .b = 0},
            {.op = Op::Br, .a = 2, .b = 2, .c = 5}}},
          {"body",
           {{.op = Op::New, .dst = 5},
            {.op = Op::New, .dst = 6, .imm = 1},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 18, .a = 6, .imm = 2},
            {.op = Op::I32ToI64, .dst = 19, .a = 18},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 4, .b = 19},
            {.op = Op::New, .dst = 7, .imm = 3},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 19, .a = 7, .imm = 4},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 4, .b = 19},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 19, .a = 7, .imm = 5},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 4, .b = 19},
            {.op = Op::New, .dst = 8, .imm = 6},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 19, .a = 8, .imm = 7},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 4, .b = 19},
            {.op = Op::New, .dst = 9, .imm = 8},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 19, .a = 9, .imm = 9},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 4, .b = 19},
            {.op = Op::New, .dst = 10, .imm = 10},
            {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I64), .dst = 19, .a = 10, .imm = 11},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 4, .b = 19},
            {.op = Op::ConstI32, .dst = 20},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::U8), .dst = 11, .a = 20},
            {.op = Op::ConstI32, .dst = 20, .imm = 5},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::U8), .dst = 11, .a = 20},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::U8), .flags = kImmB, .dst = 18, .a = 11, .imm = 4},
            {.op = Op::I32ToI64, .dst = 19, .a = 18},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 4, .b = 19},
            {.op = Op::ConstI32, .dst = 20, .imm = 1},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Bool), .dst = 12, .a = 20},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::Bool), .flags = kImmB, .dst = 3, .a = 12},
            {.op = Op::Br, .a = 3, .b = 3, .c = 4}}},
          {"bad_zero",
           {{.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 4, .imm = 1},
            {.op = Op::Jmp, .b = 4}}},
          {"zero_ok",
           {{.op = Op::ConstI32, .dst = 20, .imm = 7},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 13, .a = 20},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 18, .a = 13, .imm = 6},
            {.op = Op::I32ToI64, .dst = 19, .a = 18},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 4, .b = 19},
            {.op = Op::ConstI32, .dst = 20, .imm = 64},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I64), .dst = 14, .a = 20},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 19, .a = 14, .imm = 63},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 4, .b = 19},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::F64), .dst = 15, .a = 20},
            {.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 19, .a = 14},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 4, .b = 19},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Ref), .dst = 16, .a = 20},
            {.op = Op::ConstI32, .dst = 20, .imm = 1024},
            {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I64), .dst = 17, .a = 20},
            {.op = Op::ArrayLoad,
             .mod = kit::test::mod(TypeKind::I64),
             .flags = kImmB,
             .dst = 19,
             .a = 17,
             .imm = 1023},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .dst = 4, .a = 4, .b = 19},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I64), .flags = kImmB, .dst = 4, .a = 4, .imm = 2},
            {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done", {{.op = Op::Ret, .a = 4}}}};
      fn.members = {{.cls = "C16", .field = ""},  {.cls = "C24", .field = ""},  {.cls = "C24", .field = "a"},
                    {.cls = "C32", .field = ""},  {.cls = "C32", .field = "b"}, {.cls = "C32", .field = "c"},
                    {.cls = "C48", .field = ""},  {.cls = "C48", .field = "d"}, {.cls = "C64", .field = ""},
                    {.cls = "C64", .field = "f"}, {.cls = "C160", .field = ""}, {.cls = "C160", .field = "f17"}};
      fn.consts = {0, 999, 1};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "neg_array";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"len", Type::i32()}, {"x", Type::i32()}, {"a", Type::ref_array(Type::i32())}};
      fn.blocks = {{"entry",
                    {{.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 10},
                     {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 1},
                     {.op = Op::ArrayLen, .dst = 1, .a = 2},
                     {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "oom_array";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"len", Type::i32()}, {"a", Type::ref_array(Type::i64())}, {"x", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I64), .dst = 1, .a = 0},
                     {.op = Op::ArrayLen, .dst = 2, .a = 1},
                     {.op = Op::Ret, .a = 2}}}};
    }
  });
};

}  // namespace

TEST(jit_inline_alloc_and_stats) {
  Module m = kInlineAlloc();
  for (bool stress : {false, true}) {
    HeapOptions heap{.initial_size = 4096, .stress = stress};
    Vm vm(m, heap);
    int n = stress ? 4 : 30;
    auto r = vm.call("alloc_all", std::vector{Value::of_i32(n)});
    REQUIRE(r.has_value());
    CHECK_EQ(r->as_i64(), n);
    // Inline allocation counts like the allocator's own: 14 objects a round.
    const HeapStats stats = vm.heap().stats();
    CHECK_EQ(stats.objects_allocated, 14u * static_cast<uint64_t>(n));
    CHECK_EQ(stats.bytes_allocated, 10208u * static_cast<uint64_t>(n));
  }
  CHECK_EQ(same(m, "neg_array", {Value::of_i32(3)}).error, "negative array length -7\n  at neg_array (block 'entry')");
  Cfg small_oom{.heap = HeapOptions{.initial_size = 4096, .max_size = 16384}, .repeat = 2};
  Outcome oom = same(m, "oom_array", {Value::of_i32(4096)}, small_oom);
  CHECK(oom.error.starts_with("out of memory"));
}

TEST(jit_inline_dispatch_and_typeops) {
  Module m = kInlineDispatch();
  CHECK_EQ(same(m, "poly_virt").value.as_i32(), 1 + 10 + 100 + 1000);
  CHECK_EQ(same(m, "poly_iface", {Value::of_i32(10)}).value.as_i32(), 10 + 20 + 20 + 10 + 60 + 17);
  CHECK_EQ(same(m, "type_checks").value.as_i32(), 1 + 2 + 4 + 8 + 16 + 32 + 64);
  CHECK_EQ(same(m, "cast_dirty_fail").error, "cannot cast Other to Sub1\n  at cast_dirty_fail (block 'entry')");
}
