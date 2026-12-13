// Front-end tests: lexer, parser, checker diagnostics, and .k programs run
// end to end (compile -> verify -> run). Every successful compile also
// asserts that the IR verifier accepted the lowered module.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "compile.h"
#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

// --- helpers -------------------------------------------------------------------

// Compiles and requires success (and a verifier-clean module).
Module compile_ok(std::string_view src) {
  auto r = compile(src, "t.k");
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  CHECK(!r.verifier_failed);
  REQUIRE(r.ok());
  return std::move(*r.module);
}

// Compiles and requires failure; returns the formatted diagnostics.
std::string compile_err(std::string_view src) {
  auto r = compile(src, "t.k");
  CHECK(!r.verifier_failed);
  if (r.ok()) std::println(stderr, "  expected a compile error, but this compiled:\n{}", src);
  REQUIRE(!r.ok());
  return r.error_text;
}

bool contains(std::string_view hay, std::string_view needle) {
  bool ok = hay.find(needle) != std::string_view::npos;
  if (!ok) std::println(stderr, "  '{}' not found in:\n{}", needle, hay);
  return ok;
}

std::size_t count_of(std::string_view hay, std::string_view needle) {
  std::size_t n = 0;
  for (std::size_t at = hay.find(needle); at != std::string_view::npos; at = hay.find(needle, at + 1)) ++n;
  return n;
}

Value run(std::string_view src, std::string_view fn = "main", std::vector<Value> args = {}) {
  Module m = compile_ok(src);
  Vm vm(m);
  auto r = vm.call(fn, args);
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  return *r;
}

int32_t run_int(std::string_view src, std::vector<Value> args = {}) {
  Value v = run(src, "main", std::move(args));
  CHECK(v.type == Type::i32());
  return v.as_i32();
}

int64_t run_long(std::string_view src) {
  Value v = run(src);
  CHECK(v.type == Type::i64());
  return v.as_i64();
}

double run_double(std::string_view src) {
  Value v = run(src);
  CHECK(v.type == Type::f64());
  return v.as_f64();
}

bool run_bool(std::string_view src) {
  Value v = run(src);
  CHECK(v.type == Type::bool_());
  return v.as_bool();
}

std::string run_output(std::string_view src, std::string_view fn = "main", std::vector<Value> args = {}) {
  Module m = compile_ok(src);
  Vm vm(m);
  std::string out;
  vm.capture_output = &out;
  auto r = vm.call(fn, args);
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  return out;
}

std::string runtime_error(std::string_view src) {
  Module m = compile_ok(src);
  Vm vm(m);
  auto r = vm.call("main", {});
  REQUIRE(!r.has_value());
  return r.error();
}

std::string read_example(const char* name) {
  std::string path = std::string(KIT_EXAMPLES_DIR) + "/" + name;
  std::FILE* fp = std::fopen(path.c_str(), "rb");
  if (!fp) std::println(stderr, "  cannot open {}", path);
  REQUIRE(fp != nullptr);
  std::string src;
  char buf[4096];
  std::size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, fp)) > 0) src.append(buf, n);
  std::fclose(fp);
  return src;
}

}  // namespace

// --- lexer -------------------------------------------------------------------------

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

// --- parse errors ------------------------------------------------------------------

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

// --- newline handling ----------------------------------------------------------------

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

// --- type errors -------------------------------------------------------------------

TEST(front_type_error_int_plus_long) {
  CHECK_EQ(compile_err("fun main(a: Int, b: Long) = a + b"),
           "t.k:1:31: error: operator '+' cannot be applied to Int and Long");
  CHECK(contains(compile_err("fun main(a: Int, b: Double): Boolean = a < b"),
                 "operator '<' cannot be applied to Int and Double"));
  CHECK(contains(compile_err("fun main(a: Long): Int = a"), "type mismatch: expected Int, found Long"));
  CHECK(contains(compile_err("fun f() { val x: Double = 1 }"), "type mismatch: expected Double, found Int"));
  CHECK(contains(compile_err("fun f(b: Boolean) = b + 1"), "operator '+' cannot be applied to Boolean and Int"));
  CHECK(contains(compile_err("fun f(a: Int, b: Long) = a == b"), "operator '==' cannot be applied to Int and Long"));
}

TEST(front_type_error_wrong_arg_count) {
  CHECK_EQ(compile_err("fun add(a: Int, b: Int): Int = a + b\nfun main(): Int = add(1)\n"),
           "t.k:2:19: error: no value passed for parameter 'b' of 'add' (expected 2 arguments, got 1)");
  CHECK(contains(compile_err("fun f(a: Int) = a\nfun main() = f(1, 2)"),
                 "t.k:2:19: error: too many arguments for 'f': expected 1, got 2"));
  CHECK(contains(compile_err("fun f(a: Int) = a\nfun main() = f(1L)"),
                 "t.k:2:16: error: type mismatch: expected Int, found Long"));
}

TEST(front_type_error_if_without_else) {
  CHECK_EQ(compile_err("fun main(c: Boolean): Int {\n  val x = if (c) 1\n  return x\n}"),
           "t.k:2:11: error: 'if' must have both main and 'else' branches if used as an expression");
  CHECK(contains(compile_err("fun main(c: Boolean): Int = if (c) 1 else 2L"),
                 "incompatible types in 'if' branches: Int and Long"));
  CHECK(contains(compile_err("fun main(x: Int): Int = when (x) { 1 -> 2 }"), "'when' expression must be exhaustive"));
}

TEST(front_type_error_return) {
  CHECK_EQ(compile_err("fun main(): Int {\n  return true\n}"), "t.k:2:10: error: type mismatch: expected Int, found Boolean");
  CHECK_EQ(compile_err("fun main(): Int {\n  val x = 1\n}"),
           "t.k:3:1: error: missing 'return' in function 'main' with return type Int");
  CHECK(contains(compile_err("fun main(): Int { return }"), "must return a value of type Int"));
  CHECK(contains(compile_err("fun f() { return 1 }"), "type mismatch: expected Unit, found Int"));
  CHECK(contains(compile_err("fun f(c: Boolean): Int { if (c) return 1 }"), "missing 'return'"));
  CHECK(contains(compile_err("fun f(n: Int) = if (n < 1) 1 else n * f(n - 1)"),
                 "cannot infer the return type of 'f' because it is used recursively"));
  CHECK(contains(compile_err("fun f() = return"), "'return' is not allowed in 'f'"));
  // A loop that may exit does not count as a return.
  CHECK(contains(compile_err("fun f(c: Boolean): Int { while (true) { if (c) break } }"), "missing 'return'"));
  CHECK(contains(compile_err("fun f(c: Boolean): Int { do { if (c) continue; return 1 } while (c) }"),
                 "missing 'return'"));
}

TEST(front_type_error_undefined_names) {
  CHECK_EQ(compile_err("fun main(): Int = y"), "t.k:1:19: error: unresolved reference 'y'");
  CHECK_EQ(compile_err("fun main(): Int = foo(1)"), "t.k:1:19: error: unresolved reference 'foo'");
  CHECK(contains(compile_err("fun main(x: Foo) {}"), "t.k:1:13: error: unresolved type 'Foo'"));
  CHECK(contains(compile_err("fun g() {}\nfun main() { val x = g }"), "function 'g' cannot be used as a value"));
  CHECK(contains(compile_err("fun main(x: Int) = x.foo()"), "unresolved reference 'foo' on Int"));
  CHECK(contains(compile_err("fun main(x: Int) = x()"), "'x' is not a function"));
  CHECK(contains(compile_err("fun main(): Int {\n  if (true) { val z = 1 }\n  return z\n}"),
                 "t.k:3:10: error: unresolved reference 'z'"));
  CHECK(contains(compile_err("fun main(): Int {\n  val q = q + 1\n  return q\n}"), "t.k:2:11: error: unresolved reference 'q'"));
}

TEST(front_type_error_assign_to_val) {
  CHECK_EQ(compile_err("fun main() {\n  val x = 1\n  x = 2\n}"), "t.k:3:3: error: 'x' is a val and cannot be reassigned");
  CHECK(contains(compile_err("fun main(p: Int) { p += 1 }"), "'p' is a val and cannot be reassigned"));
  CHECK(contains(compile_err("fun main() { for (i in 0..3) i++ }"), "'i' is a val and cannot be reassigned"));
  CHECK(contains(compile_err("fun main() { var b = true; b++ }"), "operator '++' cannot be applied to Boolean"));
  CHECK(contains(compile_err("fun main() { var x = 1; x += 1L }"), "operator '+=' cannot be applied to Int and Long"));
  CHECK(contains(compile_err("fun main() { 1 = 2 }"), "invalid target for assignment"));
}

TEST(front_type_error_misc) {
  CHECK(contains(compile_err("fun main() { break }"), "'break' is not allowed outside a loop"));
  CHECK(contains(compile_err("fun main() { val x = 1\n val x = 2 }"), "conflicting declarations"));
  CHECK(contains(compile_err("fun f() {}\nfun f() {}"), "t.k:2:5: error: conflicting overloads"));
  CHECK(contains(compile_err("class A { fun f(x: Int) {}\n fun f(y: Int) {} }"), "conflicting overloads: method 'f'"));
  CHECK(contains(compile_err("fun p(s: String): Int = 1\nfun p(n: Int): String = \"\""),
                 "'p' overloads return Int, but p(Int) returns String"));
  CHECK(contains(compile_err("fun f(a: Int) {}\nfun f(a: Long) {}\nfun main() { f(\"\") }"),
                 "no overload of 'f' takes these arguments; candidates: f(Int), f(Long)"));
  CHECK(contains(compile_err("fun f(a: String?) {}\nfun f(a: Array<Int>?) {}\nfun main() { f(null) }"),
                 "call of 'f' is ambiguous between: f(String?), f(Array<Int>?)"));
  CHECK(contains(compile_err("class B<T> { fun f(t: T) {}\n fun f(n: Int) {} }\nfun main() { B<Int>().f(1) }"),
                 "call of 'f' is ambiguous"));
  CHECK(contains(compile_err("fun main() {}\nfun main(n: Int) {}"), "'main' cannot be overloaded"));
  CHECK(contains(compile_err("fun main() { val r = 1..2 }"), "ranges can only be used in 'for' loops"));
  CHECK(contains(compile_err("fun main() { val a = 1; for (i in a..2L) {} }"), "range bounds must both be Int, UInt, Long, ULong or Char"));
  CHECK(contains(compile_err("fun main() { for (i in 1..9 step 0) {} }"), "step must be positive"));
  CHECK(contains(compile_err("fun main() { for (i: Long in 1..9) {} }"), "loop variable type Long does not match"));
  CHECK(contains(compile_err("fun main(): Int = 2147483648 + 0"), "type mismatch: expected Int, found Long"));
  CHECK(contains(compile_err("fun main(): Int = 3000000000"), "integer literal 3000000000 is out of range for Int"));
  CHECK(contains(compile_err("fun main(x: Int) = when (x) { in 1L..2L -> 1; else -> 2 }"),
                 "incompatible types: Int subject and LongRange condition"));
  CHECK(contains(compile_err("fun main(x: Int) = if (x) 1 else 2"), "type mismatch: expected Boolean, found Int"));
  CHECK(contains(compile_err("fun main(x: Long) = x shl 1L"), "type mismatch: expected Int, found Long"));
  CHECK(contains(compile_err("fun main(x: Double) = x.inv()"), "unresolved reference 'inv' on Double"));
  CHECK(contains(compile_err("fun main(x: Int) = x foo 1"), "unresolved infix function 'foo' for Int"));
  CHECK(contains(compile_err("fun main(x: Int) = x in 1..9 step 2"), "'in' checks on stepped progressions"));
  CHECK(contains(compile_err("fun main(x: Unit) {}"), "parameters of type Unit are not supported"));
}

TEST(front_type_errors_are_collected) {
  std::string e = compile_err(
      "fun main(): Int {\n"
      "  val a: Int = 1L\n"
      "  val b = nope\n"
      "  val c = true + 1\n"
      "  return a + b + c\n"  // no cascade: b and c are <error>
      "}\n");
  CHECK(contains(e, "t.k:2:16: error: type mismatch"));
  CHECK(contains(e, "t.k:3:11: error: unresolved reference 'nope'"));
  CHECK(contains(e, "t.k:4:16: error: operator '+'"));
  CHECK(e.find("t.k:5:") == std::string::npos);
}

// --- running programs --------------------------------------------------------------

TEST(front_run_fib) {
  const char* src =
      "fun fib(n: Int): Int = if (n < 2) n else fib(n - 1) + fib(n - 2)\n"
      "fun main(n: Int): Int = fib(n)\n";
  CHECK_EQ(run_int(src, {Value::of_i32(20)}), 6765);
  CHECK_EQ(run_int(src, {Value::of_i32(1)}), 1);
}

TEST(front_run_factorial_long) {
  const char* src = R"(
    fun fact(n: Int): Long {
      var acc = 1L
      var i = 2
      while (i <= n) {
        acc *= i.toLong()
        i++
      }
      return acc
    }
    fun factRec(n: Long): Long = if (n <= 1) 1 else n * factRec(n - 1)
    fun main(): Long = fact(20) - factRec(20) + fact(15)
  )";
  CHECK_EQ(run_long(src), 1307674368000LL);
  CHECK_EQ(run_long("fun main(): Long { var a = 1L; for (i in 1..20) a *= i.toLong(); return a }"),
           2432902008176640000LL);
}

TEST(front_run_gcd) {
  const char* src = R"(
    fun gcd(a: Int, b: Int): Int {
      var x = a
      var y = b
      while (y != 0) {
        val t = x % y
        x = y
        y = t
      }
      return x
    }
    fun gcdRec(a: Long, b: Long): Long = if (b == 0L) a else gcdRec(b, a % b)
    fun main(): Int = gcd(1071, 462) * 1000 + gcdRec(48L, 180L).toInt()
  )";
  CHECK_EQ(run_int(src), 21012);
}

TEST(front_run_primes_nested_loops) {
  const char* src = R"(
    fun main(limit: Int): Int {
      var count = 0
      var n = 1
      while (true) {
        n++
        if (n > limit) break
        var d = 2
        var prime = true
        while (d * d <= n) {
          if (n % d == 0) {
            prime = false
            break
          }
          d++
        }
        if (!prime) continue
        count += 1
      }
      return count
    }
  )";
  CHECK_EQ(run_int(src, {Value::of_i32(100)}), 25);
  CHECK_EQ(run_int(src, {Value::of_i32(10000)}), 1229);
}

TEST(front_run_primes_for_loops) {
  const char* src = R"(
    fun main(): Int {
      var count = 0
      for (n in 2..1000) {
        var prime = true
        for (d in 2 until n) {
          if (d * d > n) break
          if (n % d != 0) continue
          prime = false
          break
        }
        if (prime) count++
      }
      return count
    }
  )";
  CHECK_EQ(run_int(src), 168);
}

TEST(front_run_when) {
  const char* src = R"(
    fun classify(x: Int): Int = when (x) {
      0 -> 100
      1, 2 -> 200
      in 3..5 -> 300
      !in 0..<100 -> 400
      else -> 500
    }
    fun sign(x: Long): Int = when {
      x < 0 -> -1
      x == 0L -> 0
      else -> 1
    }
    fun main(): Int {
      var s = 0
      s += classify(0) + classify(2) + classify(4) + classify(50) + classify(-7) + classify(100)
      s += sign(-5L) * 10 + sign(0L) + sign(99L) * 1000
      when (s) {
        2000 -> s = 1
        else -> {
          s += 1
        }
      }
      return s
    }
  )";
  // 100 + 200 + 300 + 500 + 400 + 400 = 1900; signs: -10 + 0 + 1000 = 990; then + 1
  CHECK_EQ(run_int(src), 2891);
}

TEST(front_run_when_switch) {
  // Every `switch` spelling: enum (ordinal keys), char, a branch with several
  // keys, narrow signed/unsigned keys, a non-matching statement `when`.
  const char* src = R"(
    enum class Color { Red, Green, Blue }

    fun rank(c: Color): Int = when (c) {
      Color.Red -> 1
      Color.Green -> 2
      Color.Blue -> 3
    }

    fun code(c: Char): Int = when (c) {
      'a' -> 1
      'b', 'c' -> 2
      'd' -> 3
      else -> 4
    }

    fun narrow(b: Byte): Int = when (b) {
      127 -> 1
      -1 -> 2
      0 -> 3
      else -> 4
    }

    fun unsigned(u: UInt): Int = when (u) {
      0u -> 1
      4294967295u -> 2
      1u -> 3
      else -> 4
    }

    fun statement(n: Int): Int {
      var r = 0
      when (n) {
        1 -> r = 1
        2, 3 -> r = 2
        4 -> r = 3
      }
      return r
    }

    fun main(): Int {
      val a = rank(Color.Red) + rank(Color.Green) * 10 + rank(Color.Blue) * 100
      val b = code('a') + code('c') * 10 + code('d') * 100 + code('z') * 1000
      val c = narrow(127.toByte()) + narrow(255.toByte()) * 10 + narrow(0.toByte()) * 100
      val d = unsigned(0u) + unsigned(4294967295u) * 10 + unsigned(1u) * 100
      return a * 1000000 + b * 1000 + c - d - statement(9) - 1
    }
  )";
  CHECK_EQ(run_int(src), 321 * 1000000 + 4321 * 1000 + 321 - 321 - 1);
}

TEST(front_run_when_subject_val_and_boolean) {
  const char* src = R"(
    fun f(x: Int): Int = when (val y = x * 2) {
      in 0..10 -> y
      else -> -y
    }
    fun g(b: Boolean): Int = when (b) {
      true -> 1
      false -> 2
    }
    fun main(): Int = f(3) * 100 + f(20) + g(true) * 10000 + g(false) * 100000
  )";
  CHECK_EQ(run_int(src), 600 - 40 + 10000 + 200000);
}

TEST(front_run_short_circuit_order) {
  // Side effects through ++ show both evaluation order and short-circuiting.
  const char* src = R"(
    fun main(): Int {
      var calls = 0
      var order = 0
      val r1 = (++calls > 100) && (++calls > 0)       // rhs skipped
      val r2 = (++calls > 0) || (++calls > 0)         // rhs skipped
      val r3 = (++calls > 0) && (++calls > 100)       // both evaluated
      var x = 1
      order = order * 10 + x++   // 1
      order = order * 10 + x++   // 2
      order = order * 10 + ++x   // 4
      // left to right: the lhs value is taken before the rhs side effects
      val y = x + x++            // 4 + 4
      val z = x-- - x            // 5 - 4
      if (r1 || !r2 || r3) return -1
      return calls * 1000000 + order * 1000 + y * 10 + z
    }
  )";
  CHECK_EQ(run_int(src), 4 * 1000000 + 124 * 1000 + 80 + 1);
  // The rhs of `false && ...` must not run (it would divide by zero).
  CHECK_EQ(run_int("fun main(): Int { val z = 0; return if (false && 1 / z == 0 || true) 7 else 8 }"), 7);
  CHECK_EQ(run_int("fun main(): Int { val z = 0; val b = true || 1 / z == 0; return if (b) 1 else 0 }"), 1);
}

TEST(front_run_double_math) {
  const char* src = R"(
    fun sqrt(x: Double): Double {
      var g = x / 2
      var i = 0
      while (i < 50) {
        g = (g + x / g) / 2.0
        i++
      }
      return g
    }
    fun main(): Double = sqrt(2.0) * 1e3 + 0.5 % 0.3
  )";
  CHECK(std::fabs(run_double(src) - (std::sqrt(2.0) * 1e3 + std::fmod(0.5, 0.3))) < 1e-9);
  CHECK_EQ(run_double("fun main() = 1.0 / 0.0"), INFINITY);
  CHECK_EQ(run_double("fun main(): Double = -2.5 * 4"), -10.0);
  CHECK_EQ(run_int("fun main() = (7.9).toInt() + (-7.9).toInt() + 1e30.toInt() / 1000000"), 2147);
  CHECK_EQ(run_long("fun main() = 3.99.toLong()"), 3);
  CHECK_EQ(run_double("fun main() = 7.toDouble() / 2"), 3.5);
  CHECK(run_bool("fun main(): Boolean { val nan = 0.0 / 0.0; return nan != nan && !(nan == nan) }"));
  CHECK_EQ(run_double("fun main(): Double { var d = 1.5; d++; d *= 2; d -= 0.5; return -d }"), -4.5);
}

TEST(front_run_integer_semantics) {
  CHECK_EQ(run_int("fun main() = -7 / 2"), -3);
  CHECK_EQ(run_int("fun main() = -7 % 3"), -1);
  CHECK_EQ(run_int("fun main() = 2147483647 + 1"), INT32_MIN);
  CHECK_EQ(run_int("fun main() = -2147483648"), INT32_MIN);
  CHECK_EQ(run_long("fun main() = -9223372036854775807L - 1"), INT64_MIN);
  CHECK_EQ(run_long("fun main() = -9223372036854775808L"), INT64_MIN);
  CHECK_EQ(run_long("fun main() = 2147483648"), 2147483648LL);
  CHECK_EQ(run_long("fun main(): Long = 5"), 5);
  CHECK_EQ(run_long("fun main(): Long { val x: Long = 1_000_000; return x * 1_000_000 }"), 1000000000000LL);
  CHECK_EQ(run_int("fun main(): Int { val x = 5; return -x + +x - -x }"), 5);
  CHECK(contains(runtime_error("fun main(): Int { val z = 0; return 1 / z }"), "division by zero"));
}

TEST(front_run_bitwise) {
  CHECK_EQ(run_int("fun main() = (0xF0 and 0x3C) or 1"), 0x31);
  CHECK_EQ(run_int("fun main() = 0xFF xor 0x0F"), 0xF0);
  CHECK_EQ(run_int("fun main() = 1 shl 10"), 1024);
  CHECK_EQ(run_int("fun main() = -16 shr 2"), -4);
  CHECK_EQ(run_int("fun main() = -1 ushr 28"), 15);
  CHECK_EQ(run_int("fun main() = 5.inv()"), -6);
  CHECK_EQ(run_long("fun main() = 1L shl 40"), 1LL << 40);
  CHECK_EQ(run_long("fun main(): Long { val s = 33; return 1L shl s }"), 1LL << 33);
  CHECK_EQ(run_long("fun main() = 0xFFL.inv() and 0xFFFFL"), 0xFF00);
  CHECK_EQ(run_int("fun main() = 0b1010.and(0b0110)"), 2);
  // Infix calls bind tighter than comparison, looser than arithmetic.
  CHECK(run_bool("fun main() = 1 shl 2 + 1 == 8"));
  CHECK(run_bool("fun main() = (true xor false) and true.not().not()"));
}

