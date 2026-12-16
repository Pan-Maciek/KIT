#include "support.h"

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

