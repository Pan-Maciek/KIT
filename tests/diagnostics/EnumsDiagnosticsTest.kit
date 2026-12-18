// kit:ignore-diagnostics
// Ported from tests/compiler/enums.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun enumErrorsDiagnostics() {
    assertRejects("enum class E { A, B }\nfun f(e: E): Int = when (e) { E.A -> 1 }", "must be exhaustive")
    assertRejects(
        "enum class E { A, B }\n" +
            "fun f(e: E?): Int = when (e) { E.A -> 1\n" +
            " E.B -> 2 }",
        "must be exhaustive"
    )
    assertRejects("enum class E { A }\nfun f() = E()", "enum class 'E' cannot be instantiated directly")
    assertRejects("enum class E { A, B }\nfun f() { E.A = E.B }", "'A' is a val and cannot be reassigned")
    assertRejects("enum class E { A, A }", "enum entry 'A' is already declared")
    assertRejects("enum class E { entries }", "reserved for the entries array")
    assertRejects("enum class E(val name: String) { A(\"x\") }", "property 'name' is already declared")
    assertRejects("enum class E(val x: Int) { A }", "no value passed for parameter 'x'")
    assertRejects("enum class E { A }\nfun f() = E.Nope", "unresolved enum entry 'Nope'")
    assertRejects("enum class E { A }\nfun f() = E?.A", "safe access '?.' cannot be used on enum class 'E'")
}