TEST(front_run_ranges) {
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 1..10) s += i; return s }"), 55);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 1 until 10) s += i; return s }"), 45);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 1..<10) s += i; return s }"), 45);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 10 downTo 1) s = s * 2 + i % 2; return s }"), 341);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 0..10 step 3) s = s * 10 + i; return s }"), 369);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 10 downTo 0 step 4) s = s * 100 + i; return s }"), 100602);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 1 until 10 step 4) s = s * 10 + i; return s }"), 159);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 5..1) s++; for (i in 1 until 1) s++; return s }"), 0);
  // No overflow at the ends of the type's range.
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 2147483640..2147483647) s++; return s }"), 8);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in -2147483648 until -2147483645) s++; "
                   "for (i in -2147483646 downTo -2147483648 step 2) s += 10; return s }"),
           23);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 2147483600..2147483647 step 10) s++; return s }"), 5);
  CHECK_EQ(run_long("fun main(): Long { var s = 0L; for (i in 1L..100000L step 7L) s += i; return s }"), 714278571LL);
  // Bounds are evaluated once, before the loop.
  CHECK_EQ(run_int("fun main(): Int { var n = 3; var s = 0; for (i in 0..n) { n += 10; s++ }; return s * 100 + n }"), 443);
  CHECK(contains(runtime_error("fun main(): Int { var s = 0; val k = 0; for (i in 0..10 step k) s++; return s }"),
                 "division by zero"));
  CHECK(run_bool("fun main(): Boolean { val x = 5; return x in 1..5 && x !in 1 until 5 && x in 9 downTo 5 }"));
  CHECK(run_bool("fun main(): Boolean { val x = 5L; val lo = 6L; return x !in lo..10L }"));
}

TEST(front_run_do_while) {
  const char* src = R"(
    fun main(): Int {
      var i = 0
      var s = 0
      do {
        val sq = i * i
        s += sq
        i++
        if (i == 2) continue
      } while (sq < 50)   // the condition sees the body's locals
      return s * 100 + i
    }
  )";
  // squares of 0..8: sum = 204, i = 9
  CHECK_EQ(run_int(src), 20409);
}

TEST(front_run_if_and_block_values) {
  const char* src = R"(
    fun pick(a: Int, b: Int): Int {
      val m = if (a > b) {
        val d = a - b
        d * 10
      } else if (a == b) 0 else {
        -1
      }
      return m
    }
    fun main(): Int = pick(5, 2) * 10000 + pick(3, 3) * 100 + pick(1, 9)
  )";
  CHECK_EQ(run_int(src), 300000 + 0 - 1);
  // if as a statement without else; assignment as a branch.
  CHECK_EQ(run_int("fun main(): Int { var x = 1; if (x > 0) x = 7; if (x > 100) { x = 0 }; return x }"), 7);
}

TEST(front_run_unit_and_nothing) {
  const char* src = R"(
    fun nop() {}
    fun twice(x: Int) = x * 2
    fun early(x: Int): Int {
      if (x > 10) return 10
      val y = if (x < 0) return -1 else x * 3
      return y
    }
    fun loopForever(): Int {
      var i = 0
      while (true) {
        i++
        if (i == 5) return i
      }
    }
    fun pickDo(c: Boolean): Int {
      do {
        return 3
      } while (c)
    }
    fun main(): Int {
      nop()
      val u = nop()
      return early(20) * 10000 + early(-5) * 1000 + early(2) * 100 + loopForever() + twice(1) + pickDo(true) * 0
    }
  )";
  CHECK_EQ(run_int(src), 100000 - 1000 + 600 + 5 + 2);
}

TEST(front_run_dead_code) {
  // Code after return/break is unreachable but must still lower to valid IR.
  const char* src = R"(
    fun f(x: Int): Int {
      while (true) {
        if (x > 0) {
          break
          val dead = x + 1
        }
        return 0
        var y = 1
        y++
      }
      return x + (return 5)
    }
    fun main(): Int = f(3) * 10 + f(-1)
  )";
  CHECK_EQ(run_int(src), 50);
}

TEST(front_run_forward_calls_and_inference) {
  const char* src = R"(
    fun main(): Int = a(3)
    fun a(n: Int) = b(n) + 1
    fun b(n: Int) = c(n) * 2
    fun c(n: Int): Int = n + when (isOdd(n)) { true -> 100; false -> 0 }
    fun isOdd(n: Int): Boolean = if (n == 0) false else isEven(n - 1)
    fun isEven(n: Int): Boolean = if (n == 0) true else isOdd(n - 1)
  )";
  CHECK_EQ(run_int(src), (3 + 100) * 2 + 1);
}

TEST(front_run_shadowing_and_scopes) {
  const char* src = R"(
    fun main(): Int {
      val x = 1
      var total = 0
      if (true) {
        val x = 10
        total += x
      }
      for (i in 1..2) {
        val x = i * 100
        total += x
      }
      return total + x
    }
  )";
  CHECK_EQ(run_int(src), 10 + 300 + 1);
}

TEST(front_run_assignment_into_self) {
  // The old value of the target must be read before it is overwritten.
  CHECK(run_bool("fun main(): Boolean { var b = false; val c = true; b = c && !b; return b }"));
  CHECK_EQ(run_int("fun main(): Int { var x = 3; x = if (x > 0) x * x + x else 0; return x }"), 12);
  CHECK_EQ(run_int("fun main(): Int { var x = 3; x += x++; return x }"), 6);
  CHECK_EQ(run_int("fun main(): Int { var x = 2; x = when (x) { 2 -> x + 40; else -> 0 }; return x }"), 42);
  CHECK_EQ(run_int("fun main(): Int { var x = 2; x = x + if (true) { x = 10; 1 } else 0; return x }"), 3);
}

TEST(front_run_main_args_and_types) {
  CHECK(run("fun main(a: Long, b: Double, c: Boolean): Double = if (c) a.toDouble() * b else 0.0", "main",
            {Value::of_i64(3), Value::of_f64(1.5), Value::of_bool(true)})
            .as_f64() == 4.5);
  CHECK(run("fun main() {}").type.is_void());
}

TEST(front_run_misc_syntax) {
  // Trailing commas, a declared Nothing return type, and calls to it.
  const char* src = R"(
    fun hang(): Nothing {
      while (true) {}
    }
    fun add(a: Int, b: Int,): Int = a + b
    fun pick(x: Int): Int {
      if (x > 0) return add(x, 1,)
      hang()
    }
    fun main(): Int = pick(41)
  )";
  CHECK_EQ(run_int(src), 42);
  CHECK(contains(compile_err("fun f(): Nothing { return }"), "must return a value of type Nothing"));
}

// --- IR shape ----------------------------------------------------------------------

// The program's own declarations: every .k program is linked with the
// prebuilt std part (mostly `[std]...`, plus String and the natives).
Module without_std(Module m) {
  const Module& s = std_module_part();
  std::erase_if(m.functions, [&](const Function& f) { return s.find(f.name + f.sig()) != nullptr; });
  std::erase_if(m.classes, [&](const ClassInfo& c) { return s.find_class(c.name) != nullptr; });
  std::erase_if(m.globals, [&](const GlobalInfo& g) { return s.find_global(g.name) != nullptr; });
  return m;
}

TEST(front_ir_for_without_init_block) {
  // A plain `..` loop branches straight into the body.
  std::string ir = print_module(without_std(compile_ok("fun f(n: Int) { for (i in 0..n) {} }")));
  CHECK(ir.find("forinit") == std::string::npos);
  CHECK(contains(print_module(without_std(compile_ok("fun f(n: Int) { for (i in 0 until n) {} }"))), "forinit"));
}

TEST(front_ir_roundtrip_and_shape) {
  const char* src = R"(
    fun sumTo(n: Int): Int {
      var total = 0
      var i = 0
      while (i <= n) {
        total += i
        i++
      }
      return total
    }
  )";
  Module m = compile_ok(src);
  std::string text = print_module(m);
  CHECK(contains(text, "fun sumTo(%n: i32): i32"));
  CHECK(contains(text, "%total = add.i32 %total, %i"));
  CHECK(contains(text, "%i = add.i32 %i, 1"));
  // The printed IR parses back to the same module.
  auto reparsed = parse_module(text, "x.kir");
  if (!reparsed) std::println(stderr, "  {}\n{}", reparsed.error(), text);
  REQUIRE(reparsed.has_value());
  CHECK(*reparsed == m);
}

TEST(front_ir_short_circuit_is_branches) {
  Module m = compile_ok("fun f(a: Boolean, b: Boolean): Boolean = a && b || !a");
  std::string text = print_module(m);
  CHECK(text.find("and.bool") == std::string::npos);
  CHECK(text.find("or.bool") == std::string::npos);
  CHECK(contains(text, "br %a"));
}

// A `when` whose subject is a small integer, char or enum and whose
// conditions are constant lowers to one `switch` (a jump-table dispatch)
// instead of a chain of compares; branch bodies with several conditions share
// one target. An exhaustive `when` without `else` traps on its unreachable
// unmatched path.
TEST(front_ir_when_switch) {
  const char* src = R"(
    enum class Op(val prec: Int) { Add(1), Mul(2), Neg(3) }
    fun prec(o: Op): Int = when (o) {
      Op.Add -> 1
      Op.Mul, Op.Neg -> 2
    }
    fun digit(c: Char): Int = when (c) {
      '0' -> 0
      '1', '2' -> 1
      '3' -> 3
      else -> -1
    }
  )";
  std::string ir = print_module(without_std(compile_ok(src)));
  CHECK_EQ(count_of(ir, "switch %"), std::size_t{2});
  // The enum switches on the entry's ordinal; the char `when` has an `else`
  // (the switch default), so only the exhaustive enum `when` traps.
  CHECK(contains(ir, "field.load.i32"));
  CHECK_EQ(count_of(ir, "trap \"unreachable: 'when' matched no branch\""), std::size_t{1});
  // No compare chain is left for either subject.
  CHECK_EQ(count_of(ir, "eq.i32"), std::size_t{0});
  CHECK_EQ(count_of(ir, "eq.ref"), std::size_t{0});
}

TEST(front_ir_when_quiet_when_not_constant) {
  // Ranges, `is` tests and string subjects have no constant keys: they keep
  // the compare chain (and a statement `when` without `else` has no trap).
  std::string ranges = print_module(without_std(compile_ok(R"(
    fun f(n: Int): Int = when (n) {
      in 0..10 -> 1
      in 11..20 -> 2
      else -> 3
    }
  )")));
  CHECK(ranges.find("switch ") == std::string::npos);
  std::string statements = print_module(without_std(compile_ok(R"(
    fun f(n: Int) {
      when (n) {
        1 -> println("one")
        2 -> println("two")
      }
    }
  )")));
  CHECK(statements.find("trap ") == std::string::npos);
  // A `when` used as a value and exhaustive without `else` traps on the path
  // Sema proved dead (Boolean has no `switch` form).
  std::string exhaustive = print_module(without_std(compile_ok(
      "fun f(b: Boolean): Int = when (b) {\n  true -> 1\n  false -> 2\n}")));
  CHECK(contains(exhaustive, "trap \"unreachable: 'when' matched no branch\""));
}

TEST(front_examples) {
  struct Case {
    const char* file;
    std::vector<Value> args;
    int64_t want;
  };
  const Case cases[] = {
      {"fib.k", {Value::of_i32(20)}, 6765},
      {"primes.k", {Value::of_i32(10000)}, 1229},
      {"collatz.k", {Value::of_i32(10000)}, 6171},
      {"gcd.k", {}, 6},
      {"fizzbuzz.k", {Value::of_i32(100)}, 2705},
  };
  for (const Case& c : cases) {
    auto r = compile(read_example(c.file), c.file);
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    REQUIRE(r.ok());
    Vm vm(*r.module);
    auto v = vm.call("main", c.args);
    REQUIRE(v.has_value());
    int64_t got = v->type == Type::i64() ? v->as_i64() : v->as_i32();
    if (got != c.want) std::println(stderr, "  {}: got {}, want {}", c.file, got, c.want);
    CHECK(got == c.want);
  }
  auto r = compile(read_example("sqrt.k"), "sqrt.k");
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call("main", {});
  REQUIRE(v.has_value());
  CHECK(std::fabs(v->as_f64() - std::sqrt(2.0)) < 1e-12);
}

// --- strings and println -----------------------------------------------------------

TEST(front_strings_and_escapes) {
  std::string out = run_output(R"(
    fun main() {
      println("Hello, kit!")
      println("")
      println("a\tb\nc\\d\"e\'f\$g")
      println("\u0041\u00e9\u20ac\uD83D\uDE00")
      println("utf8: ąćęłńóśźż")
      println()
    }
  )");
  CHECK_EQ(out, "Hello, kit!\n\na\tb\nc\\d\"e'f$g\nA\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80\nutf8: ąćęłńóśźż\n\n");
  CHECK_EQ(run_int(R"(fun main() = "hello".length + "".length + "€".length)"), 5 + 0 + 3);
}

TEST(front_to_string) {
  std::string out = run_output(R"KIT(
    package demo
    class Plain(private val secret: Int) { override fun hashCode(): ULong = 255uL }
    class Box<T>(val v: T) { override fun hashCode(): ULong = 0uL }
    class Named { override fun toString(): String = "named" }
    class Sub : Base() { override fun toString(): String = "sub of " + super.toString() }
    open class Base { override fun hashCode(): ULong = 0xFFFFFFFFFFFFFFFFuL }
    enum class Color { Red, Green }
    fun main() {
      println("${Plain(1)} ${Box<Int>(1)} ${Sub()}")
      println("${Color.Green} ${Color.Red.toString()}")
      val any: Any = (1, "two")
      println(any.toString())
      val none: String? = null
      println("${(x = -5, y = (true, 2.5), z = 10000000000L)} ${(none, Named())}")
      val array: Any = arrayOf<Int>(1)
      println("${arrayOf<Int>(1)}".startsWith("Array@") && array.toString().startsWith("Array@"))
    }
  )KIT");
  CHECK_EQ(out, "demo.Plain@ff demo.Box@0 sub of demo.Sub@ffffffffffffffff\n"
                "Green Red\n"
                "(1, two)\n"
                "(x = -5, y = (true, 2.5), z = 10000000000) (null, named)\n"
                "true\n");
}

TEST(front_string_errors) {
  CHECK(contains(compile_err("fun f() = \"unterminated\n"), "unterminated string literal"));
  CHECK(contains(compile_err("fun f() = \"\"\"raw\"\"\""), "raw strings"));
  CHECK(contains(compile_err("fun f() = \"hi $x\""), "unresolved reference 'x'"));
  CHECK(contains(compile_err("fun f() = \"hi ${}\""), "expected an expression"));
  CHECK(contains(compile_err("fun f() = \"hi ${1 2}\""), "to close the string template"));
  CHECK(contains(compile_err("fun f() = \"hi ${1\n"), "unterminated"));
  CHECK(contains(compile_err("fun <T> f(x: T) = \"$x\""), "has no 'toString()' method"));
  CHECK(contains(compile_err("class C { fun toString(): String = \"\" }"), "'toString' needs 'override'"));
  CHECK(contains(compile_err("fun f() = \"\\q\""), "invalid escape"));
  CHECK(contains(compile_err("fun f() = \"\\u12\""), "expected 4 hex digits"));
  CHECK(contains(compile_err("fun f() = \"\\uD800\""), "unpaired surrogate"));
  CHECK(contains(compile_err("fun f() = \"\\uDC00\""), "unpaired surrogate"));
  CHECK(contains(compile_err("fun f() = \"\\uD800\\u0041\""), "unpaired surrogate"));
  CHECK(contains(compile_err("fun f() = \"\xff\""), "not valid UTF-8"));
  CHECK(contains(compile_err("fun f(s: String) = s[0]"), "indexing a String is not supported yet"));
  CHECK(contains(compile_err("fun f(s: String) { for (c in s) {} }"), "iterating over a String is not supported yet"));
  CHECK(contains(compile_err("fun f(b: Array<UByte>) = String(b)"), "String cannot be constructed directly"));
}

TEST(front_string_templates) {
  std::string out = run_output(R"KIT(
    class P(val x: Int) {
      override fun toString(): String = "P($x)"
      fun self() = "$this/${this.x}"
    }
    open class Base { override fun toString(): String = "base" }
    class Sub : Base() { override fun toString(): String = "sub" }
    enum class Color { Red, Green }
    interface Named { fun toString(): String }
    class N : Named { override fun toString(): String = "n" }
    fun <T : Named> bounded(t: T) = "<$t>"
    fun main() {
      val i = 42
      val b: Byte = -5
      println("i=$i l=${1234567890123L} d=${1.5} z=${i > 0} c=${'x'} b=$b")
      println("$i$i ${i + 1}$ $ 5$")
      println("\$i ${"in ${"ner $i"} \"q\""}")
      println("${listOf()}${run { val k = 2; k * 3 }}")
      val s: String? = null
      val p: P? = null
      val e: Color? = null
      println("$s $p $e ${null}")
      println("${P(1)} ${P(2).self()} ${Color.Green} ${Color.entries[0]}")
      val base: Base = Sub()
      println("$base ${bounded(N())}")
      var n = 0
      println("${n++} ${n++} $n ${if (n > 1) "big" else "small"}")
      println("${
        n +
        1
      }")
      println("ą $i ę")
    }
    fun listOf() = ""
    fun run(f: () -> Int) = f()
  )KIT");
  CHECK_EQ(out, "i=42 l=1234567890123 d=1.5 z=true c=x b=-5\n"
                "4242 43$ $ 5$\n"
                "$i in ner 42 \"q\"\n"
                "6\n"
                "null null null null\n"
                "P(1) P(2)/2 Green Red\n"
                "sub <n>\n"
                "0 1 2 big\n"
                "3\n"
                "ą 42 ę\n");
}

TEST(front_lateinit) {
  std::string out = run_output(R"KIT(
    open class Named { open fun id(): Int = 1 }
    class Holder<T : Named> { lateinit var v: T }
    class Node {
      lateinit var next: Node
      private lateinit var name: String
      lateinit var f: () -> Int
      lateinit var a: Array<Int>
      val early: Int = 5
      init { name = "n$early" }
      fun show() = "$name ${f()} ${a.size}"
    }
    fun main() {
      val n = Node()
      n.next = n
      n.f = { 7 }
      n.a = Array<Int>(3)
      println(n.next.next.show())
      println(n.f())
      val m: Node? = null
      m?.next
      val h = Holder<Named>()
      h.v = Named()
      println(h.v.id())
    }
  )KIT");
  CHECK_EQ(out, "n5 7 3\n7\n1\n");
  const char* unset[] = {
    "class C { lateinit var s: String }\nfun main() { val x = C().s }",
    "class C { lateinit var s: String }\nfun main() { C().s }",
    "class C { lateinit var s: String\n init { s } }\nfun main() { C() }",
    "class C { lateinit var f: () -> Unit }\nfun main() { C().f() }",
  };
  for (const char* src : unset) CHECK(contains(runtime_error(src), "null reference"));
  CHECK(contains(compile_err("class C { lateinit val s: String }"), "only allowed on 'var' properties"));
  CHECK(contains(compile_err("lateinit var s: String"), "only allowed on 'var' properties"));
  CHECK(contains(compile_err("class C { lateinit fun f() {} }"), "only allowed on 'var' properties"));
  CHECK(contains(compile_err("class C { lateinit var x: Int }"), "non-null reference type, not Int"));
  CHECK(contains(compile_err("class C { lateinit var x: String? }"), "non-null reference type, not String?"));
  CHECK(contains(compile_err("class C<T> { lateinit var x: T }"), "non-null reference type, not T"));
  CHECK(contains(compile_err("class C { lateinit var x: String = \"\" }"), "cannot have an initializer"));
  CHECK(contains(compile_err("class C { lateinit var x }"), "needs a type"));
  CHECK(contains(compile_err("class C { lateinit var x: String }\nfun f(c: C) { c.x = null }"), "null cannot be"));
}

TEST(front_println_types) {
  std::string out = run_output(R"(
    fun main() {
      val b: Byte = -5
      val s: String? = null
      val t: String? = "ok"
      println(42)
      println(9000000000L)
      println(1.5)
      println(true)
      println(b)
      println("str")
      println(s)
      println(t)
      println(null)
    }
  )");
  CHECK_EQ(out, "42\n9000000000\n1.5\ntrue\n-5\nstr\nnull\nok\nnull\n");
  CHECK(contains(compile_err("class A\nfun main() { println(A()) }"), "println of A is not supported yet"));
  CHECK(contains(compile_err("fun main() { println(1, 2) }"), "'println' expects 1 argument, got 2"));
}

// --- classes, properties, init, methods --------------------------------------------

TEST(front_classes_basic_and_methods) {
  const char* src = R"(
    class Vec2(val x: Int, var y: Int) {
      val sum = x + y
      var scaled: Int = sum * 2
      init {
        scaled += 1
      }
      fun dot(other: Vec2): Int = x * other.x + this.y * other.y
      fun shift(dx: Int, dy: Int) {
        y += dy
        scaled = (x + y) * 2
        bump(dx)
      }
      fun bump(d: Int) {
        this.scaled += d
      }
      fun total() = dot(this) + scaled
    }
    fun main(): Int {
      val a = Vec2(3, 4)
      val b = Vec2(1, 2)
      val before = a.sum * 1000 + a.scaled  // 7*1000 + 15 = 7015
      a.shift(5, 2)                         // y=6, scaled=(3+6)*2+5=23
      return before * 10000 + a.dot(b) * 100 + a.total()  // dot=3+12=15, total=9+36+23=68
    }
  )";
  CHECK_EQ(run_int(src), 7015 * 10000 + 15 * 100 + 68);
}

TEST(front_classes_ctor_params_and_init_order) {
  // Plain ctor params vs val/var ctor properties, init block ordering, and
  // mutating a `var` ctor property inside `init`.
  const char* src = R"(
    class Box(seed: Int, var count: Int, val tag: Byte) {
      val first = seed + count
      init {
        count = count * 10
        this.count++
      }
      val second = count + first
      val seed = seed * 2
      fun readTag(): Int = tag.toInt()
    }
    fun main(): Int {
      val b = Box(3, 4, -10)
      // first = 3+4 = 7; count = 41; second = 41+7 = 48; seed = 6; tag = -10
      return b.first * 100000 + b.count * 1000 + b.second * 10 + b.seed + b.readTag()
    }
  )";
  CHECK_EQ(run_int(src), 7 * 100000 + 41 * 1000 + 48 * 10 + 6 - 10);
  // A Byte field is stored as i8 in IR.
  std::string ir = print_module(compile_ok("class B(var x: Byte)\nfun main(): Int { val b = B(-128); b.x = -5; return b.x.toInt() }"));
  CHECK(contains(ir, "field x: i8"));
  CHECK_EQ(run_int("class B(var x: Byte)\nfun main(): Int { val b = B(-128); b.x = -5; return b.x.toInt() }"), -5);
}

TEST(front_classes_forward_and_mutual_refs) {
  const char* src = R"(
    fun main(): Int = makeA(10).read()
    fun makeA(v: Int) = A(B(v))
    class A(val b: B) {
      val doubled = b.n * 2
      fun read() = doubled + b.back(this)
    }
    class B(val n: Int) {
      fun back(a: A): Int = a.doubled + n
    }
  )";
  CHECK_EQ(run_int(src), 20 + 20 + 10);
}

TEST(front_classes_property_incdec_and_compound) {
  const char* src = R"(
    class Counter(var n: Int) {
      fun step(): Int {
        n += 3
        val old = n++
        val nw = ++this.n
        return old * 100 + nw
      }
    }
    fun main(): Int {
      val c = Counter(1)
      val r = c.step()     // n: 1 -> 4, old=4 (n=5), nw=6 (n=6) -> 406
      c.n *= 2             // n = 12
      val p = c.n--        // p=12, n=11
      return r * 10000 + p * 100 + c.n
    }
  )";
  CHECK_EQ(run_int(src), 406 * 10000 + 12 * 100 + 11);
}

