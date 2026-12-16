#include "support.h"

// Operator functions: each operator syntax calls the member declared `operator`.

TEST(front_operator_errors) {
  const std::string v = "class V {\n";
  CHECK(contains(compile_err(v + "fun plus(o: V): V = o }\nfun f() { V() + V() }"), "must be declared 'operator'"));
  CHECK(contains(compile_err(v + "fun get(i: Int): Int = i }\nfun f() { V()[0] }"), "must be declared 'operator'"));
  CHECK(contains(compile_err(v + "operator fun foo() {} }"), "only allowed on member functions named"));
  CHECK(contains(compile_err("operator fun plus(a: Int): Int = a"), "only allowed on member functions"));
  CHECK(contains(compile_err(v + "operator fun plus(): V = this }"), "takes one parameter"));
  CHECK(contains(compile_err(v + "operator fun set(i: Int) {} }"), "at least two parameters"));
  CHECK(contains(compile_err(v + "operator fun contains(o: V): Int = 0 }\nfun f() { V() in V() }"),
                 "must return Boolean"));
  CHECK(contains(compile_err(v + "operator fun compareTo(o: V): Boolean = true }\nfun f() { V() < V() }"),
                 "must return Int"));
  CHECK(contains(compile_err(v + "operator fun plus(o: V): V = o\n operator fun plusAssign(o: V) {} }\n"
                             "fun f() { var a = V(); a += a }"),
                 "is ambiguous"));
  CHECK(contains(compile_err(v + "operator fun plus(o: V): V = o }\nfun f() { val a = V(); a += a }"),
                 "is a val and cannot be reassigned"));
  CHECK(contains(compile_err(v + "operator fun set(i: Int, o: V) {} }\nfun f() { V()[0] += 1 }"),
                 "does not support compound indexed assignment"));
  CHECK(contains(compile_err(v + "operator fun get(i: Int): Int = i }\nfun f() { V()[0] += 1 }"),
                 "does not support compound indexed assignment"));
  CHECK(contains(compile_err("fun f() { Array<Int>(1)[0, 1] }"), "takes one index"));
}
