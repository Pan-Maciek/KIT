// `ptr<struct<S>>` (docs/internals/ir.md): the address of a struct register, one slot the GC ignores.
// Fields are read and written through it by the optimizing tiers too, including a reference the
// struct register keeps alive.
#include "jit/support.h"

namespace {

Module pointer_module() {
  return kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "Box", .fields = {{"v", Type::i32()}}});
    m.structs.push_back({.name = "Node",
                         .size = 16,
                         .align = 8,
                         .fields = {{.name = "value", .type = Type::i32(), .offset = 0},
                                    {.name = "box", .type = Type::ref_class("Box"), .offset = 8}},
                         .equals_fn = {},
                         .hash_fn = {}});
    const Type node = Type::struct_("Node");
    const auto i32 = kit::test::mod(TypeKind::I32);
    const auto ref = kit::test::mod(TypeKind::Ref);
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "bump";
      fn.ret = Type::void_();
      fn.num_params = 2;
      // Three times `p.value += n`. The loop makes it a body that counts its calls and tiers up.
      fn.regs = {{"p", Type::ptr(node)}, {"n", Type::i32()}, {"v", Type::i32()}, {"k", Type::i32()},
                 {"more", Type::bool_()}};
      fn.blocks = {
          {"entry", {{.op = Op::ConstI32, .dst = 3, .imm = 0}, {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Lt, .mod = i32, .flags = kImmB, .dst = 4, .a = 3, .imm = 3},
            {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
          {"body",
           {{.op = Op::FieldLoad, .mod = i32, .dst = 2, .a = 0},
            {.op = Op::Add, .mod = i32, .dst = 2, .a = 2, .b = 1},
            {.op = Op::FieldStore, .mod = i32, .a = 0, .c = 2},
            {.op = Op::Add, .mod = i32, .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done", {{.op = Op::Ret}}}};
      fn.members = {{.cls = "Node", .field = "value"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "work";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},      {"s", node},          {"p", Type::ptr(node)},
                 {"i", Type::i32()},      {"more", Type::bool_()}, {"b", Type::ref_class("Box")},
                 {"x", Type::i32()},      {"y", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::PtrLocal, .dst = 2, .a = 1},
            {.op = Op::New, .dst = 5},
            {.op = Op::ConstI32, .dst = 6, .imm = 7},
            {.op = Op::FieldStore, .mod = i32, .a = 5, .c = 6, .imm = 1},
            {.op = Op::ConstI32, .dst = 6, .imm = 0},
            {.op = Op::FieldStore, .mod = i32, .a = 2, .c = 6, .imm = 2},
            {.op = Op::FieldStore, .mod = ref, .a = 2, .c = 5, .imm = 3},
            {.op = Op::ConstI32, .dst = 3, .imm = 0},
            {.op = Op::Jmp, .b = 1}}},
          {"head",
           {{.op = Op::Lt, .mod = i32, .dst = 4, .a = 3, .b = 0}, {.op = Op::Br, .a = 4, .b = 2, .c = 3}}},
          {"body",
           {{.op = Op::Call, .imm = 0},
            {.op = Op::New, .dst = 5},  // garbage, and no other reference to the first box
            {.op = Op::Add, .mod = i32, .flags = kImmB, .dst = 3, .a = 3, .imm = 1},
            {.op = Op::Jmp, .b = 1}}},
          {"done",
           {{.op = Op::FieldLoad, .mod = i32, .dst = 6, .a = 2, .imm = 2},
            {.op = Op::FieldLoad, .mod = ref, .dst = 5, .a = 2, .imm = 3},
            {.op = Op::FieldLoad, .mod = i32, .dst = 7, .a = 5, .imm = 1},
            {.op = Op::Add, .mod = i32, .dst = 6, .a = 6, .b = 7},
            {.op = Op::Ret, .a = 6}}}};
      fn.calls = {{.callee = "bump", .args = {2, 3}}};
      fn.members = {{.cls = "Box", .field = ""},
                    {.cls = "Box", .field = "v"},
                    {.cls = "Node", .field = "value"},
                    {.cls = "Node", .field = "box"}};
    }
  });
}

}  // namespace

TEST(jit_pointers) {
  const Module m = pointer_module();
  for (int n : {0, 1, 20000}) {
    const Outcome got = same(m, "work", {Value::of_i32(n)});
    CHECK(got.ok);
    same(m, "work", {Value::of_i32(n)}, {.heap = HeapOptions{.initial_size = 4096, .stress = n < 100}, .repeat = 2});
  }
  // `bump` only receives the pointer, so it has no wide register and the SSA tier takes it.
  JitOptions hot;
  hot.tier_calls = 2;
  hot.tier_loops = 2;
  hot.t1_calls = 2;
  hot.t1_loops = 2;
  JitStats stats;
  const std::vector<Outcome> got = run_all(m, "work", {Value::of_i32(20000)}, hot, {}, &stats);
  CHECK_EQ(got[0].show(), same(m, "work", {Value::of_i32(20000)}).show());
  CHECK(stats.ssa_views > 0);
}
