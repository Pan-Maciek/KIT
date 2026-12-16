#include "compiler/support.h"

// `private inline val` primitive arrays (docs/design/inline-fields.md, stage 1A): the array lives in the
// object itself, after the fixed fields.

TEST(front_inline_array_diagnostics) {
  auto err = [](const char* cls) {
    return compile_err(std::string(cls) + "\nfun main(): Int = 0\n");
  };
  CHECK(contains(err("open class A(n: Int) { private inline val a = Array<Int>(n) }"),
                 "'open' is not supported"));
  CHECK(contains(err("abstract class A(n: Int) { private inline val a = Array<Int>(n) }"),
                 "'abstract' is not supported"));
  CHECK(contains(err("trait A { private inline val a: Array<Int> = Array<Int>(1) }"),
                 "a trait cannot have an 'inline' property"));
  CHECK(contains(err("class A<T>(n: Int) { private inline val a = Array<Int>(n) }"),
                 "cannot be declared in a generic class"));
  CHECK(contains(err("class A(n: Int) {\n private inline val a = Array<Int>(n)\n private inline val b = Array<Int>(n) }"),
                 "only one 'inline' property"));
  CHECK(contains(err("class A(n: Int) { private inline val a = arrayOfNulls<String>(n) }"),
                 "'Array' or 'ImmutableArray' of a primitive type"));
  CHECK(contains(err("class A(n: Int) { private inline val a = Array<Int?>(n) { null } }"),
                 "of a primitive type"));
  CHECK(contains(err("class A(n: Int) { private inline val a: Array<Int>? = Array<Int>(n) }"),
                 "of a primitive type"));
  CHECK(contains(err("class A(n: Int) { private inline val a: ReadOnlyArray<Int> = Array<Int>(n) }"),
                 "of a primitive type"));
  CHECK(contains(err("class A(n: Int) { private inline var a = Array<Int>(n) }"),
                 "only allowed on 'private val'"));
  CHECK(contains(err("class A(n: Int) { inline val a = Array<Int>(n) }"), "must be 'private'"));
  CHECK(contains(err("class A(n: Int) { private inline val a: Array<Int> }"), "must be initialized"));
  CHECK(contains(err("fun make(n: Int): Array<Int> = Array<Int>(n)\n"
                     "class A(n: Int) { private inline val a = make(n) }"),
                 "must be 'Array<T>(n)'"));
  CHECK(contains(err("class A(n: Int) { val m = 2\n private inline val a = Array<Int>(m) }"),
                 "cannot use 'this'"));
  CHECK(contains(err("class A(n: Int) { fun n2(): Int = 2\n private inline val a = Array<Int>(n2()) }"),
                 "cannot use 'this'"));
  // A class with an inline array is final: nothing can extend any class.
  CHECK(contains(err("class A(n: Int) { private inline val a = Array<Int>(n) }\nclass B(n: Int) : A(n)"),
                 "cannot inherit from class 'A'; classes are final"));
}

TEST(front_inline_array_escapes) {
  auto err = [](const char* body) {
    return compile_err(std::string("class A(n: Int) {\n  private inline val a = Array<Int>(n)\n") + body +
                       "\n}\nfun main(): Int = 0\n");
  };
  const char* msg = "can only be indexed, iterated";
  CHECK(contains(err("  fun f(): Array<Int> = a"), msg));
  CHECK(contains(err("  fun f(): Int { val x = a\n return x[0] }"), msg));
  CHECK(contains(err("  fun f(): Int = take(a)\n  fun take(x: Array<Int>): Int = x[0]"), msg));
  CHECK(contains(err("  fun f(): Int = this.a.toList().size"), msg));
  CHECK(contains(err("  fun f(): Int { val g = { a[0] }\n return g() }\n  fun h(): Any = a"), msg));
  CHECK(contains(err("  fun f(): Boolean = a == a"), msg));
  CHECK(contains(err("  fun f() { a = Array<Int>(1) }"), "val"));
}

