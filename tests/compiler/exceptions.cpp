// Exceptions (docs/design/errors.md §3): `throw`, `try { } catch (e: T) { }`, stack
// traces, and runtime faults as standard exceptions (std/Exception.k).

#include "support.h"

namespace {

// The output of `main`, which must be the same when every allocation collects.
std::string exceptions_output(std::string_view src) {
  Module m = compile_ok(src);
  std::string first;
  for (bool stress : {false, true}) {
    Vm vm(m, HeapOptions{.stress = stress});
    std::string out;
    vm.capture_output = &out;
    auto r = vm.call("main", {});
    if (!r) std::println(stderr, "  runtime error (stress={}): {}", stress, r.error());
    REQUIRE(r.has_value());
    if (!stress) first = out;
    else CHECK_EQ(out, first);
  }
  return first;
}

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

TEST(exceptions_clauses_are_tried_in_order_across_frames) {
  CHECK_EQ(exceptions_output(program(R"(
fun handle(k: Int): String {
  try {
    return "value ${through(k)}"
  } catch (e: Missing) {
    return "missing ${e.key}"
  } catch (e: AppException) {
    return "app ${e.message}"
  } catch (e: Exception) {
    return "other ${e.message}"
  }
}
fun main() {
  for (k in 0 until 4) println(handle(k))
}
)")),
           std::string("value 1\nmissing 41\napp app\nother state\n"));
}

TEST(exceptions_try_and_throw_are_expressions) {
  CHECK_EQ(exceptions_output(program(R"(
fun orElse(k: Int): Int = try { raise(k) } catch (e: AppException) { -1 }
fun need(s: String?): String = s ?: throw IllegalStateException("no string")
fun main() {
  println(orElse(0) + orElse(5))
  println(orElse(2))
  val x: Int? = try { if (orElse(1) < 0) null else 1 } catch (e: Exception) { 2 }
  println(x == null)
  val s = try { need(null) } catch (e: IllegalStateException) { e.message }
  println(s)
  println(need("here"))
  val d: Double = try { raise(1); 1.5 } catch (e: Missing) { 2.0 }
  println(d)
  try { raise(1) } catch (_: Missing) { println("ignored") }
}
)")),
           std::string("50\n-1\ntrue\nno string\nhere\n2.0\nignored\n"));
}

TEST(exceptions_rethrow_and_nest_and_keep_the_first_trace) {
  std::string out = exceptions_output(program(R"(
fun inner() {
  try { raise(1) }
  catch (e: Missing) { println("inner"); throw e }
}
fun main() {
  try {
    try { inner() }
    catch (e: IllegalStateException) { println("wrong") }
  } catch (e: AppException) {
    println("outer ${e.message}")
    println(e.stackTrace)
  }
  try {
    try { raise(2) }
    catch (e: AppException) {
      try { raise(3) } catch (second: IllegalStateException) { println("second ${second.message}") }
      throw IllegalStateException("from catch").causedBy(e)
    }
  } catch (e: IllegalStateException) {
    println("${e.message} <- ${e.cause!!.message}")
  }
}
)"));
  CHECK(contains(out, "inner\nouter missing\n  at raise (block 'then."));
  CHECK(contains(out, "  at inner (block 'try."));
  CHECK(contains(out, "second state\nfrom catch <- app\n"));
  CHECK_EQ(count_of(out, "  at raise "), 1u);
}

TEST(exceptions_carry_message_cause_and_text) {
  CHECK_EQ(exceptions_output(program(R"(
fun main() {
  val e = Missing("gone", 1)
  println(e.cause == null)
  println(e.stackTrace.length)
  println(e)
  println(AppError(""))
  val w = AppError("wrap").causedBy(e)
  println(w.cause!!.message)
  val any: Exception = e
  if (any is Missing) println(any.key)
}
)")),
           std::string("true\n0\nMissing: gone\nAppError\ngone\n1\n"));
}

TEST(exceptions_leave_loops_and_go_through_lambdas_and_virtual_calls) {
  CHECK_EQ(exceptions_output(R"(import kit.collection.*; import kit.core.*;
trait Shape { fun area(): Int }
class Square(val side: Int) : Shape {
  override fun area(): Int = if (side < 0) throw IllegalStateException("negative") else side * side
}
fun loops(): Int {
  var total = 0
  for (i in 0 until 10) {
    try {
      if (i == 2) continue
      if (i == 8) break
      if (i % 3 == 0) throw PanicException("x")
      total = total + i
    } catch (e: PanicException) {
      if (i == 6) continue
      total = total + 100
    }
  }
  return total
}
fun main() {
  println(loops())
  val shapes = ArrayList<Shape>()
  shapes.add(Square(2))
  shapes.add(Square(-1))
  var hits = 0
  val area = { i: Int -> try { shapes[i].area() } catch (e: IllegalStateException) { hits = hits + 1; -1 } }
  println(area(0) + area(1) * 10)
  println(hits)
}
)"),
           std::string("217\n-6\n1\n"));
}

TEST(exceptions_handlers_see_the_last_values_of_locals) {
  CHECK_EQ(exceptions_output(R"(import kit.core.*;
struct P(var x: Int, var y: Int)
fun zero(): Int = 0
fun nested(): Int {
  var n = 0
  try {
    try { n = 1; throw IllegalStateException("a") }
    catch (e: IllegalStateException) {
      n = 2
      try { n = 3; val z: String? = null; z!!; n = 99 }
      catch (e2: NullPointerException) { n = n * 10; throw ArithmeticException("b") }
    }
  } catch (e: ArithmeticException) {
    return n + e.message.length
  }
  return -1
}
fun struct1(): Int {
  var p = P(1, 2)
  try {
    p.x = 10
    p = P(p.x, 20)
    p.y = p.y / zero()
  } catch (e: ArithmeticException) {
    return p.x * 100 + p.y
  }
  return 0
}
fun smart(a: Int?): Int {
  var x: Int? = a
  if (x == null) return -1
  try {
    x = null
    throw PanicException("now")
  } catch (e: PanicException) {
    return if (x == null) 1 else 2
  }
}
fun main() {
  println(nested())
  println(struct1())
  println(smart(5))
}
)"),
           std::string("31\n1020\n1\n"));
}

TEST(exceptions_catch_runtime_faults) {
  std::string out = exceptions_output(R"(import kit.collection.*; import kit.core.*;
class Node(var v: Int) { fun get(): Int = v }
fun div(a: Int, b: Int): Int = a / b
fun rem(a: Long, b: Long): Long = a % b
fun field(n: Node?): Int = n!!.v
fun method(n: Node?): Int = n!!.get()
fun at(a: Array<Int>, i: Int): Int = a[i]
fun make(n: Int): Array<Int> = Array<Int>(n) { 0 }
fun cast(a: Any): Node = a as Node
fun main() {
  try { div(1, 0) } catch (e: ArithmeticException) { println(e.message) }
  try { rem(1L, 0L) } catch (e: ArithmeticException) { println(e.message) }
  try { field(null) } catch (e: NullPointerException) { println(e.message) }
  try { method(null) } catch (e: NullPointerException) { println("NPE ${e.stackTrace.length > 0}") }
  try { at(make(3), 7) } catch (e: IndexOutOfBoundsException) { println(e.message) }
  try { at(make(3), -1) } catch (e: IndexOutOfBoundsException) { println(e.message) }
  try { make(-5) } catch (e: IndexOutOfBoundsException) { println(e.message) }
  val list = ArrayList<Int>()
  try { list[0] } catch (e: IndexOutOfBoundsException) { println(e.message) }
  try { "abc".substring(2, 9) } catch (e: IndexOutOfBoundsException) { println(e.message) }
  try { cast("s") } catch (e: ClassCastException) { println(e.message) }
  try { panic("oh no") } catch (e: PanicException) { println(e) ; println(e.stackTrace) }
  try { div(1, 0) } catch (e: Exception) { println(e) }
}
)");
  CHECK(contains(out,
                 "division by zero\ndivision by zero\nnull reference in 'nonnull'\nNPE true\n"
                 "array index 7 out of bounds for length 3\narray index -1 out of bounds for length 3\n"
                 "negative array length -5\nindex 0 out of bounds for length 0\n"
                 "range [2, 9) out of bounds for length 3\ncannot cast String to Node\nPanicException: oh no\n"));
  CHECK(contains(out, "  at [std]panic (block 'entry')\n  at main (block 'try."));
  CHECK(contains(out, "\nArithmeticException: division by zero\n"));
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

TEST(exceptions_from_global_initializers_and_to_string) {
  CHECK_EQ(exceptions_output(R"(import kit.core.*;
fun zero(): Int = 0
val seed: Int = 10 / zero()
class Loud { override fun toString(): String { panic("toString failed") } }
fun main() {
  try { println(seed) } catch (e: ArithmeticException) { println(e.message) }
  try { println("${Loud()}") } catch (e: PanicException) { println(e.message) }
}
)"),
           std::string("division by zero\ntoString failed\n"));
}

TEST(exceptions_try_bang_throws_the_error) {
  CHECK_EQ(exceptions_output(R"(import kit.core.*;
error object Missing
error class Timeout(val ms: Int)
error set NetError = { Missing, Timeout }
fun get(k: Int): NetError!Int {
  if (k == 1) return Missing
  if (k == 2) return Timeout(250)
  return k
}
fun name(k: Int): String {
  try {
    return "ok ${try! get(k)}"
  } catch (e: UnhandledErrorException) {
    return when (val error = e.error) {
      is Timeout -> "timeout ${error.ms}"
      is Missing -> "notfound"
      else -> "?"
    } + " [${e.message}]"
  }
}
fun main() {
  for (k in 0 until 3) println(name(k))
}
)"),
           std::string("ok 0\nnotfound [unhandled error]\ntimeout 250 [unhandled error]\n"));
}

TEST(exceptions_and_error_values_work_in_one_function) {
  CHECK_EQ(exceptions_output(program(R"(
error object Bad
fun checkValue(k: Int): !Int {
  if (k == 0) return Bad
  return raise(k)
}
fun both(k: Int): !Int {
  try {
    val v = try checkValue(k)
    return v
  } catch (e: Missing) {
    return Bad
  }
}
fun show(k: Int): String {
  try {
    val v = try both(k) catch { else -> return "error $k" }
    return "value $v"
  } catch (e: AppException) {
    return "exception ${e.message}"
  }
}
fun main() {
  for (k in 0 until 3) println(show(k))
  println(try { try! both(1) } catch (e: UnhandledErrorException) { -7 })
  println(try? both(0) == null)
  println(try? both(4) == null)
  println(try? both(4) ?: -1)
}
)")),
           std::string("error 0\nerror 1\nexception app\n-7\ntrue\nfalse\n40\n"));
}

TEST(exceptions_uncaught_report_their_class_and_trace) {
  std::string err = runtime_error(program("fun main() { through(1) }"));
  CHECK(contains(err, "uncaught exception Missing: missing\n  at raise (block 'then."));
  CHECK(contains(err, "  at through (block 'entry')\n  at main (block 'entry')"));
  // Rethrown: still where it was first thrown.
  err = runtime_error(program("fun main() { try { through(2) } catch (e: AppException) { throw e } }"));
  CHECK(contains(err, "uncaught exception AppError: app\n  at raise "));
  CHECK(contains(runtime_error("import kit.core.*; fun main() { throw IllegalStateException(\"\") }"), "uncaught exception IllegalStateException\n  at main"));
  // A fault nothing catches is reported as the fault, inside a `try` for others too.
  err = runtime_error(R"(import kit.core.*;
fun main() {
  try { val a = Array<Int>(1) { 0 }; println(a[3]) } catch (e: NullPointerException) { println("no") }
}
)");
  CHECK(contains(err, "array index 3 out of bounds for length 1"));
  CHECK(err.find("uncaught exception") == std::string::npos);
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
