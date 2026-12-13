#include "compiler/support.h"

TEST(front_type_error_int_plus_long) {
  CHECK_EQ(compile_err("fun main(a: Int, b: Long) = a + b"),
           "t.k:1:31: error: operator '+' cannot be applied to Int and Long");
  CHECK(contains(compile_err("fun main(a: Int, b: Double): Boolean = a < b"),
                 "operator '<' cannot be applied to Int and Double"));
  CHECK(contains(compile_err("fun main(a: Long): Int = a"), "type mismatch: expected Int, found Long"));
  CHECK(contains(compile_err("fun f() { val x: Double = 1 }"), "type mismatch: expected Double, found Int"));
  CHECK(contains(compile_err("fun f(b: Boolean) = b + 1"), "operator '+' cannot be applied to Boolean and Int"));
  CHECK(contains(compile_err("fun f(a: Int, b: Long) = a == b"), "operator '==' cannot be applied to Int and Long"));
}

TEST(front_type_error_wrong_arg_count) {
  CHECK_EQ(compile_err("fun add(a: Int, b: Int): Int = a + b\nfun main(): Int = add(1)\n"),
           "t.k:2:19: error: no value passed for parameter 'b' of 'add' (expected 2 arguments, got 1)");
  CHECK(contains(compile_err("fun f(a: Int) = a\nfun main() = f(1, 2)"),
                 "t.k:2:19: error: too many arguments for 'f': expected 1, got 2"));
  CHECK(contains(compile_err("fun f(a: Int) = a\nfun main() = f(1L)"),
                 "t.k:2:16: error: type mismatch: expected Int, found Long"));
}

TEST(front_type_error_if_without_else) {
  CHECK_EQ(compile_err("fun main(c: Boolean): Int {\n  val x = if (c) 1\n  return x\n}"),
           "t.k:2:11: error: 'if' must have both main and 'else' branches if used as an expression");
  CHECK(contains(compile_err("fun main(c: Boolean): Int = if (c) 1 else 2L"),
                 "incompatible types in 'if' branches: Int and Long"));
  CHECK(contains(compile_err("fun main(x: Int): Int = when (x) { 1 -> 2 }"), "'when' expression must be exhaustive"));
}

TEST(front_type_error_return) {
  CHECK_EQ(compile_err("fun main(): Int {\n  return true\n}"), "t.k:2:10: error: type mismatch: expected Int, found Boolean");
  CHECK_EQ(compile_err("fun main(): Int {\n  val x = 1\n}"),
           "t.k:3:1: error: missing 'return' in function 'main' with return type Int");
  CHECK(contains(compile_err("fun main(): Int { return }"), "must return a value of type Int"));
  CHECK(contains(compile_err("fun f() { return 1 }"), "type mismatch: expected Unit, found Int"));
  CHECK(contains(compile_err("fun f(c: Boolean): Int { if (c) return 1 }"), "missing 'return'"));
  CHECK(contains(compile_err("fun f(n: Int) = if (n < 1) 1 else n * f(n - 1)"),
                 "cannot infer the return type of 'f' because it is used recursively"));
  CHECK(contains(compile_err("fun f() = return"), "'return' is not allowed in 'f'"));
  // A loop that may exit does not count as a return.
  CHECK(contains(compile_err("fun f(c: Boolean): Int { while (true) { if (c) break } }"), "missing 'return'"));
  CHECK(contains(compile_err("fun f(c: Boolean): Int { do { if (c) continue; return 1 } while (c) }"),
                 "missing 'return'"));
}

TEST(front_type_error_undefined_names) {
  CHECK_EQ(compile_err("fun main(): Int = y"), "t.k:1:19: error: unresolved reference 'y'");
  CHECK_EQ(compile_err("fun main(): Int = foo(1)"), "t.k:1:19: error: unresolved reference 'foo'");
  CHECK(contains(compile_err("fun main(x: Foo) {}"), "t.k:1:13: error: unresolved type 'Foo'"));
  CHECK(contains(compile_err("fun g() {}\nfun main() { val x = g }"), "function 'g' cannot be used as a value"));
  CHECK(contains(compile_err("fun main(x: Int) = x.foo()"), "unresolved reference 'foo' on Int"));
  CHECK(contains(compile_err("fun main(x: Int) = x()"), "'x' is not a function"));
  CHECK(contains(compile_err("fun main(): Int {\n  if (true) { val z = 1 }\n  return z\n}"),
                 "t.k:3:10: error: unresolved reference 'z'"));
  CHECK(contains(compile_err("fun main(): Int {\n  val q = q + 1\n  return q\n}"), "t.k:2:11: error: unresolved reference 'q'"));
}