TEST(front_classes_errors) {
  CHECK(contains(compile_err("data class A"), "the 'data' modifier is not supported yet"));
  CHECK(contains(compile_err("class A : B"), "unresolved supertype 'B'"));
  CHECK(contains(compile_err("class A { fun init() {} }"), "a method cannot be named 'init'"));
  CHECK(contains(compile_err("class String"), "'String' cannot be used as a class name"));
  CHECK(contains(compile_err("class A\nclass A"), "class 'A' is already declared"));
  CHECK(contains(compile_err("class A\nfun A() {}"), "conflicts with the constructor of class 'A'"));
  CHECK(contains(compile_err("class A(val x: Int) { val x = 1 }"), "property 'x' is already declared"));
  CHECK(contains(compile_err("class A(val x: Int) { init { x = 2 } }"), "'x' is a val and cannot be reassigned"));
  CHECK(contains(compile_err("class A { val a = b; val b = 1 }"), "must be initialized before it is used"));
  CHECK(contains(compile_err("class A { init { x = 2 }; var x = 1 }"), "must be initialized before it is used"));
  CHECK(contains(compile_err("class A { init { this.x = 2 }; var x = 1 }"), "must be initialized before it is used"));
  CHECK(contains(compile_err("class A { init { return } }"), "'return' is not allowed in a class initializer"));
  CHECK(contains(compile_err("fun main() = this"), "'this' is not defined in this context"));
  CHECK(contains(compile_err("class A(val x: Int) { fun m() = 1 }\nfun main(a: A) = a.m"), "'m' is a method; call it with '()'"));
  CHECK(contains(compile_err("class A(val x: Int)\nfun main(a: A) = a.x()"), "'x' is a property of A, not a method"));
}

// --- null safety, ?. ?: !!, smart casts -------------------------------------------

TEST(front_null_safety_operators) {
  const char* src = R"(
    class Node(val value: Int, val next: Node?) {
      fun twice(): Int = value * 2
      fun step(): Node? = next
      fun noop() {}
    }
    fun chain(n: Node?): Int = n?.next?.value ?: -1
    fun methodChain(n: Node?): Int = n?.step()?.twice() ?: -2
    fun assertChain(n: Node?): Int = n?.next?.value!!
    fun unitElvis(n: Node?): Int {
      n?.noop() ?: return 99
      return 1
    }
    fun identity(a: Node?, b: Node?): Int {
      var r = 0
      if (a === b) r += 1
      if (a !== b) r += 2
      if (a == b) r += 4
      if (a != null) r += 8
      if (null == b) r += 16
      return r
    }
    fun main(): Int {
      val tail = Node(7, null)
      val head = Node(3, tail)
      val none: Node? = null
      val s: String? = null
      val t: String? = "abcd"
      val c1 = chain(head)                  // 7
      val c2 = chain(tail)                  // -1
      val c3 = chain(none)                  // -1
      val m1 = methodChain(head)            // 14
      val m2 = methodChain(tail)            // -2
      val a1 = assertChain(head)            // 7
      val u1 = unitElvis(head)              // 1
      val u2 = unitElvis(none)              // 99
      val sl = (s?.length ?: 0) + (t?.length ?: 0)  // 4
      val id1 = identity(head, head)        // 1 + 4 + 8 = 13
      val id2 = identity(none, none)        // 1 + 4 + 16 = 21
      val id3 = identity(head, tail)        // 2 + 8 = 10
      val nn = (if (true) head else null)!!
      return c1 + c2 + c3 + m1 + m2 + a1 + u1 + u2 + sl + id1 + id2 + id3 + nn.value
    }
  )";
  CHECK_EQ(run_int(src), 7 - 1 - 1 + 14 - 2 + 7 + 1 + 99 + 4 + 13 + 21 + 10 + 3);
  CHECK(contains(runtime_error("class A(val x: Int)\nfun main(): Int { val a: A? = null; return a!!.x }"),
                 "null reference"));
  CHECK(contains(runtime_error("class A(val x: Int)\nfun main(): Int { val a: A? = null; return a?.x!! }"),
                 "null reference"));
  CHECK(contains(runtime_error("fun main(): Int { val x: Int = null!!; return x }"), "null reference"));
}

TEST(front_smart_casts) {
  const char* src = R"(
    class Box(val v: Int, var next: Box?)
    fun earlyReturn(a: Box?, b: Box?): Int {
      if (a == null || b == null) return -1
      return a.v + b.v
    }
    fun elvisReturn(a: Box?): Int {
      a ?: return -2
      return a.v
    }
    fun whenSmart(a: Box?): Int = when {
      a == null -> -3
      else -> a.v * 10
    }
    fun whileSmart(head: Box?): Int {
      var cur = head
      var sum = 0
      while (cur != null) {
        sum += cur.v
        cur = cur.next
      }
      return sum
    }
    fun andOr(a: Box?): Int = if (a != null && a.v > 5) a.v else 0
    fun afterAssert(a: Box?): Int {
      val unused = a!!
      return a.v
    }
    fun reassignNonNull(): Int {
      var a: Box? = null
      a = Box(9, null)
      return a.v
    }
    fun main(): Int {
      val b2 = Box(6, null)
      val b1 = Box(4, b2)
      return earlyReturn(b1, b2) + earlyReturn(b1, null) + elvisReturn(b1) + elvisReturn(null) +
             whenSmart(b1) + whenSmart(null) + whileSmart(b1) + andOr(b2) + andOr(b1) +
             afterAssert(b1) + reassignNonNull()
    }
  )";
  CHECK_EQ(run_int(src), 10 - 1 + 4 - 2 + 40 - 3 + 10 + 6 + 0 + 4 + 9);
}

TEST(front_null_safety_errors) {
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?) = a.x"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed on a nullable receiver of type A?"));
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?): A = a"),
                 "type mismatch: expected A, found A?"));
  CHECK(contains(compile_err("class A\nfun f(): A = null"),
                 "null cannot be a value of the non-null type A"));
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?) = a?.x"),
                 "nullable Int is not supported yet"));
  CHECK(contains(compile_err("fun f(c: Boolean) = if (c) 1 else null"),
                 "nullable Int is not supported yet"));
  // Reassignment invalidates smart cast.
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?): Int { var p = a; if (p != null) { p = null; return p.x }; return 0 }"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed"));
  // Loop assignment invalidates smart cast on loop entry.
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A): Int { var p: A? = a; while (true) { val v = p.x; p = null }; return 0 }"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed"));
}

// --- arrays and Byte ---------------------------------------------------------------

TEST(front_arrays_primitive_and_ref) {
  const char* src = R"(
    class Item(val k: Int)
    fun main(): Int {
      val ints = Array<Int>(4)
      for (i in ints.indices) ints[i] = i * 10
      ints[2] += 5
      val post = ints[2]++
      val pre = ++ints[3]

      val longs = arrayOf<Long>(100L, 200L)
      val dbls = arrayOf<Double>(1.5, 2.5)
      val bools = arrayOf<Boolean>(true, false, true)
      val bytes = arrayOf<Byte>(-128, -1, 0, 127)
      val bsum = bytes[0].toInt() + bytes[1].toInt() + bytes[2].toInt() + bytes[3].toInt()

      val items = arrayOfNulls<Item>(3)
      items[0] = Item(11)
      items[2] = Item(22)
      var isum = 0
      for (it in items) isum += it?.k ?: 1

      val strs = arrayOf("a", "bc", "def")
      var slen = 0
      for (s in strs) slen += s.length

      val nested: Array<Array<Int>> = arrayOf(arrayOf<Int>(1, 2), arrayOf<Int>(3, 4))
      var nsum = 0
      for (row in nested) {
        for (v in row) nsum += v
      }

      var bcount = 0
      for (b in bools) if (b) bcount++

      val empty = arrayOf<Int>()
      return ints.size * 100000 + ints.lastIndex * 10000 + post * 100 + pre +
             (longs[0] + longs[1]).toInt() + (dbls[0] + dbls[1]).toInt() +
             bsum + isum + slen + nsum + bcount + empty.lastIndex
    }
  )";
  // ints.size=4, ints.lastIndex=3, post=25, pre=31, longs=300, dbls=4, bsum=-2, isum=34, slen=6, nsum=10, bcount=2, empty.lastIndex=-1
  CHECK_EQ(run_int(src), 4 * 100000 + 3 * 10000 + 25 * 100 + 31 + 300 + 4 - 2 + 34 + 6 + 10 + 2 - 1);
  CHECK(contains(runtime_error("fun main(): Int { val a = Array<Int>(2); return a[2] }"), "out of bounds"));
  CHECK(contains(runtime_error("fun main(): Int { val a = Array<Int>(-1); return a.size }"), "negative"));
}

TEST(front_primitive_array_spellings) {
  // Primitive elements: annotations, constructors, literals and `is`.
  const char* src = R"(
    fun first(a: Array<Int>): Int = a[0]
    fun main(): Int {
      val a: Array<Int> = Array<Int>(2) { it + 5 }
      val b = arrayOf(1, 2)
      val c = Array(3) { it.toLong() }
      val d = Array<Char>(1) { 'a' }
      val x: Any = c
      val same = if (x is Array<Long> && x !is Array<Int>) 1000 else 0
      val e = arrayOf<Double>(1, 2)
      val z = Array<Long>(3)
      return same + first(a) + first(b) * 100 + c[2].toInt() * 10 + d[0].code + e[1].toInt() + z.size
    }
  )";
  CHECK_EQ(run_int(src), 1000 + 5 + 100 + 20 + 97 + 2 + 3);
}

TEST(front_array_errors) {
  CHECK(contains(compile_err("fun f(a: IntArray) {}"), "unresolved type 'IntArray'"));
  CHECK(contains(compile_err("fun f() = arrayOf()"), "cannot infer the element type of 'arrayOf'"));
  CHECK(contains(compile_err("fun f() = arrayOfNulls<Int>(3)"), "not supported (it would box its elements)"));
  CHECK(contains(compile_err("fun f() = Array(3)"), "needs an initializer lambda"));
  CHECK(contains(compile_err("fun f(a: Array<Int>) { a.size = 5 }"), "'size' is a val and cannot be reassigned"));
  CHECK(contains(compile_err("fun f(a: Array<Int>?) = a[0]"), "only safe (?.) or non-null asserted (!!.)"));
  CHECK(contains(compile_err("fun f(a: Array<Int>) = a.indices"), "'indices' can only be used as a 'for' loop iterable"));
}

TEST(front_nothing_targets_and_null_edge_cases) {
  // Nothing-typed assignment/incdec targets and null branches must lower to valid IR.
  const char* src = R"(
    class Box(var x: Int)
    fun assignIndex(a: Array<Int>): Int {
      a[return 11] = 99
      return 0
    }
    fun assignField(): Int {
      (return 22).x = 99
    }
    fun incIndex(a: Array<Int>): Int {
      a[return 33]++
      return 0
    }
    fun nullIf(c: Boolean): Box? = if (c) null else null
    fun main(): Int {
      val a = Array<Int>(1)
      val n = nullIf(true)
      val extra = if (n == null) 1 else 0
      return assignIndex(a) + assignField() + incIndex(a) + extra
    }
  )";
  CHECK_EQ(run_int(src), 11 + 22 + 33 + 1);
}

TEST(front_ir_roundtrip_objects_and_arrays) {
  Module m = compile_ok(read_example("linked_list.k"));
  std::string text = print_module(m);
  CHECK(contains(text, "class Node"));
  CHECK(contains(text, "fun Node::init("));
  auto reparsed = parse_module(text, "ll.kir");
  if (!reparsed) std::println(stderr, "  {}\n{}", reparsed.error(), text);
  REQUIRE(reparsed.has_value());
  CHECK(*reparsed == m);
}

TEST(front_examples_objects) {
  {
    auto r = compile(read_example("hello.k"), "hello.k");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    auto v = vm.call("main", {});
    REQUIRE(v.has_value());
    CHECK_EQ(out, "Hello, kit!\n");
  }
  {
    auto r = compile(read_example("linked_list.k"), "linked_list.k");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    std::vector<Value> args{Value::of_i32(300)};
    auto v = vm.call("main", args);
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i64(), 44850);
    CHECK_EQ(out, "0\n300\n44850\n");
  }
  {
    auto r = compile(read_example("binary_trees.k"), "binary_trees.k");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    std::vector<Value> args{Value::of_i32(6)};
    auto v = vm.call("main", args);
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i64(), 4398);
  }
  {
    auto r = compile(read_example("sort.k"), "sort.k");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    std::vector<Value> args{Value::of_i32(50)};
    auto v = vm.call("main", args);
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i64(), -3224970318600070888LL);
    CHECK(contains(out, "false\n"));
    CHECK(contains(out, "true\n"));
  }
}

// --- globals, external fun, private, Char, multi-file ------------------------------

TEST(front_top_level_globals) {
  const char* src = R"(
    class Box(val n: Int)
    val base = 100
    var counter = base + 5
    var tag: Byte = -7
    val holder = Box(42)

    fun bump(d: Int): Int {
      counter += d
      val old = counter++
      val nw = ++counter
      return old * 1000 + nw
    }

    fun main(): Int {
      // Churn heap so GC moves `holder` stored in global.
      var i = 0
      while (i < 50) {
        val tmp = Box(i)
        i++
      }
      tag = -3
      val r = bump(2)  // counter: 105 -> 107, old=107 (108), nw=109
      return r + holder.n + tag.toInt()
    }
  )";
  CHECK_EQ(run_int(src), 107109 + 42 - 3);
  // Errors: val reassignment, forward use in initializer, return in initializer.
  CHECK(contains(compile_err("val x = 1\nfun main() { x = 2 }"), "'x' is a val and cannot be reassigned"));
  CHECK(contains(compile_err("val a = b\nval b = 1"), "must be initialized before it is used"));
  CHECK(contains(compile_err("val a = return 1"), "'return' is not allowed in a top-level initializer"));
}

TEST(front_external_fun_and_native) {
  const char* src = R"(
    @Native("kit.rt.stringBytes")
    external fun stringBytes(s: String): Array<UByte>

    @Native("kit.rt.stdoutWrite")
    external fun stdoutWrite(bytes: ReadOnlyArray<UByte>, len: Int)

    @Native("kit.rt.doubleToBytes")
    external fun doubleToBytes(d: Double): Array<UByte>

    @Native("kit.rt.parseDouble")
    external fun myParseDouble(bytes: ReadOnlyArray<UByte>, len: Int): Double

    fun main(): Double {
      val msg = "hi"
      stdoutWrite(stringBytes(msg), msg.length)
      val b = doubleToBytes(6.5)
      return myParseDouble(b, b.size)
    }
  )";
  Module m = compile_ok(src);
  Vm vm(m);
  std::string out;
  vm.capture_output = &out;
  auto r = vm.call("main", {});
  REQUIRE(r.has_value());
  CHECK_EQ(r->as_f64(), 6.5);
  CHECK_EQ(out, "hi");

  CHECK(contains(compile_err("external fun f() {}"), "'external' functions cannot have a body"));
  CHECK(contains(compile_err("@Native(\"x\") fun f() {}"), "'@Native' is only allowed on 'external fun'"));
  CHECK(contains(compile_err("@Native(\"bad name\") external fun f()"), "invalid @Native symbol name"));
}

TEST(front_private_visibility) {
  const char* ok_src = R"(
    class Secret(private val raw: Int) {
      private var bonus = 10
      private fun helper(): Int = raw + bonus
      fun reveal(): Int {
        bonus++
        return helper()
      }
    }
    fun main(): Int = Secret(31).reveal()
  )";
  CHECK_EQ(run_int(ok_src), 42);
  CHECK(contains(compile_err("class S(private val x: Int)\nfun main(s: S) = s.x"),
                 "cannot access 'x': it is private in 'S'"));
  CHECK(contains(compile_err("class S { private fun m() = 1 }\nfun main(s: S) = s.m()"),
                 "cannot access 'm': it is private in 'S'"));
  CHECK(contains(compile_err("class S { private var x = 1 }\nfun main(s: S) { s.x = 2 }"),
                 "cannot access 'x': it is private in 'S'"));
}

TEST(front_char_type_and_ranges) {
  const char* src = R"(
    fun classify(c: Char): Int = when (c) {
      in '0'..'9' -> 1
      in 'a'..'z' -> 2
      '\n', '\t' -> 3
      '€' -> 4
      else -> 0
    }
    fun main(): Int {
      var count = 0
      for (c in 'a'..'z' step 2) count++
      val arr = arrayOf<Char>('A', 'Z', '\u0042')
      val buf = Array<Char>(2)
      buf[0] = 65.toChar()
      buf[1] = '€'
      val eq = if (arr[0] == buf[0] && arr[0] < arr[1]) 100 else 0
      return count + eq + arr[2].code + buf[1].toInt() + arr[0].toByte().toInt() +
             classify('5') * 10000 + classify('m') * 1000 + classify('\n') * 100 + classify('€') * 10
    }
  )";
  // count=13, eq=100, 'B'=66, '€'=8364, 'A'=65, classify=12340
  CHECK_EQ(run_int(src), 13 + 100 + 66 + 8364 + 65 + 12340);
  CHECK(contains(compile_err("fun f() = ''"), "empty character literal"));
  CHECK(contains(compile_err("fun f() = 'ab'"), "too many characters in a character literal"));
  CHECK(contains(compile_err("fun f() = '\\q'"), "invalid escape"));
  CHECK(contains(compile_err("fun f() = '\\uD800'"), "unpaired surrogate"));
}

TEST(front_multi_file_and_file_private) {
  std::vector<SourceFile> ok_files = {
      {"lib.k", R"(
        val kFactor = 3
        private val kHidden = 7
        private fun helper(x: Int): Int = x + kHidden
        class Acc(val v: Int) {
          fun compute(): Int = helper(v) * kFactor
        }
      )"},
      {"app.k", R"(
        fun main(): Int = Acc(5).compute() + kFactor
      )"},
  };
  auto r = compile(ok_files);
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call("main", {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), (5 + 7) * 3 + 3);

  // Accessing file-private declarations across files reports the caller's filename.
  std::vector<SourceFile> bad_files = {
      {"lib.k", "private val secret = 1\nprivate fun hidden() = 2\nprivate class Priv\n"},
      {"app.k", "fun main(p: Priv): Int = secret + hidden()\n"},
  };
  auto bad = compile(bad_files);
  REQUIRE(!bad.ok());
  CHECK(contains(bad.error_text, "app.k:1:13: error: cannot access 'Priv': it is private in another file"));
  CHECK(contains(bad.error_text, "app.k:1:26: error: cannot access 'secret': it is private in another file"));
  CHECK(contains(bad.error_text, "app.k:1:35: error: cannot access 'hidden': it is private in another file"));
}

// --- SDK String, StringBuilder and IO ---------------------------------------------

