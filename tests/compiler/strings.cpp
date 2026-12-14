#include "compiler/support.h"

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
