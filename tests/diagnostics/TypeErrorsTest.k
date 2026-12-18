// kit:ignore-diagnostics
// Ported from tests/compiler/type_errors.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun typeErrorIntPlusLong() {
    assertThat(compileErr("fun main(a: Int, b: Long) = a + b"))
        .isEqualTo("t.k:1:31: error: operator '+' cannot be applied to Int and Long")
    assertRejects(
        "fun main(a: Int, b: Double): Boolean = a < b",
        "operator '<' cannot be applied to Int and Double"
    )
    assertRejects("fun main(a: Long): Int = a", "type mismatch: expected Int, found Long")
    assertRejects("fun f() { val x: Double = 1 }", "type mismatch: expected Double, found Int")
    assertRejects("fun f(b: Boolean) = b + 1", "operator '+' cannot be applied to Boolean and Int")
    assertRejects("fun f(a: Int, b: Long) = a == b", "operator '==' cannot be applied to Int and Long")
}

@Test
fun typeErrorWrongArgCount() {
    assertThat(compileErr("fun add(a: Int, b: Int): Int = a + b\nfun main(): Int = add(1)\n"))
        .isEqualTo("t.k:2:19: error: no value passed for parameter 'b' of 'add' (expected 2 arguments, got 1)")
    assertRejects(
        "fun f(a: Int) = a\nfun main() = f(1, 2)",
        "t.k:2:19: error: too many arguments for 'f': expected 1, got 2"
    )
    assertRejects(
        "fun f(a: Int) = a\nfun main() = f(1L)",
        "t.k:2:16: error: type mismatch: expected Int, found Long"
    )
}

@Test
fun typeErrorIfWithoutElse() {
    assertThat(compileErr("fun main(c: Boolean): Int {\n  val x = if (c) 1\n  return x\n}"))
        .isEqualTo("t.k:2:11: error: 'if' must have both main and 'else' branches if used as an expression")
    assertRejects(
        "fun main(c: Boolean): Int = if (c) 1 else 2L",
        "incompatible types in 'if' branches: Int and Long"
    )
    assertRejects("fun main(x: Int): Int = when (x) { 1 -> 2 }", "'when' expression must be exhaustive")
}

@Test
fun typeErrorReturn() {
    assertThat(compileErr("fun main(): Int {\n  return true\n}"))
        .isEqualTo("t.k:2:10: error: type mismatch: expected Int, found Boolean")
    assertThat(compileErr("fun main(): Int {\n  val x = 1\n}"))
        .isEqualTo("t.k:3:1: error: missing 'return' in function 'main' with return type Int")
    assertRejects("fun main(): Int { return }", "must return a value of type Int")
    assertRejects("fun f() { return 1 }", "type mismatch: expected Unit, found Int")
    assertRejects("fun f(c: Boolean): Int { if (c) return 1 }", "missing 'return'")
    assertRejects(
        "fun f(n: Int) = if (n < 1) 1 else n * f(n - 1)",
        "cannot infer the return type of 'f' because it is used recursively"
    )
    assertRejects("fun f() = return", "'return' is not allowed in 'f'")
    // A loop that may exit does not count as a return.
    assertRejects("fun f(c: Boolean): Int { while (true) { if (c) break } }", "missing 'return'")
    assertRejects("fun f(c: Boolean): Int { do { if (c) continue; return 1 } while (c) }", "missing 'return'")
}

@Test
fun typeErrorUndefinedNames() {
    assertThat(compileErr("fun main(): Int = y")).isEqualTo("t.k:1:19: error: unresolved reference 'y'")
    assertThat(compileErr("fun main(): Int = foo(1)")).isEqualTo("t.k:1:19: error: unresolved reference 'foo'")
    assertRejects("fun main(x: Foo) {}", "t.k:1:13: error: unresolved type 'Foo'")
    assertRejects("fun g() {}\nfun main() { val x = g }", "function 'g' cannot be used as a value")
    assertRejects("fun main(x: Int) = x.foo()", "unresolved reference 'foo' on Int")
    assertRejects("fun main(x: Int) = x()", "'x' is not a function")
    assertRejects(
        "fun main(): Int {\n" +
            "  if (true) { val z = 1 }\n" +
            "  return z\n" +
            "}",
        "t.k:3:10: error: unresolved reference 'z'"
    )
    assertRejects(
        "fun main(): Int {\n" +
            "  val q = q + 1\n" +
            "  return q\n" +
            "}",
        "t.k:2:11: error: unresolved reference 'q'"
    )
}

