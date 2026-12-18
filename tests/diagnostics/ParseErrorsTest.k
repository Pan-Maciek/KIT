// kit:ignore-diagnostics
// Ported from tests/compiler/parse_errors.cpp.

import kit.collection.*
import kit.core.*
import kit.test.*

@Test
fun parseErrorPositions() {
    assertThat(compileErr("fun main(): Int {\n  return (1 + 2\n}\n"))
        .isEqualTo("t.k:3:1: error: expected ')' to close the parenthesized expression, found '}'")
    assertThat(compileErr("fun main() {\n  val x = 1 val y = 2\n}\n"))
        .isEqualTo("t.k:2:13: error: unexpected 'val'; use ';' or a newline to separate statements")
    assertThat(compileErr("fun main() {\n  val = 3\n}"))
        .isEqualTo("t.k:2:7: error: expected identifier (variable name), found '='")
    assertThat(compileErr("fun main(): Int {\n  return 1 +\n}"))
        .isEqualTo("t.k:3:1: error: expected an expression, found '}'")
    assertThat(compileErr("fun f() {}\npackage foo\n"))
        .isEqualTo("t.k:2:1: error: 'package' must be the first declaration in a file")
    assertThat(compileErr("fun f(x Int) {}"))
        .isEqualTo("t.k:1:9: error: expected ':' after parameter name, found identifier 'Int'")
    assertThat(compileErr("fun f() {"))
        .isEqualTo("t.k:1:10: error: expected '}' to close the block, found end of file")
}

@Test
fun parseReportsMultipleErrors() {
    val e = compileErr(
        "fun a() {\n" +
            "  val = 1\n" +
            "  val ok = 2\n" +
            "  if x) {}\n" +
            "}\n" +
            "fun b() { return +* }\n"
    )
    assertThat(e).contains("t.k:2:7:")
    assertThat(e).contains("t.k:4:6: error: expected '(' after 'if', found identifier 'x'")
    assertThat(e).contains("t.k:6:19: error: expected an expression, found '*'")
}

@Test
fun parseUnsupported() {
    assertRejects("fun f() { val x = object : Any {} }", "anonymous 'object' expressions are not supported yet")
    assertRejects("fun f() { val x = null }", "cannot infer the type of 'x' from 'null'")
    assertRejects("fun f() { var x: Int }", "must be initialized")
}

@Test
fun parseDeepNestingDoesNotCrash() {
    assertRejects("fun main(): Int = " + repeatString("(", 5000) + "1" + repeatString(")", 5000), "nested too deeply")
    assertRejects("fun main(): Int = 1" + repeatString(" + 1", 5000), "nested too deeply")
    assertRejects("fun main(): Int = " + repeatString("!", 5000) + "true", "nested too deeply")
    assertRejects("fun main(): Int = 1" + repeatString(".inv()", 5000), "nested too deeply")
    // Moderately long chains are fine.
    assertThat(compiles("fun main(): Int = 0" + repeatString(" + 1", 200))).isTrue()
}

@Test
fun parseGarbageDoesNotCrash() {
    val inputs = arrayListOf<String>()
    inputs.add("fun")
    inputs.add("fun (")
    inputs.add("fun f(")
    inputs.add("fun f() =")
    inputs.add("}}}}")
    inputs.add("fun f() { ) }")
    inputs.add("fun f() { when { -> } }")
    inputs.add("fun f() { for (in) {} }")
    inputs.add("fun f() { do }")
    inputs.add("fun f() = if")
    inputs.add("fun f() { x = = 1 }")
    inputs.add("fun f(): = 1")
    inputs.add("fun main() { 1..2.. }")
    inputs.add("fun f() { a b c d }")
    inputs.add("fun f() { (((( }")
    inputs.add("fun f() { if (true) else 1 }")
    inputs.add("\u0001\u0002")
    inputs.add("fun f() { 1 step 2 }")
    inputs.add("fun f() { when (val x) {} }")
    inputs.add("fun f() = when (1) { else -> 1; else -> 2 }")
    inputs.add("fun f(): Int { return return }")
    for (src in inputs) assertThat(compiles(src)).isFalse()
    assertThat(compiles("")).isTrue()  // an empty file is an empty module
}
