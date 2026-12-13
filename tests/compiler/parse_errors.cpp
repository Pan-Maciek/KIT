#include "compiler/support.h"

TEST(front_parse_error_positions) {
  CHECK_EQ(compile_err("fun main(): Int {\n  return (1 + 2\n}\n"),
           "t.k:3:1: error: expected ')' to close the parenthesized expression, found '}'");
  CHECK_EQ(compile_err("fun main() {\n  val x = 1 val y = 2\n}\n"),
           "t.k:2:13: error: unexpected 'val'; use ';' or a newline to separate statements");
  CHECK_EQ(compile_err("fun main() {\n  val = 3\n}"), "t.k:2:7: error: expected identifier (variable name), found '='");
  CHECK_EQ(compile_err("fun main(): Int {\n  return 1 +\n}"), "t.k:3:1: error: expected an expression, found '}'");
  CHECK_EQ(compile_err("fun f() {}\npackage foo\n"), "t.k:2:1: error: 'package' must be the first declaration in a file");
  CHECK_EQ(compile_err("fun f(x Int) {}"),
           "t.k:1:9: error: expected ':' after parameter name, found identifier 'Int'");
  CHECK_EQ(compile_err("fun f() {"), "t.k:1:10: error: expected '}' to close the block, found end of file");
}

TEST(front_parse_reports_multiple_errors) {
  std::string e = compile_err(
      "fun a() {\n"
      "  val = 1\n"
      "  val ok = 2\n"
      "  if x) {}\n"
      "}\n"
      "fun b() { return +* }\n");
  CHECK(contains(e, "t.k:2:7:"));
  CHECK(contains(e, "t.k:4:6: error: expected '(' after 'if', found identifier 'x'"));
  CHECK(contains(e, "t.k:6:19: error: expected an expression, found '*'"));
}

TEST(front_parse_unsupported) {
  CHECK(contains(compile_err("object A"), "object declarations are not supported yet"));
  CHECK(contains(compile_err("fun f() { val x = null }"), "cannot infer the type of 'x' from 'null'"));
  CHECK(contains(compile_err("fun f(): Int? = 1"), "nullable type 'Int?' is not supported yet"));
  CHECK(contains(compile_err("fun f() { var x: Int }"), "must be initialized"));
}

TEST(front_parse_deep_nesting_does_not_crash) {
  std::string src = "fun main(): Int = " + std::string(5000, '(') + "1" + std::string(5000, ')');
  CHECK(contains(compile_err(src), "nested too deeply"));
  std::string chain = "fun main(): Int = 1";
  for (int i = 0; i < 5000; ++i) chain += " + 1";
  CHECK(contains(compile_err(chain), "nested too deeply"));
  std::string unary = "fun main(): Int = " + std::string(5000, '!') + "true";
  CHECK(contains(compile_err(unary), "nested too deeply"));
  std::string calls = "fun main(): Int = 1";
  for (int i = 0; i < 5000; ++i) calls += ".inv()";
  CHECK(contains(compile_err(calls), "nested too deeply"));
  // Moderately long chains are fine.
  std::string ok = "fun main(): Int = 0";
  for (int i = 0; i < 200; ++i) ok += " + 1";
  CHECK_EQ(run_int(ok), 200);
}

TEST(front_parse_garbage_does_not_crash) {
  const char* inputs[] = {
      "fun", "fun (", "fun f(", "fun f() =", "}}}}", "fun f() { ) }", "fun f() { when { -> } }",
      "fun f() { for (in) {} }", "fun f() { do }", "fun f() = if", "fun f() { x = = 1 }",
      "fun f(): = 1", "fun main() { 1..2.. }", "fun f() { a b c d }", "fun f() { (((( }",
      "fun f() { if (true) else 1 }", "\x01\x02", "fun f() { 1 step 2 }", "fun f() { when (val x) {} }",
      "fun f() = when (1) { else -> 1; else -> 2 }", "fun f(): Int { return return }",
  };
  for (const char* src : inputs) {
    auto r = compile(src, "t.k");
    CHECK(!r.verifier_failed);
    CHECK(!r.ok());
  }
  CHECK(compile("", "t.k").ok());  // an empty file is an empty module
}
