// kit:ignore-diagnostics
// Ported from tests/compiler/arrays.cpp and tests/compiler/array_views.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun arrayErrors() {
    assertRejects("fun f(a: IntArray) {}", "unresolved type 'IntArray'")
    assertRejects("fun f() = arrayOf()", "cannot infer the element type of 'arrayOf'")
    assertRejects("fun f() = Array(3)", "needs an initializer lambda")
    assertRejects("fun f(a: Array<Int>) { a.size = 5 }", "'size' is a val and cannot be reassigned")
    assertRejects("fun f(a: Array<Int>?) = a[0]", "only safe (?.) or non-null asserted (!!.)")
    assertRejects("fun f(a: Array<Int>) = a.indices", "'indices' can only be used as a 'for' loop iterable")
}

@Test
fun arrayViewErrors() {
    val e = compileErr(
        "\n" +
            "fun main() {\n" +
            "    val i = ImmutableArray<Int>(3)\n" +
            "    val v: ReadOnlyArray<Int> = i\n" +
            "    i[0] = 1\n" +
            "    v[0] += 1\n" +
            "    val m: Array<Int> = v\n" +
            "    val n: ImmutableArray<Int> = Array<Int>(1)\n" +
            "    i.unsafeFreeze()\n" +
            "    val r = ReadOnlyArray<Int>(1)\n" +
            "}\n"
    )
    assertThat(e).contains("cannot assign to an element of ImmutableArray<Int>")
    assertThat(e).contains("cannot assign to an element of ReadOnlyArray<Int>")
    assertThat(e).contains("expected Array<Int>, found ReadOnlyArray<Int>")
    assertThat(e).contains("expected ImmutableArray<Int>, found Array<Int>")
    assertThat(e).contains("'unsafeFreeze' needs an Array")
    assertThat(e).contains("'ReadOnlyArray' cannot be constructed")
}