TEST(front_sdk_string_methods_and_ops) {
  const char* src = R"(
    fun matchKw(s: String?): Int = when (s) {
      "fun" -> 1
      "class", "val" -> 2
      null -> 3
      else -> 0
    }
    fun main(): Int {
      val a = "hello"
      val b = " world"
      val c = a + b
      var ok = 0
      if (c == "hello world") ok += 1
      if (c != "hello") ok += 2
      if (a.substring(1, 4) == "ell") ok += 4
      if (c.substring(6) == "world") ok += 8
      if (c.startsWith("hello") && !c.startsWith("world")) ok += 16
      if (c.endsWith("world") && !c.endsWith("hello")) ok += 32
      if (c.contains("lo wo") && !c.contains("xyz")) ok += 64
      if (c.indexOf('w') == 6 && c.indexOf('z') == -1) ok += 128
      if (a.compareTo("hf") < 0 && a.compareTo("hello") == 0 && b.compareTo(" a") > 0) ok += 256
      if (c.hashCode() == ("hello" + " world").hashCode()) ok += 512
      if (a.byteAt(0) == 104.toUByte() && !a.isEmpty() && "".isEmpty()) ok += 1024
      val nullS: String? = null
      if (nullS == null && !(nullS == "x") && nullS != "x") ok += 2048
      val raw = a.toByteArray()
      val rebuilt = stringFromBytes(raw, raw.size)
      if (rebuilt == "hello") ok += 4096
      val badUtf8 = arrayOf<UByte>(255u, 254u)
      if (stringFromBytes(badUtf8, 2) == null) ok += 8192
      val w = matchKw("fun") * 1000 + matchKw("val") * 100 + matchKw(null) * 10 + matchKw("other")
      return ok * 10000 + w
    }
  )";
  CHECK_EQ(run_int(src), 16383 * 10000 + 1230);
  // String.byteAt out-of-bounds (including at `length`, the hidden NUL) must trap.
  CHECK(contains(runtime_error("fun main(): Int = \"hi\".byteAt(2).toInt()"), "out of bounds"));
  CHECK(contains(runtime_error("fun main(): String = \"hi\".substring(1, 5)"), "out of bounds"));
}

TEST(front_sdk_string_substring_utf8) {
  const char* src = R"(
    fun main(): Int {
      val s1 = "héllo"
      val s2 = "a€b"
      val s3 = "😀x"
      var ok = 0
      if (s1.substring(0, 1) == "h" && s1.substring(1, 3) == "é" && s1.substring(3, 6) == "llo") ok += 1
      if (s1.substring(1) == "éllo" && s1.substring(0, 0) == "" && s1.substring(6, 6) == "") ok += 2
      if (s2.substring(0, 1) == "a" && s2.substring(1, 4) == "€" && s2.substring(4, 5) == "b") ok += 4
      if (s2.substring(1) == "€b" && s3.substring(0, 4) == "😀" && s3.substring(4, 5) == "x") ok += 8
      if (s3.substring(4) == "x") ok += 16
      return ok
    }
  )";
  CHECK_EQ(run_int(src), 31);
  CHECK(contains(runtime_error("fun main(): String = \"héllo\".substring(2, 4)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"héllo\".substring(0, 2)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"héllo\".substring(2, 2)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"a€b\".substring(2, 4)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"a€b\".substring(1, 3)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"😀x\".substring(1, 4)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"😀x\".substring(0, 3)"), "UTF-8 character boundary"));
}

TEST(front_sdk_string_builder_and_formatting) {
  const char* src = R"(
    fun main(): Int {
      val sb = StringBuilder()
      sb.append("nums:")
      sb.append(0)
      sb.append(',')
      sb.append(-2147483648)
      sb.append(',')
      sb.append(-9223372036854775808L)
      sb.append(',')
      sb.append(1234567890123L)
      sb.append(',')
      sb.append(1.5)
      sb.append(',')
      sb.append(true)
      sb.append(',')
      sb.append('€')
      sb.append(0x1F600.toChar())
      val s = sb.toString()
      val want = "nums:0,-2147483648,-9223372036854775808,1234567890123,1.5,true,€\uD83D\uDE00"
      var ok = 0
      if (s == want) ok += 1
      if (parseInt("-42") == -42) ok += 2
      if (parseLong("9000000000") == 9000000000L) ok += 4
      if (parseDouble("3.25") == 3.25) ok += 8
      sb.clear()
      sb.appendLine("line1")
      if (sb.toString() == "line1\n") ok += 16
      return ok
    }
  )";
  CHECK_EQ(run_int(src), 31);
}

TEST(front_sdk_io_file_and_exit) {
  namespace fs = std::filesystem;
  fs::path tmp = fs::temp_directory_path() / std::format("kit_sdk_io_{}.txt", ::getpid());
  std::string p = tmp.string();
  const char* src = R"(
    fun runIo(path: String): Int {
      print("out:")
      eprintln("err1")
      val f = File(path)
      if (!f.writeText("hello from kit!\n")) return -1
      val got = f.readText() ?: return -2
      if (got != "hello from kit!\n") return -3
      print(got)
      if (File("/nonexistent/kit/path_99999").readText() != null) return -4
      return got.length
    }
    fun exitEarly(code: Int): Int {
      val s: String = File("/nonexistent/kit/path_99999").readText() ?: exitProcess(code)
      return s.length
    }
  )";
  Module m = compile_ok(src);
  {
    Vm vm(m);
    std::string out, err;
    vm.capture_output = &out;
    vm.capture_stderr = &err;
    HandleScope scope(vm.heap());
    StringObject* ps = vm.heap().alloc_string(vm.types().string_mt(), p);
    REQUIRE(ps != nullptr);
    std::vector<Value> args{Value{Type::ref_string(), reinterpret_cast<uint64_t>(ps)}};
    auto r = vm.call("runIo", args);
    REQUIRE(r.has_value());
    CHECK_EQ(r->as_i32(), 16);
    CHECK_EQ(out, "out:hello from kit!\n");
    CHECK_EQ(err, "err1\n");
  }
  {
    Vm vm(m);
    std::vector<Value> args{Value::of_i32(7)};
    auto r = vm.call("exitEarly", args);
    REQUIRE(r.has_value());
    REQUIRE(vm.exit_code().has_value());
    int32_t code = *vm.exit_code();
    CHECK_EQ(code, 7);
  }
  fs::remove(tmp);
}

TEST(front_stdlib_is_a_module) {
  // std is not compiled into the program's part: the program declares only
  // its own functions and is linked with the prebuilt std part.
  Module m = compile_ok(read_example("gcd.k"));
  Module own = without_std(m);
  CHECK(own.classes.empty());
  CHECK_EQ(own.functions.size(), 4u);
  CHECK(m.find_class("[std]ArrayList") != nullptr);
  CHECK_EQ(m.functions.size(), own.functions.size() + std_module_part().functions.size());
}

// --- Enum classes -----------------------------------------------------------------

TEST(front_enum_basic_and_when) {
  const char* src = R"(
    enum class Color {
      Red,
      Green,
      Blue,
    }
    val defaultColor = Color.Green
    val allCount = Color.entries.size

    fun score(c: Color): Int = when (c) {
      Color.Red -> 10
      Color.Green -> 20
      Color.Blue -> 30
    }

    fun scoreOpt(c: Color?): Int = when (c) {
      Color.Red -> 1
      Color.Green, Color.Blue -> 2
      null -> 9
    }

    fun main(): Int {
      var ok = 0
      if (Color.Red == Color.Red && Color.Red != Color.Blue) ok += 1
      if (Color.Red === Color.entries[0]) ok += 2
      if (Color.Red.ordinal == 0 && Color.Green.ordinal == 1 && Color.Blue.ordinal == 2) ok += 4
      if (Color.Red.name == "Red" && Color.Blue.name == "Blue") ok += 8
      if (defaultColor == Color.Green && allCount == 3) ok += 16
      var sum = 0
      for (c in Color.entries) sum += score(c)
      if (sum == 60) ok += 32
      if (scoreOpt(Color.Red) == 1 && scoreOpt(Color.Blue) == 2 && scoreOpt(null) == 9) ok += 64
      return ok
    }
  )";
  CHECK_EQ(run_int(src), 127);
}

TEST(front_enum_properties_methods_and_init) {
  const char* src = R"kit(
    enum class Op(val prec: Int, val sym: String, seed: Int) {
      Add(1, "+", 10),
      Sub(1, "-", 20),
      Mul(2, "*", 30);

      val weight = prec * 100 + seed + ordinal
      var hits = 0

      init {
        hits = name.length
      }

      fun describe(): String = name + "(" + sym + ")"
      fun bump(n: Int): Int {
        hits += n
        return hits
      }
    }

    fun main(): Int {
      var ok = 0
      if (Op.Add.weight == 110 && Op.Sub.weight == 121 && Op.Mul.weight == 232) ok += 1
      if (Op.Mul.describe() == "Mul(*)") ok += 2
      if (Op.Add.hits == 3 && Op.Add.bump(4) == 7 && Op.Add.hits == 7) ok += 4
      // Allocate garbage to trigger GC and verify enum singletons + strings survive intact.
      var i = 0
      while (i < 200) {
        val junk = Array<Int>(64)
        junk[0] = i
        i++
      }
      if (Op.Sub.describe() == "Sub(-)" && Op.Add.hits == 7 && Op.entries[2] === Op.Mul) ok += 8
      return ok
    }
  )kit";
  CHECK_EQ(run_int(src), 15);
}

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

// --- Inheritance, interfaces, sealed classes, is/as, smart casts ------------------

TEST(front_inheritance_vtable_super_and_init_order) {
  const char* src = R"kit(
    var log = ""

    open class Animal(val name: String) {
      val baseLen = name.length
      init {
        log = log + "A:" + name + ";"
      }
      open fun speak(): String = "..."
      fun intro(): String = name + ":" + speak()
    }

    open class Dog(n: String, val breed: String) : Animal(n) {
      init {
        log = log + "D:" + breed + ";"
      }
      override fun speak(): String = "woof(" + super.speak() + ")"
    }

    class Puppy(n: String, b: String, val age: Int) : Dog(n, b) {
      init {
        log = log + "P;"
      }
      override fun speak(): String = "yip+" + super.speak()
    }

    abstract class Shape(val id: Int) {
      abstract fun area(): Int
      open fun tag(): Int = id * 10
    }

    class Rect(id: Int, val w: Int, val h: Int) : Shape(id) {
      override fun area(): Int = w * h
      final override fun tag(): Int = super.tag() + 1
    }

    class Square(id: Int, val side: Int) : Shape(id) {
      override fun area(): Int = side * side
    }

    fun totalArea(shapes: Array<Shape>): Int {
      var s = 0
      for (sh in shapes) s += sh.area() + sh.tag()
      return s
    }

    fun main(): Int {
      val a: Animal = Animal("Cat")
      val d: Animal = Dog("Rex", "Lab")
      val p: Animal = Puppy("Pip", "Pug", 1)
      var ok = 0
      if (a.intro() == "Cat:...") ok += 1
      if (d.intro() == "Rex:woof(...)") ok += 2
      if (p.intro() == "Pip:yip+woof(...)") ok += 4
      if (log == "A:Cat;A:Rex;D:Lab;A:Pip;D:Pug;P;") ok += 8

      val shapes = arrayOf<Shape>(Rect(1, 3, 4), Square(2, 5))
      // Rect: area=12, tag=11; Square: area=25, tag=20 -> 68
      if (totalArea(shapes) == 68) ok += 16

      // Join of sibling subclasses yields common base class.
      val chosen: Shape = if (ok > 0) Rect(3, 2, 2) else Square(4, 3)
      if (chosen.area() == 4) ok += 32

      // Allocate garbage to ensure subclass ref runs survive GC.
      var i = 0
      while (i < 150) {
        val junk = Array<Int>(64)
        junk[0] = i
        i++
      }
      if (p.intro() == "Pip:yip+woof(...)" && d.name == "Rex" && d.baseLen == 3) ok += 64
      return ok
    }
  )kit";
  CHECK_EQ(run_int(src), 127);
}

TEST(front_interfaces_default_methods_and_enums) {
  const char* src = R"kit(
    interface Named {
      fun label(): String
      fun doubled(): String = label() + label()
    }

    interface Weighted : Named {
      fun weight(): Int
    }

    class Item(val title: String, val w: Int) : Weighted {
      override fun label(): String = title
      override fun weight(): Int = w
    }

    enum class Priority(val w: Int) : Weighted {
      Low(1),
      High(10);

      override fun label(): String = name
      override fun weight(): Int = w
    }

    fun sumNamed(xs: Array<Named>): Int {
      var total = 0
      for (x in xs) total += x.doubled().length
      return total
    }

    fun sumWeighted(xs: Array<Weighted>): Int {
      var total = 0
      for (x in xs) total += x.weight() + x.label().length
      return total
    }

    fun main(): Int {
      val item = Item("box", 5)
      val named = arrayOf<Named>(item, Priority.Low, Priority.High)
      val weighted = arrayOf<Weighted>(item, Priority.Low, Priority.High)
      // doubled lengths: "boxbox"=6, "LowLow"=6, "HighHigh"=8 -> 20
      // weighted: (5+3) + (1+3) + (10+4) = 26
      return sumNamed(named) * 100 + sumWeighted(weighted)
    }
  )kit";
  CHECK_EQ(run_int(src), 2026);
}

TEST(front_sealed_classes_exhaustive_when_and_smart_casts) {
  const char* src = R"kit(
    sealed class Expr
    class Num(val v: Int) : Expr()
    sealed class BinOp(val lhs: Expr, val rhs: Expr) : Expr()
    class Add(a: Expr, b: Expr) : BinOp(a, b)
    class Mul(a: Expr, b: Expr) : BinOp(a, b)

    fun eval(e: Expr): Int = when (e) {
      is Num -> e.v
      is Add -> eval(e.lhs) + eval(e.rhs)
      is Mul -> eval(e.lhs) * eval(e.rhs)
    }

    fun evalOpt(e: Expr?): Int = when (e) {
      null -> -1
      is Num -> e.v
      is BinOp -> eval(e.lhs) + eval(e.rhs)
    }

    sealed interface Result
    class Ok(val value: Int) : Result
    class Err(val code: Int) : Result

    fun unwrap(r: Result): Int = when (r) {
      is Ok -> r.value
      is Err -> -r.code
    }

    fun main(): Int {
      val tree: Expr = Mul(Add(Num(2), Num(3)), Num(4))  // (2 + 3) * 4 = 20
      val r1 = eval(tree)
      val r2 = evalOpt(null)                             // -1
      val r3 = evalOpt(Add(Num(7), Num(8)))              // 15
      val r4 = unwrap(Ok(100)) + unwrap(Err(7))          // 93
      return r1 * 10000 + (r2 + 10) * 1000 + r3 * 100 + r4
    }
  )kit";
  CHECK_EQ(run_int(src), 20 * 10000 + 9 * 1000 + 15 * 100 + 93);
}

