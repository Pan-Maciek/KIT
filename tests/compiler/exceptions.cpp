// Exceptions (docs/design/errors.md §3): `throw`, `try { } catch (e: T) { }`, stack
// traces, and runtime faults as standard exceptions (std/kit/core/Exception.k).

#include "support.h"

namespace {

constexpr std::string_view kDecls = R"(import kit.collection.*; import kit.core.*;
trait AppException : Exception
class AppError(val message: String) : AppException
class Missing(val message: String, val key: Int) : AppException

fun raise(k: Int): Int {
  if (k == 1) throw Missing("missing", 41)
  if (k == 2) throw AppError("app")
  if (k == 3) throw IllegalStateException("state")
  return k * 10
}

fun through(k: Int): Int = raise(k) + 1
)";

std::string program(std::string_view rest) { return std::string(kDecls) + std::string(rest); }

bool rejects(std::string_view rest, std::string_view message) { return contains(compile_err(program(rest)), message); }

}  // namespace

TEST(exceptions_catch_faults_in_compiled_hot_code) {
  // Low thresholds reach every tier in few iterations: the suite also runs collecting at every allocation.
  JitOptions jit;
  jit.tier_calls = 10;
  jit.tier_loops = 50;
  jit.t1_calls = 100;
  jit.t1_loops = 200;
  Module m = compile_ok(R"(import kit.core.*;
class Bad(val code: Int) : Exception { val message: String = "bad" }
class Cell(var v: Int)
fun pick(i: Int): Cell? = if (i % 7 == 3) null else Cell(i)
fun work(i: Int): Int {
  var a = 0
  var b = 1
  val d = i % 5
  try {
    a = i
    b = b + a * 3
    val c = pick(i)!!
    a = a + 1
    b = b + c.v / d
    a = a + 1
    if (i % 11 == 0) throw Bad(i)
    a = a + 100
  } catch (e: Bad) {
    return a * 1000 + b + e.code
  } catch (e: NullPointerException) {
    return -(a * 1000 + b)
  } catch (e: ArithmeticException) {
    return a + b + 5
  }
  return a + b
}
fun expected(i: Int): Int {
  var a = i
  var b = 1 + i * 3
  if (i % 7 == 3) return -(a * 1000 + b)
  a = a + 1
  if (i % 5 == 0) return a + b + 5
  b = b + i / (i % 5)
  a = a + 1
  if (i % 11 == 0) return a * 1000 + b + i
  return a + 100 + b
}
fun loop(n: Int): Int {
  var i = 0
  var caught = 0
  var sum = 0
  while (i < n) {
    try {
      val a = Array<Int>(4) { it }
      sum = sum + a[i % 6]
    } catch (e: IndexOutOfBoundsException) {
      caught = caught + 1
    }
    i = i + 1
  }
  return caught * 100000 + sum
}
fun main() {
  var wrong = 0
  for (i in 0 until 600) if (work(i) != expected(i)) wrong++
  println(wrong)
  println(loop(1500))
}
)");
  Vm vm(m, HeapOptions{}, jit);
  std::string out;
  vm.capture_output = &out;
  auto r = vm.call("main", {});
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  CHECK_EQ(out, std::string("0\n50001500\n"));
}

TEST(exceptions_parse_errors) {
  CHECK(contains(compile_err("fun main() { try { } }"), "needs at least one 'catch (e: SomeException)' clause"));
  CHECK(contains(compile_err("fun main() { try { } catch { else -> {} } }"), "expected '(' after 'catch'"));
  CHECK(contains(compile_err("fun main() { try? { } catch (e: Exception) { } }"),
                 "'try?' and 'try!' apply to a call, not to a block"));
  CHECK(contains(compile_err("fun main() { try { } catch (e: Exception) { } finally { } }"),
                 "'finally' is not supported yet"));
}

TEST(exceptions_type_errors) {
  CHECK(rejects("fun main() { throw \"no\" }", "'throw' needs an Exception, not String"));
  CHECK(rejects("fun main() { val e: Exception? = null; throw e }", "'throw' needs a non-null Exception"));
  CHECK(rejects("error object Bad\nfun main() { throw Bad }", "not the error value"));
  CHECK(rejects("fun main() { try { } catch (e: String) { } }", "'catch' needs a subclass of Exception or a trait, not String"));
  CHECK(rejects("fun main() { try { } catch (e: Exception?) { } }", "'catch' needs a subclass of Exception"));
  CHECK(rejects("error object Bad\nfun main() { try { } catch (e: Bad) { } }", "not the error type Bad"));
  CHECK(rejects("class G<T> : Exception { val message: String = \"g\" }\nfun main() { try { } catch (e: G<Int>) { } }",
                "a generic class cannot be caught"));
  CHECK(rejects("fun main() { try { } catch (e: AppException) { } catch (e: Missing) { } }",
                "this 'catch' is unreachable: the clause for 'AppException' takes every Missing"));
  CHECK(rejects("fun main() { try { } catch (e: Missing) { } catch (e: Missing) { } }", "unreachable"));
  CHECK(rejects("fun main() { val x: Int = try { 1 } catch (e: Exception) { \"no\" } }", "String"));
  CHECK(rejects("fun main() { val x = try { 1 } catch (e: Exception) { println(\"\") } }", "Unit"));
  CHECK(rejects("fun main() { try { } catch (e: Exception) { e = IllegalStateException(\"\") } }", "'e'"));
  CHECK(rejects("fun main() { try { } catch (e: Exception) { }\nprintln(e) }", "e"));
  // What the body assigns is not known in a handler.
  CHECK(rejects(R"(
fun main() {
  var s: String? = "a"
  if (s != null) {
    try { s = null; raise(1) } catch (e: Exception) { println(s.length) }
  }
}
)",
                "nullable receiver of type String?"));
}
