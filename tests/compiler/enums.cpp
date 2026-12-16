#include "compiler/support.h"

TEST(front_enum_errors) {
  CHECK(contains(compile_err("enum class E { A, B }\nfun f(e: E): Int = when (e) { E.A -> 1 }"),
                 "must be exhaustive"));
  CHECK(contains(compile_err("enum class E { A, B }\nfun f(e: E?): Int = when (e) { E.A -> 1\n E.B -> 2 }"),
                 "must be exhaustive"));
  CHECK(contains(compile_err("enum class E { A }\nfun f() = E()"),
                 "enum class 'E' cannot be instantiated directly"));
  CHECK(contains(compile_err("enum class E { A, B }\nfun f() { E.A = E.B }"),
                 "'A' is a val and cannot be reassigned"));
  CHECK(contains(compile_err("enum class E { A, A }"),
                 "enum entry 'A' is already declared"));
  CHECK(contains(compile_err("enum class E { entries }"),
                 "reserved for the entries array"));
  CHECK(contains(compile_err("enum class E(val name: String) { A(\"x\") }"),
                 "property 'name' is already declared"));
  CHECK(contains(compile_err("enum class E(val x: Int) { A }"),
                 "no value passed for parameter 'x'"));
  CHECK(contains(compile_err("enum class E { A }\nfun f() = E.Nope"),
                 "unresolved enum entry 'Nope'"));
  CHECK(contains(compile_err("enum class E { A }\nfun f() = E?.A"),
                 "safe access '?.' cannot be used on enum class 'E'"));
  // Enum entries are initialized lazily on their own, so they may use top-level properties.
  CHECK_EQ(run_int("val base = 1\nenum class E(val x: Int) { A(base + 1) }\nfun main(): Int = E.A.x"), 2);
}
