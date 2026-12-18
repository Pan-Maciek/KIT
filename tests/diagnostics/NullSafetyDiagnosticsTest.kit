// kit:ignore-diagnostics
// Ported from tests/compiler/null_safety.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun nullSafetyErrors() {
    assertRejects(
        "class A(val x: Int)\nfun f(a: A?) = a.x",
        "only safe (?.) or non-null asserted (!!.) calls are allowed on a nullable receiver of type A?"
    )
    assertRejects("class A(val x: Int)\nfun f(a: A?): A = a", "type mismatch: expected A, found A?")
    assertRejects("class A\nfun f(): A = null", "null cannot be a value of the non-null type A")
    assertRejects("fun f(a: Int?): Int = a + 1", "operator '+' cannot be applied to Int? and Int")
    assertRejects("fun f(a: Int?): Int = a", "type mismatch: expected Int, found Int?")
    assertRejects("fun f(a: Int?): Long? = a", "type mismatch: expected Long?, found Int?")
    assertRejects("fun f(a: Int?, b: Long?) = a == b", "operator '==' cannot be applied to Int? and Long?")
    // Reassignment invalidates smart cast.
    assertRejects(
        "class A(val x: Int)\n" +
            "fun f(a: A?): Int { var p = a; if (p != null) { p = null; return p.x }; return 0 }",
        "only safe (?.) or non-null asserted (!!.) calls are allowed"
    )
    // Loop assignment invalidates smart cast on loop entry.
    assertRejects(
        "class A(val x: Int)\n" +
            "fun f(a: A): Int { var p: A? = a; while (true) { val v = p.x; p = null }; return 0 }",
        "only safe (?.) or non-null asserted (!!.) calls are allowed"
    )
}
