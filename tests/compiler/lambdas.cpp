#include "compiler/support.h"

TEST(front_lambda_errors) {
  CHECK(contains(compile_err("fun f() { while (true) { val g = { break } } }"),
                 "'break' cannot cross a lambda boundary"));
  CHECK(contains(compile_err("fun f() { while (true) { val g = { continue } } }"),
                 "'continue' cannot cross a lambda boundary"));
  CHECK(contains(compile_err("fun f(cb: (() -> Int)?) = cb()"),
                 "cannot directly invoke nullable function type"));
  CHECK(contains(compile_err("class C(val cb: (() -> Int)?)\nfun f(c: C) = c.cb()"),
                 "cannot directly invoke nullable function property"));
  CHECK(contains(compile_err("fun f() { val g = { x -> x + 1 } }"),
                 "cannot infer type for lambda parameter 'x'"));
  CHECK(contains(compile_err("fun g(f: (Int, Int) -> Int) = f(1, 2)\nfun main() = g { it }"),
                 "expected 2 parameters for lambda"));
  CHECK(contains(compile_err("fun g(f: (Int) -> Int) = f(1)\nfun main() = g { a, b -> a + b }"),
                 "lambda has 2 parameters, expected 1"));
  CHECK(contains(compile_err("fun f() { val g: (Int) -> Int = { x: String -> 1 } }"),
                 "expected parameter of type Int, found String"));
  CHECK(contains(compile_err("fun f() { val g: () -> Unit = { x: Unit -> } }"),
                 "lambda has 1 parameter, expected 0"));
  CHECK(contains(compile_err("fun f() { val g = { x: Unit -> 1 } }"),
                 "parameters of type Unit are not supported"));
  CHECK(contains(compile_err("fun f(): Int { var s: String? = \"hi\"; val g = { s = null }; val k = { s.length }; return 0 }"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed"));
}

