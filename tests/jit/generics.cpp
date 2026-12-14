#include "jit/support.h"

// Generic code: one compiled body per instantiation (ir-v2.md D1).
TEST(jit_generics) {
  Module m = load(test::kGenerics);
  CHECK_EQ(same(m, "sum_i32", {Value::of_i32(100)}).value.as_i32(), 4950);
  CHECK_EQ(same(m, "sum_f64", {Value::of_i32(10)}).value.as_f64(), 22.5);
  CHECK_EQ(same(m, "count_bools", {Value::of_i32(11)}).value.as_i32(), 6);
  CHECK_EQ(same(m, "sum_nodes", {Value::of_i32(50)}).value.as_i32(), 1225 + 100);
  CHECK_EQ(same(m, "nested", {Value::of_i32(10)}).value.as_i32(), 45 + 2);
  CHECK_EQ(same(m, "dispatch").value.as_i32(), 10 + 1100 + 1100 + 10000 + 10000 + 1);
  CHECK_EQ(same(m, "reified").value.as_i32(), 1 + 4 + 8 + 32 + 256 + 512 + 3000);
  CHECK_EQ(same(m, "bad_cast").error, "cannot cast Box<i32> to Box<f64>\n  at unbox (block 'entry')\n  at bad_cast (block 'entry')");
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
  Module m = load(test::kEqHash);
  CHECK_EQ(same(m, "prims").value.as_i32(), 70001 + 300000 + 2000000 + 1231 + 7 * 10000000);
  CHECK_EQ(same(m, "refs").value.as_i32(), 155 + 8000 + 1);
}
