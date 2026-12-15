#include "compiler/support.h"

TEST(front_packages_same_simple_name_in_two_packages) {
  // Two packages declare `Box` and `make`; each file sees its own package.
  CHECK_EQ(run_files_int({
               {"a.k", "package geo.a\nclass Box(val v: Int)\nfun make(): Box = Box(1)\nval scale = 10\n"},
               {"b.k", "package geo.b\nclass Box(val v: Int)\nfun make(): Box = Box(2)\n"},
               {"m.k", "import geo.a.make\nimport geo.b.make as makeB\nimport geo.a.scale\n"
                       "fun main(): Int = make().v * scale + makeB().v\n"},
           }),
           12);
}

TEST(front_packages_star_import_and_same_package) {
  CHECK_EQ(run_files_int({
               {"p1.k", "package util\nfun twice(x: Int): Int = helper(x) * 2\n"},
               {"p2.k", "package util\nfun helper(x: Int): Int = x + 1\nclass Pair2<T>(val a: T, val b: T)\n"},
               {"m.k", "import util.*\nfun main(): Int {\n  val p = Pair2<Int>(twice(1), 3)\n  return p.a + p.b\n}\n"},
           }),
           7);
}

TEST(front_packages_main_in_package_and_root_visible) {
  // Root-package declarations (like std) are visible everywhere; `main` keeps its name.
  CHECK_EQ(run_files_int({
               {"root.k", "fun rootHelper(): Int = 40\n"},
               {"app.k", "package app\nfun main(): Int = rootHelper() + local()\nprivate fun local(): Int = 2\n"},
           }),
           42);
}

TEST(front_packages_types_supertypes_and_enums) {
  CHECK_EQ(run_files_int({
               {"s.k", "package shapes\ntrait Shape { fun area(): Int }\nclass Rect(val w: Int, val h: Int) : Shape {\n"
                       "  override fun area(): Int = w * h\n}\nenum class Kind { Small, Big }\n"},
               {"m.k", "import shapes.*\nclass Square(val s: Int) : Shape { override fun area(): Int = s * s }\n"
                       "fun kind(s: Shape): Kind = if (s.area() > 10) Kind.Big else Kind.Small\n"
                       "fun main(): Int {\n  val s: Shape = Square(4)\n  return s.area() + kind(s).ordinal\n}\n"},
           }),
           17);
}

TEST(front_internal_modifier) {
  // One compilation is one module, so `internal` is visible everywhere in it.
  CHECK_EQ(run_files_int({
               {"a.k", "package a\ninternal class C(internal val x: Int) {\n  internal fun twice(): Int = x * 2\n}\n"
                       "internal fun mk(): C = C(21)\n"},
               {"m.k", "import a.mk\nfun main(): Int = mk().twice()\n"},
           }),
           42);
  CHECK(contains(compile_err("private internal fun f() {}"), "'private' and 'internal' cannot be combined"));
}

TEST(front_packages_qualified_names_in_code) {
  // Fully qualified names work without imports, in types, calls, globals and enums.
  CHECK_EQ(run_files_int({
               {"a.k", "package geo.shapes\ntrait Shape { fun area(): Int = 1 }\nclass Rect(val w: Int, val h: Int) : Shape { override fun area(): Int = w * h }\n"
                       "fun unit(): Rect = Rect(1, 1)\nval offset = 100\nenum class Kind { Small, Big }\n"
                       "class Box<T>(val v: T)\n"},
               {"m.k", "class Sq(val s: Int) : geo.shapes.Shape { override fun area(): Int = s * s }\n"
                       "fun pick(r: geo.shapes.Shape?): geo.shapes.Kind =\n"
                       "  if (r != null && r.area() > 10) geo.shapes.Kind.Big else geo.shapes.Kind.Small\n"
                       "fun main(): Int {\n"
                       "  val r: geo.shapes.Shape = geo.shapes.Rect(2, 3)\n"
                       "  val b = geo.shapes.Box<Int>(5)\n"
                       "  return r.area() + geo.shapes.unit().area() + geo.shapes.offset + pick(Sq(4)).ordinal + b.v +\n"
                       "    geo.shapes.Kind.entries.size\n"
                       "}\n"},
           }),
           6 + 1 + 100 + 1 + 5 + 2);
  // Assignment and compound assignment to a qualified top-level var.
  CHECK_EQ(run_files_int({
               {"a.k", "package app.state\nvar counter = 1\n"},
               {"m.k", "fun main(): Int {\n  app.state.counter = 5\n  app.state.counter += 2\n  app.state.counter++\n"
                       "  return app.state.counter\n}\n"},
           }),
           8);
  // A local variable shadows a package of the same name.
  CHECK_EQ(run_files_int({
               {"a.k", "package p\nval x = 1\n"},
               {"m.k", "class Q(val x: Int)\nfun main(): Int {\n  val p = Q(7)\n  return p.x\n}\n"},
           }),
           7);
  CHECK(contains(files_err({{"a.k", "package p\nval x = 1\n"}, {"m.k", "fun main(): Int = p.y\n"}}),
                 "unresolved reference 'p.y'"));
  CHECK(contains(files_err({{"a.k", "package p\nclass C\n"}, {"m.k", "fun main() { val c: p.D? = null }\n"}}),
                 "unresolved type 'p.D'"));
}

TEST(front_packages_errors) {
  CHECK(contains(files_err({{"m.k", "import nope.Thing\nfun main() {}\n"}}), "m.k:1:1: error: unresolved import 'nope.Thing'"));
  CHECK(contains(files_err({{"m.k", "import nope.*\nfun main() {}\n"}}),
                 "unresolved import: package 'nope' does not exist"));
  CHECK(contains(files_err({{"m.k", "import Thing\nfun main() {}\n"}}), "needs a package"));
  CHECK(contains(files_err({{"m.k", "fun main() {}\nimport a.b\n"}}), "imports must come before the declarations"));
  // Not imported: a packaged declaration is not visible by its simple name.
  CHECK(contains(files_err({{"a.k", "package a\nfun f(): Int = 1\n"}, {"m.k", "fun main(): Int = f()\n"}}),
                 "m.k:1:19: error:"));
  // Ambiguous star imports.
  CHECK(contains(files_err({{"a.k", "package a\nfun f(): Int = 1\n"},
                            {"b.k", "package b\nfun f(): Int = 2\n"},
                            {"m.k", "import a.*\nimport b.*\nfun main(): Int = f()\n"}}),
                 "'f' is ambiguous: both 'a.f' and 'b.f' are imported"));
  // Two explicit imports of the same simple name.
  CHECK(contains(files_err({{"a.k", "package a\nfun f(): Int = 1\n"},
                            {"b.k", "package b\nfun f(): Int = 2\n"},
                            {"m.k", "import a.f\nimport b.f\nfun main(): Int = f()\n"}}),
                 "conflicting imports: 'f' is already imported as 'a.f'"));
  // file-private still applies across files of one package.
  CHECK(contains(files_err({{"a.k", "package a\nprivate fun f(): Int = 1\n"},
                            {"b.k", "package a\nfun main(): Int = f()\n"}}),
                 "private"));
  // Same qualified name twice is a conflict, different packages are not.
  CHECK(contains(files_err({{"a.k", "package a\nclass C\n"}, {"b.k", "package a\nclass C\nfun main() {}\n"}}),
                 "class 'a.C' is already declared"));
}
