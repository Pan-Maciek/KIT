#include "jit/support.h"
#include "loops_module.h"

TEST(jit_loops) {
  Module m = load(kLoops);
  CHECK_EQ(same(m, "hot_loop", {Value::of_i32(200)}).as_i32(), 19900);
  CHECK_EQ(same(m, "call_hot_loop", {Value::of_i32(200)}).as_i32(), 19907);
  // Normal return, errors and Process.exit out of a loop with calls.
  for (int mode : {0, 1, 2, 3}) same(m, "outer_loop", {Value::of_i32(100), Value::of_i32(mode)});
  CHECK_EQ(same(m, "alloc_loop", {Value::of_i32(600)}, Cfg{.heap = HeapOptions{.initial_size = 4096}}).as_i32(), 179700);
  same(m, "alloc_loop", {Value::of_i32(80)}, Cfg{.heap = HeapOptions{.initial_size = 4096, .stress = true}});
  CHECK_EQ(same(m, "call_gen_loop", {Value::of_i32(100)}).as_i32(), 4950);
}