TEST(front_is_and_as_casts_and_smart_casts) {
  const char* src = R"kit(
    interface Tag
    open class Base(val x: Int)
    class SubA(x: Int, val a: Int) : Base(x), Tag
    class SubB(x: Int, val b: Int) : Base(x)

    fun probe(v: Base?): Int {
      if (v !is SubA) {
        val sb = v as? SubB ?: return -1
        return sb.x + sb.b
      }
      // Smart-cast to non-null SubA after `if (v !is SubA) return`!
      return v.x + v.a
    }

    fun checkAndOr(v: Base?): Int {
      if (v is SubA && v.a > 5) return v.a * 10
      val nullableA: SubA? = v as SubA?
      return nullableA?.a ?: 0
    }

    fun main(): Int {
      val a: Base = SubA(10, 7)
      val b: Base = SubB(20, 3)
      var ok = 0
      if (a is SubA && a is Base && a is Tag && a !is SubB) ok += 1
      if (b is SubB && b !is Tag) ok += 2
      val n: Base? = null
      if (!(n is SubA) && (n is SubA?) && (n as SubA?) == null && (n as? SubA) == null) ok += 4
      if (probe(a) == 17 && probe(b) == 23 && probe(null) == -1) ok += 8
      if (checkAndOr(a) == 70 && checkAndOr(null) == 0) ok += 16
      val castBack = a as SubA
      if (castBack.a == 7) ok += 32
      return ok
    }
  )kit";
  CHECK_EQ(run_int(src), 63);
  CHECK(contains(runtime_error(R"(
    open class A
    class B : A()
    class C : A()
    fun main(): Int {
      val x: A = B()
      val c = x as C
      return 0
    }
  )"), "cannot cast B to C"));
  CHECK(contains(runtime_error(R"(
    class A
    fun main(): Int {
      val x: A? = null
      val a = x as A
      return 0
    }
  )"), "null reference"));
}

TEST(front_type_test_infers_type_arguments) {
  // `is`, `!is`, `as`, `as?` and `when` take the type arguments of a generic
  // target from the subject's type (Kotlin's rule), including through
  // supertypes that reorder or fix arguments, and nullable subjects.
  const char* src = R"kit(
    sealed class Outcome<T>
    class Ok<T>(val value: T) : Outcome<T>()
    class Fail<T>(val message: String) : Outcome<T>()

    interface Shape<T> { fun get(): T }
    class Box<T>(val v: T) : Shape<T> { override fun get(): T = v }
    open class Two<X, Y>(val x: X, val y: Y)
    class Swap<A, B>(b: B, a: A) : Two<B, A>(b, a)
    class IntFirst<T>(y: T) : Two<Int, T>(1, y)
    sealed interface Res<T>
    class Good<T>(val v: T) : Res<T>
    class Bad<T>(val code: Int) : Res<T>

    fun pick(o: Outcome<Int>?): Int {
      if (o is Fail) return -1
      if (o !is Ok) return -2
      return o.value
    }
    fun viaWhen(o: Outcome<Int>): Int = when (o) {
      is Ok -> o.value
      is Fail -> -3
    }
    fun viaCast(o: Outcome<Int>): Int {
      val f = o as? Fail ?: return 7
      return 9
    }
    fun viaSubjectVar(o: Outcome<Int>): Int = when (val r = o) {
      is Ok -> r.value * 2
      else -> -4
    }
    fun asShape(s: Shape<Int>): Int = if (s is Box) s.v + 1 else 0
    fun asShapeOf(b: Box<Int>): Int = if (b is Shape) b.get() * 2 else 0
    fun swapped(t: Two<Int, String>): Int = if (t is Swap) t.x * 100 + t.y.length else 0
    fun fixedFirst(t: Two<Int, String>): Int = if (t is IntFirst) t.y.length else 0
    fun nullable(r: Res<Int>?): Int = when (r) {
      null -> 0
      is Good -> r.v
      is Bad -> -r.code
    }
    fun notIs(r: Res<Int>): Int {
      if (r !is Good) return -5
      return r.v
    }
    fun cast(s: Res<Int>): Int = (s as Good).v
    fun exhaustive(r: Res<Int>): Int = when (r) {
      is Good -> 1
      is Bad -> 2
    }

    fun main(): Int {
      val a: Outcome<Int> = Ok(40)
      val b: Outcome<Int> = Fail("x")
      val t: Two<Int, String> = Swap(3, "hi")
      val r: Res<Int> = Good(8)
      val f: Two<Int, String> = IntFirst("abc")
      return pick(a) + viaWhen(b) + viaCast(b) + viaSubjectVar(a) +
        pick(null) + asShape(Box(41)) + asShapeOf(Box(4)) + swapped(t) +
        nullable(r) + notIs(Bad(2)) + cast(r) + exhaustive(r) + fixedFirst(f)
    }
  )kit";
  // 40 - 3 + 9 + 80 - 2 + 42 + 8 + 302 + 8 - 5 + 8 + 1 + 3
  CHECK_EQ(run_int(src), 491);
}

TEST(front_type_test_inference_errors) {
  // Where the subject's type does not determine every type argument, or
  // there is no subject at all, the test is an error: nothing is guessed.
  const char* decls = R"kit(
    sealed class Outcome<T>
    class Ok<T>(val value: T) : Outcome<T>()
    class Fail<T>(val message: String) : Outcome<T>()
    class Other
  )kit";
  auto with = [&](std::string_view body) { return std::string(decls) + std::string(body); };
  // A supertype argument the subject does not fix.
  CHECK(contains(compile_err(with(R"kit(
    open class Ext<A, B> : Outcome<B>()
    fun f(o: Outcome<String>): Int = if (o is Ext) 1 else 0
  )kit")), "cannot infer type argument 'A' of 'Ext' from 'Outcome<String>'"));
  // A parameter the subject fixes two ways (Clash<T> : Two<T, T>).
  CHECK(contains(compile_err(with(R"kit(
    open class Two<X, Y>
    class Clash<T> : Two<T, T>()
    fun f(o: Two<Int, String>): Int = if (o is Clash) 1 else 0
  )kit")), "the type arguments of 'Clash' do not fit 'Two<Int, String>'"));
  // A fixed supertype argument that the subject contradicts.
  CHECK(contains(compile_err(with(R"kit(
    open class Two<X, Y>
    class IntFirst<T> : Two<Int, T>()
    fun f(o: Two<String, String>): Int = if (o is IntFirst) 1 else 0
  )kit")), "the type arguments of 'IntFirst' do not fit 'Two<String, String>'"));
  // Unrelated classes, and `Any`, which every class is a subtype of.
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Other): Int = if (o is Ok) 1 else 0
  )kit")), "'Ok' is not related to 'Other'"));
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Any): Int = if (o is Ok) 1 else 0
  )kit")), "cannot infer the type arguments of 'Ok' from 'Any'"));
  // A primitive subject, and a subject-less `when`.
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Int): Int = if (o is Ok) 1 else 0
  )kit")), "cannot infer the type arguments of 'Ok' from 'Int'"));
  CHECK(contains(compile_err(with(R"kit(
    fun f(): Int = when { is Ok -> 1; else -> 0 }
  )kit")), "there is no subject to take them from"));
  // `as` follows the same rule.
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Any): Int = if ((o as Fail).message.length > 0) 1 else 0
  )kit")), "cannot infer the type arguments of 'Fail' from 'Any'"));
  // Nothing about the inference changes a sealed `when` that misses a branch.
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Outcome<Int>): Int = when (o) { is Ok -> 1 }
  )kit")), "'when' expression must be exhaustive"));
  // An explicit list still has to be the right length.
  CHECK(contains(compile_err(with(R"kit(
    fun f(o: Outcome<Int>): Boolean = o is Ok<Int, Int>
  )kit")), "expects 1 type argument, got 2"));
}

TEST(front_type_test_generic_sealed_exhaustive) {
  // A generic subclass counts as the instance its supertype fixes, even when
  // no branch names that instance yet; a subclass whose type argument the
  // subject does not fix needs an `else`.
  const char* src = R"kit(
    sealed class Outcome<T> {
      fun isOk(): Boolean = this is Ok
      fun tag(): Int = when (this) {
        is Ok -> 1
        is Mid -> 2
        is Fail -> 3
      }
    }
    class Ok<T>(val value: T) : Outcome<T>()
    class Fail<T>(val message: String) : Outcome<T>()
    sealed class Mid<T> : Outcome<T>()
    class Leaf<T>(val v: T) : Mid<T>()

    fun probe(o: Outcome<Int>): Int = when (o) {
      is Ok -> o.value
      is Leaf -> o.v + 100
      is Fail -> -1
    }
    fun probeAll(o: Outcome<Int>): Int = when (o) {
      is Ok -> 1
      is Mid -> 2
      is Fail -> 3
    }
    fun main(): Int {
      val l: Outcome<Int> = Leaf(5)
      return probe(l) + probeAll(l) * 1000 + (if (l.isOk()) 1 else 0) + Ok(2).tag() * 0
    }
  )kit";
  CHECK_EQ(run_int(src), 2105);
  CHECK(contains(compile_err(R"kit(
    sealed class S<T>
    class G<A, B> : S<B>()
    class H : S<Int>()
    fun f(s: S<Int>): Int = when (s) { is H -> 1 }
  )kit"), "'when' expression must be exhaustive"));
}

TEST(front_inheritance_and_cast_errors) {
  // Classes are closed by default.
  CHECK(contains(compile_err("class A\nclass B : A()"), "cannot inherit from final class 'A'"));
  // Methods are closed by default.
  CHECK(contains(compile_err("open class A { fun f() = 1 }\nclass B : A() { override fun f() = 2 }"),
                 "cannot override final method 'A.f'"));
  // Missing override modifier.
  CHECK(contains(compile_err("open class A { open fun f() = 1 }\nclass B : A() { fun f() = 2 }"),
                 "needs 'override'"));
  // Override nothing.
  CHECK(contains(compile_err("class A { override fun f() = 1 }"), "'f' overrides nothing"));
  // Return type mismatch on override (including inferred).
  CHECK(contains(compile_err("open class A { open fun f() = 1 }\nclass B : A() { override fun f() = \"no\" }"),
                 "return type of 'f' is String, expected Int"));
  // Concrete class missing abstract/interface implementation.
  CHECK(contains(compile_err("abstract class A { abstract fun f(): Int }\nclass B : A()"),
                 "does not implement abstract method 'f'"));
  CHECK(contains(compile_err("interface I { fun f(): Int }\nclass B : I"),
                 "does not implement 'I.f'"));
  // Direct instantiation of abstract, sealed, interface.
  CHECK(contains(compile_err("abstract class A\nfun f() = A()"), "abstract class 'A' cannot be instantiated"));
  CHECK(contains(compile_err("sealed class A\nfun f() = A()"), "sealed class 'A' cannot be instantiated"));
  CHECK(contains(compile_err("interface I\nfun f() = I()"), "interface 'I' cannot be instantiated"));
  // Non-exhaustive when on sealed class (and nullable sealed class missing null).
  CHECK(contains(compile_err("sealed class E\nclass A : E()\nclass B : E()\nfun f(e: E): Int = when (e) { is A -> 1 }"),
                 "must be exhaustive"));
  CHECK(contains(compile_err("sealed class E\nclass A : E()\nfun f(e: E?): Int = when (e) { is A -> 1 }"),
                 "must be exhaustive"));
  // Cycles.
  CHECK(contains(compile_err("open class A : B()\nopen class B : A()"), "inheritance cycle"));
  CHECK(contains(compile_err("interface A : B\ninterface B : A"), "inheritance cycle"));
  // Property hiding & private base members.
  CHECK(contains(compile_err("open class A(val x: Int)\nclass B(val x: Int) : A(x)"),
                 "hides property of superclass 'A'"));
  CHECK(contains(compile_err("open class A(private val x: Int)\nclass B(n: Int) : A(n) { fun f() = x }"),
                 "it is private in 'A'"));
  // Super errors.
  CHECK(contains(compile_err("abstract class A { abstract fun f(): Int }\nclass B : A() { override fun f() = super.f() }"),
                 "cannot call abstract method"));
  CHECK(contains(compile_err("class A { fun f() = super.missing() }"), "has no superclass"));
  // `is`/`as` on primitives.
  CHECK(contains(compile_err("class A\nfun f(x: Int) = x is A"), "requires a reference operand"));
  CHECK(contains(compile_err("class A\nfun f(x: A) = x as Int"), "target must be a reference type"));
}

// --- generics & Collections SDK ---------------------------------------------------

TEST(front_generics_classes_interfaces_functions) {
  const char* src = R"kit(
    interface Getter<T> {
      fun getValue(): T
    }

    open class Holder<T>(var value: T) : Getter<T> {
      override fun getValue(): T = value
      fun <U> pairWith(other: U): (first: T, second: U) = (value, other)
    }

    class LabeledHolder<T>(v: T, val label: String) : Holder<T>(v)

    class Node<T>(val item: T, var next: Node<T>?)

    fun <T> identity(x: T): T = x

    fun <A, B> swap(p: (first: A, second: B)): (first: B, second: A) = (p.second, p.first)

    fun <T : Getter<Int>> doubleVal(g: T): Int = g.getValue() * 2

    fun sumNodes(head: Node<Int>?): Int {
      var cur = head
      var total = 0
      while (cur != null) {
        total += cur.item
        cur = cur.next
      }
      return total
    }

    fun main(): Int {
      val a = identity(10)
      val b = identity<String>("hi").length
      val h = LabeledHolder(21, "ans")
      val g: Getter<Int> = h
      val p = h.pairWith("kit")
      val sp = swap(p)
      val d = doubleVal(h)
      val list = Node(3, Node(4, Node(5, null)))
      // a=10, b=2, g=21, sp.first="kit"(3), sp.second=21, d=42, sum=12
      return a * 10000 + b * 1000 + g.getValue() * 10 + sp.first.length + sp.second + d + sumNodes(list)
    }
  )kit";
  CHECK_EQ(run_int(src), 10 * 10000 + 2 * 1000 + 21 * 10 + 3 + 21 + 42 + 12);
}

// A class without hashCode() hashes by identity, the same directly and in
// generic code, so its instances spread over a HashSet instead of colliding.
TEST(front_identity_hash) {
  const char* src = R"kit(
    class Item
    fun <T> generic(x: T): ULong = hashOf(x)
    fun main(): Int {
      val a = Item()
      val b = Item()
      val set = HashSet<Item>()
      set.add(a)
      set.add(b)
      val none: Item? = null
      var r = 0
      if (hashOf(a) == generic(a)) r += 1
      if (hashOf(a) != hashOf(b)) r += 10
      if (set.contains(a) && set.contains(b) && !set.contains(Item())) r += 100
      if (hashOf(none) == 0) r += 1000
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 1111);
}

// Any is the supertype of every reference: classes, interfaces, String,
// arrays and function values; `is` / `as` get the object back.
TEST(front_any) {
  const char* src = R"kit(
    interface Named { fun name(): String }
    class A(val x: Int) : Named { override fun name(): String = "a" }
    fun pick(first: Boolean, a: Any, s: String): Any = if (first) a else s
    fun kind(v: Any?): Int = when (v) {
      null -> 1
      is A -> 2
      is String -> 3
      is Array<Int> -> 4
      else -> 5
    }
    fun main(): Int {
      val a = A(7)
      val named: Named = a
      val f: () -> Int = { 1 }
      val items = ArrayList<Any>()
      items.add(a)
      items.add("s")
      items.add(Array<Int>(1))
      items.add(f)
      items.add(named)
      var r = 0
      for (i in 0 until items.size()) r = r * 10 + kind(items[i])
      val got = pick(true, a, "s")
      if (got === a && items.contains(a) && got is Any) r = r * 10 + (got as A).x
      return r * 10 + kind(null)
    }
  )kit";
  CHECK_EQ(run_int(src), 2345271);
  CHECK(contains(compile_err("fun f(a: Any): String = a"), "String"));
  CHECK(contains(compile_err("fun f(x: Int): Any = x"), "Any"));
  CHECK(contains(compile_err("class Any"), "'Any' cannot be used as a class name"));
  CHECK(contains(compile_err("class P { fun equals(other: P): Boolean = true }"), "declare 'operator fun equals'"));
  CHECK(contains(compile_err("class P { fun hashCode(): ULong = 1uL }"), "'hashCode' needs 'override'"));
  CHECK(contains(compile_err("fun <T : Any> f(x: T) {}"), "'Any' is not supported as a bound yet"));
}

// Named tuples, `type` aliases and destructuring.
TEST(front_tuples) {
  const char* src = R"kit(
    type Point = (x: Int, y: Int)
    type Size = (w: Int, h: Int)
    val origin: Point = (0, 0)
    fun sum(p: (x: Int, y: Int)): Int = p.x + p.y
    fun swap(p: Point): Point = (p.y, p.x)
    fun <T> first(p: (x: T, y: T)): T = p.x
    fun main(): Int {
      var r = 0
      val (a, b) = (1, 2)
      if (a == 1 && b == 2) r += 1
      if (sum((3, 4)) == 7 && sum((x = 5, y = 6)) == 11) r += 2
      if (swap((1, 2)) == (2, 1) && (2, 1) == swap((1, 2))) r += 4
      if (first((7, 8)) == 7 && first((x = "a", y = "b")) == "a") r += 8
      val set = HashSet<Point>()
      set.add((0, 0))
      set.add(origin)
      if (set.size() == 1) r += 16
      val p: Any = origin
      val s: Size = (0, 0)
      val q: Any = s
      if (p is Point && p !is Size && p != q) r += 32
      var none: Point? = null
      if ((none?.x ?: -1) == -1) r += 64
      var (c, d) = swap((1, 2))
      val inc = { c += 10 }
      inc()
      if (c == 12 && d == 1) r += 128
      val (inner, _) = ((1, 2), "x")
      val (e, f) = inner
      if (e + f == 3) r += 256
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 511);
  const std::string t = "type P = (x: Int, y: Int)\ntype S = (w: Int, h: Int)\n";
  CHECK(contains(compile_err(t + "fun f(p: P): S = p"), "expected (w: Int, h: Int), found (x: Int, y: Int)"));
  CHECK(contains(compile_err(t + "fun f(p: P) = p === p"), "they have no identity"));
  CHECK(contains(compile_err(t + "fun f(p: P) { val (a, b, c) = p }"), "has 2 fields, but 3 names"));
  CHECK(contains(compile_err(t + "fun f(p: P) { p.x = 1 }"), "cannot be reassigned"));
  CHECK(contains(compile_err("fun f() { val (a, b) = 1 }"), "only tuples can be destructured"));
  CHECK(contains(compile_err("fun f() { val p = (x = 1, 2) }"), "name every field"));
  CHECK(contains(compile_err("fun f(p: (x: Int)) {}"), "at least two fields"));
  CHECK(contains(compile_err("type A = B\ntype B = A"), "refers to itself"));
  CHECK(contains(compile_err("typealias A = Int"), "write 'type Name = Type'"));
}

// `operator fun equals`: `==`, `!=`, `when` and generic collections use it.
TEST(front_operator_equals) {
  const char* src = R"kit(
    open class Point(val x: Int) {
      operator fun equals(other: Point): Boolean = x == other.x
      override fun hashCode(): ULong = x.toULong()
    }
    class Pixel(x: Int, val color: Int) : Point(x)
    abstract class Length {
      abstract fun mm(): Int
      operator fun equals(other: Length): Boolean = mm() == other.mm()
      override fun hashCode(): ULong = mm().toULong()
    }
    class Meters(val n: Int) : Length() { override fun mm(): Int = n * 1000 }
    class Millis(val n: Int) : Length() { override fun mm(): Int = n }
    class Box<T>(val item: T) {
      operator fun equals(other: Box<T>): Boolean = item == other.item
      override fun hashCode(): ULong = hashOf(item)
    }
    interface Id {
      fun id(): Int
      operator fun equals(other: Id): Boolean = id() == other.id()
      fun hashCode(): ULong
    }
    class User(val n: Int) : Id {
      override fun id(): Int = n
      override fun hashCode(): ULong = n.toULong()
    }
    fun main(): Int {
      var r = 0
      val none: Point? = null
      if (Point(1) == Point(1) && Point(1) != Point(2)) r += 1
      if (none != Point(1) && Point(1) != none && none == null) r += 2
      if (Point(1) == Pixel(1, 5) && Pixel(1, 5) == Point(1)) r += 4
      val set = HashSet<Point>()
      set.add(Point(3))
      set.add(Point(3))
      if (set.size() == 1 && set.contains(Pixel(3, 0))) r += 8
      val lengths = ArrayList<Length>()
      lengths.add(Meters(1))
      if (Meters(1) == Millis(1000) && lengths.contains(Millis(1000))) r += 16
      val boxes = HashMap<Box<String>, String>()
      boxes[Box("a")] = "found"
      if (Box("a") == Box("a") && Box(1) != Box(2) && boxes.containsKey(Box("a"))) r += 32
      val users = HashSet<User>()
      users.add(User(7))
      if (User(7) == User(7) && users.contains(User(7))) r += 64
      when (Point(4)) {
        Point(4) -> r += 128
        else -> {}
      }
      if (Point(1) !== Point(1)) r += 256
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 511);
  const std::string p = "class P(val x: Int) {\n override fun hashCode(): ULong = x.toULong()\n";
  CHECK(contains(compile_err("class P { operator fun equals(other: P): Boolean = true }"), "needs 'fun hashCode(): ULong'"));
  CHECK(contains(compile_err(p + "operator fun equals(other: String): Boolean = true }"), "must have type P"));
  CHECK(contains(compile_err("class P { operator fun same(other: P): Boolean = true }"), "only allowed on 'equals'"));
}

// Any.equals / Any.hashCode: `==` dispatches on the object when the static type
// does not decide, and every reference, arrays included, has both.
TEST(front_any_equals) {
  const char* src = R"kit(
    interface Shape
    class Circle(val r: Int) : Shape {
      operator fun equals(other: Circle): Boolean = r == other.r
      override fun hashCode(): ULong = r.toULong()
    }
    open class Base
    class Named(val name: String) : Base() {
      operator fun equals(other: Named): Boolean = name == other.name
      override fun hashCode(): ULong = name.hashCode()
    }
    class Plain
    fun main(): Int {
      var r = 0
      val a: Shape = Circle(2)
      val b: Shape = Circle(2)
      if (a == b && a != Circle(3) && a.equals(b) && a.hashCode() == 2uL) r += 1
      val c: Base = Named("n")
      if (c == Named("n") && Base() != c) r += 2
      val s: Any = "te" + "xt"
      if (s == "text" && "text" == s && s.hashCode() == "text".hashCode()) r += 4
      if (Named("n") != "n" && "n" != Named("n")) r += 8
      val xs: Any = Array<Int>(1)
      if (xs == xs && xs != Array<Int>(1) && xs.hashCode() == hashOf(xs)) r += 16
      val p = Plain()
      val pa: Any = p
      if (p.hashCode() == pa.hashCode() && p.equals(p) && !p.equals(Plain())) r += 32
      when (a) {
        Circle(2) -> r += 64
        else -> {}
      }
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 127);
}

// `==` on Doubles is IEEE; through a type parameter NaN equals NaN, so it can be
// found again in a collection.
TEST(front_nan_equality) {
  const char* src = R"kit(
    fun <T> same(a: T, b: T): Boolean = a == b
    fun main(): Int {
      val nan = 0.0 / 0.0
      val xs = ArrayList<Double>()
      xs.add(nan)
      val set = HashSet<Double>()
      set.add(nan)
      set.add(nan)
      set.add(0.0)
      var r = 0
      if (nan != nan) r += 1
      if (same(nan, nan) && !same(nan, 1.0) && same(0.0, -0.0)) r += 2
      if (xs.contains(nan)) r += 4
      if (set.size() == 2 && set.contains(nan) && set.contains(-0.0)) r += 8
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 15);
}

// Tuples and std's lists, sets and maps compare and hash by contents.
TEST(front_std_content_equality) {
  const char* src = R"kit(
    fun list(a: String, b: String): ArrayList<String> {
      val l = ArrayList<String>()
      l.add(a)
      l.add(b)
      return l
    }
    fun main(): Int {
      var r = 0
      if (("a", 1) == ("a", 1) && ("a", 1) != ("a", 2)) r += 1
      val a = list("x", "y")
      val b: List<String> = list("x", "y")
      if (a == b && b == a && a != list("y", "x") && a !== b && a.hashCode() == b.hashCode()) r += 2
      val s = HashSet<Int>()
      val t = HashSet<Int>()
      for (i in 0 until 20) s.add(i)
      for (i in 0 until 20) t.add(19 - i)
      if (s == t && s.hashCode() == t.hashCode()) r += 4
      t.remove(3)
      if (s != t) r += 8
      val m = HashMap<String, String>()
      val n = HashMap<String, String>()
      m["k"] = "v"
      n["k"] = "v"
      val view: Map<String, String> = n
      if (m == view && m.hashCode() == view.hashCode()) r += 16
      n["k"] = "w"
      if (m != n) r += 32
      val keys = HashMap<(a: Int, b: Int), String>()
      keys[(1, 2)] = "found"
      val nested = HashSet<List<String>>()
      nested.add(a)
      if (keys.containsKey((1, 2)) && nested.contains(b)) r += 64
      val any: Any = a
      if (any == b && a != s) r += 128
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 255);
}

TEST(front_generics_errors) {
  CHECK(contains(compile_err("class A<T>\nfun f(x: A) {}"), "expects 1 type argument, got 0"));
  CHECK(contains(compile_err("class A<T>\nfun f(x: A<Int, String>) {}"), "expects 1 type argument, got 2"));
  CHECK(contains(compile_err("class A<T, T>"), "duplicate type parameter 'T'"));
  CHECK(contains(compile_err("enum class E<T> { A }"), "enum classes cannot have type parameters"));
  CHECK(contains(compile_err("interface I { fun <T> f(x: T): T }"), "virtual or interface methods cannot declare"));
  CHECK(contains(compile_err("open class Base\nclass Other\nfun <T : Base> f(x: T) {}\nfun g() = f(Other())"),
                 "does not satisfy upper bound Base"));
  CHECK(contains(compile_err("fun <T> empty(): ArrayList<T> = ArrayList()\nfun main() { empty() }"),
                 "cannot infer type argument for 'T'"));
  CHECK(contains(compile_err("class Wrap<T>(val x: T)\nclass Bad<T>(val next: Bad<Wrap<T>>?)\nfun main() { val b = Bad<Int>(null) }"),
                 "nests too deeply"));
  CHECK(contains(compile_err("fun main() { val m = HashMap<String, Int>() }"),
                 "nullable type 'Int?' is not supported yet"));
}

// kitc emits generic IR (docs/ir.md "Generics"): one ArrayList class with a
// type parameter and one body per method, whatever it is instantiated with.
TEST(front_kitc_generics_emitted_once) {
  const char* src = R"kit(
    fun main(): Int {
      val a = ArrayList<String>()
      a.add("x")
      val b = ArrayList<Int>()
      b.add(2)
      val m = HashMap<String, String>()
      m["k"] = "v"
      return a.size() + b.get(0) + m.size()
    }
  )kit";
  Module m = compile_ok(src);
  int array_lists = 0;
  for (const ClassInfo& c : m.classes) {
    CHECK(c.name.find(".G.") == std::string::npos);
    if (c.name == "[std]ArrayList") {
      ++array_lists;
      CHECK_EQ(c.type_params.size(), 1u);
    }
  }
  CHECK_EQ(array_lists, 1);
  int adds = 0;
  for (const Function& f : m.functions) {
    CHECK(f.name.find(".G.") == std::string::npos);
    if (f.name == "[std]ArrayList::add") {
      ++adds;
      CHECK_EQ(f.num_this_tparams, 1);
    }
  }
  CHECK_EQ(adds, 1);
  std::string text = print_module(m);
  CHECK(text.find("class [std]HashMap<K, V>") != std::string::npos);
  CHECK(text.find("call [std]ArrayList::add<String>[ref<[std]ArrayList<#0>>, #0](") != std::string::npos);
  CHECK(text.find("call [std]ArrayList::add<i32>[ref<[std]ArrayList<#0>>, #0](") != std::string::npos);
  // Generic code compares and hashes through Any's signed method declarations.
  CHECK(text.find("call.t Any::equals[ref<Any>](") != std::string::npos);
  CHECK(text.find("call.t Any::hashCode[](") != std::string::npos);
  Vm vm(m);
  auto v = vm.call("main", {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 4);
}

TEST(front_collections_arraylist) {
  const char* src = R"kit(
    fun sumList(xs: List<Int>): Int {
      var s = 0
      for (x in xs) s += x
      return s
    }

    fun main(): Int {
      val ints: MutableList<Int> = ArrayList()
      for (i in 1..20) ints.add(i)  // triggers multiple grows past cap 8 -> 16 -> 32
      ints[0] = 100                 // was 1
      ints[1] += 50                 // was 2 -> 52
      ints[2]++                     // was 3 -> 4
      val removed = ints.removeAt(19) // 20
      val has100 = if (ints.contains(100)) 1 else 0
      val idx52 = ints.indexOf(52)  // 1

      val strs = arrayListOf<String>()
      strs.add("alpha")
      strs.add("beta")
      strs.addAt(1, "mid")
      val popped = strs.pop()       // "beta"
      var strLen = 0
      for (s in strs) strLen += s.length // "alpha"(5) + "mid"(3) = 8

      val nested = ArrayList<ArrayList<Int>>()
      val inner = ArrayList<Int>()
      inner.add(7)
      inner.add(8)
      nested.add(inner)
      val nestedSum = nested[0][0] + nested[0][1]  // 15

      // ints sum: 100 + 52 + 4 + (4..19 = 184) = 340
      val total = sumList(ints)
      ints.clear()
      val cleared = if (ints.isEmpty() && strs.size() == 2 && popped == "beta") 1 else 0
      return total * 10000 + removed * 100 + strLen + nestedSum + has100 + idx52 + cleared
    }
  )kit";
  CHECK_EQ(run_int(src), 340 * 10000 + 20 * 100 + 8 + 15 + 1 + 1 + 1);
}

TEST(front_collections_hashmap) {
  const char* src = R"kit(
    enum class Color { Red, Green, Blue }

    class IntBox(var value: Int)

    class Key(val id: Int) {
      override fun hashCode(): ULong = (id * 31).toULong()
    }

    fun lookup(m: Map<String, String>, k: String): String = m.getOrDefault(k, "none")

    fun main(): Int {
      val m: MutableMap<String, String> = HashMap()
      // Insert 40 entries to exercise multiple rehashes (16 -> 32 -> 64).
      for (i in 0 until 40) {
        val k = "k" + stringOf(i)
        val v = "v" + stringOf(i * 10)
        m[k] = v
      }
      // Overwrite existing entry.
      val old = m.put("k5", "five")
      // Remove half of entries to exercise tombstones + re-insertion.
      for (i in 0 until 20) {
        m.remove("k" + stringOf(i * 2))
      }
      // Re-insert some deleted keys.
      m["k0"] = "zero"
      m["k2"] = "two"

      var ok = 0
      if (old == "v50") ok += 1
      if (m["k5"] == "five") ok += 2
      if (m["k0"] == "zero") ok += 4
      if (m["k4"] == null) ok += 8
      if (lookup(m, "k39") == "v390") ok += 16
      if (lookup(m, "missing") == "none") ok += 32
      if (m.size() == 22 && m.keys().size() == 22 && m.values().size() == 22) ok += 64

      // Int keys + IntBox values.
      val im = hashMapOf<Int, IntBox>()
      for (i in 0 until 30) im[i] = IntBox(i * i)
      val sq = im[12]?.value ?: -1  // 144

      // Enum keys.
      val em = HashMap<Color, String>()
      em[Color.Red] = "r"
      em[Color.Blue] = "b"
      if (em[Color.Red] == "r" && em[Color.Green] == null) ok += 128

      // Custom key with hashCode().
      val k1 = Key(7)
      val km = HashMap<Key, String>()
      km[k1] = "seven"
      if (km[k1] == "seven") ok += 256

      m.clear()
      if (m.isEmpty()) ok += 512

      return ok * 1000 + sq
    }
  )kit";
  CHECK_EQ(run_int(src), (1 + 2 + 4 + 8 + 16 + 32 + 64 + 128 + 256 + 512) * 1000 + 144);
}

// --- lambdas and closures ----------------------------------------------------------

TEST(front_lambda_basic_and_types) {
  std::string_view src = R"kit(
    open class Base(val v: Int)
    class Sub(v: Int) : Base(v) {
      fun ok() = v + 1
    }
    class Box<T>(val value: T)

    fun apply1(x: Int, f: (Int) -> Int): Int = f(x)
    fun applyNamed(x: Int, f: (arg: Int) -> Int): Int = f(x)
    fun runUnit(f: () -> Unit) { f() }

    fun makeRightAssoc(): (Int) -> (Int) -> Int = { a -> { b -> a * 10 + b } }

    fun main(): Int {
      val f0: () -> Int = { 7 }
      val f0b = { -> 8 }
      val f1: (Int) -> Int = { it + 1 }
      val f2: (Int, Int) -> Int = { a, b -> a * b }
      val fWild: (Int, Int, Int) -> Int = { _, mid, _ -> mid }
      val fFuncParam: ((Int) -> Int, Int) -> Int = { g: (Int) -> Int, x -> g(x) + 1 }
      val fUntyped = { a: Int, b: Int -> a - b }

      var side = 0
      runUnit {
        side += 5
        12345  // discarded by () -> Unit coercion
      }
      val noop: () -> Unit = {}
      noop()

      val s = Sub(9)
      val curried = makeRightAssoc()
      val boxed = Box<(Int) -> Int>({ it * 3 })

      return f0() + f0b() + apply1(10) { it * 2 } + applyNamed(4) { it + 3 } +
             f1(2) + f2(3, 4) + fWild(1, 5, 2) + fFuncParam(f1, 6) +
             fUntyped(20, 5) + side + s.ok() + curried(2)(3) + boxed.value(4)
    }
  )kit";
  // 7 + 8 + 20 + 7 + 3 + 12 + 5 + 8 + 15 + 5 + 10 + 23 + 12 = 135
  CHECK_EQ(run_int(src), 135);
}

TEST(front_lambda_trailing_and_invoke) {
  std::string_view src = R"kit(
    fun <T> wrap(x: T, f: (T) -> Int): Int = f(x)
    fun take1(x: Int, f: (Int) -> Int): Int = f(x)

    val topClosure: (Int) -> Int = { it + 100 }

    class Holder(val cb: (Int) -> Int, var dyn: (Int) -> Int) {
      fun callOwn(x: Int): Int = cb(x)
    }

    fun main(): Int {
      val h: Holder? = Holder({ it + 1 }, { it * 2 })
      val h2 = Holder({ it + 10 }, { it * 3 })

      // Nullable closure invocation + Elvis + smart cast
      var opt: ((Int) -> Int)? = null
      val a = opt?.invoke(5) ?: 99  // 99
      opt = { it * 4 }
      val b = opt?.invoke(5) ?: 0   // 20
      val c = if (opt != null) opt(6) else 0  // 24 (smart cast)
      val d = opt!!.invoke(7)       // 28

      // Chained InvokeExpr + array of functions + immediate invocation
      val makeFn: (Int) -> (Int) -> Int = { k -> { v -> k + v } }
      val arr = Array<(Int) -> Int>(3) { i -> { x: Int -> x + i * 10 } }
      val imm = { a0: Int, b0: Int -> a0 + b0 }(11, 22)

      // Trailing lambda on local closure & generic function & member call
      val higher: ((Int) -> Int) -> Int = { fn -> fn(9) }
      val rHigh = higher { it + 2 }  // 11
      val rGen = wrap<Int>(8) { it * 5 }  // 40
      val rInf = wrap(8) { it * 6 }  // 48
      val rTake = take1(3) { it + 4 }  // 7

      // Reassigning closure var during argument evaluation still invokes old closure
      var mutFn: (Int) -> Int = { it + 1 }
      val oldCalled = mutFn({ mutFn = { it + 1000 }; 5 }())  // 6 (calls +1, not +1000)
      val newCalled = mutFn(5)  // 1005

      // Function-valued property call via member access & own-class unqualified call
      val rProp = h2.cb(1) + h2.dyn(2) + (h?.cb(3) ?: 0) + h2.callOwn(4)  // 11 + 6 + 4 + 14 = 35
      var nullHolder: Holder? = null
      val rNullProp = nullHolder?.cb(3) ?: 77

      return topClosure(1) + a + b + c + d + makeFn(10)(5) + arr[2](3) + imm +
             rHigh + rGen + rInf + rTake + oldCalled + newCalled + rProp + rNullProp
    }
  )kit";
  // 101 + 99 + 20 + 24 + 28 + 15 + 23 + 33 + 11 + 40 + 48 + 7 + 6 + 1005 + 35 + 77 = 1572
  CHECK_EQ(run_int(src), 1572);
}

TEST(front_lambda_local_return_and_is_as) {
  std::string_view src = R"kit(
    fun runUnit(f: () -> Unit) = f()

    fun checkReturn(x: Int): Int {
      val f: (Int) -> Int = { n ->
        if (n < 0) return -n
        n * 2
      }
      val inferredRet = { n: Int ->
        if (n == 0) return 100
        n + 1
      }
      val inferredNullable = { n: Int ->
        if (n < 0) return null
        "ok"
      }
      var acc = 0
      runUnit {
        if (x == 0) {
          acc = 500
          return
        }
        acc = 10
      }
      val s = inferredNullable(-1)
      val sLen = if (s == null) 1 else 0
      return f(-3) + f(4) + inferredRet(0) + inferredRet(5) + acc + sLen
    }

    fun main(): Int {
      val fn: (Int) -> Int = { it + 1 }
      val opt: ((Int) -> Int)? = fn
      var ok = 0
      if (opt is (Int) -> Int) {
        val castFn = opt as (Int) -> Int
        ok += castFn(9)
      }
      val nOpt: ((Int) -> Int)? = null
      if (nOpt !is (Int) -> Int) ok += 1
      val safeCast = nOpt as? (Int) -> Int
      if (safeCast == null) ok += 1
      return checkReturn(0) + checkReturn(1) + ok
    }
  )kit";
  // checkReturn(0) = 3 + 8 + 100 + 6 + 500 + 1 = 618
  // checkReturn(1) = 3 + 8 + 100 + 6 + 10 + 1 = 128
  // ok = 10 + 1 + 1 = 12 -> total = 758
  CHECK_EQ(run_int(src), 758);
}

