// kit:ignore-diagnostics
// Ported from tests/compiler/inline_fields.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

private fun inlineClass(cls: String): String = cls + "\nfun main(): Int = 0\n"

private fun inlineBody(body: String): String =
    "class A(n: Int) {\n  private inline val a = Array<Int>(n)\n" + body + "\n}\nfun main(): Int = 0\n"

// `private inline val` primitive arrays (docs/design/inline-fields.md, stage 1A): the array lives in the
// object itself, after the fixed fields.
@Test
fun inlineArrayDiagnostics() {
    assertRejects(
        inlineClass("open class A(n: Int) { private inline val a = Array<Int>(n) }"),
        "'open' is not supported"
    )
    assertRejects(
        inlineClass("abstract class A(n: Int) { private inline val a = Array<Int>(n) }"),
        "'abstract' is not supported"
    )
    assertRejects(
        inlineClass("trait A { private inline val a: Array<Int> = Array<Int>(1) }"),
        "a trait cannot have an 'inline' property"
    )
    assertRejects(
        inlineClass("class A<T>(n: Int) { private inline val a = Array<Int>(n) }"),
        "cannot be declared in a generic class"
    )
    assertRejects(
        inlineClass(
            "class A(n: Int) {\n private inline val a = Array<Int>(n)\n private inline val b = Array<Int>(n) }"
        ),
        "only one 'inline' property"
    )
    assertRejects(
        inlineClass("class A(n: Int) { private inline val a = arrayOfNulls<String>(n) }"),
        "'Array' or 'ImmutableArray' of a primitive type"
    )
    assertRejects(
        inlineClass("class A(n: Int) { private inline val a = Array<Int?>(n) { null } }"),
        "of a primitive type"
    )
    assertRejects(
        inlineClass("class A(n: Int) { private inline val a: Array<Int>? = Array<Int>(n) }"),
        "of a primitive type"
    )
    assertRejects(
        inlineClass("class A(n: Int) { private inline val a: ReadOnlyArray<Int> = Array<Int>(n) }"),
        "of a primitive type"
    )
    assertRejects(
        inlineClass("class A(n: Int) { private inline var a = Array<Int>(n) }"),
        "only allowed on 'private val'"
    )
    assertRejects(inlineClass("class A(n: Int) { inline val a = Array<Int>(n) }"), "must be 'private'")
    assertRejects(inlineClass("class A(n: Int) { private inline val a: Array<Int> }"), "must be initialized")
    assertRejects(
        inlineClass("fun make(n: Int): Array<Int> = Array<Int>(n)\nclass A(n: Int) { private inline val a = make(n) }"),
        "must be 'Array<T>(n)'"
    )
    assertRejects(
        inlineClass("class A(n: Int) { val m = 2\n private inline val a = Array<Int>(m) }"),
        "cannot use 'this'"
    )
    assertRejects(
        inlineClass("class A(n: Int) { fun n2(): Int = 2\n private inline val a = Array<Int>(n2()) }"),
        "cannot use 'this'"
    )
    // A class with an inline array is final: nothing can extend any class.
    assertRejects(
        inlineClass("class A(n: Int) { private inline val a = Array<Int>(n) }\nclass B(n: Int) : A(n)"),
        "cannot inherit from class 'A'; classes are final"
    )
}

@Test
fun inlineArrayEscapes() {
    val msg = "can only be indexed, iterated"
    assertRejects(inlineBody("  fun f(): Array<Int> = a"), msg)
    assertRejects(inlineBody("  fun f(): Int { val x = a\n return x[0] }"), msg)
    assertRejects(inlineBody("  fun f(): Int = take(a)\n  fun take(x: Array<Int>): Int = x[0]"), msg)
    assertRejects(inlineBody("  fun f(): Int = this.a.toList().size"), msg)
    assertRejects(inlineBody("  fun f(): Int { val g = { a[0] }\n return g() }\n  fun h(): Any = a"), msg)
    assertRejects(inlineBody("  fun f(): Boolean = a == a"), msg)
    assertRejects(inlineBody("  fun f() { a = Array<Int>(1) }"), "val")
}
