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
  std::string err = compile_err("/* multi\nline */ fun main(): Int = \"bad\"");
  CHECK(contains(err, "t.k:2:"));
}

TEST(front_lex_errors) {
  std::string text = compile_err("fun main() {\n  val s = ''\n  val x = 1 # 2\n/* open");
  CHECK(contains(text, "t.k:2:11: error: empty character literal"));
  CHECK(contains(text, "t.k:3:13: error: unexpected character '#'"));
  CHECK(contains(text, "t.k:4:1: error: unterminated block comment"));
}

TEST(front_lex_bad_numbers) {
  CHECK(contains(compile_err("fun main() = 99999999999999999999"), "integer literal is too large"));
  CHECK(contains(compile_err("fun main() = 1_"), "malformed number literal"));
  CHECK(contains(compile_err("fun main() = 1.5f"), "invalid number literal '1.5f'"));
  CHECK(contains(compile_err("fun main() = 12abc"), "t.k:1:14: error: invalid number literal '12abc'"));
}