TEST(front_lambda_captures_and_boxing) {
  std::string_view src = R"kit(
    class Counter(val inc: (Int) -> Int, val get: () -> Int)

    fun makeCounter(start: Int): Counter {
      var x = start
      val i: (Int) -> Int = { delta ->
        x += delta
        x++
      }
      val g: () -> Int = { x }
      return Counter(i, g)
    }

    fun nestedTransitive(init: Int): Int {
      var sum = init
      val step = 2
      val outer: (Int) -> () -> Int = { mult ->
        val local = mult * step
        { ->
          sum += local
          sum
        }
      }
      val fn = outer(3)
      val a = fn()  // init + 6
      val b = fn()  // init + 12
      return a * 100 + b
    }

    fun loopCells(): Int {
      val fns = Array<() -> Int>(4) { { 0 } }
      var outerVar = 0
      for (i in 0 until 4) {
        var innerVar = i * 10
        fns[i] = {
          innerVar += 1
          outerVar += 1
          innerVar
        }
      }
      var sum = 0
      for (i in 0 until 4) sum += fns[i]()
      for (i in 0 until 4) sum += fns[i]()
      return sum * 100 + outerVar
    }

    fun boxedTypes(): Int {
      var b: Byte = 5.toByte()
      var d: Double = 2.5
      var s: String? = "hi"
      val f = { ->
        b = (b.toInt() + 1).toByte()
        d += 1.5
        s = if (s == null) "x" else "yo!"
      }
      f()
      return b.toInt() + d.toInt() + s!!.length
    }

    fun main(): Int {
      val c = makeCounter(10)
      val r1 = c.inc(5)  // returns old x+5=15, x becomes 16
      val r2 = c.get()   // 16
      return r1 * 1000000 + r2 * 10000 + nestedTransitive(1) + loopCells() + boxedTypes()
    }
  )kit";
  // r1=15, r2=16; nestedTransitive(1)=7*100+13=713; loopCells: (1+11+21+31)+(2+12+22+32)=132, outerVar=8 => 13208
  // boxedTypes: 6 + 4 + 3 = 13
  // Check exact sum carefully: 15*1000000 + 16*10000 + 713 + 13208 + 13 = 15173934
  CHECK_EQ(run_int(src), 15173934);
}

TEST(front_lambda_this_and_generics) {
  std::string_view src = R"kit(
    open class BaseObj(val baseVal: Int) {
      open fun compute(k: Int): Int = baseVal + k
    }

    class Worker(ctorBias: Int, var total: Int) : BaseObj(ctorBias) {
      val initClosure: (Int) -> Int = { it + total }
      var viaInit = 0

      init {
        val f = { delta: Int -> total += delta }
        f(3)
        viaInit = total
      }

      fun makeUpdater(step: Int): () -> Int {
        return {
          total += step
          helper(total)
        }
      }

      fun callSuperInLambda(x: Int): Int {
        val f = { k: Int -> super.compute(k) }
        return f(x)
      }

      private fun helper(v: Int): Int = v + this.baseVal
    }

    class GenericBox<T>(var item: T, val makeEmpty: () -> T) {
      fun transformWithClosure(seed: Int): () -> T {
        var cur: T = item
        val toggle: () -> T = {
          val prev = cur
          cur = if (seed > 0) item else makeEmpty()
          prev
        }
        return toggle
      }

      fun <R> pipeBox(a: T, b: T, f: (T, T) -> R): R = f(a, b)
    }

    fun <A, B> pipe2(x: A, f: (A) -> B, g: (B) -> Int): Int = g(f(x))

    fun gcStressClosures(): Int {
      var acc = 0
      for (i in 0 until 50) {
        val label = "v"
        val f = { k: Int ->
          val tmp = BoxedStr(label)
          tmp.v.length + k
        }
        acc += f(i)
      }
      return acc
    }
    class BoxedStr(val v: String)

    fun main(): Int {
      val w = Worker(5, 10)  // init sets total=13, viaInit=13
      val up = w.makeUpdater(4)
      val u1 = up()  // total=17, helper=22
      val u2 = up()  // total=21, helper=26
      val sc = w.callSuperInLambda(7)  // 5+7=12
      val ic = w.initClosure(2)  // 2 + total(21) = 23

      val gb = GenericBox<String>("ok") { "empty" }
      val gfn = gb.transformWithClosure(0)
      val s1 = gfn()  // "ok"
      val s2 = gfn()  // "empty"
      val piped = gb.pipeBox("ab", "cde") { x, y -> x.length + y.length }  // 5

      val gbi = GenericBox<Int>(42) { 0 }
      val ig = gbi.transformWithClosure(1)()  // 42

      val p2 = pipe2(7, { it + 3 }, { it * 2 })  // 20

      return w.viaInit + u1 + u2 + sc + ic + s1.length + s2.length + piped + ig + p2 + gcStressClosures()
    }
  )kit";
  // 13 + 22 + 26 + 12 + 23 + 2 + 5 + 5 + 42 + 20 + (50 + 49*50/2 = 1275) = 170 + 1275 = 1445
  CHECK_EQ(run_int(src), 1445);
}

TEST(front_array_initializers) {
  std::string_view src = R"kit(
    fun <T> fillGeneric(n: Int, fn: (Int) -> T): Array<T> = Array<T>(n) { i -> fn(i) }

    fun main(): Int {
      val ints = Array<Int>(4) { it * it }
      val longs = Array<Long>(3) { it.toLong() * 10L }
      val doubles = Array<Double>(2) { (it + 1).toDouble() }
      val bools = Array<Boolean>(3) { it % 2 == 0 }
      val bytes = Array<Byte>(3) { (it + 1).toByte() }
      val chars = Array<Char>(2) { (65 + it).toChar() }

      val strs = Array(3) { i -> if (i == 0) "a" else "bc" }
      val explStrs: Array<String?> = Array(2) { if (it == 0) "x" else null }
      val genArr = fillGeneric<String>(3) { "k" }

      var n = 5
      val guardSize = Array<Int>(n) {
        n = 0  // mutating captured n must not truncate loop bound!
        it + 1
      }

      var sum = ints[3] + longs[2].toInt() + doubles[1].toInt() +
                (if (bools[0] && !bools[1]) 1 else 0) +
                bytes[2].toInt() + chars[1].code +
                strs[0].length + strs[2].length +
                (explStrs[0]?.length ?: 0) + (if (explStrs[1] == null) 1 else 0) +
                genArr[0].length + guardSize[4]
      return sum
    }
  )kit";
  // 9 + 20 + 2 + 1 + 3 + 66 + 1 + 2 + 1 + 1 + 1 + 5 = 112
  CHECK_EQ(run_int(src), 112);
}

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

TEST(front_list_higher_order_helpers) {
  std::string_view src = R"kit(
    class Item(val name: String, val score: Int)

    fun main(): Int {
      val nums = arrayListOf<Int>()
      for (i in 1..6) nums.add(i)

      var sumForEach = 0
      nums.forEach { sumForEach += it }  // 21

      val chained = nums
        .filter { it % 2 == 0 }
        .map { it * 10 }
        .fold(0) { acc, x -> acc + x }  // (2 + 4 + 6) * 10 = 120

      val mappedStr = nums.filter { it <= 3 }.map { "v" + stringOf(it) }
      val strFold = mappedStr.fold("") { acc, s -> acc + s }  // "v1v2v3" (len 6)

      // Expected-type inference on ArrayList<String?> from map { ... }
      val optMapped: ArrayList<String?> = nums.map { if (it % 2 == 0) "even" else null }
      var optCount = 0
      optMapped.forEach { if (it != null) optCount++ }  // 3

      // any / all / none / indexOfFirst on custom class list and empty list
      val items = arrayListOf<Item>()
      items.add(Item("a", 5))
      items.add(Item("bb", 15))
      items.add(Item("ccc", 25))

      var flags = 0
      if (items.any { it.score > 20 }) flags += 1
      if (!items.any { it.score > 100 }) flags += 2
      if (items.all { it.score >= 5 }) flags += 4
      if (!items.all { it.score >= 10 }) flags += 8
      if (items.none { it.score < 0 }) flags += 16
      if (!items.none { it.score == 15 }) flags += 32
      val idxHit = items.indexOfFirst { it.name == "bb" }  // 1
      val idxMiss = items.indexOfFirst { it.name == "z" }  // -1
      if (idxHit == 1 && idxMiss == -1) flags += 64

      val empty = arrayListOf<Int>()
      if (!empty.any { it > 0 } && empty.all { it > 0 } && empty.none { it > 0 } && empty.indexOfFirst { it > 0 } == -1) {
        flags += 128
      }

      return sumForEach * 10000 + chained * 100 + strFold.length * 10 + optCount * 1000000 + flags
    }
  )kit";
  // optCount=3 => 3000000; sumForEach=21 => 210000; chained=120 => 12000; strFold.length=6 => 60; flags=255
  // 3000000 + 210000 + 12000 + 60 + 255 = 3222315
  CHECK_EQ(run_int(src), 3222315);
}

// --- packages and imports ------------------------------------------------------------

namespace {

CompileResult compile_files(std::vector<SourceFile> files) { return compile(std::span<const SourceFile>(files)); }

int32_t run_files_int(std::vector<SourceFile> files) {
  auto r = compile_files(std::move(files));
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  CHECK(!r.verifier_failed);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call("main", {});
  if (!v) std::println(stderr, "  runtime error: {}", v.error());
  REQUIRE(v.has_value());
  return v->as_i32();
}

std::string files_err(std::vector<SourceFile> files) {
  auto r = compile_files(std::move(files));
  CHECK(!r.verifier_failed);
  REQUIRE(!r.ok());
  return r.error_text;
}

}  // namespace

TEST(front_packages_same_simple_name_in_two_packages) {
  // Two packages declare `Box` and `make`; each file sees its own package.
  CHECK_EQ(run_files_int({
               {"a.k", "package geo.a\nclass Box(val v: Int)\nfun make(): Box = Box(1)\nval scale = 10\n"},
               {"b.k", "package geo.b\nclass Box(val v: Int)\nfun make(): Box = Box(2)\n"},
               {"m.k", "import geo.a.make\nimport geo.b.make as makeB\nimport geo.a.scale\n"
                       "fun main(): Int = make().v * scale + makeB().v\n"},
           }),
           12);
}

TEST(front_packages_star_import_and_same_package) {
  CHECK_EQ(run_files_int({
               {"p1.k", "package util\nfun twice(x: Int): Int = helper(x) * 2\n"},
               {"p2.k", "package util\nfun helper(x: Int): Int = x + 1\nclass Pair2<T>(val a: T, val b: T)\n"},
               {"m.k", "import util.*\nfun main(): Int {\n  val p = Pair2<Int>(twice(1), 3)\n  return p.a + p.b\n}\n"},
           }),
           7);
}

TEST(front_packages_main_in_package_and_root_visible) {
  // Root-package declarations (like std) are visible everywhere; `main` keeps its name.
  CHECK_EQ(run_files_int({
               {"root.k", "fun rootHelper(): Int = 40\n"},
               {"app.k", "package app\nfun main(): Int = rootHelper() + local()\nprivate fun local(): Int = 2\n"},
           }),
           42);
}

TEST(front_packages_types_supertypes_and_enums) {
  CHECK_EQ(run_files_int({
               {"s.k", "package shapes\ninterface Shape { fun area(): Int }\nopen class Rect(val w: Int, val h: Int) : Shape {\n"
                       "  override fun area(): Int = w * h\n}\nenum class Kind { Small, Big }\n"},
               {"m.k", "import shapes.*\nclass Square(s: Int) : Rect(s, s)\n"
                       "fun kind(s: Shape): Kind = if (s.area() > 10) Kind.Big else Kind.Small\n"
                       "fun main(): Int {\n  val s: Shape = Square(4)\n  return s.area() + kind(s).ordinal\n}\n"},
           }),
           17);
}

TEST(front_internal_modifier) {
  // One compilation is one module, so `internal` is visible everywhere in it.
  CHECK_EQ(run_files_int({
               {"a.k", "package a\ninternal class C(internal val x: Int) {\n  internal fun twice(): Int = x * 2\n}\n"
                       "internal fun mk(): C = C(21)\n"},
               {"m.k", "import a.mk\nfun main(): Int = mk().twice()\n"},
           }),
           42);
  CHECK(contains(compile_err("private internal fun f() {}"), "'private' and 'internal' cannot be combined"));
}

TEST(front_packages_qualified_names_in_code) {
  // Fully qualified names work without imports, in types, calls, globals and enums.
  CHECK_EQ(run_files_int({
               {"a.k", "package geo.shapes\nopen class Rect(val w: Int, val h: Int) { fun area(): Int = w * h }\n"
                       "fun unit(): Rect = Rect(1, 1)\nval offset = 100\nenum class Kind { Small, Big }\n"
                       "class Box<T>(val v: T)\n"},
               {"m.k", "class Sq(s: Int) : geo.shapes.Rect(s, s)\n"
                       "fun pick(r: geo.shapes.Rect?): geo.shapes.Kind =\n"
                       "  if (r != null && r.area() > 10) geo.shapes.Kind.Big else geo.shapes.Kind.Small\n"
                       "fun main(): Int {\n"
                       "  val r: geo.shapes.Rect = geo.shapes.Rect(2, 3)\n"
                       "  val b = geo.shapes.Box<Int>(5)\n"
                       "  return r.area() + geo.shapes.unit().area() + geo.shapes.offset + pick(Sq(4)).ordinal + b.v +\n"
                       "    geo.shapes.Kind.entries.size\n"
                       "}\n"},
           }),
           6 + 1 + 100 + 1 + 5 + 2);
  // Assignment and compound assignment to a qualified top-level var.
  CHECK_EQ(run_files_int({
               {"a.k", "package app.state\nvar counter = 1\n"},
               {"m.k", "fun main(): Int {\n  app.state.counter = 5\n  app.state.counter += 2\n  app.state.counter++\n"
                       "  return app.state.counter\n}\n"},
           }),
           8);
  // A local variable shadows a package of the same name.
  CHECK_EQ(run_files_int({
               {"a.k", "package p\nval x = 1\n"},
               {"m.k", "class Q(val x: Int)\nfun main(): Int {\n  val p = Q(7)\n  return p.x\n}\n"},
           }),
           7);
  CHECK(contains(files_err({{"a.k", "package p\nval x = 1\n"}, {"m.k", "fun main(): Int = p.y\n"}}),
                 "unresolved reference 'p.y'"));
  CHECK(contains(files_err({{"a.k", "package p\nclass C\n"}, {"m.k", "fun main() { val c: p.D? = null }\n"}}),
                 "unresolved type 'p.D'"));
}

