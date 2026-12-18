// kit:ignore-diagnostics
// Ported from tests/compiler/comparison_chains.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun chainSmartCastsDiagnostics() {
    // A later operand may not run, so it proves nothing when the chain is false.
    assertRejects("fun f(a: Int?): Int { if (0 < 1 < a!!) return 0; return a }", "type mismatch")
    assertRejects("fun f(a: Int?): Int { val r = 1 < 0 < a!!; return a }", "type mismatch")
}

@Test
fun chainErrorsDiagnostics() {
    assertRejects("fun f(x: Int): Boolean = 0 < x > 10", "cannot mix '<' and '>'")
    assertRejects("fun f(x: Int): Boolean = 0 >= x <= 10", "cannot mix '>=' and '<='")
    assertRejects("fun f(x: Long, y: Int): Boolean = 0 < y < x", "cannot be applied to Int and Long")
    // Strings compare through `compareTo`
    assertThat(compileErr("fun f(s: String): Int = \"a\" < s < \"c\"").isEmpty()).isFalse()
    // Parentheses end a chain.
    assertRejects("fun f(x: Int): Boolean = (0 < x) < 10", "cannot be applied to Boolean and Int")
    assertRejects("fun f(x: Int): Boolean = 0 < (x < 10)", "cannot be applied to Int and Boolean")
}