TEST(front_type_error_assign_to_val) {
  CHECK_EQ(compile_err("fun main() {\n  val x = 1\n  x = 2\n}"), "t.k:3:3: error: 'x' is a val and cannot be reassigned");
  CHECK(contains(compile_err("fun main(p: Int) { p += 1 }"), "'p' is a val and cannot be reassigned"));
  CHECK(contains(compile_err("fun main() { for (i in 0..3) i++ }"), "'i' is a val and cannot be reassigned"));
  CHECK(contains(compile_err("fun main() { var b = true; b++ }"), "operator '++' cannot be applied to Boolean"));
  CHECK(contains(compile_err("fun main() { var x = 1; x += 1L }"), "operator '+=' cannot be applied to Int and Long"));
  CHECK(contains(compile_err("fun main() { 1 = 2 }"), "invalid target for assignment"));
}

TEST(front_type_error_misc) {
  CHECK(contains(compile_err("fun main() { break }"), "'break' is not allowed outside a loop"));
  CHECK(contains(compile_err("fun main() { val x = 1\n val x = 2 }"), "conflicting declarations"));
  CHECK(contains(compile_err("fun f() {}\nfun f() {}"), "t.k:2:5: error: conflicting overloads"));
  CHECK(contains(compile_err("class A { fun f(x: Int) {}\n fun f(y: Int) {} }"), "conflicting overloads: method 'f'"));
  CHECK(contains(compile_err("fun p(s: String): Int = 1\nfun p(n: Int): String = \"\""),
                 "'p' overloads return Int, but p(Int) returns String"));
  CHECK(contains(compile_err("fun f(a: Int) {}\nfun f(a: Long) {}\nfun main() { f(\"\") }"),
                 "no overload of 'f' takes these arguments; candidates: f(Int), f(Long)"));
  CHECK(contains(compile_err("fun f(a: String?) {}\nfun f(a: Array<Int>?) {}\nfun main() { f(null) }"),
                 "call of 'f' is ambiguous between: f(String?), f(Array<Int>?)"));
  CHECK(contains(compile_err("class B<T> { fun f(t: T) {}\n fun f(n: Int) {} }\nfun main() { B<Int>().f(1) }"),
                 "call of 'f' is ambiguous"));
  CHECK(contains(compile_err("fun main() {}\nfun main(n: Int) {}"), "'main' cannot be overloaded"));
  CHECK(contains(compile_err("fun main() { val r = 1..2 }"), "ranges can only be used in 'for' loops"));
  CHECK(contains(compile_err("fun main() { val a = 1; for (i in a..2L) {} }"), "range bounds must both be Int, UInt, Long, ULong or Char"));
  CHECK(contains(compile_err("fun main() { for (i in 1..9 step 0) {} }"), "step must be positive"));
  CHECK(contains(compile_err("fun main() { for (i: Long in 1..9) {} }"), "loop variable type Long does not match"));
  CHECK(contains(compile_err("fun main(): Int = 2147483648 + 0"), "type mismatch: expected Int, found Long"));
  CHECK(contains(compile_err("fun main(): Int = 3000000000"), "integer literal 3000000000 is out of range for Int"));
  CHECK(contains(compile_err("fun main(x: Int) = when (x) { in 1L..2L -> 1; else -> 2 }"),
                 "incompatible types: Int subject and LongRange condition"));
  CHECK(contains(compile_err("fun main(x: Int) = if (x) 1 else 2"), "type mismatch: expected Boolean, found Int"));
  CHECK(contains(compile_err("fun main(x: Long) = x shl 1L"), "type mismatch: expected Int, found Long"));
  CHECK(contains(compile_err("fun main(x: Double) = x.inv()"), "unresolved reference 'inv' on Double"));
  CHECK(contains(compile_err("fun main(x: Int) = x foo 1"), "unresolved infix function 'foo' for Int"));
  CHECK(contains(compile_err("fun main(x: Int) = x in 1..9 step 2"), "'in' checks on stepped progressions"));
  CHECK(contains(compile_err("fun main(x: Unit) {}"), "parameters of type Unit are not supported"));
}

TEST(front_type_errors_are_collected) {
  std::string e = compile_err(
      "fun main(): Int {\n"
      "  val a: Int = 1L\n"
      "  val b = nope\n"
      "  val c = true + 1\n"
      "  return a + b + c\n"  // no cascade: b and c are <error>
      "}\n");
  CHECK(contains(e, "t.k:2:16: error: type mismatch"));
  CHECK(contains(e, "t.k:3:11: error: unresolved reference 'nope'"));
  CHECK(contains(e, "t.k:4:16: error: operator '+'"));
  CHECK(e.find("t.k:5:") == std::string::npos);
}
