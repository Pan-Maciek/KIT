// Error values (docs/design/errors.md §2): `error object`, `error class` and
// `error set` declarations, fallible functions, `try` / `catch`, and errors as
// ordinary values.

#include "support.h"

namespace {

// The output of `main`, which must be the same when every allocation collects.
std::string errors_output(std::string_view src) {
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
error object Missing
error object Denied
error class Timeout(val ms: Int)
error set FsError = { Missing, Denied }
error set NetError = { FsError, Timeout }

fun read(k: Int): FsError!Int {
  if (k == 1) return Missing
  if (k == 2) return Denied
  return k * 10
}

fun net(k: Int): NetError!Int {
  if (k == 3) return Timeout(250)
  return try read(k)
}

fun name(e: NetError): String = when (e) {
  is Timeout -> "timeout ${e.ms}"
  is Missing -> "notfound"
  is Denied -> "denied"
}
)";

std::string program(std::string_view rest) { return std::string(kDecls) + std::string(rest); }

bool rejects(std::string_view rest, std::string_view message) { return contains(compile_err(program(rest)), message); }

}  // namespace

TEST(errors_objects_are_singletons_and_classes_carry_payloads) {
  CHECK_EQ(errors_output(program(R"(
fun same(e: NetError): Boolean = e === Missing
fun main() {
  println(same(Missing))
  val a = try read(1) catch { else -> return println(ex === Missing) }
}
)")),
           std::string("true\ntrue\n"));
  CHECK_EQ(errors_output(program(R"(
error class Bad(val name: String, val code: Long)
fun checkValue(): !Unit { return Bad("zero", 7L) }
fun main() {
  println(Denied === Denied)
  println(Timeout(1) === Timeout(1))
  try checkValue() catch { is Bad -> println(ex.name + " " + ex.code.toString()) }
  println(Missing)
}
)")),
           std::string("true\nfalse\nzero 7\nMissing\n"));
}

TEST(errors_catch_branches_narrow_ex) {
  CHECK_EQ(errors_output(program(R"(
fun describe(k: Int): String {
  val v = try net(k) catch {
    is Timeout -> return "t " + ex.ms.toString()
    is FsError -> return "io " + name(ex)
  }
  return "ok " + v.toString()
}
fun main() {
  for (k in 0..<4) println(describe(k))
}
)")),
           std::string("ok 0\nio notfound\nio denied\nt 250\n"));
  CHECK_EQ(errors_output(program(R"(
fun main() {
  var s = 0
  for (i in 0..<9) {
    val v = try net(if (i == 1) 1 else i) catch {
      is Missing -> continue
      is Timeout -> ex.ms
      is Error -> break
    }
    s += v
  }
  println(s)
  try read(1) catch { else -> println("caught") }
}
)")),
           std::string("0\ncaught\n"));
}

TEST(errors_are_ordinary_values) {
  CHECK_EQ(errors_output(program(R"(
class Holder(var last: NetError?)
fun show(e: FsError): String = when (e) {
  Missing -> "nf"
  Denied -> "de"
}
fun main() {
  val e: FsError = Missing
  val wide: NetError = e
  val root: Error = wide
  println(name(wide))
  println(show(e))
  println(e == Denied)
  val list = ArrayList<FsError>()
  list.add(Missing)
  list.add(Denied)
  for (x in list) println(name(x))
  val h = Holder(null)
  println(h.last == null)
  h.last = Timeout(4)
  val last = h.last
  if (last is Timeout) println(last.ms)
  println(root is FsError)
  println(root is Timeout)
  val any: Any = Timeout(1)
  println(any is NetError)
  println(any is FsError)
  println(any is Error)
}
)")),
           std::string("notfound\nnf\nfalse\nnotfound\ndenied\ntrue\n4\ntrue\nfalse\ntrue\nfalse\ntrue\n"));
}

TEST(errors_nested_sets_flatten_and_widen) {
  CHECK_EQ(errors_output(program(R"(
error object Busy
error set Deep = { NetError, FsError, Busy, Missing }
fun deep(k: Int): Deep!Int {
  if (k == 9) return Busy
  return try net(k)
}
fun show(k: Int): String {
  val v = try deep(k) catch {
    is NetError -> return name(ex)
    is Busy -> return "busy"
  }
  return v.toString()
}
fun main() {
  for (k in 0..<4) println(show(k))
  println(try deep(9) catch { is FsError -> -1
    else -> -2 })
}
)")),
           std::string("0\nnotfound\ndenied\ntimeout 250\n-2\n"));
}

TEST(errors_try_forms) {
  CHECK_EQ(errors_output(program(R"(
fun maybe(k: Int): FsError!String? {
  if (k == 0) return null
  if (k == 1) return Missing
  return "s$k"
}
fun twice(k: Int): FsError!Int {
  val a = try read(k)
  return a + try read(k)
}
class P(val a: Int)
fun make(k: Int): FsError!P = if (k > 0) P(k) else { return Denied }
fun main() {
  println(try? read(1) ?: -1)
  println(try? read(5) ?: -1)
  println(try? maybe(0) ?: "none")
  println(try? maybe(1) ?: "none")
  println(try? maybe(2) ?: "none")
  println(try! read(7))
  println((try! maybe(3))!!)
  println(try? twice(4) ?: -1)
  println(try? twice(2) ?: -1)
  println((try! make(3)).a)
  println((try? make(0))?.a ?: -1)
  println(try? read(1) ?: try? read(4) ?: 0)
  println("v=${try! read(1 + 2)}")
}
)")),
           std::string("-1\n50\nnone\nnone\ns2\n70\ns3\n80\n-1\n3\n-1\n40\nv=30\n"));
}

TEST(errors_try_bang_traps) {
  CHECK(contains(runtime_error(program("fun main() { println(try! read(1)) }")), "unhandled error"));
}

TEST(errors_fallible_main) {
  CHECK_EQ(errors_output(program("fun main(): !Unit { println(try read(2 - 2)) }")), std::string("0\n"));
  CHECK(contains(runtime_error(program("fun main(): Error!Unit { println(try read(1)) }")), "unhandled error"));
  CHECK(contains(runtime_error(program("fun main(): FsError!Unit { return Denied }")), "unhandled error"));
}

TEST(errors_inferred_sets) {
  CHECK_EQ(errors_output(program(R"(
fun helper(k: Int): !Int = try net(k)
fun even(n: Int): !Boolean {
  if (n == 100) return Missing
  if (n == 0) return true
  return try odd(n - 1)
}
fun odd(n: Int): !Boolean {
  if (n == 51) return Timeout(n)
  if (n == 0) return false
  return try even(n - 1)
}
class C {
  fun ping(k: Int): !Int {
    if (k == 0) return Timeout(1)
    return try pong(k - 1)
  }
  fun pong(k: Int): !Int {
    if (k == 0) return Denied
    return try ping(k - 1)
  }
}
fun <T> get(x: T, fail: Boolean): !T {
  if (fail) return Missing
  return x
}
fun pick(k: Int): !Int = if (k > 0) k else { return if (k == 0) Missing else Denied }
fun none(): !Int = 4
fun alsoNone(): Int = none() + try none()
fun main() {
  for (k in 0..<4) {
    val v = try helper(k) catch {
      is NetError -> -1
    }
    println(v)
  }
  println(try? even(10) ?: false)
  val r = try even(120) catch {
    is Missing -> false
    is Timeout -> ex.ms == 51
  }
  println(r)
  println(try? C().ping(3) ?: -5)
  println(try? get(1, false) ?: -1)
  println(try? get(2, true) ?: -1)
  println(try! get("z", false))
  println(try pick(0) catch { is FsError -> if (ex === Missing) -1 else -2 })
  println(alsoNone())
}
)")),
           std::string("0\n-1\n-1\n-1\ntrue\nfalse\n-5\n1\n-1\nz\n-1\n8\n"));
}

TEST(errors_virtual_interface_and_function_values) {
  CHECK_EQ(errors_output(program(R"(
trait Source {
  fun load(k: Int): FsError!Int
  fun safe(k: Int): FsError!Int = try load(k)
}
class Good : Source { override fun load(k: Int): FsError!Int = k }
class Lazy : Source { override fun load(k: Int): !Int = Missing }
trait Base { fun f(k: Int): FsError!Int }
class Derived : Base { override fun f(k: Int): FsError!Int = try read(k) }
trait Box<T> { val v: T; fun get(): Missing!T = v }
class Empty : Box<Int> { override val v: Int = 3; override fun get(): Missing!Int { return Missing } }
class StrBox : Box<String> { override val v: String = "k" }
fun apply(f: (Int) -> FsError!Int, x: Int): NetError!Int = try f(x)
fun main() {
  val sources = ArrayList<Source>()
  sources.add(Good())
  sources.add(Lazy())
  for (s in sources) println(try? s.safe(9) ?: -9)
  val b: Base = Derived()
  println(try? b.f(1) ?: -1)
  println(try! b.f(4))
  val boxed: Box<Int> = Empty()
  println(try? boxed.get() ?: -1)
  println(try! StrBox().get())
  println(try! apply({ x -> try read(x) }, 6))
  println(try? apply({ x -> try read(x) }, 2) ?: -2)
  var base = 100
  val g: (Int) -> FsError!Int = { x -> base + try read(x) }
  println(try? g(3) ?: 0)
}
)")),
           std::string("9\n-9\n-1\n40\n-1\nk\n60\n-2\n130\n"));
}

TEST(errors_struct_and_optional_results) {
  CHECK_EQ(errors_output(program(R"(
struct Point(val x: Int, val label: String)
fun point(k: Int): FsError!Point {
  if (k < 0) return Denied
  return Point(k, "p$k")
}
fun move(k: Int): FsError!Point {
  val p = try point(k)
  return Point(p.x + 1, p.label)
}
fun opt(k: Int): FsError!Int? {
  if (k == 0) return null
  if (k == 1) return Missing
  return k
}
fun main() {
  val p = try! move(3)
  println(p.x.toString() + p.label)
  println((try? move(-1))?.x ?: -1)
  for (k in 0..<3) {
    val o = try? opt(k)
    if (o != null) println(o + 1) else println("null")
  }
}
)")),
           std::string("4p3\n-1\nnull\nnull\n3\n"));
}

// An error-typed value of a function whose success type is an error type goes
// out on the error channel only if it is not a success.
TEST(errors_as_success_values) {
  CHECK_EQ(errors_output(program(R"(
fun pick(k: Int): NetError!Missing {
  if (k == 0) return Denied
  return Missing
}
fun any(k: Int): Missing!Any {
  if (k == 0) return Missing
  return "any"
}
fun main() {
  println(try! pick(1) === Missing)
  println((try? pick(0)) == null)
  println((try? any(0)) == null)
  println(try! any(1))
}
)")),
           std::string("true\ntrue\ntrue\nany\n"));
}

TEST(errors_across_files) {
  CHECK_EQ(run_files_int({{"a.k", "error object Gone\nerror set Fail = { Gone }\nfun f(k: Int): !Int = if (k > 0) k else try g()\n"
                                  "fun g(): Fail!Int = Gone\n"},
                          {"b.k", "fun main(): Int = try f(0) catch { is Gone -> 7 }\n"}}),
           7);
}

TEST(errors_missing_try_is_an_error) {
  CHECK(rejects("fun main() { val x = read(1) }", "'read' can fail; handle the error with 'try'"));
  CHECK(rejects("fun main() { println(\"${read(1)}\") }", "'read' can fail"));
  CHECK(rejects("val g = read(1)\nfun main() {}", "'read' can fail"));
  CHECK(rejects("fun main() { val f: (Int) -> FsError!Int = { k -> k }\n val x = f(1) }",
                "this function value can fail"));
  CHECK(rejects("class C { var p: Int = 0 }\nfun main() { C().p = read(1) }", "'read' can fail"));
}

TEST(errors_try_needs_a_fallible_context_and_call) {
  CHECK(rejects("fun main() { val x = try read(1) }", "'try' cannot propagate an error out of 'main'"));
  CHECK(rejects("fun main() { val f: (Int) -> Int = { k -> try read(k) } }",
                "'try' cannot propagate an error out of this lambda"));
  CHECK(rejects("class C { val x = try read(1) }\nfun main() {}", "'try' cannot propagate"));
  CHECK(rejects("fun main() { val y = 1\n val x = try? y }", "'try' must be applied to a call"));
  CHECK(rejects("fun g(): Int = 1\nfun main() { val x = try? g() }", "'try' needs a call that can fail"));
  CHECK(rejects("fun main() { try { } }", "needs at least one 'catch (e: SomeException)' clause"));
}

TEST(errors_catch_and_when_are_exhaustive) {
  CHECK(rejects("fun main() { val x = try read(1) catch { is Missing -> 1 } }", "'catch' does not handle Denied"));
  CHECK(rejects("fun main() { val x = try net(1) catch { is FsError -> 1 } }", "'catch' does not handle Timeout"));
  CHECK(rejects("fun f(e: FsError): Int = when (e) { is Missing -> 1 }\nfun main() {}", "must be exhaustive"));
  CHECK(rejects("fun main() { val x = try read(1) catch { is Int -> 1\n else -> 2 } }",
                "'catch' branches test error types, not Int"));
  CHECK(rejects("fun main() { val x = try read(1) catch { is Timeout -> 1\n else -> 2 } }",
                "Timeout is not in the error set of this call"));
  CHECK(rejects("fun main() { val x: Int = try read(1) catch { else -> \"a\" } }", "type mismatch"));
}

// What `catch` cannot tell the errors of gets one diagnostic.
TEST(errors_catch_on_an_infallible_call) {
  auto err = compile_err("import kit.core.*; fun f(): !Int = 1\nfun main() { val x = try f() catch { is Error -> 2 } }");
  CHECK(contains(err, "'catch' needs a call that can fail, and 'f' cannot"));
  CHECK_EQ(count_of(err, "error:"), 1u);
}

TEST(errors_declarations_are_checked) {
  CHECK(rejects("class X : Error()\nfun main() {}", "cannot inherit from error type 'kit.core.Error'"));
  CHECK(rejects("class X : Missing\nfun main() {}", "cannot inherit from error type 'Missing'"));
  CHECK(rejects("error class X(val a: Int) : Error\nfun main() {}", "errors cannot implement traits"));
  CHECK(rejects("error object X : Error\nfun main() {}", "errors cannot implement traits"));
  CHECK(rejects("open error class X(val a: Int)\nfun main() {}", "'open' is not supported"));
  CHECK(rejects("error set A = { B }\nerror set B = { A, Missing }\nfun main() {}", "error set 'A' refers to itself"));
  CHECK(rejects("error set A = { Int }\nfun main() {}", "'Int' is not an error type"));
  CHECK(rejects("error set A = { }\nfun main() {}", "at least one member"));
  CHECK(rejects("fun main() { val x = Missing() }", "'Missing' is an error object"));
  CHECK(rejects("fun main() { val a: Any = 1\n val x = a as? FsError }", "cannot cast to an error set"));
  CHECK(rejects("operator fun Int.plus(o: Int): !Int = 1\nfun main() {}", "expected"));
  CHECK(rejects("@Test\nfun t(): !Unit {}\nfun main() {}", "a '@Test' function cannot be fallible"));
}

TEST(errors_sets_of_returns_and_overrides_are_checked) {
  CHECK(rejects("fun f(): Missing!Int = Denied\nfun main() {}", "cannot return Denied"));
  CHECK(rejects("fun f(): Missing!Int = try read(1)\nfun main() {}", "'try' can propagate Denied"));
  CHECK(rejects("fun g(k: Int): !Int = try read(k)\nfun f(): Missing!Int = try g(1)\nfun main() {}",
                "can propagate Denied"));
  CHECK(rejects("trait S { fun f(): Missing!Int }\nclass C : S { override fun f(): FsError!Int = 1 }\nfun main() {}",
                "can fail with Denied"));
  CHECK(rejects("trait S { fun f(): Missing!Int }\nclass C : S { override fun f(): !Int = Denied }\nfun main() {}",
                "can fail with Denied"));
  CHECK(rejects("trait S { fun f(): Int }\nclass C : S { override fun f(): FsError!Int = 1 }\nfun main() {}",
                "which cannot fail"));
  CHECK(rejects("trait B { fun f(): FsError!Int = 1 }\nclass D : B { override fun f(): Int = 7 }\nfun main() {}",
                "it must be fallible too"));
  CHECK(rejects("trait B { fun f(): Int = 7 }\ntrait I { fun f(): FsError!Int }\nclass D : B, I\nfun main() {}",
                "it must be fallible too"));
  CHECK(rejects("trait S { fun f(): !Int }\nfun main() {}", "cannot infer its errors"));
  CHECK(rejects("fun run(f: () -> !Int) {}\nfun main() {}", "needs a declared error set"));
  CHECK(rejects("fun a(k: Int): !Int { val x = try a(k) catch { else -> 1 }\n return x }\nfun main() {}",
                "inside the recursion that infers them"));
}
