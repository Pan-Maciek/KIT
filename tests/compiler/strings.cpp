#include "compiler/support.h"

// The other string-literal diagnostics are in tests/diagnostics/StringsDiagnosticsTest.kit; a Kit String
// cannot hold invalid UTF-8, so this case stays here.
TEST(front_string_invalid_utf8) {
  CHECK(contains(compile_err("fun f() = \"\xff\""), "not valid UTF-8"));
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
      fun setup() { name = "n$early" }
      fun show() = "$name ${f()} ${a.size}"
    }
    fun main() {
      val n = Node()
      n.setup()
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
    "class C { lateinit var s: String\n fun peek() { s } }\nfun main() { C().peek() }",
    "class C { lateinit var f: () -> Unit }\nfun main() { C().f() }",
  };
  for (const char* src : unset) CHECK(contains(runtime_error(src), "null reference"));
}

TEST(front_println_types) {
  std::string out = run_output(R"(import kit.core.*;
    fun main() {
      val b: Int8 = -5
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
}
