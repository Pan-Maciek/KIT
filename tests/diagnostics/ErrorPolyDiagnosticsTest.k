// kit:ignore-diagnostics
// Ported from tests/compiler/error_poly.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

// Declarations every case is compiled after (kDecls in error_poly.cpp).
private fun baseDeclarations(): String =
    "import kit.collection.*; import kit.core.*; import kit.io.*; import kit.text.*;\n" +
        "error object Missing\n" +
        "error object Denied\n" +
        "error class Timeout(val ms: Int)\n" +
        "error set FsError = { Missing, Denied }\n" +
        "\n" +
        "fun read(k: Int): FsError!Int {\n" +
        "  if (k == 1) return Missing\n" +
        "  if (k == 2) return Denied\n" +
        "  return k * 10\n" +
        "}\n" +
        "\n" +
        "fun list(a: Int, b: Int): ArrayList<Int> {\n" +
        "  val xs = ArrayList<Int>()\n" +
        "  xs.add(a)\n" +
        "  xs.add(b)\n" +
        "  return xs\n" +
        "}\n" +
        "\n" +
        "fun show(xs: List<Int>): String {\n" +
        "  var s = \"\"\n" +
        "  for (i in 0..<xs.size()) s = s + \" \" + xs.get(i).toString()\n" +
        "  return s\n" +
        "}\n" +
        "\n" +
        "fun show(xs: List<String>): String {\n" +
        "  var s = \"\"\n" +
        "  for (i in 0..<xs.size()) s = s + \" \" + xs.get(i)\n" +
        "  return s\n" +
        "}\n" +
        "\n" +
        "fun name(e: FsError): String = when (e) {\n" +
        "  is Missing -> \"notfound\"\n" +
        "  is Denied -> \"denied\"\n" +
        "}\n"

// Higher-order helpers with error parameters (kHigherOrder in error_poly.cpp).
private fun higherOrder(): String =
    "\n" +
        "fun <T, R, error E = {}> map(xs: ArrayList<T>, f: (T) -> E!R): E!List<R> {\n" +
        "  val out = ArrayList<R>()\n" +
        "  for (i in 0..<xs.size()) out.add(try f(xs.get(i)))\n" +
        "  return out\n" +
        "}\n" +
        "\n" +
        "fun <T, error E = {}> filter(xs: ArrayList<T>, f: (T) -> E!Boolean): E!List<T> {\n" +
        "  val out = ArrayList<T>()\n" +
        "  for (i in 0..<xs.size()) {\n" +
        "    val x = xs.get(i)\n" +
        "    if (try f(x)) out.add(x)\n" +
        "  }\n" +
        "  return out\n" +
        "}\n" +
        "\n" +
        "fun <T, error E = {}> each(xs: ArrayList<T>, f: (T) -> E!Unit): E!Unit {\n" +
        "  for (i in 0..<xs.size()) try f(xs.get(i))\n" +
        "}\n" +
        "\n" +
        "fun <T, R, error E = {}> fold(xs: ArrayList<T>, initial: R, f: (R, T) -> E!R): E!R {\n" +
        "  var acc = initial\n" +
        "  for (i in 0..<xs.size()) acc = try f(acc, xs.get(i))\n" +
        "  return acc\n" +
        "}\n"

private fun errorPolyRejects(rest: String, message: String) =
    assertRejects(baseDeclarations() + higherOrder() + rest, message)

// Two lists over the same elements as an ArrayList: one with only the defaults of
// `List`, one overriding some of them (kStdLists in error_poly.cpp).
private fun stdLists(): String =
    "\n" +
        "class Plain(private val items: ArrayList<Int>) : List<Int> {\n" +
        "  override fun size(): Int = items.size()\n" +
        "  override fun isEmpty(): Boolean = items.isEmpty()\n" +
        "  override fun get(index: Int): Int = items[index]\n" +
        "  override fun contains(element: Int): Boolean = items.contains(element)\n" +
        "  override fun indexOf(element: Int): Int = items.indexOf(element)\n" +
        "  override fun hashCode(): ULong = items.hashCode()\n" +
        "}\n" +
        "class Logged(private val items: ArrayList<Int>) : List<Int> {\n" +
        "  override fun size(): Int = items.size()\n" +
        "  override fun isEmpty(): Boolean = items.isEmpty()\n" +
        "  override fun get(index: Int): Int = items[index]\n" +
        "  override fun contains(element: Int): Boolean = items.contains(element)\n" +
        "  override fun indexOf(element: Int): Int = items.indexOf(element)\n" +
        "  override fun hashCode(): ULong = items.hashCode()\n" +
        "  override fun <R, error E = {}> map(transform: (Int) -> E!R): E!List<R> {\n" +
        "    println(\"logged map\")\n" +
        "    return try items.map(transform)\n" +
        "  }\n" +
        "  override fun <error E = {}> any(predicate: (Int) -> E!Boolean): E!Boolean {\n" +
        "    println(\"logged any\")\n" +
        "    return try items.any(predicate)\n" +
        "  }\n" +
        "}\n" +
        "fun of(a: Int, b: Int, c: Int): ArrayList<Int> {\n" +
        "  val xs = ArrayList<Int>()\n" +
        "  xs.add(a)\n" +
        "  xs.add(b)\n" +
        "  xs.add(c)\n" +
        "  return xs\n" +
        "}\n" +
        "fun text(l: List<Int>): String {\n" +
        "  var s = \"\"\n" +
        "  for (i in 0..<l.size()) s = s + \" \" + l.get(i).toString()\n" +
        "  return s\n" +
        "}\n"

