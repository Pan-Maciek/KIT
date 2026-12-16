// Error-set polymorphism (docs/design/errors.md §2.4): `error E` type
// parameters, `{}` and the collapse of `{}!T` to `T`, inferring E from lambdas
// and function values, and `Result<T, E>`.

#include "support.h"

namespace {

// The output of `main`, which must be the same when every allocation collects.
std::string poly_output(std::string_view src) {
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

constexpr std::string_view kDecls = R"(import kit.collection.*; import kit.core.*; import kit.io.*; import kit.text.*;
error object Missing
error object Denied
error class Timeout(val ms: Int)
error set FsError = { Missing, Denied }

fun read(k: Int): FsError!Int {
  if (k == 1) return Missing
  if (k == 2) return Denied
  return k * 10
}

fun list(a: Int, b: Int): ArrayList<Int> {
  val xs = ArrayList<Int>()
  xs.add(a)
  xs.add(b)
  return xs
}

fun show(xs: List<Int>): String {
  var s = ""
  for (i in 0 until xs.size()) s = s + " " + xs.get(i).toString()
  return s
}

fun show(xs: List<String>): String {
  var s = ""
  for (i in 0 until xs.size()) s = s + " " + xs.get(i)
  return s
}

fun name(e: FsError): String = when (e) {
  is Missing -> "notfound"
  is Denied -> "denied"
}
)";

constexpr std::string_view kHigherOrder = R"(
fun <T, R, error E = {}> map(xs: ArrayList<T>, f: (T) -> E!R): E!List<R> {
  val out = ArrayList<R>()
  for (i in 0 until xs.size()) out.add(try f(xs.get(i)))
  return out
}

fun <T, error E = {}> filter(xs: ArrayList<T>, f: (T) -> E!Boolean): E!List<T> {
  val out = ArrayList<T>()
  for (i in 0 until xs.size()) {
    val x = xs.get(i)
    if (try f(x)) out.add(x)
  }
  return out
}

fun <T, error E = {}> each(xs: ArrayList<T>, f: (T) -> E!Unit): E!Unit {
  for (i in 0 until xs.size()) try f(xs.get(i))
}

fun <T, R, error E = {}> fold(xs: ArrayList<T>, initial: R, f: (R, T) -> E!R): E!R {
  var acc = initial
  for (i in 0 until xs.size()) acc = try f(acc, xs.get(i))
  return acc
}
)";

// The shape of std's List: generic interface defaults, one of them overridden.
constexpr std::string_view kList = R"(
trait MyList<T> {
  fun size(): Int
  fun get(i: Int): T

  fun <R, error E = {}> map(f: (T) -> E!R): E!List<R> {
    val out = ArrayList<R>()
    for (i in 0 until size()) out.add(try f(get(i)))
    return out
  }
  fun <error E = {}> filter(f: (T) -> E!Boolean): E!List<T> {
    val out = ArrayList<T>()
    for (i in 0 until size()) {
      val x = get(i)
      if (try f(x)) out.add(x)
    }
    return out
  }
  fun <error E = {}> forEach(f: (T) -> E!Unit): E!Unit {
    for (i in 0 until size()) try f(get(i))
  }
  fun <R, error E = {}> fold(initial: R, f: (R, T) -> E!R): E!R {
    var acc = initial
    for (i in 0 until size()) acc = try f(acc, get(i))
    return acc
  }
}

class Two(val a: Int, val b: Int) : MyList<Int> {
  override fun size(): Int = 2
  override fun get(i: Int): Int = if (i == 0) a else b
}

class Doubled(val a: Int, val b: Int) : MyList<Int> {
  override fun size(): Int = 2
  override fun get(i: Int): Int = if (i == 0) a else b
  override fun <R, error E = {}> map(f: (Int) -> E!R): E!List<R> {
    val out = ArrayList<R>()
    out.add(try f(a * 2))
    out.add(try f(b * 2))
    return out
  }
}
)";

std::string program(std::string_view rest) { return std::string(kDecls) + std::string(rest); }

std::string higher(std::string_view rest) {
  return std::string(kDecls) + std::string(kHigherOrder) + std::string(rest);
}

bool rejects(std::string_view rest, std::string_view message) { return contains(compile_err(higher(rest)), message); }

}  // namespace

