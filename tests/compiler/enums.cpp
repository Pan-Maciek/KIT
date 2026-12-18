#include "compiler/support.h"

TEST(front_enum_errors) {
  // Enum entries are initialized lazily on their own, so they may use top-level properties.
  CHECK_EQ(run_int("val base = 1\nenum class E(val x: Int) { A(base + 1) }\nfun main(): Int = E.A.x"), 2);
}
