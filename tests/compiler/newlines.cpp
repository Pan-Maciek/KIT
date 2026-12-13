#include "compiler/support.h"

TEST(front_newlines) {
  // A binary operator at the end of a line continues the expression; at the
  // start of the next line it does not (except && and ||, which may lead).
  CHECK_EQ(run_int("fun main(): Int {\n  val x = 1 +\n    2\n  return x\n}"), 3);
  CHECK_EQ(run_int("fun main(): Int {\n  var x = 1\n  -2\n  return x\n}"), 1);
  CHECK_EQ(run_int("fun main(): Int {\n  val b = true\n    && false\n  return if (b) 1 else 0\n}"), 0);
  // Inside parentheses newlines are insignificant.
  CHECK_EQ(run_int("fun main(): Int {\n  val x = (1\n  + 2)\n  return x\n}"), 3);
  // `else` and `.` may start a line.
  CHECK_EQ(run_int("fun main(): Int {\n  val x = if (false) 1\n  else 2\n  return x\n    .toLong()\n    .toInt()\n}"), 2);
  // Semicolons.
  CHECK_EQ(run_int("fun main(): Int { var x = 1; x += 2; return x }"), 3);
  CHECK_EQ(run_int("fun main(): Int { var x = 0; if (x == 0) x = 5; else x = 6; return x }"), 5);
  // `return` followed by a newline returns nothing.
  CHECK(run("fun main() {\n  return\n}").type.is_void());
}
