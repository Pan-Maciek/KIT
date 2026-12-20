// Exceptions (docs/design/errors.md §3): `throw`, `try { } catch (e: T) { }`, stack
// traces, and runtime faults as standard exceptions (std/kit/core/Exception.kit).

#include "support.h"

// Diagnostics live in tests/diagnostics/ExceptionsDiagnosticsTest.kit.

TEST(exceptions_trait_throw_keeps_cast_target) {
  // No concrete exception or catch clause otherwise keeps the cast target reachable.
  auto image = compile_kimg(std::array{SourceFile{"t.kit", R"(
trait Tagged { val tag: String }
private fun raiseTagged(t: Tagged) { throw t }
fun main() {}
)"}});
  if (!image) std::println(stderr, "  {}", image.error());
  REQUIRE(image.has_value());
}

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
  for (i in 0..<600) if (work(i) != expected(i)) wrong++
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

