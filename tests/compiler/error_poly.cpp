// Error-set polymorphism (docs/design/errors.md §2.4): `error E` type
// parameters, `{}` and the collapse of `{}!T` to `T`, inferring E from lambdas
// and function values, and `Result<T, E>`.

#include "support.h"

namespace {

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

std::string program(std::string_view rest) { return std::string(kDecls) + std::string(rest); }

std::string higher(std::string_view rest) {
  return std::string(kDecls) + std::string(kHigherOrder) + std::string(rest);
}

bool rejects(std::string_view rest, std::string_view message) { return contains(compile_err(higher(rest)), message); }

}  // namespace

// Error arguments are erased: one body serves all, with no IR type parameter.
TEST(errors_poly_error_parameters_are_erased) {
  Module m = compile_ok(program(R"(
struct Box<T, error E>(val value: T?, val err: E?)
fun <T, error E = {}> boxed(f: () -> E!T): E!Box<T, E> = Box<T, E>(try f(), null)
fun main() { println(boxed<Int, {}> { 1 }.value) }
)"));
  const Function* boxed = m.find("boxed");
  REQUIRE(boxed);
  REQUIRE(boxed->type_params.size() == 1);
  CHECK_EQ(boxed->type_params.front().name, "T");
  const StructInfo* box = m.find_struct("Box");
  REQUIRE(box);
  REQUIRE(box->type_params.size() == 1);
  CHECK_EQ(box->type_params.front().name, "T");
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

// std's List and std/kit/collection/Result.k.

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

// The first error stops the walk and comes out of the method.
TEST(errors_std_list_functions_need_the_error_handled) {
  CHECK(contains(compile_err(lists("fun f(l: List<Int>) { val x = l.map { try read(it) } }\nfun main() {}")),
                 "'map' can fail; handle the error"));
  CHECK(contains(compile_err(lists("fun f(l: ArrayList<Int>) { l.forEach { try read(it) } }\nfun main() {}")),
                 "'forEach' can fail; handle the error"));
  CHECK(contains(compile_err(lists("fun f(l: List<Int>): Boolean = l.none { try read(it) > 0 }\nfun main() {}")),
                 "'none' can fail; handle the error"));
}

