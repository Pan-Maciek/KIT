#include "support.h"

TEST(front_chain_run_ranges) {
  CHECK_EQ(run_int("fun f(x: Int): Int = if (0 < x < 10) 1 else 0\n"
                   "fun main(): Int = f(-1) * 10000 + f(0) * 1000 + f(1) * 100 + f(9) * 10 + f(10)"),
           110);
  CHECK(run_bool("fun main(): Boolean { val x = 3; return 3 <= x <= 3 && 10 > x >= 3 && !(10 > x > 3) }"));
  CHECK(run_bool("fun main(): Boolean { val x = 5; return 0 < 1 <= 2 < x <= 5 < 6 }"));
  CHECK(run_bool("fun main(): Boolean { val p = 0.5; return 0 <= p <= 1 && 0.0 < p < 1.0 }"));
  CHECK(run_bool("fun main(): Boolean { val x = 5L; return 0 < 1 < x < 5000000000L }"));
  CHECK(run_bool("fun main(): Boolean { val c = 'm'; return 'a' <= c <= 'z' }"));
}

TEST(front_chain_run_evaluation) {
  // Each operand runs at most once, left to right, up to the first failing pair.
  const char* src = R"(
    var trace = 0
    fun v(x: Int): Int { trace = trace * 10 + x; return x }
    fun main(): Int {
      var ok = 0
      if (v(1) < v(2) < v(3)) ok += 1
      if (v(5) < v(4) < v(9)) ok += 10
      return trace * 100 + ok
    }
  )";
  CHECK_EQ(run_int(src), 1235401);
}

TEST(front_chain_run_mutating_operands) {
  // An operand keeps the value it had when it was evaluated.
  CHECK(run_bool("fun main(): Boolean { var x = 1; return x < x++ + 1 < x + 1 && x == 2 }"));
  CHECK(run_bool("fun main(): Boolean { var x = 5; return 0 < x <= x++ && x == 6 }"));
  CHECK(run_bool("fun main(): Boolean { var x = 5; return 9 > x >= x-- && x == 4 }"));
}

TEST(front_chain_run_nothing_operand) {
  // The third operand runs, and returns, only if the first pair holds.
  const char* src = "fun f(x: Int): Int { if (0 < x < return 7) return 1; return 2 }\n"
                    "fun main(): Int = f(5) * 10 + f(-5)";
  CHECK_EQ(run_int(src), 72);
}

TEST(front_chain_smart_casts) {
  compile_ok("fun f(a: Int?): Int { if (0 < 1 < a!!) return a; return 0 }");
  compile_ok("fun f(a: Int?): Int { val r = 0 < a!! < 10; return a }");
  // A later operand may not run, so it proves nothing when the chain is false.
  CHECK(contains(compile_err("fun f(a: Int?): Int { if (0 < 1 < a!!) return 0; return a }"), "type mismatch"));
  CHECK(contains(compile_err("fun f(a: Int?): Int { val r = 1 < 0 < a!!; return a }"), "type mismatch"));
}

TEST(front_chain_errors) {
  CHECK(contains(compile_err("fun f(x: Int): Boolean = 0 < x > 10"), "cannot mix '<' and '>'"));
  CHECK(contains(compile_err("fun f(x: Int): Boolean = 0 >= x <= 10"), "cannot mix '>=' and '<='"));
  CHECK(contains(compile_err("fun f(x: Long, y: Int): Boolean = 0 < y < x"), "cannot be applied to Int and Long"));
  CHECK(compile_err("fun f(s: String): Int = \"a\" < s < \"c\"") != "");  // Strings compare through `compareTo`
  // Parentheses end a chain.
  CHECK(contains(compile_err("fun f(x: Int): Boolean = (0 < x) < 10"), "cannot be applied to Boolean and Int"));
  CHECK(contains(compile_err("fun f(x: Int): Boolean = 0 < (x < 10)"), "cannot be applied to Int and Boolean"));
}

TEST(front_chain_leaves_equality) {
  CHECK(run_bool("fun main(): Boolean { val a = false; val b = false; return a == b == true }"));
  CHECK(run_bool("fun main(): Boolean { val x = 5; return 0 < x == x < 10 }"));
}
