// kit:ignore-diagnostics
// Ported from tests/compiler/generics_collections.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun anyDiagnostics() {
    assertRejects("fun f(a: Any): String = a", "String")
    assertRejects("class Any", "'Any' cannot be used as a class name")
    assertRejects("class P { fun equals(other: P): Boolean = true }", "declare 'operator fun equals'")
    assertRejects("class P { fun hashCode(): ULong = 1uL }", "needs 'override'")
    assertRejects("fun <T : Any> f(x: T) {}", "'Any' is not supported as a bound yet")
}

private fun tupleDecls(rest: String): String = "type P = (x: Int, y: Int)\ntype S = (w: Int, h: Int)\n" + rest

@Test
fun tuplesDiagnostics() {
    assertRejects(tupleDecls("fun f(p: P): S = p"), "expected (w: Int, h: Int), found (x: Int, y: Int)")
    assertRejects(tupleDecls("fun f(p: P) = p === p"), "they have no identity")
    assertRejects(tupleDecls("fun f(p: P) { val (a, b, c) = p }"), "has 2 fields, but 3 names")
    assertRejects(tupleDecls("fun f(p: P) { p.x = 1 }"), "cannot be reassigned")
    assertRejects("fun f() { val (a, b) = 1 }", "only tuples can be destructured")
    assertRejects("fun f() { val p = (x = 1, 2) }", "name every field")
    assertRejects("fun f(p: (x: Int)) {}", "at least two fields")
    assertRejects("type A = B\ntype B = A", "refers to itself")
    assertRejects("typealias A = Int", "write 'type Name = Type'")
}

@Test
fun operatorEqualsDiagnostics() {
    assertRejects("class P { operator fun equals(other: P): Boolean = true }", "needs 'fun hashCode(): ULong'")
    assertRejects(
        "class P(val x: Int) {\n override fun hashCode(): ULong = x.toULong()\n" +
            "operator fun equals(other: String): Boolean = true }",
        "must have type P"
    )
    assertRejects(
        "class P { operator fun same(other: P): Boolean = true }",
        "'operator' is only allowed on member functions named"
    )
}

@Test
fun genericsErrors() {
    assertRejects("class A<T>\nfun f(x: A) {}", "expects 1 type argument, got 0")
    assertRejects("class A<T>\nfun f(x: A<Int, String>) {}", "expects 1 type argument, got 2")
    assertRejects("class A<T, T>", "duplicate type parameter 'T'")
    assertRejects("enum class E<T> { A }", "enum classes cannot have type parameters")
    assertRejects(
        "trait Base\n" +
            "class Other\n" +
            "fun <T : Base> f(x: T) {}\n" +
            "fun g() = f(Other())",
        "does not satisfy upper bound Base"
    )
    assertRejects(
        "fun <T> empty(): ArrayList<T> = ArrayList()\nfun main() { empty() }",
        "cannot infer type argument for 'T'"
    )
    assertRejects(
        "class Wrap<T>(val x: T)\n" +
            "class Bad<T>(val next: Bad<Wrap<T>>?)\n" +
            "fun main() { val b = Bad<Int>(null) }",
        "nests too deeply"
    )
    assertRejects("fun <T> f(x: T): Any? { val y: T? = x; return y }", "type mismatch")
    assertRejects("fun <T> f(x: T?) = x === null", "operator '===' cannot be applied")
}

@Test
fun genericVirtualErrorsDiagnostics() {
    val mismatch = compileErr(
        "trait I { fun f(): Int }\n" +
            "class C : I { override fun f(): Long = 1L }"
    )
    assertThat(countOf(mismatch, "return type of 'f' is Long")).isEqualTo(1)
    assertRejects(
        "trait I { fun <R> m(r: R): R }\n" +
            "class A : I { override fun <R, S> m(r: R): R = r }",
        "overrides nothing"
    )
    assertRejects(
        "trait B { fun <T> g(t: T): Int = 1 }\n" +
            "class C : B { override fun <T> g(t: T): Long = 1L }",
        "return type of 'g' is Long, expected Int"
    )
    assertRejects(
        "trait B { fun <T> g(t: T): Int = 1 }\nclass D : B { fun <T> g(t: T): Int = 2 }",
        "implements trait method and needs 'override'"
    )
    assertRejects(
        "trait B { final fun <T> f(t: T): T = t }\n" +
            "class C : B { override fun <T> f(t: T): T = t }",
        "cannot override final method 'B.f'"
    )
    assertRejects(
        "trait Base\n" +
            "trait J { fun <R : Base> m(r: R): Int }\n" +
            "class E : J { override fun <R> m(r: R): Int = 1 }",
        "needs the bound of 'R'"
    )
    assertRejects("trait J { fun <R> m(r: R): Int }\nclass F : J", "does not implement 'J.m'")
}