TEST(front_packages_errors) {
  CHECK(contains(files_err({{"m.k", "import nope.Thing\nfun main() {}\n"}}), "m.k:1:1: error: unresolved import 'nope.Thing'"));
  CHECK(contains(files_err({{"m.k", "import nope.*\nfun main() {}\n"}}),
                 "unresolved import: package 'nope' does not exist"));
  CHECK(contains(files_err({{"m.k", "import Thing\nfun main() {}\n"}}), "needs a package"));
  CHECK(contains(files_err({{"m.k", "fun main() {}\nimport a.b\n"}}), "imports must come before the declarations"));
  // Not imported: a packaged declaration is not visible by its simple name.
  CHECK(contains(files_err({{"a.k", "package a\nfun f(): Int = 1\n"}, {"m.k", "fun main(): Int = f()\n"}}),
                 "m.k:1:19: error:"));
  // Ambiguous star imports.
  CHECK(contains(files_err({{"a.k", "package a\nfun f(): Int = 1\n"},
                            {"b.k", "package b\nfun f(): Int = 2\n"},
                            {"m.k", "import a.*\nimport b.*\nfun main(): Int = f()\n"}}),
                 "'f' is ambiguous: both 'a.f' and 'b.f' are imported"));
  // Two explicit imports of the same simple name.
  CHECK(contains(files_err({{"a.k", "package a\nfun f(): Int = 1\n"},
                            {"b.k", "package b\nfun f(): Int = 2\n"},
                            {"m.k", "import a.f\nimport b.f\nfun main(): Int = f()\n"}}),
                 "conflicting imports: 'f' is already imported as 'a.f'"));
  // file-private still applies across files of one package.
  CHECK(contains(files_err({{"a.k", "package a\nprivate fun f(): Int = 1\n"},
                            {"b.k", "package a\nfun main(): Int = f()\n"}}),
                 "private"));
  // Same qualified name twice is a conflict, different packages are not.
  CHECK(contains(files_err({{"a.k", "package a\nclass C\n"}, {"b.k", "package a\nclass C\nfun main() {}\n"}}),
                 "class 'a.C' is already declared"));
}

// --- modules (one compilation, several modules) ---------------------------------------

namespace {

CompileResult compile_mods(std::vector<SourceFile> files, std::vector<ModuleSpec> mods) {
  return compile(std::span<const SourceFile>(files), std::span<const ModuleSpec>(mods));
}

}  // namespace

TEST(front_modules_internal_and_deps) {
  std::vector<ModuleSpec> mods = {{"core", {}}, {"ext", {"core"}}, {"app2", {"ext", "core"}}};
  // core: a public API plus internal helpers; ext extends core's namespace.
  SourceFile core{"core.k",
                  "package metrics\n"
                  "class Registry(internal val count: Int) {\n  fun size(): Int = count\n  internal fun secret(): Int = 1\n}\n"
                  "internal fun hidden(): Int = 5\nfun registry(): Registry = Registry(hidden())\n",
                  "core"};
  SourceFile core_test{"core_test.k", "package metrics\nfun coreSelf(): Int = hidden() + registry().count + registry().secret()\n",
                       "core"};
  SourceFile ext{"ext.k", "package metrics.prometheus\nimport metrics.*\nfun scrape(): Int = registry().size() * 10\n", "ext"};
  {
    SourceFile app{"m.k", "import metrics.prometheus.scrape\nimport metrics.coreSelf\nfun main(): Int = scrape() + coreSelf()\n",
                   "app2"};
    auto r = compile_mods({core, core_test, ext, app}, mods);
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    REQUIRE(r.ok());
    CHECK_EQ(r.module->entry, std::string("[app2]main[]"));
    Vm vm(*r.module);
    auto v = vm.call(r.module->entry_name(), {});
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i32(), 50 + 11);
  }
  auto err_with = [&](std::string body) {
    SourceFile app{"m.k", std::move(body), "app2"};
    auto r = compile_mods({core, core_test, ext, app}, mods);
    CHECK(!r.verifier_failed);
    REQUIRE(!r.ok());
    return r.error_text;
  };
  CHECK(contains(err_with("import metrics.hidden\nfun main(): Int = hidden()\n"),
                 "cannot access 'metrics.hidden': it is internal in module 'core'"));
  CHECK(contains(err_with("fun main(): Int = metrics.registry().count\n"),
                 "cannot access 'count': it is internal in module 'core'"));
  CHECK(contains(err_with("fun main(): Int = metrics.registry().secret()\n"),
                 "cannot access 'secret': it is internal in module 'core'"));
  // ext does not depend on app2: a module only sees its dependencies.
  {
    SourceFile app{"m.k", "package appx\nfun v(): Int = 1\nfun main() {}\n", "app2"};
    SourceFile ext2{"ext2.k", "package metrics.otel\nfun w(): Int = appx.v()\n", "ext"};
    auto r = compile_mods({core, ext, ext2, app}, mods);
    REQUIRE(!r.ok());
    CHECK(contains(r.error_text, "module 'ext' does not depend on module 'app2'"));
  }
  // The same qualified name in two modules is rejected for now.
  {
    SourceFile a{"a.k", "package p\nfun f(): Int = 1\n", "core"};
    SourceFile b{"b.k", "package p\nfun f(): Int = 2\nfun main() {}\n", "ext"};
    auto r = compile_mods({a, b}, {{"core", {}}, {"ext", {"core"}}});
    REQUIRE(!r.ok());
    CHECK(contains(r.error_text, "'p.f' is declared in both module 'core' and module 'ext'"));
  }
  // Dependency graph errors.
  {
    SourceFile a{"a.k", "fun main() {}\n", "x"};
    auto r = compile_mods({a}, {{"x", {"y"}}, {"y", {"x"}}});
    REQUIRE(!r.ok());
    CHECK(contains(r.error_text, "module dependency cycle: x -> y -> x"));
    auto r2 = compile_mods({a}, {{"x", {"nope"}}});
    REQUIRE(!r2.ok());
    CHECK(contains(r2.error_text, "depends on unknown module 'nope'"));
  }
}

TEST(front_overload_signatures_packages_and_modules) {
  // Overloading on classes with the same simple name in different packages.
  CHECK_EQ(run_files_int({
               {"a.k", "package a\nclass Foo(val v: Int)\nclass Box<T>(val x: T)\n"},
               {"b.k", "package b\nclass Foo(val v: Int)\nclass Box<T>(val x: T)\n"},
               {"m.k",
                "fun pick(x: a.Foo): Int = x.v * 10\n"
                "fun pick(x: b.Foo): Int = x.v * 100\n"
                "fun box(x: a.Box<Int>): Int = x.x + 1\n"
                "fun box(x: b.Box<Int>): Int = x.x + 2\n"
                "class Handler {\n"
                "  fun handle(x: a.Foo): Int = x.v + 3\n"
                "  fun handle(x: b.Foo): Int = x.v + 4\n"
                "}\n"
                "fun main(): Int {\n"
                "  val h = Handler()\n"
                "  return pick(a.Foo(2)) + pick(b.Foo(3)) + box(a.Box<Int>(5)) + box(b.Box<Int>(6)) +\n"
                "    h.handle(a.Foo(7)) + h.handle(b.Foo(8))\n"
                "}\n"},
           }),
           20 + 300 + 6 + 8 + 10 + 12);

  // Overloading on classes from named modules (including '-' and '_' in module names).
  std::vector<ModuleSpec> mods = {{"mod-a", {}}, {"mod_a", {}}, {"mod-b", {}}, {"app2", {"mod-a", "mod_a", "mod-b"}}};
  SourceFile fa{"a.k", "package a\nclass Foo(val v: Int)\n", "mod-a"};
  SourceFile fb{"b.k", "package b\nclass Foo(val v: Int)\n", "mod_a"};
  SourceFile fc{"c.k", "class Bar(val v: Int)\n", "mod-b"};
  SourceFile fapp{"m.k",
                  "fun tag(x: a.Foo): Int = x.v\n"
                  "fun tag(x: b.Foo): Int = x.v * 10\n"
                  "fun tag(x: Bar): Int = x.v * 100\n"
                  "fun tag(x: ArrayList<Int>): Int = x.size()\n"
                  "fun main(): Int {\n"
                  "  val l = ArrayList<Int>()\n"
                  "  l.add(7)\n"
                  "  return tag(a.Foo(2)) + tag(b.Foo(3)) + tag(Bar(4)) + tag(l)\n"
                  "}\n",
                  "app2"};
  auto r = compile_mods({fa, fb, fc, fapp}, mods);
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  CHECK(!r.verifier_failed);
  REQUIRE(r.ok());
  std::string ir = print_module(*r.module);
  CHECK(contains(ir, "call [app2]tag[ref<[mod-a]a.Foo>]("));
  CHECK(contains(ir, "call [app2]tag[ref<[mod_a]b.Foo>]("));
  CHECK(contains(ir, "call [app2]tag[ref<[mod-b]Bar>]("));
  CHECK(contains(ir, "call [app2]tag[ref<[std]ArrayList<i32>>]("));
  CHECK(ir.find("[app2]tag$") == std::string::npos);
  Vm vm(*r.module);
  auto v = vm.call(r.module->entry_name(), {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 2 + 30 + 400 + 1);
}

TEST(front_open_signatures_use_the_declaration_scope) {
  const char* src = R"kit(
    class Box<T>(val value: T) {
      fun <U> convert(x: U): String = "generic"
      fun convert(x: Int, y: Int): String = "pair"
    }
    open class Base {
      open fun put(x: Int): String = "int"
      open fun put(x: String): String = "string"
    }
    class Derived : Base() {
      override fun put(x: Int): String = "derived int"
      override fun put(x: String): String = "derived string"
    }
    fun main(): Int {
      val b = Box<String>("x")
      val base: Base = Derived()
      if (b.convert(1) != "generic") return 1
      if (b.convert(1, 2) != "pair") return 2
      if (base.put(1) != "derived int") return 3
      if (base.put("x") != "derived string") return 4
      return 0
    }
  )kit";
  Module m = compile_ok(src);
  std::string ir = print_module(m);
  // Method parameter #1 follows class parameter #0, regardless of their names
  // or the arguments at this call site. Virtual signatures exclude `this`.
  CHECK(contains(ir, "call Box::convert<String, i32>[ref<Box<#0>>, #1]("));
  CHECK(contains(ir, "call Box::convert<String>[ref<Box<#0>>, i32, i32]("));
  CHECK(contains(ir, "call.virt Base::put[i32]("));
  CHECK(contains(ir, "call.virt Base::put[ref<String>]("));
  CHECK(contains(ir, "override Base::put[i32] = Derived::put[ref<Derived>, i32]"));
  Vm vm(m);
  auto result = vm.call("main", {});
  REQUIRE(result.has_value());
  CHECK_EQ(result->as_i32(), 0);
}

TEST(front_overloads_colliding_after_substitution_get_their_own_slots) {
  const char* src = R"kit(
    interface Shape {
      fun area(): Int
      fun describe(): Int = area() + 100
    }
    open class Box<T>(val v: T) : Shape {
      open fun put(x: T): Int = 1
      open fun put(x: Int): Int = 2
      override fun area(): Int = 3
    }
    open class Mid<U> : Box<String>("m") {
      open fun put(x: U): Int = 30
    }
    class Leaf : Mid<Char>() {
      override fun area(): Int = 40
      override fun put(x: Char): Int = 31
    }
    fun viaBox(b: Box<String>): Int = b.put("s") * 100 + b.put(1)
    fun main(): Int {
      val m = Mid<Boolean>()
      if (m.put(true) != 30) return 1
      if (m.put("a") != 1) return 2
      val s: Shape = Leaf()
      if (s.area() != 40) return 3
      if (s.describe() != 140) return 4
      val mc: Mid<Char> = Leaf()
      if (mc.put('c') != 31) return 5
      if (viaBox(Leaf()) != 102) return 6
      return 0
    }
  )kit";
  Module m = compile_ok(src);
  Vm vm(m);
  auto result = vm.call("main", {});
  REQUIRE(result.has_value());
  CHECK_EQ(result->as_i32(), 0);
}

TEST(front_the_most_derived_default_method_wins) {
  const char* src = R"kit(
    interface Shape { fun describe(): Int = 100 }
    interface Named : Shape { override fun describe(): Int = 7 }
    interface Other { fun other(): Int = 1 }
    open class A : Shape
    class Later : A(), Named
    open class Mid : Shape, Named { fun own(): Int = describe() + this.describe() }
    class Sub : Mid() { override fun describe(): Int = super.describe() + 1 }
    interface G<T> { fun get(): Int = 3 }
    interface H<T> : G<T> { override fun get(): Int = 4 }
    class GC<T> : G<T>, H<T> { fun own(): Int = get() }
    abstract class Abs : Shape
    class Conc : Abs()
    interface Left : Shape { override fun describe(): Int = 11 }
    interface Right : Shape { override fun describe(): Int = 22 }
    class Both : Left, Right { override fun describe(): Int = 33 }
    fun <T : Shape> generic(t: T): Int = t.describe()
    fun main(): Int {
        val s: Shape = Later()
        val a: A = Later()
        if (s.describe() != 7 || a.describe() != 7 || Later().describe() != 7) return 1
        if (Mid().own() != 14) return 2
        val m: Mid = Sub()
        if (m.describe() != 8 || m.own() != 16 || (m as Shape).describe() != 8) return 3
        val g: G<String> = GC<String>()
        if (g.get() != 4 || GC<Int>().own() != 4) return 6
        val c: Abs = Conc()
        if (c.describe() != 100) return 7
        if ((Both() as Left).describe() != 33 || (Both() as Shape).describe() != 33) return 8
        return 0
    }
  )kit";
  Module m = compile_ok(src);
  Vm vm(m);
  auto result = vm.call("main", {});
  REQUIRE(result.has_value());
  CHECK_EQ(result->as_i32(), 0);
}

TEST(front_conflicting_default_methods_need_an_override) {
  const std::string shapes =
      "interface Shape { fun describe(): Int = 100 }\n"
      "interface Left : Shape { override fun describe(): Int = 11 }\n"
      "interface Right : Shape { override fun describe(): Int = 22 }\n";
  const std::string conflict = "inherits more than one implementation of 'describe' (from 'Left', 'Right'); override it";
  auto has = [](const std::string& error, const std::string& part) { return error.find(part) != std::string::npos; };
  CHECK(has(compile_err(shapes + "class Both : Left, Right\n"), "class 'Both' " + conflict));
  CHECK(has(compile_err(shapes + "interface Joined : Left, Right\n"), "interface 'Joined' " + conflict));
  CHECK(has(compile_err(shapes + "abstract class Some : Left, Right\n"), "class 'Some' " + conflict));
  // A sub-interface may take the body away again.
  CHECK(has(compile_err(shapes + "interface Re : Shape { override fun describe(): Int }\nclass Missing : Re\n"),
            "class 'Missing' does not implement 'Shape.describe'"));
}

// --- lazy initialization of top-level properties -----------------------------------

TEST(front_lazy_init_runs_on_first_use) {
  // A file's initializer runs on the first access to one of its properties, not before main.
  std::vector<SourceFile> files = {
      {"a.k", "package a\nfun loud(): String {\n  println(\"init a\")\n  return \"hi\"\n}\nval greeting = loud()\nval other = 2\n"},
      {"m.k", "fun main() {\n  println(\"main\")\n  println(a.greeting)\n  println(a.other)\n  println(a.greeting)\n}\n"},
  };
  auto r = compile_files(files);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  std::string out;
  vm.capture_output = &out;
  REQUIRE(vm.call("main", {}).has_value());
  CHECK_EQ(out, std::string("main\ninit a\nhi\n2\nhi\n"));
}

