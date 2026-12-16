#include "compiler/support.h"

TEST(front_run_main_args_and_types) {
  CHECK(run("fun main(a: Long, b: Double, c: Boolean): Double = if (c) a.toDouble() * b else 0.0", "main",
            {Value::of_i64(3), Value::of_f64(1.5), Value::of_bool(true)})
            .as_f64() == 4.5);
  CHECK(run("fun main() {}").type.is_void());
}

TEST(front_run_misc_syntax) {
  // Trailing commas, a declared Nothing return type, and calls to it.
  const char* src = R"(
    fun hang(): Nothing {
      while (true) {}
    }
    fun add(a: Int, b: Int,): Int = a + b
    fun pick(x: Int): Int {
      if (x > 0) return add(x, 1,)
      hang()
    }
    fun main(): Int = pick(41)
  )";
  CHECK_EQ(run_int(src), 42);
  CHECK(contains(compile_err("fun f(): Nothing { return }"), "must return a value of type Nothing"));
}
