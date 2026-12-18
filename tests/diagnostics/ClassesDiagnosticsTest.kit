// kit:ignore-diagnostics
// Ported from tests/compiler/classes.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun classesErrors() {
    assertRejects("data class A", "the 'data' modifier is not supported yet")
    assertRejects("class A : B", "unresolved supertype 'B'")
    assertRejects("class A { fun init() {} }", "a method cannot be named 'init'")
    assertRejects("class String", "'String' cannot be used as a class name")
    assertRejects("class A\nclass A", "class 'A' is already declared")
    assertRejects("class A\nfun A() {}", "conflicts with the constructor of class 'A'")
    assertRejects("class A(val x: Int) { val x = 1 }", "property 'x' is already declared")
    assertRejects("class A(val x: Int) { init { x = 2 } }", "'x' is a val and cannot be reassigned")
    assertRejects("class A { val a = b; val b = 1 }", "must be initialized before it is used")
    assertRejects("class A { init { x = 2 }; var x = 1 }", "must be initialized before it is used")
    assertRejects("class A { init { this.x = 2 }; var x = 1 }", "must be initialized before it is used")
    assertRejects("class A { init { return } }", "'return' is not allowed in a class initializer")
    assertRejects("fun main() = this", "'this' is not defined in this context")
    assertRejects(
        "class A(val x: Int) { fun m() = 1 }\nfun main(a: A) = a.m",
        "'m' is a method; call it with '()'"
    )
    assertRejects("class A(val x: Int)\nfun main(a: A) = a.x()", "'x' is a property of A, not a method")
}
