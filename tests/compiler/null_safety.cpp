#include "compiler/support.h"

TEST(front_null_safety_errors) {
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?) = a.x"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed on a nullable receiver of type A?"));
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?): A = a"),
                 "type mismatch: expected A, found A?"));
  CHECK(contains(compile_err("class A\nfun f(): A = null"),
                 "null cannot be a value of the non-null type A"));
  CHECK(contains(compile_err("fun f(a: Int?): Int = a + 1"), "operator '+' cannot be applied to Int? and Int"));
  CHECK(contains(compile_err("fun f(a: Int?): Int = a"), "type mismatch: expected Int, found Int?"));
  CHECK(contains(compile_err("fun f(a: Int?): Long? = a"), "type mismatch: expected Long?, found Int?"));
  CHECK(contains(compile_err("fun f(a: Int?, b: Long?) = a == b"), "operator '==' cannot be applied to Int? and Long?"));
  // Reassignment invalidates smart cast.
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?): Int { var p = a; if (p != null) { p = null; return p.x }; return 0 }"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed"));
  // Loop assignment invalidates smart cast on loop entry.
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A): Int { var p: A? = a; while (true) { val v = p.x; p = null }; return 0 }"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed"));
}
