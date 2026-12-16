#include "compiler/support.h"

TEST(front_string_errors) {
  CHECK(contains(compile_err("fun f() = \"unterminated\n"), "unterminated string literal"));
  CHECK(contains(compile_err("fun f() = \"\"\"raw"), "unterminated raw string literal"));
  CHECK(contains(compile_err("fun f() = \"hi $x\""), "unresolved reference 'x'"));
  CHECK(contains(compile_err("fun f() = \"hi ${}\""), "expected an expression"));
  CHECK(contains(compile_err("fun f() = \"hi ${1 2}\""), "to close the string template"));
  CHECK(contains(compile_err("fun f() = \"hi ${1\n"), "unterminated"));
  CHECK(contains(compile_err("fun <T> f(x: T) = \"$x\""), "has no 'toString()' method"));
  CHECK(contains(compile_err("class C { fun toString(): String = \"\" }"), "needs 'override'"));
  CHECK(contains(compile_err("fun f() = \"\\q\""), "invalid escape"));
  CHECK(contains(compile_err("fun f() = \"\\u12\""), "expected 4 hex digits"));
  CHECK(contains(compile_err("fun f() = \"\\uD800\""), "unpaired surrogate"));
  CHECK(contains(compile_err("fun f() = \"\\uDC00\""), "unpaired surrogate"));
  CHECK(contains(compile_err("fun f() = \"\\uD800\\u0041\""), "unpaired surrogate"));
  CHECK(contains(compile_err("fun f() = \"\xff\""), "not valid UTF-8"));
  CHECK(contains(compile_err("fun f(s: String) = s[0]"), "indexing a String is not supported yet"));
  CHECK(contains(compile_err("fun f(s: String) { for (c in s) {} }"), "iterating over a String is not supported yet"));
  CHECK(contains(compile_err("import kit.core.*; fun f(b: Array<UByte>) = String(b)"), "has no 'new' constructor"));
}

TEST(front_lateinit) {
  std::string out = run_output(R"KIT(
    class Named { fun id(): Int = 1 }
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
  std::string out = run_output(R"(import kit.core.*;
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
      var i: Int? = null
      println(i)
      i = 3
      println(i)
      println('c')
      val d: Char? = 'd'
      println(d)
      println(A(4))
      var a: A? = null
      println(a)
      println(P(1))
      var p: P? = null
      println(p)
      p = P(2)
      println(p)
      println(E.Y)
      val any: Any = 7
      println(any)
    }
    class A(val v: Int) { override fun toString(): String = "A$v" }
    struct P(val x: Int) { override fun toString(): String = "P$x" }
    enum class E { X, Y }
  )");
  CHECK_EQ(out, "42\n9000000000\n1.5\ntrue\n-5\nstr\nnull\nok\nnull\n"
                "null\n3\nc\nd\nA4\nnull\nP1\nnull\nP2\nY\n7\n");
  CHECK(contains(compile_err("fun <T> f(x: T) { println(x) }"), "a value of type T cannot be printed"));
  CHECK(contains(compile_err("fun main() { println(1, 2) }"), "'println' expects 1 argument, got 2"));
}