TEST(front_lazy_init_helpers_and_stores) {
  // A helper called by the initializer may read properties already set.
  CHECK_EQ(run_int("val x = 21\nval y = twice()\nfun twice(): Int = x * 2\nfun main(): Int = y"), 42);
  // A store before the first read still runs the initializer first, then stores.
  std::vector<SourceFile> files = {
      {"a.k", "package a\nfun start(): Int {\n  println(\"init\")\n  return 1\n}\nvar counter = start()\n"},
      {"m.k", "fun main(): Int {\n  a.counter = 10\n  a.counter += 1\n  return a.counter\n}\n"},
  };
  auto r = compile_files(files);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  std::string out;
  vm.capture_output = &out;
  auto v = vm.call("main", {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 11);
  CHECK_EQ(out, std::string("init\n"));
}

TEST(front_lazy_init_cycles_are_runtime_errors) {
  // Across files: a needs b, b needs a.
  {
    auto r = compile_files({{"a.k", "package a\nval x: Int = b.y + 1\n"},
                            {"b.k", "package b\nval y: Int = a.x + 1\n"},
                            {"m.k", "fun main(): Int = a.x\n"}});
    REQUIRE(r.ok());
    Vm vm(*r.module);
    auto v = vm.call("main", {});
    REQUIRE(!v.has_value());
    CHECK(contains(v.error(), "cyclic initialization: 'a.x' is used before its initializer"));
  }
  // In one file, through a helper that reads a property declared later.
  CHECK(contains(runtime_error("val y = getZ()\nval z = 5\nfun getZ(): Int = z\nfun main(): Int = y"),
                 "cyclic initialization: 'z' is used before its initializer"));
}

// --- separate compilation and linking (modules M5 step 3) ---------------------------

TEST(separate_compilation_and_link) {
  std::vector<ModuleSpec> specs = {{"core", {}}, {"app2", {"core"}}};
  SourceFile core{"core.k",
                  "package core\nclass Box(val v: Int) { fun twice(): Int = v * 2 }\n"
                  "fun unusedHelper(): Int = 7\nval seed = 20\nenum class K { A, B }\n",
                  "core"};
  SourceFile app{"m.k", "package app\nimport core.*\nfun main(): Int = Box(seed).twice() + K.B.ordinal + listOf()\n"
                        "fun listOf(): Int {\n  val l = ArrayList<Int>()\n  l.add(1)\n  return l.size()\n}\n",
                 "app2"};
  auto std_ir = compile_module_ir({}, {}, "std");
  if (!std_ir) std::println(stderr, "  {}", std_ir.error());
  REQUIRE(std_ir.has_value());
  // std alone is a complete module.
  {
    auto r = link_ir(std::vector<std::string>{*std_ir});
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    REQUIRE(r.ok());
  }
  std::vector<SourceFile> core_files = {core};
  std::vector<ModuleSpec> core_specs = {specs[0]};
  auto core_ir = compile_module_ir(core_files, core_specs, "core");
  REQUIRE(core_ir.has_value());
  std::vector<SourceFile> all = {core, app};
  auto app_ir = compile_module_ir(all, specs, "app2");
  REQUIRE(app_ir.has_value());
  // Each part holds only its own module; a library keeps every declaration.
  CHECK(contains(*core_ir, "fun [core]core.unusedHelper("));
  CHECK(core_ir->find("[app2]") == std::string::npos);
  CHECK(core_ir->find("fun [std]") == std::string::npos);
  CHECK(app_ir->find("fun [core]") == std::string::npos);
  CHECK(contains(*app_ir, "entry [app2]main[]"));
  auto r = link_ir(std::vector<std::string>{*std_ir, *core_ir, *app_ir});
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call(r.module->entry_name(), {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 40 + 1 + 1);
  // The same module linked twice: every name is defined twice.
  auto dup = link_ir(std::vector<std::string>{*std_ir, *core_ir, *core_ir, *app_ir});
  REQUIRE(!dup.ok());
  CHECK(!dup.verifier_failed);
  CHECK(contains(dup.error_text, "error: link: "));
  CHECK(contains(dup.error_text, "duplicate"));
  // Two different entry functions.
  auto two = link_ir(std::vector<std::string>{"entry [a]main\n", "entry [b]main\n"});
  REQUIRE(!two.ok());
  CHECK(contains(two.error_text, "two entry functions, '[a]main' and '[b]main'"));
}

TEST(module_part_images_link) {
  std::vector<ModuleSpec> specs = {{"core", {}}, {"app2", {"core"}}};
  SourceFile core{"core.k", "package core\nclass Box(val v: Int) { fun twice(): Int = v * 2 }\nval seed = 20\n", "core"};
  SourceFile app{"m.k", "package app\nimport core.*\nfun main(): Int = Box(seed).twice() + 2\n", "app2"};
  std::vector<SourceFile> core_files = {core};
  std::vector<ModuleSpec> core_specs = {specs[0]};
  std::vector<SourceFile> all = {core, app};
  auto std_part = compile_module({}, {}, "std");
  auto core_part = compile_module(core_files, core_specs, "core");
  auto app_part = compile_module(all, specs, "app2");
  REQUIRE(std_part.has_value() && core_part.has_value() && app_part.has_value());
  // A part round-trips through a part image, which refuses to load as a program.
  auto bytes = image::save(*core_part, image::SaveOptions{.part = true});
  auto as_program = image::load_verified(bytes);
  REQUIRE(!as_program.has_value());
  CHECK(contains(as_program.error(), "module part"));
  auto loaded = image::load_verified(bytes, image::LoadOptions{.link = false});
  REQUIRE(loaded.has_value());
  CHECK(*loaded == *core_part);
  CHECK(image::save(*loaded, image::SaveOptions{.part = true}) == bytes);
  // Linked from images.
  auto r = link_parts({*std_part, *loaded, *app_part});
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call(r.module->entry_name(), {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 42);
  // A missing part leaves names unresolved.
  auto missing = link_parts({*std_part, *app_part});
  REQUIRE(!missing.ok());
  CHECK(!missing.verifier_failed);
  CHECK(contains(missing.error_text, "error: link: "));
  CHECK(contains(missing.error_text, "unknown"));
}

TEST(front_array_views) {
  CHECK_EQ(run_output(R"(
fun sum(a: ReadOnlyArray<Int>): Int {
    var s = 0
    for (x in a) s += x
    return s
}
fun <T> keep(a: ReadOnlyArray<T>): ImmutableArray<T> = a.toImmutableArray()
fun kind(x: Any): String = when (x) {
    is ImmutableArray<Int> -> "immutable"
    is Array<Int> -> "mutable"
    else -> "other"
}
fun over(a: ReadOnlyArray<Int>) = "view"
fun over(a: ImmutableArray<Int>) = "immutable"

fun main() {
    val m = arrayOf(1, 2, 3)
    val i = ImmutableArray<Int>(3) { it * 10 }
    println(sum(m) + sum(i))
    println(kind(m))
    println(kind(i))
    println(over(m))
    println(over(i))
    val a: Any = i
    println(a is ReadOnlyArray<Int>)
    println(a is ReadOnlyArray<Long>)
    println((a as? Array<Int>) == null)

    val copy = m.toImmutableArray()
    val view: ReadOnlyArray<Int> = m
    m[0] = 100
    println(copy[0])
    println(view[0])
    println(keep(i) === i)
    println(keep(view) === view)
    val back = i.toArray()
    back[1] = 7
    println(back[1] + i[1])

    val raw = Array<Byte>(2)
    raw[0] = (-1).toByte()
    val frozen = raw.unsafeFreeze()
    val same: Any = raw
    println(frozen[0].toInt())
    println(same === frozen)
    println(keep(arrayOf<String?>("x", null))[1])
    val none: Array<Int>? = null
    println(none?.toImmutableArray() == null)
    println(ImmutableArray<Long>(2)[1])
}
)"),
           std::string("36\nmutable\nimmutable\nview\nimmutable\ntrue\nfalse\ntrue\n1\n100\ntrue\nfalse\n17\n-1\n"
                       "true\nnull\ntrue\n0\n"));
}

TEST(front_array_view_errors) {
  std::string e = compile_err(R"(
fun main() {
    val i = ImmutableArray<Int>(3)
    val v: ReadOnlyArray<Int> = i
    i[0] = 1
    v[0] += 1
    val m: Array<Int> = v
    val n: ImmutableArray<Int> = Array<Int>(1)
    i.unsafeFreeze()
    val r = ReadOnlyArray<Int>(1)
}
)");
  CHECK(contains(e, "cannot assign to an element of ImmutableArray<Int>"));
  CHECK(contains(e, "cannot assign to an element of ReadOnlyArray<Int>"));
  CHECK(contains(e, "expected Array<Int>, found ReadOnlyArray<Int>"));
  CHECK(contains(e, "expected ImmutableArray<Int>, found Array<Int>"));
  CHECK(contains(e, "'unsafeFreeze' needs an Array"));
  CHECK(contains(e, "'ReadOnlyArray' cannot be constructed"));
}

TEST(front_std_reading_apis_take_any_array) {
  CHECK_EQ(run_output(R"(
fun main() {
    val bytes = "ok".toByteArray()
    val frozen = bytes.toImmutableArray()
    val view: ReadOnlyArray<UByte> = bytes
    println(stringFromBytes(frozen, frozen.size))
    println(stringFromBytes(view, view.size))
    println(isValidUtf8(frozen, 0, frozen.size))
}
)"),
           std::string("ok\nok\ntrue\n"));
}

// --- sized integer types --------------------------------------------------------------

TEST(front_unsigned_arithmetic_and_conversions) {
  CHECK_EQ(run_output(R"(
    fun main() {
      val max = 4294967295u
      val big = 18446744073709551615uL
      println("${max + 1u} ${max / 2u} ${max > 1u} ${max shr 28} ${max.inv()}")
      println("$big ${big % 10u} ${big shr 60}")
      println("${(-1).toUInt()} ${(-1).toULong()} ${max.toLong()} ${max.toInt()} ${3.9e9.toUInt()}")
      println("${200.toUByte().toByte()} ${40000.toShort()} ${(-1).toShort().toUShort()} ${big.toUByte()}")
    }
  )"),
           std::string("0 2147483647 true 15 0\n"
                       "18446744073709551615 5 15\n"
                       "4294967295 18446744073709551615 4294967295 -1 3900000000\n"
                       "-56 -25536 65535 255\n"));
}

TEST(front_sized_ints_in_storage_generics_and_ranges) {
  CHECK_EQ(run_output(R"(
    class Box(var a: UByte, var b: Short, var d: UInt, var c: Byte)
    class Cell<T>(var v: T)
    fun main() {
      val x = Box(255u, -32768, 4294967295u, -128)
      x.d += 2u
      println("${x.a} ${x.b} ${x.d} ${x.c}")
      val a = arrayOf<Short>(-1, 2)
      println("${a[0]} ${a[0] < a[1]} ${Cell(200.toUByte()).v}")
      val m = HashMap<UInt, String>()
      m[4294967295u] = "max"
      println(m[4294967295u])
      for (i in 4294967290u..4294967295u step 4u) println(i)
      for (i in 5u downTo 0u step 2u) println(i)
    }
  )"),
           std::string("255 -32768 1 -128\n-1 true 200\nmax\n4294967290\n4294967294\n5\n3\n1\n"));
}

TEST(front_sized_int_errors) {
  CHECK(contains(compile_err("fun main() { val a: UByte = 256 }"), "integer literal 256 is out of range for UByte"));
  CHECK(contains(compile_err("fun main() { val a: UInt = -1 }"), "integer literal -1 is out of range for UInt"));
  CHECK(contains(compile_err("fun main() { val a = -1u }"), "unary operator cannot be applied to an unsigned literal"));
  CHECK(contains(compile_err("fun main() { val a = 1u; val b = -a }"), "unary operator cannot be applied to UInt"));
  CHECK(contains(compile_err("fun main() { val a: Short = 1; val b = a + a }"),
                 "operator '+' cannot be applied to Short and Short"));
  CHECK(contains(compile_err("fun main() { val a: Int = 5u }"), "type mismatch"));
}

// --- file system natives --------------------------------------------------------------

TEST(front_directory_natives) {
  namespace fs = std::filesystem;
  std::string tmpl = (fs::temp_directory_path() / "kit-dir-test-XXXXXX").string();
  REQUIRE(mkdtemp(tmpl.data()) != nullptr);
  fs::path dir = tmpl;
  fs::create_directories(dir / "sub");
  std::ofstream(dir / "b.txt") << "b";
  std::ofstream(dir / "a.txt") << "a";
  fs::create_directory_symlink("sub", dir / "to-dir");
  fs::create_symlink("a.txt", dir / "to-file");
  fs::create_symlink("nowhere", dir / "dangling");

  std::string src = R"(
    fun main() {
      val dir = "@DIR@"
      val entries = listDirectory(dir)!!
      for (i in 0 until entries.size()) {
        val e = entries.get(i)
        println("${e.name} ${e.isDirectory} ${e.isFile}")
      }
      println("${isDirectory(dir + "/to-dir")} ${isFile(dir + "/to-file")} ${isFile(dir)} ${isFile(dir + "/none")}")
      println(listDirectory(dir + "/a.txt") == null)
      println(canonicalPath(dir + "/to-dir/../sub/./x") == canonicalPath(dir)!! + "/sub/x")
    }
  )";
  src.replace(src.find("@DIR@"), 5, dir.string());
  std::string out = run_output(src);
  fs::remove_all(dir);
  CHECK_EQ(out, std::string("a.txt false true\n"
                            "b.txt false true\n"
                            "dangling false false\n"
                            "sub true false\n"
                            "to-dir false false\n"
                            "to-file false true\n"
                            "true true false false\n"
                            "true\n"
                            "true\n"));
}

// Exact runtime nullability: List<String?> is not List<String>, in every
// execution mode. The bit helpers return a small code; main returns 0 when
// every one matches.
TEST(front_exact_nullability) {
  const char* src = R"kit(
    fun <T> matches(x: Any): Boolean = x is List<T>

    fun listBits(a: Any): Int {
      var bits = 0
      if (a is List<String?>) bits += 1
      if (a is List<String>) bits += 2
      if (matches<String?>(a)) bits += 4
      if (matches<String>(a)) bits += 8
      if ((a as? List<String>) != null) bits += 16
      return bits
    }
    fun listBitsRev(a: Any): Int {
      var bits = 0
      if (a is List<String?>) bits += 1
      if (a is List<String>) bits += 2
      if (matches<String>(a)) bits += 8
      if (matches<String?>(a)) bits += 4
      if ((a as? List<String>) != null) bits += 16
      return bits
    }

    fun <T> probe(): Int {
      val made = ArrayList<T?>()
      val raw = ArrayList<T>()
      val sample: Any = made
      val box: Any = raw
      var bits = 0
      if (made is List<String?>) bits += 1
      if (box is List<String>) bits += 4
      if (box is List<String?>) bits += 8
      if (sample is List<T?>) bits += 16
      return bits
    }

    fun <T> nestBits(): Int {
      val inner = ArrayList<T>()
      val outer = ArrayList<List<T>>()
      outer.add(inner)
      val a: Any = outer
      var bits = 0
      if (a is List<List<String>>) bits += 1
      if (a is List<List<String?>>) bits += 2
      return bits
    }

    fun <T> factory(): List<T?> {
      val xs = ArrayList<T?>()
      xs.add(null)
      return xs
    }

    fun arrayBits(): Int {
      val a = arrayOf<String?>("x")
      val b = arrayOf<String>("y")
      val c = arrayOf<String?>("z")
      val anyA: Any = a
      val anyB: Any = b
      val frozen = c.toImmutableArray()
      val anyF: Any = frozen
      val view: ReadOnlyArray<String?> = a
      val anyV: Any = view
      var bits = 0
      if (anyA is Array<String?>) bits += 1
      if (anyA is Array<String>) bits += 2
      if (anyB is Array<String>) bits += 4
      if (anyB is Array<String?>) bits += 8
      if (anyF is ImmutableArray<String?>) bits += 16
      if (anyF is ImmutableArray<String>) bits += 32
      if (anyV is ReadOnlyArray<String?>) bits += 64
      if (anyV is ReadOnlyArray<String>) bits += 128
      if (anyA is ReadOnlyArray<String?>) bits += 256
      if (anyA is ReadOnlyArray<String>) bits += 512
      return bits
    }

    fun ifaceBits(a: Any): Int {
      var bits = 0
      if (a is MutableList<String?>) bits += 1
      if (a is List<String?>) bits += 2
      if (a is MutableList<String>) bits += 4
      if (a is List<String>) bits += 8
      return bits
    }

    fun closureBits(): Int {
      val a: (String) -> Int = { it.length }
      val b: (String?) -> Int = { if (it == null) 0 else it.length }
      val c: (String) -> String? = { it }
      val d: (String) -> String = { it }
      val aa: Any = a
      val ab: Any = b
      val ac: Any = c
      var bits = 0
      if (aa is (String) -> Int) bits += 1
      if (aa is (String?) -> Int) bits += 2
      if (ab is (String?) -> Int) bits += 4
      if (ab is (String) -> Int) bits += 8
      if (ac is (String) -> String?) bits += 16
      if (ac is (String) -> String) bits += 32
      if (a("hi") == 2 && b(null) == 0 && c("z") == "z" && d("z") == "z") bits += 64
      return bits
    }
    fun closureBitsRev(): Int {
      val b: (String?) -> Int = { if (it == null) 0 else it.length }
      val a: (String) -> Int = { it.length }
      val c: (String) -> String? = { it }
      val aa: Any = a
      val ab: Any = b
      val ac: Any = c
      var bits = 0
      if (aa is (String) -> Int) bits += 1
      if (ab is (String?) -> Int) bits += 4
      if (ac is (String) -> String?) bits += 16
      if (a("hi") == 2 && b(null) == 0 && c("z") == "z") bits += 64
      return bits
    }

    fun <T> mapper(): (T) -> T? = { it }
    fun sigBits(f: (String) -> String?, g: (String?) -> String?): Int {
      val af: Any = f
      val ag: Any = g
      var bits = 0
      if (af is (String) -> String?) bits += 1
      if (af is (String?) -> String?) bits += 2
      if (ag is (String?) -> String?) bits += 4
      if (ag is (String) -> String?) bits += 8
      if (f("a") == "a" && g(null) == null) bits += 0
      return bits
    }
    fun mapperForward(): Int {
      val f = mapper<String>()
      val g = mapper<String?>()
      return sigBits(f, g)
    }
    fun mapperReverse(): Int {
      val g = mapper<String?>()
      val f = mapper<String>()
      return sigBits(f, g)
    }

    fun whenKind(a: Any?): Int = when (a) {
      null -> 1
      is List<String?> -> 2
      is List<String> -> 4
      else -> 8
    }
    fun nullBits(): Int {
      val n: List<String>? = null
      var bits = 0
      if (n is List<String>?) bits += 1
      if (n is List<String>) bits += 2
      if (n is List<String?>) bits += 4
      if ((n as? List<String>) == null) bits += 8
      if ((n as List<String>?) == null) bits += 16
      if (whenKind(null) == 1) bits += 32
      if (whenKind(ArrayList<String?>()) != 2) return 100
      if (whenKind(ArrayList<String>()) != 4) return 200
      return bits
    }

    fun <T> id(x: T): T = x
    fun idNull(): Int {
      val s: String? = id<String?>(null)
      return if (s == null) 1 else 0
    }

    class Hold<T>(val item: T)

    interface View<T> { fun tag(): Int }
    class One<T> : View<T> { override fun tag(): Int = 1 }
    class Two<T> : View<T> { override fun tag(): Int = 2 }
    fun pick(q: Boolean): Int {
      val v: View<String> = if (q) Two<String>() else One<String>()
      val u: View<String?> = if (q) Two<String?>() else One<String?>()
      return v.tag() + u.tag()
    }

    fun makeNullableList(): ArrayList<String?> {
      val xs = ArrayList<String?>()
      xs.add(null)
      return xs
    }
    fun needStringList(xs: List<String>): Int = xs.size()
    fun needString(s: String): Int = s.length
    fun needStringQ(s: String?): Int = if (s == null) 1 else s.length
    fun hello(): String = "hi"
    fun makeStringArray(): Array<String> = arrayOf("ab")
    fun needStringQArray(a: Array<String?>): Int = a.size
    fun takeInt(x: Int): Int = x

    fun check(got: Int, want: Int, tag: Int): Int = if (got == want) 0 else tag * 1000 + got

    fun main(): Int {
      val withNull = ArrayList<String?>()
      withNull.add(null)
      val onlyStrings = ArrayList<String?>()
      onlyStrings.add("a")
      onlyStrings.add("b")
      val strings = ArrayList<String>()
      strings.add("a")
      var bad = 0
      bad += check(listBits(withNull), 5, 1)
      bad += check(listBits(ArrayList<String?>()), 5, 2)
      bad += check(listBits(onlyStrings), 5, 3)
      bad += check(listBits(strings), 26, 4)
      bad += check(listBits(ArrayList<String>()), 26, 5)
      bad += check(listBitsRev(withNull), 5, 6)
      bad += check(listBitsRev(strings), 26, 7)
      bad += check(probe<String>(), 21, 8)
      bad += check(probe<String?>(), 25, 9)
      bad += check(probe<String?>(), 25, 10)
      bad += check(probe<String>(), 21, 11)
      bad += check(nestBits<String>(), 1, 12)
      bad += check(nestBits<String?>(), 2, 13)
      bad += check(arrayBits(), 341, 14)
      val made: Any = factory<String>()
      val madeQ: Any = factory<String?>()
      var factoryBits = 0
      if (made is List<String?>) factoryBits += 1
      if (made is List<String>) factoryBits += 2
      if (madeQ is List<String?>) factoryBits += 4
      if (madeQ is List<String>) factoryBits += 8
      bad += check(factoryBits, 5, 15)
      bad += check(ifaceBits(withNull), 3, 16)
      bad += check(ifaceBits(strings), 12, 17)
      bad += check(closureBits(), 85, 18)
      bad += check(closureBitsRev(), 85, 19)
      bad += check(mapperForward(), 5, 20)
      bad += check(mapperReverse(), 5, 21)
      bad += check(nullBits(), 57, 22)
      bad += check(idNull(), 1, 23)
      return bad
    }
  )kit";

  Module m = compile_ok(src);
  auto run_main = [](Vm& vm) {
    auto r = vm.call("main", {});
    if (!r) std::println(stderr, "  {}", r.error());
    REQUIRE(r.has_value());
    CHECK(r->type == Type::i32());
    return r->as_i32();
  };
  {
    Vm vm(m);
    CHECK_EQ(run_main(vm), 0);
  }
  {
    Vm vm(m, HeapOptions{.initial_size = 4096, .stress = true});
    CHECK_EQ(run_main(vm), 0);
  }
  {
    JitOptions warm;
    warm.tier_calls = 0;
    warm.t1_calls = 2;
    Vm vm(m, {}, warm);
    CHECK_EQ(run_main(vm), 0);
    CHECK_EQ(run_main(vm), 0);
    CHECK_EQ(run_main(vm), 0);
  }
  {
    std::vector<uint8_t> bytes = image::save(m);
    auto loaded = image::load_verified(bytes);
    if (!loaded) std::println(stderr, "  {}", loaded.error());
    REQUIRE(loaded.has_value());
    CHECK(*loaded == m);
    Vm vm(*loaded);
    CHECK_EQ(run_main(vm), 0);
  }
  {
    std::vector<uint8_t> code;
    {
      Vm builder(m);
      code = builder.jit().precompile();
    }
    JitOptions o;
    o.precompiled = code;
    Vm vm(m, {}, o);
    // GC-stress runs compile on first call instead of loading the section.
    if (!vm.heap().stress()) CHECK(vm.jit().stats().precompiled > 0);
    CHECK_EQ(run_main(vm), 0);
  }
  {
    JitOptions d;
    d.tier_calls = 0;
    d.t1_calls = 3;
    d.bet_samples = 2;
    d.inlining = false;
    Vm vm(m, {}, d);
    for (int i = 0; i < 20; ++i) CHECK_EQ(vm.call("pick", std::vector{Value::of_bool(false)})->as_i32(), 2);
    CHECK_EQ(vm.call("pick", std::vector{Value::of_bool(true)})->as_i32(), 4);
    CHECK(vm.jit().stats().deopts >= 1);
  }

  TypeTable types(m);
  const MethodTable* hold_q = types.mt_for(Type::ref_class("Hold", std::vector{Type::ref_string().or_null()}));
  const MethodTable* hold = types.mt_for(Type::ref_class("Hold", std::vector{Type::ref_string()}));
  REQUIRE(hold && hold_q && hold != hold_q);
  CHECK_EQ(hold_q->name, std::string("Hold<String?>"));
  CHECK_EQ(hold->name, std::string("Hold<String>"));
  CHECK(types.mt_for(Type::ref_class("Hold", std::vector{Type::ref_string().or_null()}).or_null()) == hold_q);
  const ClassInfo& cls = m.classes[hold_q->class_index];
  const FieldInfo* item = nullptr;
  for (const FieldInfo& f : cls.fields)
    if (f.name == "item") item = &f;
  REQUIRE(item != nullptr);
  auto field = item->type.subst(hold_q->type_args);
  REQUIRE(field.has_value());
  CHECK(*field == Type::ref_string().or_null());

  Vm host(m);
  auto made = host.call("makeNullableList", {});
  if (!made) std::println(stderr, "  {}", made.error());
  REQUIRE(made.has_value());
  const Function* need_list = m.find("needStringList");
  REQUIRE(need_list != nullptr);
  auto lied = host.call("needStringList", std::vector{Value{need_list->regs[0].type, made->bits}});
  REQUIRE(!lied.has_value());
  CHECK(contains(lied.error(), "is not a"));
  CHECK(contains(lied.error(), "String?"));

  auto hi = host.call("hello", {});
  REQUIRE(hi.has_value());
  auto narrowed = host.call("needString", std::vector{Value{Type::ref_string().or_null(), hi->bits}});
  REQUIRE(!narrowed.has_value());
  CHECK(contains(narrowed.error(), "should be"));
  auto null_as_string = host.call("needString", std::vector{Value{Type::ref_string(), 0}});
  REQUIRE(!null_as_string.has_value());
  CHECK(contains(null_as_string.error(), "null"));
  CHECK_EQ(host.call("needStringQ", std::vector{Value::null()})->as_i32(), 1);
  CHECK_EQ(host.call("needStringQ", std::vector{Value{Type::ref_string().or_null(), hi->bits}})->as_i32(), 2);

  auto arr = host.call("makeStringArray", {});
  REQUIRE(arr.has_value());
  const Function* need_arr = m.find("needStringQArray");
  REQUIRE(need_arr != nullptr);
  auto arr_lie = host.call("needStringQArray", std::vector{Value{need_arr->regs[0].type, arr->bits}});
  REQUIRE(!arr_lie.has_value());
  CHECK(contains(arr_lie.error(), "is not a"));
  auto wide = host.call("takeInt", std::vector{Value{Type::i8(), 1}});
  REQUIRE(!wide.has_value());
  CHECK(contains(wide.error(), "should be i32, got i8"));

  CHECK(contains(compile_err("fun <T> id(x: T): T = x\nfun main(): String = id<String>(null)\n"),
                 "null cannot be a value of the non-null type String"));
  std::string cast = runtime_error(R"kit(
    fun main(): Int {
      val xs = ArrayList<String>()
      val a: Any = xs
      val alias = a as MutableList<String?>
      alias.add(null)
      return 0
    }
  )kit");
  CHECK(contains(cast, "cannot cast"));
  CHECK(contains(cast, "ArrayList<String>"));
  CHECK(contains(cast, "MutableList<String?>"));
}
