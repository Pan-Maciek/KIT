#include "compiler/support.h"

TEST(front_lex_basic) {
  CHECK_EQ(run_int("fun sq(x: Int) = x * x\nfun main() = sq(7)"), 49);
}

TEST(front_lex_operators) {
  const char* src = R"(
    fun main(): Int {
      var acc = 0
      for (i in 1..4) acc += i
      for (i in 1..<4) acc += i
      var k = 10
      k--
      k %= 7
      val cond = (k == 2 && !(k != 2)) || false
      val ok = cond && (k <= 2 && 3 >= k)
      val d = when (k) {
        2 -> 100
        else -> 0
      }
      return if (ok) acc + d else -1
    }
  )";
  CHECK_EQ(run_int(src), 116);
}

TEST(front_lex_numbers) {
  CHECK_EQ(run_int("fun main() = 1_000 + 0xFF + 0b101 + 7"), 1000 + 255 + 5 + 7);
  CHECK_EQ(run_long("fun main() = 42L + 1_000L"), 1042LL);
  CHECK(std::fabs(run_double("fun main() = 1.5 + .5 + 2.5e-3 + 1e2") - 102.0025) < 1e-12);
}

TEST(front_lex_range_vs_double) {
  // `1..10` is a range, not the double `1.` followed by `.10`; `1.toLong()` is a call.
  const char* src = R"(
    fun main(): Long {
      var s = 0L
      for (i in 1..10) s += i.toLong()
      return s + 1.toLong()
    }
  )";
  CHECK_EQ(run_long(src), 56LL);
}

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

TEST(front_lex_keywords) {
  const char* src = R"(
    fun main(): Int {
      val until = 3
      var step = 4
      var s = 0
      for (i in 1..until) {
        s += when (i) {
          in 1..2 -> step
          else -> 10
        }
      }
      return if (true) s else 0
    }
  )";
  CHECK_EQ(run_int(src), 18);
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