private fun lists(rest: String) = baseDeclarations() + stdLists() + rest

// The first error stops the walk and comes out of the method.
@Test
fun errorsStdListFunctionsNeedTheErrorHandled() {
    assertRejects(
        lists("fun f(l: List<Int>) { val x = l.map { try read(it) } }\nfun main() {}"),
        "'map' can fail; handle the error"
    )
    assertRejects(
        lists("fun f(l: ArrayList<Int>) { l.forEach { try read(it) } }\nfun main() {}"),
        "'forEach' can fail; handle the error"
    )
    assertRejects(
        lists("fun f(l: List<Int>): Boolean = l.none { try read(it) > 0 }\nfun main() {}"),
        "'none' can fail; handle the error"
    )
}

@Test
fun errorsPolyDiagnostics() {
    errorPolyRejects(
        "fun main() { println(map<Int, Int, Int>(list(1, 2), { x: Int -> x })) }",
        "the type argument for error parameter 'E' must be an error type, found 'Int'"
    )
    errorPolyRejects("fun main() { val x = map(list(1, 2)) { try read(it) } }", "'map' can fail; handle the error")
    errorPolyRejects(
        "fun f(g: (Int) -> FsError!Int) { val x = map(list(1, 2), g) }\nfun main() {}",
        "'map' can fail; handle the error"
    )
    errorPolyRejects("fun main() { val x = try map(list(1, 2)) { it } }", "'try' needs a call that can fail")
    errorPolyRejects(
        "fun f(): Int = (try map(list(1, 2)) { try read(it) }).size()\nfun main() {}",
        "'try' cannot propagate an error out of 'f', which is not fallible"
    )
    errorPolyRejects(
        "fun <error E> f(g: () -> E!Int): Int = try g()\nfun main() {}",
        "'try' cannot propagate an error out of 'f'"
    )
    errorPolyRejects(
        "fun <error E> f(g: () -> E!Int): FsError!Int = try g()\nfun main() {}",
        "'try' can propagate E, which the error set of 'f' (FsError) does not include"
    )
    errorPolyRejects(
        "fun <error E> f(g: () -> E!Int): Int = try g() catch { is Missing -> 1 }\n" +
            "fun main() {}",
        "'catch' does not handle E"
    )
    errorPolyRejects(
        "fun <error E> f(e: E): Int = when (e) { is Missing -> 1 }\nfun main() {}",
        "'when' expression must be exhaustive"
    )
    errorPolyRejects(
        "fun <error E> f(x: Any): Boolean = x is E\nfun main() {}",
        "error parameters are not known at run time"
    )
    errorPolyRejects(
        "class R<error E>(val e: E?)\n" +
            "fun f(x: Any): Boolean = x is R<FsError>\n" +
            "fun main() {}",
        "'is' cannot test the type argument for error parameter 'E'"
    )
    errorPolyRejects(
        "fun <error E> f(g: () -> E!Int): !Int = try g()\nfun main() {}",
        "a function with error parameters in scope cannot infer its errors"
    )
    errorPolyRejects(
        "fun recur(n: Int): !Int { if (n == 0) return Missing\n" +
            "  return try map(list(n, n)) { try recur(n - 1) }.size() }\n" +
            "fun main() {}",
        "cannot infer the errors of this lambda"
    )
    errorPolyRejects("fun <error E: Int> f() {}\nfun main() {}", "an error type parameter cannot have a bound")
    errorPolyRejects("fun <T = {}> f() {}\nfun main() {}", "only an error type parameter")
    errorPolyRejects(
        "trait S<error E> { fun put(e: E) }\n" +
            "class C : S<Missing> { override fun put(e: Missing) {} }\n" +
            "fun main() {}",
        "which a concrete error type cannot override yet"
    )
    errorPolyRejects(
        "trait S<error E> { fun next(): E!Int }\n" +
            "class C<error E> : S<E> { override fun next(): Int = 1 }\n" +
            "fun main() {}",
        "which can fail, so it must be fallible too"
    )
    errorPolyRejects(
        "trait S<error E> { fun next(): E!Int }\n" +
            "trait P { fun next(): Int }\n" +
            "class C : P, S<{}> { override fun next(): Int = 1 }\n" +
            "fun main() {}",
        "declare both with the error parameter"
    )
}
