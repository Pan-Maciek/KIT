// kit:ignore-diagnostics
// Ported from tests/compiler/lambdas.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

@Test
fun lambdaErrors() {
    assertRejects("fun f() { while (true) { val g = { break } } }", "'break' cannot cross a lambda boundary")
    assertRejects(
        "fun f() { while (true) { val g = { continue } } }",
        "'continue' cannot cross a lambda boundary"
    )
    assertRejects("fun f(cb: (() -> Int)?) = cb()", "cannot directly invoke nullable function type")
    assertRejects(
        "class C(val cb: (() -> Int)?)\nfun f(c: C) = c.cb()",
        "cannot directly invoke nullable function property"
    )
    assertRejects("fun f() { val g = { x -> x + 1 } }", "cannot infer type for lambda parameter 'x'")
    assertRejects(
        "fun g(f: (Int, Int) -> Int) = f(1, 2)\nfun main() = g { it }",
        "expected 2 parameters for lambda"
    )
    assertRejects(
        "fun g(f: (Int) -> Int) = f(1)\nfun main() = g { a, b -> a + b }",
        "lambda has 2 parameters, expected 1"
    )
    assertRejects(
        "fun f() { val g: (Int) -> Int = { x: String -> 1 } }",
        "expected parameter of type Int, found String"
    )
    assertRejects("fun f() { val g: () -> Unit = { x: Unit -> } }", "lambda has 1 parameter, expected 0")
    assertRejects("fun f() { val g = { x: Unit -> 1 } }", "parameters of type Unit are not supported")
    assertRejects(
        "fun f(): Int { var s: String? = \"hi\"; val g = { s = null }; val k = { s.length }; return 0 }",
        "only safe (?.) or non-null asserted (!!.) calls are allowed"
    )
}
