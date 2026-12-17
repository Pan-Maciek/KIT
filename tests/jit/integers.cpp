#include "jit/support.h"
#include "ints_module.h"

// docs/internals/ir.md "Integer types": storage in fields, arrays and globals, the
// conversions, implicit widening, and `.t` / `call.t` per instantiation.
TEST(jit_integer_types) {
  Module m = kInts();
  for (int32_t x : {0, 65, 200, 40000, -1, 0x12345678, std::numeric_limits<int32_t>::min()})
    CHECK(same(m, "ints", {Value::of_i32(x)}).ok);
  Outcome o = same(m, "ints", {Value::of_i32(-1)});
  CHECK(o.out.starts_with("-1\n255\n-1\n65535\n-1\n-1\n255\n-1\n65535\n-1\n-1\n-1\n-1\n255\n-1\n65535\n-1\n65788\n"));
  same(m, "ints", {Value::of_i32(-7)}, Cfg{.heap = HeapOptions{.initial_size = 4096, .stress = true}});
}

TEST(jit_unsigned) {
  Module m = kit::test::fixture([](Module& m) {
    for (bool wide : {false, true}) {
      auto& fn = m.functions.emplace_back();
      fn.name = wide ? "ops64" : "ops32";
      fn.num_params = 2;
      const Type t = wide ? Type::u64() : Type::u32();
      const auto width = kit::test::mod(t.kind);
      fn.regs = {{"x", t}, {"y", t}, {"r", t}, {"b", Type::bool_()}, {"d", Type::f64()}};
      fn.blocks.push_back({"entry", {}});
      auto emit = [&](Instr in) { fn.blocks.back().instrs.push_back(in); };
      const Instr print{.op = Op::Print, .mod = width, .a = 2};
      const Instr flag{.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 3};
      for (Op op : {Op::Add, Op::Sub, Op::Mul, Op::And, Op::Or, Op::Xor, Op::Shl, Op::Shr, Op::Div, Op::Rem}) {
        emit({.op = op, .mod = width, .dst = 2, .a = 0, .b = 1});
        emit(print);
      }
      for (Op op : {Op::Eq, Op::Ne, Op::Lt, Op::Le, Op::Gt, Op::Ge}) {
        emit({.op = op, .mod = width, .dst = 3, .a = 0, .b = 1});
        emit(flag);
        // Compare with an immediate directly before a branch to exercise fusion.
        emit({.op = op, .mod = width, .flags = kImmB, .dst = 3, .a = 0, .imm = wide ? fn.add_const(7) : 7});
        const auto yes = static_cast<BlockId>(fn.blocks.size());
        const auto next = static_cast<BlockId>(yes + 1);
        emit({.op = Op::Br, .a = 3, .b = yes, .c = next});
        fn.blocks.push_back({std::format("true_{}", yes), {flag, {.op = Op::Jmp, .b = next}}});
        fn.blocks.push_back({std::format("next_{}", next), {}});
      }
      emit({.op = wide ? Op::U64ToF64 : Op::U32ToF64, .dst = 4, .a = 0});
      emit({.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 4});
      emit({.op = wide ? Op::F64ToU64 : Op::F64ToU32, .dst = 2, .a = 4});
      emit(print);
      emit({.op = Op::Ret});
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "conv";
      fn.num_params = 2;
      fn.regs = {{"x", Type::u32()}, {"d", Type::f64()}, {"w", Type::u64()}, {"s", Type::i64()}, {"n", Type::u32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::U32ToU64, .dst = 2, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::U64), .a = 2},
                     {.op = Op::U32ToI64, .dst = 3, .a = 0},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 3},
                     {.op = Op::Mul, .mod = kit::test::mod(TypeKind::U64), .flags = kImmB, .dst = 2, .a = 2},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::U64), .a = 2},
                     {.op = Op::U64ToU32, .dst = 4, .a = 2},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::U32), .a = 4},
                     {.op = Op::F64ToU32, .dst = 4, .a = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::U32), .a = 4},
                     {.op = Op::F64ToU64, .dst = 2, .a = 1},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::U64), .a = 2},
                     {.op = Op::Ret}}}};
      fn.consts = {-1};
    }
  });
  for (uint32_t x : {0u, 7u, 100u, 0x80000000u, 0xFFFFFFFFu})
    for (uint32_t y : {1u, 7u, 33u, 0xFFFFFFFFu}) same(m, "ops32", {Value{Type::u32(), x}, Value{Type::u32(), y}});
  for (uint64_t x : {uint64_t{0}, uint64_t{7}, uint64_t{1} << 63, (uint64_t{1} << 63) + 1025, ~uint64_t{0}})
    for (uint64_t y : {uint64_t{1}, uint64_t{7}, uint64_t{65}, ~uint64_t{0}})
      same(m, "ops64", {Value{Type::u64(), x}, Value{Type::u64(), y}});
  CHECK(same(m, "ops32", {Value{Type::u32(), 1}, Value{Type::u32(), 0}}).error.starts_with("division by zero"));
  for (double d :
       {-1.5, 0.0, 3.9, 4294967296.0, 1.8446744073709552e19, 1e300, std::numeric_limits<double>::quiet_NaN()})
    same(m, "conv", {Value{Type::u32(), 0xFFFFFFFFu}, Value::of_f64(d)});
  Outcome o = same(m, "conv", {Value{Type::u32(), 0xFFFFFFFFu}, Value::of_f64(-3.0)});
  CHECK_EQ(o.out, "4294967295\n4294967295\n18446744069414584321\n1\n0\n0\n");
}