TEST(errors_poly_functions_that_cannot_fail_need_no_try) {
  CHECK_EQ(poly_output(higher(R"(
fun main() {
  println(show(map(list(3, 4)) { it * 2 }))
  println(show(filter(list(3, 4)) { it > 3 }))
  each(list(3, 4)) { println(it) }
  println(fold(list(3, 4), 0) { a, x -> a + x })
  val twice: (Int) -> Int = { it * 2 }
  println(show(map(list(5, 6), twice)))
  val big: (Int) -> Boolean = { it > 5 }
  println(show(filter(list(5, 6), big)))
  val print: (Int) -> Unit = { println(it + 1) }
  each(list(5, 6), print)
  val add: (Int, Int) -> Int = { a, x -> a * 10 + x }
  println(fold(list(5, 6), 0, add))
}
)")),
           std::string(" 6 8\n 4\n3\n4\n7\n 10 12\n 6\n6\n7\n56\n"));
}

TEST(errors_poly_functions_fail_with_the_errors_of_the_lambda) {
  CHECK_EQ(poly_output(higher(R"(
fun doubled(xs: ArrayList<Int>): FsError!List<Int> = try map(xs) { try read(it) }
fun report(k: Int) {
  val xs = try doubled(list(3, k)) catch {
    is Missing -> return println("notfound")
    is Denied -> return println("denied")
  }
  println(show(xs))
}
fun main() {
  report(4)
  report(1)
  report(2)
  println(show(try filter(list(3, 4)) { try read(it) > 30 } catch { else -> return println(name(ex)) }))
  try filter(list(3, 2)) { try read(it) > 30 } catch { else -> println(name(ex)) }
  try each(list(3, 1)) { println(try read(it)) } catch { else -> println(name(ex)) }
  println(try fold(list(3, 4), 0L) { a, x -> a + (try read(x)).toLong() } catch { else -> -1L })
  println(try fold(list(3, 1), 0) { a, x -> a + (try read(x)) } catch { is Missing -> -1; is Denied -> -2 })
  // A stored function that can fail.
  val rd: (Int) -> FsError!Int = { try read(it) }
  println(show(try map(list(3, 4), rd) catch { else -> return }))
  try map(list(2, 4), rd) catch { else -> println(name(ex)) }
  // `try?` and `try!`.
  println(try? map(list(1, 4), rd))
  println(show(try! map(list(5, 6), rd)))
  // A lambda that returns an error itself.
  val r = try map(list(1, 500)) { x -> if (x > 100) return Timeout(x); x } catch {
    is Timeout -> return println(ex.ms)
  }
  println(show(r))
}
)")),
           std::string(" 30 40\nnotfound\ndenied\n 4\ndenied\n30\nnotfound\n70\n-1\n 30 40\ndenied\nnull\n 50 60\n500\n"));
}

TEST(errors_poly_interface_defaults_and_overrides) {
  CHECK_EQ(poly_output(program(std::string(kList) + R"(
fun use(l: MyList<Int>) {
  println(show(l.map { it + 1 }))
  println(show(l.filter { it > 3 }))
  l.forEach { println(it) }
  println(l.fold(0) { a, x -> a + x })

  val got = try l.map { try read(it) } catch { else -> return println(name(ex)) }
  println(show(got))
  println(show(try l.filter { try read(it) > 30 } catch { else -> return println(name(ex)) }))
  try l.forEach { println(try read(it)) } catch { else -> println(name(ex)) }
  println(try l.fold(0) { a, x -> a + (try read(x)) } catch { else -> -1 })

  val pure: (Int) -> Int = { it * 100 }
  println(show(l.map(pure)))
  val fails: (Int) -> FsError!Int = { try read(it) }
  println(show(try l.map(fails) catch { else -> return println(name(ex)) }))
}
fun main() {
  use(Two(3, 4))
  use(Two(3, 1))
  use(Doubled(3, 4))
  val d = Doubled(2, 3)
  println(show(d.map { it }))
  println(show(try d.map { try read(it) } catch { else -> return }))
}
)")),
           std::string(" 4 5\n 4\n3\n4\n7\n 30 40\n 4\n30\n40\n70\n 300 400\n 30 40\n"
                       " 4 2\n\n3\n1\n4\nnotfound\n"
                       " 7 9\n 4\n3\n4\n7\n 60 80\n 4\n30\n40\n70\n 600 800\n 60 80\n"
                       " 4 6\n 40 60\n"));
}

TEST(errors_poly_several_parameters_form_a_union) {
  CHECK_EQ(poly_output(program(R"(
fun <A, B, C, error E1 = {}, error E2 = {}> pipe(x: A, f: (A) -> E1!B, g: (B) -> E2!C): { E1, E2 }!C =
  try g(try f(x))
fun <A, B, C, D, error E1 = {}, error E2 = {}, error E3 = {}> pipe3(
  x: A, f: (A) -> E1!B, g: (B) -> E2!C, h: (C) -> E3!D
): { E1, E2, E3 }!D = try pipe(try pipe(x, f, g), { it }, h)
fun <error E = {}> timed(f: () -> E!Int): { E, Timeout }!Int {
  val v = try f()
  if (v > 100) return Timeout(v)
  return v
}
// The rest of a set goes to the parameter.
fun <error E = {}> retried(f: () -> { E, Timeout }!Int): E!Int =
  try f() catch {
    is Timeout -> -ex.ms
    is Missing -> -7
    else -> 0
  }
fun <error E = {}> both(a: () -> E!Int, b: () -> E!Int): E!Int = (try a()) + (try b())

fun run(k: Int): Int = try pipe(k, { try read(it) }, { if (it > 30) return Timeout(it); it }) catch {
  is Missing -> -1
  is Denied -> -2
  is Timeout -> -ex.ms
}
fun main() {
  println(pipe(2, { it + 1 }, { it.toString() + "!" }))
  println(run(1))
  println(run(3))
  println(run(4))
  println(pipe3(1, { it + 1 }, { it + 2 }, { it + 3 }))
  println(try pipe3(3, { try read(it) }, { it + 2 }, { x -> if (x > 0) return Timeout(x); x }) catch {
    is Timeout -> -ex.ms
    else -> 0
  })
  println(try timed { 5 } catch { is Timeout -> -1 })
  println(try timed { 500 } catch { is Timeout -> -ex.ms })
  println(try timed { try read(2) } catch { is Timeout -> -1; is Missing -> -2; is Denied -> -3 })
  println(retried { 3 })
  println(retried { if (true) return Timeout(9); 1 })
  println(both({ 1 }, { 2 }))
  println(try both({ try read(1) }, { 2 }) catch { else -> -1 })
  println(try both({ 1 }, { try read(2) }) catch { is Missing -> -1; is Denied -> -2 })
}
)")),
           std::string("3!\n-1\n30\n-40\n7\n-32\n5\n-500\n-3\n3\n-9\n3\n-1\n-2\n"));
}

TEST(errors_poly_bodies_pass_their_functions_on) {
  CHECK_EQ(poly_output(higher(R"(
fun <T, R, error E = {}> direct(xs: ArrayList<T>, f: (T) -> E!R): E!List<R> = try map(xs, f)
fun <T, R, error E = {}> wrapped(xs: ArrayList<T>, f: (T) -> E!R): E!List<R> =
  try map(xs) { try f(it) }
fun <error E> onError(f: () -> E!Unit, g: (E) -> Unit) {
  try f() catch { else -> g(ex) }
}
fun <error E = {}> pass(f: () -> E!Int): E!Int {
  return try f() catch { else -> return ex }
}
fun slow(k: Int): Timeout!Int { if (k > 0) return Timeout(k); return 0 }
fun main() {
  println(show(direct(list(1, 2)) { it + 1 }))
  println(show(try direct(list(3, 4)) { try read(it) } catch { else -> return }))
  println(show(wrapped(list(1, 2)) { it * 3 }))
  try wrapped(list(1, 4)) { try read(it) } catch { else -> println(name(ex)) }
  onError({ try slow(3) }) { println(it.ms) }
  println(pass { 4 })
  println(try pass { try slow(5) } catch { else -> -ex.ms })
}
)")),
           std::string(" 2 3\n 30 40\n 3 6\nnotfound\n3\n4\n-5\n"));
}

TEST(errors_poly_explicit_type_arguments) {
  CHECK_EQ(poly_output(higher(R"(
fun <error E = {}> f(g: () -> E!Int): E!Int = try g()
fun main() {
  println(show(map<Int, Int, {}>(list(1, 2)) { it }))
  println(show(map<Int, String>(list(1, 2)) { (it + 1).toString() }))
  println(show(try map<Int, String, FsError>(list(3, 4)) { (try read(it)).toString() } catch { else -> return }))
  try map<Int, Int>(list(1, 4)) { try read(it) } catch { else -> println(name(ex)) }
  println(f<{}> { 6 })
  println(try f<Missing> { 7 } catch { is Missing -> -1 })
  println(try f<{ Missing, Timeout }> { try f<Missing> { 8 } } catch { else -> -1 })
}
)")),
           std::string(" 1 2\n 2 3\n 30 40\nnotfound\n6\n7\n8\n"));
}

TEST(errors_poly_function_values_differ_only_in_the_error_channel) {
  CHECK_EQ(poly_output(program(R"(
fun small(k: Int): Missing!String { if (k > 0) return Missing; return "ok" }
fun wide(f: (Int) -> FsError!String, k: Int): String = try f(k) catch { is Missing -> "nf"; is Denied -> "dn" }
fun <error E = {}> run(f: () -> E!Int): E!Int = try f()
fun <error E = {}> keep(f: () -> E!Int): () -> E!Int = f
fun source(): () -> Int = { 9 }
fun main() {
  val s: (Int) -> Missing!String = { try small(it) }
  println(wide(s, 0))
  println(wide(s, 1))
  val pure: (Int) -> String = { "pure" + it.toString() }
  println(wide(pure, 1))
  val widened: (Int) -> FsError!String = pure
  println(try widened(2) catch { else -> "?" })
  var maybe: ((Int) -> String)? = pure
  val some: ((Int) -> FsError!String)? = maybe
  println(try some!!(3) catch { else -> "?" })
  maybe = null
  val none: ((Int) -> FsError!String)? = maybe
  println(none == null)
  val g: () -> Int = keep { 7 }
  println(g())
  println(keep { 6 }())
  println(try keep { try read(1) }() catch { else -> -1 })
  println(run(source()))
  println(run(keep(source())))
}
)")),
           std::string("ok\nnf\npure1\npure2\npure3\ntrue\n7\n6\n-1\n9\n9\n"));
}

constexpr std::string_view kPoint = R"(
struct Point(val x: Int, val y: Int)
)";

TEST(errors_poly_result_struct) {
  CHECK_EQ(poly_output(program(std::string(kPoint) + R"(
fun text(k: Int): FsError!String = "s" + (try read(k)).toString()
fun main() {
  val ok = resultOf { 42 }
  println(ok.unwrap())
  println(ok.isOk())
  val bad = resultOf { try read(1) }
  println(bad.isOk())
  println(try bad.unwrap() catch { is Missing -> -1; is Denied -> -2 })
  println(try resultOf { try text(3) }.unwrap() catch { else -> "no" })
  println(try resultOf { try text(2) }.unwrap() catch { else -> name(ex) })
  println(resultOf { 5L }.unwrap() + 1L)
  println((try resultOf { Point(1, try read(3)) }.unwrap() catch { else -> Point(0, -1) }).y)
  println(resultOf { Point(7, 8) }.unwrap().x)
  val written: Result<Int, FsError> = resultOk(3)
  println(try written.unwrap() catch { else -> 0 })
  val all = ArrayList<Result<Int, FsError>>()
  for (i in 0 until 4) all.add(resultOf { try read(i) })
  var sum = 0
  for (i in 0 until 4) sum = sum + (try all.get(i).unwrap() catch { else -> 1000 })
  println(sum)
}
)")),
           std::string("42\ntrue\nfalse\n-1\ns30\ndenied\n6\n30\n7\n3\n2030\n"));
}

// An error argument of one error: what is stored as `Error` reads back as it.
TEST(errors_poly_values_of_one_error_keep_its_members) {
  CHECK_EQ(poly_output(program(R"(
class Holder<error E>(var e: E?) {
  fun get(): E? = e
  fun put(x: E) { e = x }
}
fun <error E> or(e: E?, other: E): E = e ?: other
fun slow(k: Int): Timeout!Int { if (k > 0) return Timeout(k); return 0 }
fun main() {
  val r = resultOf { try slow(5) }
  println(r.errorOrNull()!!.ms)
  println(r.errorOrNull()?.ms)
  val t: Timeout? = r.errorOrNull()
  println(t!!.ms)
  println(resultOf { try slow(0) }.errorOrNull() == null)
  val h = Holder<Timeout>(null)
  println(h.get() == null)
  h.put(Timeout(8))
  println(h.get()!!.ms)
  h.e = Timeout(9)
  val e = h.e
  if (e != null) println(e.ms)
  println(or(h.get(), Timeout(1)).ms)
}
)")),
           std::string("5\n5\n5\ntrue\ntrue\n8\n9\n9\n"));
}

// `T` itself nullable: a success that is null is not an error.
TEST(errors_poly_result_classes_with_nullable_values) {
  CHECK_EQ(poly_output(program(R"(
sealed trait Res<T, error E>
class Good<T, error E>(val value: T) : Res<T, E>
class Bad<T, error E>(val err: E) : Res<T, E>
fun <T, error E = {}> wrap(f: () -> E!T): Res<T, E> {
  val v = try f() catch { else -> return Bad<T, E>(ex) }
  return Good<T, E>(v)
}
fun <T, error E> unpack(r: Res<T, E>): E!T {
  if (r is Good) return r.value
  return (r as Bad<T, E>).err
}
fun get(r: Res<String?, FsError>): String? = try unpack(r) catch { is Missing -> "nf"; is Denied -> "dn" }
fun text(k: Int): FsError!String = "s" + (try read(k)).toString()
fun main() {
  println(get(wrap<String?, FsError> { if (false) try text(1) else null }) ?: "null value")
  println(get(wrap { try text(2) }) ?: "null value")
  println(get(wrap { try text(3) }))
  val n = wrap<String?, FsError> { try text(1) }
  if (n is Bad<String?, FsError>) println(n.err == Missing)
  when (n) {
    is Good -> println("good")
    is Bad -> println("bad")
  }
}
)")),
           std::string("null value\ndn\ns30\ntrue\nbad\n"));
}

TEST(errors_poly_classes_and_interfaces_with_error_parameters) {
  CHECK_EQ(poly_output(program(R"(
trait Source<T, error E> { fun next(): E!T }
class Const<T>(val v: T) : Source<T, {}> { override fun next(): T = v }
class Read(val k: Int) : Source<Int, FsError> { override fun next(): FsError!Int = try read(k) }
class Wrap<T, error E>(val s: Source<T, E>) : Source<T, E> { override fun next(): E!T = try s.next() }
class Late<error E>(val s: Source<Int, E>) : Source<Int, { E, Timeout }> {
  override fun next(): { E, Timeout }!Int {
    val v = try s.next()
    if (v > 30) return Timeout(v)
    return v
  }
}
trait Base {
  fun <R, error E = {}> apply(f: (Int) -> E!R): { E, Timeout }!R = try f(1)
}
class PlainBase : Base
class Derived : Base {
  override fun <R, error E = {}> apply(f: (Int) -> E!R): { E, Timeout }!R = try f(4)
}
class Lazy<error E>(val f: () -> E!Int) {
  var other: (() -> E!Int)? = null
  fun force(): E!Int = try f()
  fun either(): E!Int {
    val o = other
    if (o != null) return try o()
    return try this.f()
  }
}
class Total {
  var sum: Int = 0
  fun <error E = {}> add(g: () -> E!Int): E!Unit { sum += try g() }
  fun <error E = {}> addTwice(g: () -> E!Int): E!Unit { try add(g); try add { try g() } }
}
fun <T, error E> drain(s: Source<T, E>): E!T = try s.next()
fun late(s: Late<FsError>): Int = try drain(s) catch { is Timeout -> -ex.ms; is Missing -> -1; is Denied -> -2 }

fun main(): !Unit {
  println(drain(Const(3)))
  println(Const("s").next())
  println(drain(Wrap<Int, {}>(Const(4))))
  println(try drain(Wrap(Read(3))) catch { else -> -1 })
  println(try drain(Wrap<Int, FsError>(Read(1))) catch { is Missing -> -1; is Denied -> -2 })
  println(try drain(Late<{}>(Const(5))) catch { is Timeout -> -ex.ms })
  println(try drain(Late<{}>(Const(50))) catch { is Timeout -> -ex.ms })
  println(late(Late(Read(2))))
  println(late(Late(Read(4))))
  val c: Source<Int, {}> = Const(6)
  println(c.next())

  val b: Base = Derived()
  println(try b.apply { it * 2 } catch { is Timeout -> -1 })
  println(try b.apply { try read(it) } catch { is Timeout -> -1; else -> -2 })
  println(try PlainBase().apply { try read(it) } catch { is Timeout -> -1; else -> -2 })

  val a = Lazy { 3 }
  println(a.force() + a.either())
  val f = Lazy { try read(1) }
  println(try f.force() catch { else -> -1 })
  f.other = { try read(2) }
  println(try f.either() catch { is Missing -> -1; is Denied -> -2 })

  val t = Total()
  t.add { 1 }
  try t.add { try read(3) }
  t.addTwice { 100 }
  try t.addTwice { try read(1) } catch { else -> println(name(ex)) }
  println(t.sum)
}
)")),
           std::string("3\ns\n4\n30\n-1\n5\n-50\n-2\n-40\n6\n8\n40\n-2\n6\n-1\n-2\nnotfound\n231\n"));
}

// Error arguments are erased: one body serves all, with no IR type parameter.
TEST(errors_poly_error_parameters_are_erased) {
  Module m = compile_ok(program(R"(
struct Box<T, error E>(val value: T?, val err: E?)
fun <T, error E = {}> boxed(f: () -> E!T): E!Box<T, E> = Box<T, E>(try f(), null)
fun main() { println(boxed<Int, {}> { 1 }.value) }
)"));
  const std::string text = print_module(m);
  CHECK(text.find("#T") != std::string::npos);
  CHECK(text.find("#E") == std::string::npos);
}

TEST(errors_poly_diagnostics) {
  CHECK(rejects("fun main() { println(map<Int, Int, Int>(list(1, 2), { x: Int -> x })) }",
                "the type argument for error parameter 'E' must be an error type, found 'Int'"));
  CHECK(rejects("fun main() { val x = map(list(1, 2)) { try read(it) } }", "'map' can fail; handle the error"));
  CHECK(rejects("fun f(g: (Int) -> FsError!Int) { val x = map(list(1, 2), g) }\nfun main() {}",
                "'map' can fail; handle the error"));
  CHECK(rejects("fun main() { val x = try map(list(1, 2)) { it } }", "'try' needs a call that can fail"));
  CHECK(rejects("fun f(): Int = (try map(list(1, 2)) { try read(it) }).size()\nfun main() {}",
                "'try' cannot propagate an error out of 'f', which is not fallible"));
  CHECK(rejects("fun <error E> f(g: () -> E!Int): Int = try g()\nfun main() {}",
                "'try' cannot propagate an error out of 'f'"));
  CHECK(rejects("fun <error E> f(g: () -> E!Int): FsError!Int = try g()\nfun main() {}",
                "'try' can propagate E, which the error set of 'f' (FsError) does not include"));
  CHECK(rejects("fun <error E> f(g: () -> E!Int): Int = try g() catch { is Missing -> 1 }\nfun main() {}",
                "'catch' does not handle E"));
  CHECK(rejects("fun <error E> f(e: E): Int = when (e) { is Missing -> 1 }\nfun main() {}",
                "'when' expression must be exhaustive"));
  CHECK(rejects("fun <error E> f(x: Any): Boolean = x is E\nfun main() {}", "error parameters are not known at run time"));
  CHECK(rejects("class R<error E>(val e: E?)\nfun f(x: Any): Boolean = x is R<FsError>\nfun main() {}",
                "'is' cannot test the type argument for error parameter 'E'"));
  CHECK(rejects("fun <error E> f(g: () -> E!Int): !Int = try g()\nfun main() {}",
                "a function with error parameters in scope cannot infer its errors"));
  CHECK(rejects("fun recur(n: Int): !Int { if (n == 0) return Missing\n  return try map(list(n, n)) "
                "{ try recur(n - 1) }.size() }\nfun main() {}",
                "cannot infer the errors of this lambda"));
  CHECK(rejects("fun <error E: Int> f() {}\nfun main() {}", "an error type parameter cannot have a bound"));
  CHECK(rejects("fun <T = {}> f() {}\nfun main() {}", "only an error type parameter"));
  CHECK(rejects("trait S<error E> { fun put(e: E) }\nclass C : S<Missing> { override fun put(e: Missing) {} }\n"
                "fun main() {}", "which a concrete error type cannot override yet"));
  CHECK(rejects("trait S<error E> { fun next(): E!Int }\nclass C<error E> : S<E> { override fun next(): Int = 1 }\n"
                "fun main() {}", "which can fail, so it must be fallible too"));
  CHECK(rejects("trait S<error E> { fun next(): E!Int }\ntrait P { fun next(): Int }\n"
                "class C : P, S<{}> { override fun next(): Int = 1 }\nfun main() {}",
                "declare both with the error parameter"));
}

// std's List and std/Result.k.

namespace {

// Two lists over the same elements as an ArrayList: one with only the defaults of
// `List`, one overriding some of them.
constexpr std::string_view kStdLists = R"(
class Plain(private val items: ArrayList<Int>) : List<Int> {
  override fun size(): Int = items.size()
  override fun isEmpty(): Boolean = items.isEmpty()
  override fun get(index: Int): Int = items[index]
  override fun contains(element: Int): Boolean = items.contains(element)
  override fun indexOf(element: Int): Int = items.indexOf(element)
  override fun hashCode(): ULong = items.hashCode()
}
class Logged(private val items: ArrayList<Int>) : List<Int> {
  override fun size(): Int = items.size()
  override fun isEmpty(): Boolean = items.isEmpty()
  override fun get(index: Int): Int = items[index]
  override fun contains(element: Int): Boolean = items.contains(element)
  override fun indexOf(element: Int): Int = items.indexOf(element)
  override fun hashCode(): ULong = items.hashCode()
  override fun <R, error E = {}> map(transform: (Int) -> E!R): E!List<R> {
    println("logged map")
    return try items.map(transform)
  }
  override fun <error E = {}> any(predicate: (Int) -> E!Boolean): E!Boolean {
    println("logged any")
    return try items.any(predicate)
  }
}
fun of(a: Int, b: Int, c: Int): ArrayList<Int> {
  val xs = ArrayList<Int>()
  xs.add(a)
  xs.add(b)
  xs.add(c)
  return xs
}
fun text(l: List<Int>): String {
  var s = ""
  for (i in 0 until l.size()) s = s + " " + l.get(i).toString()
  return s
}
)";

std::string lists(std::string_view rest) { return program(std::string(kStdLists) + std::string(rest)); }

}  // namespace

TEST(errors_std_list_functions_that_cannot_fail) {
  CHECK_EQ(poly_output(lists(R"(
fun use(l: List<Int>) {
  println(text(l.map { it * 2 }))
  println(text(l.filter { it > 3 }))
  var seen = ""
  l.forEach { seen = seen + it.toString() }
  println(seen)
  println("${l.any { it == 4 }} ${l.all { it > 3 }} ${l.none { it > 9 }}")
  println(l.fold(0L) { a, x -> a * 10L + x.toLong() })
  println(l.indexOfFirst { it > 3 })
  val twice: (Int) -> Int = { it * 2 }
  val odd: (Int) -> Boolean = { it % 2 == 1 }
  println("${text(l.map(twice))} |${text(l.filter(odd))} | ${l.any(odd)} ${l.all(odd)} ${l.indexOfFirst(odd)}")
}
fun main() {
  val xs = of(3, 4, 5)
  println(text(xs.map { it + 1 }))
  println(text(xs.filter { it != 4 }))
  xs.forEach { println(it) }
  println("${xs.any { it == 4 }} ${xs.all { it > 2 }} ${xs.none { it > 4 }}")
  println(xs.fold("") { a, x -> a + x.toString() })
  println(xs.indexOfFirst { it == 5 })
  use(xs)
  use(Plain(xs))
  use(Logged(xs))
}
)")),
           std::string(" 4 5 6\n 3 5\n3\n4\n5\ntrue true false\n345\n2\n"
                       " 6 8 10\n 4 5\n345\ntrue false true\n345\n1\n 6 8 10 | 3 5 | true false 0\n"
                       " 6 8 10\n 4 5\n345\ntrue false true\n345\n1\n 6 8 10 | 3 5 | true false 0\n"
                       "logged map\n 6 8 10\n 4 5\n345\nlogged any\nlogged any\ntrue false true\n345\n1\n"
                       "logged map\nlogged any\n 6 8 10 | 3 5 | true false 0\n"));
}

// The first error stops the walk and comes out of the method.
TEST(errors_std_list_functions_stop_at_the_first_error) {
  CHECK_EQ(poly_output(lists(R"(
var seen: String = ""
fun visit(x: Int): FsError!Int {
  seen = seen + x.toString()
  return try read(x)
}
fun report(result: String) {
  println("$result after $seen")
  seen = ""
}
fun count(r: Result<Int, FsError>): String = (try r.unwrap() catch { else -> return name(ex) }).toString()
fun flag(r: Result<Boolean, FsError>): String = (try r.unwrap() catch { else -> return name(ex) }).toString()
fun use(l: List<Int>) {
  report(count(resultOf { (try l.map { try visit(it) }).size() }))
  report(count(resultOf { (try l.filter { try visit(it) > 0 }).size() }))
  try l.forEach { try visit(it) } catch { else -> println("forEach " + name(ex)) }
  report("forEach")
  report(flag(resultOf { try l.any { try visit(it) == 30 } }))
  report(flag(resultOf { try l.all { try visit(it) < 40 } }))
  report(flag(resultOf { try l.none { try visit(it) == 30 } }))
  report(count(resultOf { try l.fold(0) { a, x -> a + (try visit(x)) } }))
  report(count(resultOf { try l.indexOfFirst { try visit(it) == 40 } }))
  val stored: (Int) -> FsError!Int = { try visit(it) }
  report((try? l.map(stored)) == null)
}
fun report(failed: Boolean) = report(failed.toString())
fun walk(l: List<Int>): FsError!List<Int> = try l.map { try visit(it) }
fun main() {
  println("good")
  val good = of(3, 4, 5)
  use(good)
  use(Plain(good))
  println("bad")
  val bad = of(3, 1, 5)
  use(bad)
  use(Plain(bad))
  println("logged")
  println((try? Logged(bad).map { try visit(it) })?.size() ?: -1)
  println(try Logged(bad).any { try visit(it) == 0 } catch { else -> false })
  seen = ""
  println(text(try walk(good) catch { else -> return }))
  seen = ""
  try walk(of(2, 3, 4)) catch { else -> println("walk " + name(ex)) }
  println(seen)
}
)")),
           [] {
             const std::string good =
                 "3 after 345\n3 after 345\nforEach after 345\ntrue after 3\nfalse after 34\nfalse after 3\n"
                 "120 after 345\n1 after 34\nfalse after 345\n";
             const std::string bad =
                 "notfound after 31\nnotfound after 31\nforEach notfound\nforEach after 31\ntrue after 3\n"
                 "notfound after 31\nfalse after 3\nnotfound after 31\nnotfound after 31\ntrue after 31\n";
             return "good\n" + good + good + "bad\n" + bad + bad +
                    "logged\nlogged map\n-1\nlogged any\nfalse\n 30 40 50\nwalk denied\n2\n";
           }());
}

TEST(errors_std_list_functions_need_the_error_handled) {
  CHECK(contains(compile_err(lists("fun f(l: List<Int>) { val x = l.map { try read(it) } }\nfun main() {}")),
                 "'map' can fail; handle the error"));
  CHECK(contains(compile_err(lists("fun f(l: ArrayList<Int>) { l.forEach { try read(it) } }\nfun main() {}")),
                 "'forEach' can fail; handle the error"));
  CHECK(contains(compile_err(lists("fun f(l: List<Int>): Boolean = l.none { try read(it) > 0 }\nfun main() {}")),
                 "'none' can fail; handle the error"));
}

TEST(errors_std_result_values) {
  CHECK_EQ(poly_output(program(R"(
fun load(k: Int): FsError!String? {
  val v = try read(k)
  if (v == 30) return null
  return "s$v"
}
struct Point(val x: Int, val name: String)
fun point(k: Int): FsError!Point = Point(try read(k), "p")
fun slow(k: Int): Timeout!Long { if (k > 0) return Timeout(k); return 7L }
fun code(r: Result<Int, FsError>): Int = try r.unwrap() catch { is Missing -> -1; is Denied -> -2 }

fun main() {
  val a = resultOf { try read(3) }
  val b = resultOf { try read(1) }
  println("${a.isOk()} ${a.isError()} ${b.isOk()} ${b.isError()}")
  println("${code(a)} ${code(b)} ${a.valueOrNull() ?: -5} ${b.valueOrNull() ?: -5}")
  println("${a.errorOrNull() == null} ${b.errorOrNull() == Missing}")
  println("${resultOf { 42 }.unwrap() + 1} ${resultOf { true }.unwrap()} ${resultOf { 2.5 }.unwrap()}")

  val x: Result<Int, FsError> = resultOk(3)
  val y: Result<Int, FsError> = resultErr(Denied)
  println("${code(x)} ${code(y)} ${resultOk<Int, FsError>(4).isOk()} ${resultErr<Int, FsError>(Missing).isOk()}")

  // A success holding null is not a failure.
  val none = resultOf { try load(3) }
  val failed = resultOf { try load(1) }
  println("${none.isOk()} ${failed.isOk()} ${none.valueOrNull() == null} ${failed.valueOrNull() == null}")
  println(try none.unwrap() catch { else -> "failed" })
  println(try failed.unwrap() catch { else -> "failed" })
  println("${none == failed} ${failed == resultOf { try load(1) }} ${failed == resultOf { try load(2) }}")
  println("${none == resultOf { try load(3) }} ${failed.hashCode() == resultOf { try load(1) }.hashCode()}")

  val p = resultOf { try point(4) }
  val q = resultOf { try point(1) }
  println("${(try p.unwrap() catch { else -> Point(0, "") }).name} ${q.isError()} ${q.valueOrNull() == null}")
  println("${p == q} ${p == resultOf { try point(4) }} ${q == resultOf { try point(1) }}")
  val boxed: Any = q
  println("${boxed.equals(q)} ${boxed.hashCode() == q.hashCode()}")

  println(try resultOf { try slow(0) }.unwrap() catch { is Timeout -> -1L })
  println(resultOf { try slow(9) }.errorOrNull()!!.ms)

  val all = ArrayList<Result<String?, FsError>>()
  for (i in 0 until 500) all.add(resultOf { try load(i % 5) })
  var sum = 0
  all.forEach { sum += (try it.unwrap() catch { else -> "error" })?.length ?: 1 }
  println("${all.all { it.isOk() }} ${all.indexOfFirst { it.isError() }} $sum")
  println("${all.indexOf(resultErr<String?, FsError>(Denied))} ${all.contains(resultOk<String?, FsError>(null))}")
  val seen = HashSet<Result<Int, FsError>>()
  for (i in 0 until 40) seen.add(resultOf { try read(i % 6) })
  println(seen.size())
  val mapped = try all.map { try it.unwrap() } catch { else -> return println("map " + name(ex)) }
  println(mapped.size())
}
)")),
           std::string("true false false true\n30 -1 30 -5\ntrue true\n43 true 2.5\n3 -2 true false\n"
                       "true false true true\nnull\nfailed\nfalse true false\ntrue true\n"
                       "p true true\nfalse true true\ntrue true\n7\n9\n"
                       "false 1 1600\n2 true\n6\nmap notfound\n"));
}

TEST(errors_poly_struct_parameter_beats_generic_overload) {
  CHECK_EQ(poly_output(program(R"(
fun <T> describe(x: T): String = "value"
fun <T, error E> describe(x: Result<T, E>): String = if (x.isOk()) "result ok" else "result failed"
fun main() {
  println(describe(7))
  println(describe(resultOf { 42 }))
  println(describe(resultOf { try read(1) }))
  println(describe(resultOk<String>("s")))
}
)")),
           std::string("value\nresult ok\nresult failed\nresult ok\n"));
}
