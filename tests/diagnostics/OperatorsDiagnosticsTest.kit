// kit:ignore-diagnostics
// Ported from tests/compiler/operators.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

private fun withV(rest: String): String = "class V {\n" + rest

// Operator functions: each operator syntax calls the member declared `operator`.
@Test
fun operatorErrors() {
    assertRejects(withV("fun plus(o: V): V = o }\nfun f() { V() + V() }"), "must be declared 'operator'")
    assertRejects(withV("fun get(i: Int): Int = i }\nfun f() { V()[0] }"), "must be declared 'operator'")
    assertRejects(withV("operator fun foo() {} }"), "only allowed on member functions named")
    assertRejects("operator fun plus(a: Int): Int = a", "only allowed on member functions")
    assertRejects(withV("operator fun plus(): V = this }"), "takes one parameter")
    assertRejects(withV("operator fun set(i: Int) {} }"), "at least two parameters")
    assertRejects(
        withV("operator fun contains(o: V): Int = 0 }\nfun f() { V() in V() }"),
        "must return Boolean"
    )
    assertRejects(
        withV("operator fun compareTo(o: V): Boolean = true }\nfun f() { V() < V() }"),
        "must return Int"
    )
    assertRejects(
        withV(
            "operator fun plus(o: V): V = o\n operator fun plusAssign(o: V) {} }\n" +
                "fun f() { var a = V(); a += a }"
        ),
        "is ambiguous"
    )
    assertRejects(
        withV("operator fun plus(o: V): V = o }\nfun f() { val a = V(); a += a }"),
        "is a val and cannot be reassigned"
    )
    assertRejects(
        withV("operator fun set(i: Int, o: V) {} }\nfun f() { V()[0] += 1 }"),
        "does not support compound indexed assignment"
    )
    assertRejects(
        withV("operator fun get(i: Int): Int = i }\nfun f() { V()[0] += 1 }"),
        "does not support compound indexed assignment"
    )
    assertRejects("fun f() { Array<Int>(1)[0, 1] }", "takes one index")
}
