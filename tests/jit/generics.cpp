#include "jit/support.h"

// Generic code: one compiled body per instantiation (docs/internals/ir.md, Generics).
TEST(jit_generics) {
  Module m = test::kGenerics();
  CHECK_EQ(same(m, "sum_i32", {Value::of_i32(100)}).value.as_i32(), 4950);
  CHECK_EQ(same(m, "sum_f64", {Value::of_i32(10)}).value.as_f64(), 22.5);
  CHECK_EQ(same(m, "count_bools", {Value::of_i32(11)}).value.as_i32(), 6);
  CHECK_EQ(same(m, "sum_nodes", {Value::of_i32(50)}).value.as_i32(), 1225 + 100);
  CHECK_EQ(same(m, "nested", {Value::of_i32(10)}).value.as_i32(), 45 + 2);
  CHECK_EQ(same(m, "dispatch").value.as_i32(), 10 + 1100 + 1100 + 10000 + 10000 + 1);
  CHECK_EQ(same(m, "reified").value.as_i32(), 1 + 4 + 8 + 256 + 512 + 3000);
  CHECK_EQ(same(m, "bad_cast").error,
           "cannot cast Box<i32> to Box<f64>\n  at unbox (block 'entry')\n  at bad_cast (block 'entry')");
  CHECK_EQ(same(m, "defaults").out, "");
  CHECK(same(m, "read_cleared").error.starts_with("uninitialized non-null value in 'array.load.ref'"));
  same(m, "opt_ok");
  CHECK_EQ(same(m, "opt_prim").value.as_i32(), 7);
  Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  same(m, "sum_nodes", {Value::of_i32(100)}, stress);
  same(m, "nested", {Value::of_i32(12)}, stress);
  same(m, "dispatch", {}, stress);

  // Several instantiations of one generic function are compiled separately.
  Vm vm(m);
  CHECK_EQ(vm.call("sum_i32", std::vector{Value::of_i32(10)})->as_i32(), 45);
  CHECK_EQ(vm.call("sum_f64", std::vector{Value::of_i32(4)})->as_f64(), 3.0);
  uint64_t before = vm.jit().stats().compiled;
  CHECK_EQ(vm.call("count_bools", std::vector{Value::of_i32(5)})->as_i32(), 3);
  CHECK(vm.jit().stats().compiled > before);  // Vec.push<bool> etc.
}

TEST(jit_eq_hash_t) {
  Module m = test::kEqHash();
  CHECK_EQ(same(m, "prims").value.as_i32(), 70001 + 300000 + 2000000 + 1231 + 7 * 10000000);
  CHECK_EQ(same(m, "refs").value.as_i32(), 155 + 8000 + 1);
}

// Exercise the VM's concrete .t loads/stores and the GC maps of merged frames.
// fill<T> calls Vec.push<T>, including when fill itself is merged into its caller.
TEST(jit_generic_inlining) {
  Module m = test::kGenerics();
  const Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 4};
  for (const char* name : {"sum_i32", "sum_f64", "sum_nodes", "count_bools", "nested"}) {
    const std::vector<Value> args{Value::of_i32(40)};
    const auto base = run_all(m, name, args, {}, stress);
    REQUIRE(base[0].ok);
    for (bool ssa : {false, true}) {
      JitOptions o;
      o.tier_calls = o.t1_calls = 1;
      o.tier_loops = o.t1_loops = 3;
      o.ssa = ssa;
      JitStats stats;
      const auto got = run_all(m, name, args, o, stress, &stats);
      CHECK(stats.generic_inlines > 0);
      for (std::size_t i = 0; i < base.size(); ++i) CHECK_EQ(got[i].show(), base[i].show());
    }
  }
}

// The first calls take the bypass, so the nested call has no cached target
// when relay<i32> is inlined. Its #T belongs to relay, not to the caller.
TEST(jit_inline_cold_generic_call) {
  Module m = kit::test::fixture([](Module& m) {
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "identity";
      fn.ret = Type::param("T", 0);
      fn.num_params = 1;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"x", Type::param("T", 0)}};
      fn.blocks = {{"entry", {{.op = Op::Ret, .a = 0}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "relay";
      fn.ret = Type::param("T", 0);
      fn.num_params = 2;
      fn.type_params = {{.name = "T", .bound = Type::void_()}};
      fn.regs = {{"x", Type::param("T", 0)}, {"skip", Type::bool_()}, {"r", Type::param("T", 0)}};
      fn.blocks = {{"entry", {{.op = Op::Br, .a = 1, .b = 1, .c = 2}}},
                   {"bypass", {{.op = Op::Ret, .a = 0}}},
                   {"invoke", {{.op = Op::Call, .dst = 2}, {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "identity", .args = {0}, .type_args = {Type::param("T", 0)}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "main";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"x", Type::i32()}, {"skip", Type::bool_()}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::Call, .dst = 2}, {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "relay", .args = {0, 1}, .type_args = {Type::i32()}}};
    }
  });
  JitOptions o;
  o.tier_calls = o.t1_calls = 1;
  Vm vm(m, {}, o);
  for (int i = 0; i < 5; ++i) {
    auto result = vm.call("main", std::vector{Value::of_i32(i), Value::of_bool(i < 4)});
    REQUIRE(result.has_value());
    CHECK_EQ(result->as_i32(), i);
  }
  CHECK(vm.jit().stats().generic_inlines > 0);
}
