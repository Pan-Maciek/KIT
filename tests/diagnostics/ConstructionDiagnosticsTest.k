// kit:ignore-diagnostics
// Ported from tests/compiler/construction.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

private fun withMain(decls: String): String = decls + "\nfun main() {}\n"

private fun withMainFun(decls: String, main: String): String = decls + "\n" + main + "\n"

@Test
fun constructionVisibilityDiagnostics() {
    assertRejects(
        "\n" +
            "class A {\n" +
            "  val x: Int\n" +
            "  private constructor fun secret(): A = A { x = 1 }\n" +
            "  constructor fun new(): A = A.secret()\n" +
            "}\n" +
            "fun main() { A.secret() }\n",
        "cannot access 'secret': it is private in 'A'"
    )
}

@Test
fun constructionErrors() {
    // Constructor functions replace the primary constructor and `init` blocks.
    assertRejects(
        withMain("class A(val x: Int) { constructor fun new(): A = A { x = 1 } }"),
        "declares 'constructor fun's, so it cannot also have a primary constructor"
    )
    assertRejects(
        withMain("class A { val x: Int\n init { }\n constructor fun new(): A = A { x = 1 } }"),
        "so it cannot have 'init' blocks"
    )
    assertRejects(
        withMain("class A { val x: Int\n constructor fun new(): A = A { x = this.x } }"),
        "'this' is not defined in this context"
    )
    assertRejects(
        withMain("class A { val x: Int\n fun f(): Int = 1\n constructor fun new(): A = A { x = f() } }"),
        "unresolved reference 'f'"
    )
    // The literal is a constructor function's.
    assertRejects(
        withMainFun(
            "class A { val x: Int\n constructor fun new(): A = A { x = 1 } }",
            "fun main() { val a = A { x = 1 } }"
        ),
        "error:"
    )
    assertRejects(
        withMain("class A { val x: Int\n val y: Int\n constructor fun new(): A = A { x = 1 } }"),
        "does not set the field 'y' of 'A'"
    )
    assertRejects(
        withMain("class A { val x: Int\n constructor fun new(): A = A { x = 1, x = 2 } }"),
        "the field 'x' is set more than once"
    )
    assertRejects(
        withMain("class A { val x: Int\n constructor fun new(): A = A { x = 1, z = 2 } }"),
        "'A' has no field 'z'"
    )
    assertRejects(
        withMain("class A { val x: Int\n val c: Int get() = 1\n constructor fun new(): A = A { x = 1, c = 2 } }"),
        "'c' is computed, not a field"
    )
    assertRejects(
        withMain("class A { val x: Int\n constructor fun new(): A = A { x = \"s\" } }"),
        "type mismatch: expected Int, found String"
    )
    assertRejects(
        withMain("class A { val x: Int\n constructor fun new(y: Int): A = A { x = 1, y } }"),
        "'A' has no field 'y'"
    )
    assertRejects(
        withMain("class A { val x: Int\n constructor fun new(): A = A { x } }"),
        "needs a local variable or parameter named 'x'"
    )
    assertRejects(
        withMain("class A { val x: Int\n constructor fun new(): Int = 1 }"),
        "a constructor function of 'A' returns"
    )
    assertRejects(
        withMain("class A { val x: Int\n constructor fun new() = A { x = 1 } }"),
        "must declare its return type"
    )
    assertRejects(
        withMain(
            "class A { val x: Int\n constructor fun a(): A = A { x = 1 }\n constructor fun a(): A = A { x = 2 } }"
        ),
        "conflicting overloads: constructor function 'a'"
    )
    // Calling them.
    assertRejects(
        withMainFun(
            "class A { val x: Int\n fun m(): Int = 1\n constructor fun new(): A = A { x = 1 } }",
            "fun main() { A.m() }"
        ),
        "method 'm' on 'A' requires a receiver"
    )
    assertRejects(
        withMainFun("class A { val x: Int\n constructor fun of(): A = A { x = 1 } }", "fun main() { A() }"),
        "class 'A' has no 'new' constructor; use one of its named constructors"
    )
    assertRejects(
        withMainFun(
            "class A { val x: Int\n constructor fun new(): A = A { x = 1 } }",
            "fun main() { A.nope() }"
        ),
        "'A' has no constructor function 'nope'"
    )
    // Not allowed on these.
    assertRejects(
        withMain("enum class E { A;\n constructor fun new(): E = E { } }"),
        "an enum class cannot have 'constructor fun's"
    )
    assertRejects(
        withMain("trait T { constructor fun new(): T = T { } }"),
        "a trait cannot have a 'constructor fun'"
    )
    assertRejects(
        withMain("trait T(p: Int)\nclass A : T(1) { val x: Int\n constructor fun new(): A = A { x = 1 } }"),
        "a class with constructor functions cannot pass trait parameters yet"
    )
    // A field without an initializer still needs a constructor function.
    assertRejects(withMain("class A { val x: Int }"), "property 'x' must be initialized")
}

@Test
fun constructionGenericClassesDiagnostics() {
    assertRejects(
        "\n" +
            "class Box<T> {\n" +
            "  val value: T\n" +
            "  constructor fun many(v: T): Box<T> = Box { value = v }\n" +
            "  constructor fun many(v: String): Box<T> = Box { value = v }\n" +
            "}\n" +
            "fun main() { Box.many(1) }\n",
        "overloaded: write the type arguments"
    )
}

@Test
fun constructionStructsDiagnostics() {
    assertRejects(
        "struct S(val a: Int) { constructor fun new(): S = S { a = 1 } }\nfun main() {}",
        "cannot also have a primary constructor"
    )
    assertRejects(
        "struct S { val a: Int = 1 }\nfun main() {}",
        "needs a primary constructor '(val x: T, ...)' or 'constructor fun's"
    )
    assertRejects(
        "struct S { val a: Int\n" +
            " val b: Int\n" +
            " constructor fun new(a: Int): S = S { a } }\n" +
            "fun main() {}",
        "does not set the field 'b' of 'S'"
    )
}

@Test
fun constructionInlineArraysDiagnostics() {
    assertRejects(
        "\n" +
            "class Buf {\n" +
            "  private inline val data: Array<Int>\n" +
            "  constructor fun with(n: Int): Buf = Buf { data = intArray(n) }\n" +
            "}\n" +
            "fun intArray(n: Int): Array<Int> = Array<Int>(n)\n" +
            "fun main() {}\n",
        "must be 'Array<T>(n)'"
    )
    assertRejects(
        "\n" +
            "class Buf {\n" +
            "  private inline val data: Array<Int>\n" +
            "  constructor fun with(n: Int): Buf = Buf { }\n" +
            "}\n" +
            "fun main() {}\n",
        "does not set the field 'data' of 'Buf'"
    )
}
