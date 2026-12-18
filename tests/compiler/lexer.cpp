#include "compiler/support.h"

TEST(front_lex_comments_and_newlines) {
  const char* src = R"(
    fun main(): Int {
      val a = /* x /* nested */ y */ 10 // line
      val b = /* multi
line */ a + 5
      return b
    }
  )";
  CHECK_EQ(run_int(src), 15);
}
