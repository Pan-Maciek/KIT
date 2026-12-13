#include "jit/support.h"
#include "errors_module.h"

TEST(jit_errors_and_traces) {
  Module m = load(kErrors);
  const char* trace = "\n  at level3 (block '{}')\n  at level2 (block 'entry')\n  at level1 (block 'entry')";
  auto expect = [&](int k, std::string_view msg, std::string_view block) {
    Outcome o = same(m, "level1", {Value::of_i32(k)});
    CHECK_EQ(o.error, std::string(msg) + std::vformat(trace, std::make_format_args(block)));
  };
  expect(0, "null reference in 'field.load.i32'", "null_field");
  expect(1, "array index -1 out of bounds for length 3", "bounds");
  expect(2, "cannot cast Other to Node", "cast");
  expect(3, "negative array length -5", "neg");
  expect(4, "null reference in 'nonnull'", "nonnull");
  expect(5, "null reference in 'field.store.ref'", "store");
  CHECK_EQ(same(m, "level1", {Value::of_i32(9)}).value.as_i32(), 10);

  Outcome o = same(m, "recurse", {Value::of_i32(0)}, Cfg{.max_frames = 1000, .repeat = 2});
  CHECK(o.error.starts_with("stack overflow (more than 1000 frames)\n  at recurse (block 'entry')\n"));
  CHECK_EQ(std::count(o.error.begin(), o.error.end(), '\n'), 1000);

  // The default depth limit: 100 000 compiled frames on the native stack.
  o = same(m, "recurse", {Value::of_i32(0)}, Cfg{.repeat = 2});
  CHECK(o.error.starts_with("stack overflow (more than 100000 frames)\n  at recurse (block 'entry')\n"));

  o = same(m, "hog", {Value::of_i32(1'000'000)}, Cfg{.heap = HeapOptions{.initial_size = 4096, .max_size = 1 << 16}, .repeat = 2});
  CHECK_EQ(o.error, "out of memory (live data exceeds the heap limit of 65536 bytes)\n  at hog (block 'body')");
}

TEST(jit_process_exit) {
  Module m = load(kErrors);
  Outcome o = same(m, "deep_exit", {Value::of_i32(5)}, Cfg{.repeat = 1});
  CHECK(o.ok);
  CHECK(o.exit == 7);
  CHECK_EQ(o.out, "5\n4\n3\n2\n1\n0\n");
  // The exit code stays set; later calls that do not exit still run normally.
  {
    Vm vm(m);
    std::string out;
    vm.capture_output = &out;
    CHECK(vm.call("deep_exit", std::vector{Value::of_i32(2)}).has_value());
    CHECK(vm.exit_code() == 7);
    for (int i = 0; i < 3; ++i) CHECK_EQ(vm.call("level1", std::vector{Value::of_i32(9)})->as_i32(), 10);
    CHECK_EQ(out, "2\n1\n0\n");
  }
}