@Test
fun typeErrorAssignToVal() {
    assertThat(compileErr("fun main() {\n  val x = 1\n  x = 2\n}"))
        .isEqualTo("t.k:3:3: error: 'x' is a val and cannot be reassigned")
    assertRejects("fun main(p: Int) { p += 1 }", "'p' is a val and cannot be reassigned")
    assertRejects("fun main() { for (i in 0..3) i++ }", "'i' is a val and cannot be reassigned")
    assertRejects("fun main() { var b = true; b++ }", "operator '++' cannot be applied to Boolean")
    assertRejects("fun main() { var x = 1; x += 1L }", "operator '+=' cannot be applied to Int and Long")
    assertRejects("fun main() { 1 = 2 }", "invalid target for assignment")
}

@Test
fun typeErrorMisc() {
    assertRejects("fun main() { break }", "'break' is not allowed outside a loop")
    assertRejects("fun main() { val x = 1\n val x = 2 }", "conflicting declarations")
    assertRejects("fun f() {}\nfun f() {}", "t.k:2:5: error: conflicting overloads")
    assertRejects("class A { fun f(x: Int) {}\n fun f(y: Int) {} }", "conflicting overloads: method 'f'")
    assertRejects(
        "fun p(s: String): Int = 1\nfun p(n: Int): String = \"\"",
        "'p' overloads return Int, but p(Int) returns String"
    )
    assertRejects(
        "fun f(a: Int) {}\n" +
            "fun f(a: Long) {}\n" +
            "fun main() { f(\"\") }",
        "no overload of 'f' takes these arguments; candidates: f(Int), f(Long)"
    )
    assertRejects(
        "fun f(a: String?) {}\n" +
            "fun f(a: Array<Int>?) {}\n" +
            "fun main() { f(null) }",
        "call of 'f' is ambiguous between: f(String?), f(Array<Int>?)"
    )
    assertRejects(
        "class B<T> { fun f(t: T) {}\n" +
            " fun f(n: Int) {} }\n" +
            "fun main() { B<Int>().f(1) }",
        "call of 'f' is ambiguous"
    )
    assertRejects("fun main() {}\nfun main(n: Int) {}", "'main' cannot be overloaded")
    assertRejects("fun main() { val r = 1..2 }", "ranges can only be used in 'for' loops")
    assertRejects(
        "fun main() { val a = 1; for (i in a..2L) {} }",
        "range bounds must both be Int, UInt, Long, ULong or Char"
    )
    assertRejects("fun main() { for (i in 1..9 step 0) {} }", "step must be positive")
    assertRejects("fun main() { for (i: Long in 1..9) {} }", "loop variable type Long does not match")
    assertRejects("fun main(): Int = 2147483648 + 0", "type mismatch: expected Int, found Long")
    assertRejects("fun main(): Int = 3000000000", "integer literal 3000000000 is out of range for Int")
    assertRejects(
        "fun main(x: Int) = when (x) { in 1L..2L -> 1; else -> 2 }",
        "incompatible types: Int subject and LongRange condition"
    )
    assertRejects("fun main(x: Int) = if (x) 1 else 2", "type mismatch: expected Boolean, found Int")
    assertRejects("fun main(x: Long) = x shl 1L", "type mismatch: expected Int, found Long")
    assertRejects("fun main(x: Double) = x.inv()", "unresolved reference 'inv' on Double")
    assertRejects("fun main(x: Int) = x foo 1", "unresolved infix function 'foo' for Int")
    assertRejects("fun main(x: Int) = x in 1..9 step 2", "'in' checks on stepped progressions")
    assertRejects("fun main(x: Unit) {}", "parameters of type Unit are not supported")
}

@Test
fun typeErrorsAreCollected() {
    val e = compileErr(
        "fun main(): Int {\n" +
            "  val a: Int = 1L\n" +
            "  val b = nope\n" +
            "  val c = true + 1\n" +
            "  return a + b + c\n" +  // no cascade: b and c are <error>
            "}\n"
    )
    assertThat(e).contains("t.k:2:16: error: type mismatch")
    assertThat(e).contains("t.k:3:11: error: unresolved reference 'nope'")
    assertThat(e).contains("t.k:4:16: error: operator '+'")
    assertThat(e.contains("t.k:5:")).isFalse()
}
