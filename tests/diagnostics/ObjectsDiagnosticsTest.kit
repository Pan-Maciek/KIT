// kit:ignore-diagnostics
// Ported from tests/compiler/objects.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun objectDeclarationErrors() {
    assertRejects("object B<T>", "an object cannot have type parameters")
    assertRejects("object C(val x: Int)", "an object cannot have constructor parameters")
    assertRejects("object A { constructor fun make(): A = A {} }", "an object cannot have 'constructor fun's")
    assertRejects("class K { object Inner }", "nested objects are not supported yet")
    assertRejects("class K { companion object }", "the 'companion' modifier is not supported yet")
    assertRejects("fun f() { object Local }", "an object can only be declared at the top level")
    assertRejects("sealed object A", "invalid modifier on object declaration")
    assertRejects(
        "object A { private inline val a = Array<Int>(4) }",
        "an 'inline' property cannot be declared in an object"
    )
    assertRejects("object A\nclass H { lateinit var a: A }", "'lateinit' cannot hold 'A'")
    assertRejects("error object A\nclass H { lateinit var a: A }", "'lateinit' cannot hold 'A'")
    assertRejects("enum class E { X }\nclass H { lateinit var e: E }", "'lateinit' cannot hold 'E'")
    assertRejects("object G\nval G: Int = 1", "'G' is already declared")
    assertRejects("class H\nobject H", "class 'H' is already declared")
    assertRejects("object H\nfun H(): Int = 1", "conflicts with the constructor")
    assertRejects("object H\nclass I : H", "cannot inherit from class 'H'")
}

@Test
fun objectUseErrors() {
    assertRejects("object A\nfun f() { A() }", "'A' is an object: use it without '()'")
    assertRejects("object A\nfun f() { A = 1 }", "'A' is an object and cannot be reassigned")
    assertRejects(
        "object A { val p: Int = A.q\n val q: Int = 1 }",
        "property 'q' must be initialized before it is used"
    )
    assertRejects("object A { val x: Int = 1 }\nfun f() { A.x = 2 }", "cannot be reassigned")
    val notYet = "is not initialized yet"
    assertRejects("enum class E(val v: Int) { X(E.Y.v), Y(1) }", notYet)
    assertRejects("enum class E(val v: Int) { X(E.X.v) }", notYet)
    assertRejects("enum class E(val v: Int) { X(E.entries.size) }", notYet)
    assertRejects("enum class E { P; val n: Int = E.entries.size }", notYet)
    assertRejects("enum class E { P; init { val p = E.P } }", notYet)
    assertRejects("enum class E { X }\nfun f() { val a: Array<E> = E.entries }", "Array<E>")
    assertRejects(
        "sealed trait S\n" +
            "object A : S\n" +
            "object B : S\n" +
            "fun f(s: S): Int = when (s) { A -> 1 }",
        "'when' expression must be exhaustive"
    )
}
