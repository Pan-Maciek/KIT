// Structs and byrefs (docs/internals/ir.md "Structs"): layouts, copies, byref field
// access, byte views, the verifier's rules and image round trips. Runtime behaviour
// is tested in tests/language/StructsLanguageTest.kit.

#include <cstring>

#include "support/compile_helper.h"
#include "image/image.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

void expect_contains(const std::string& haystack, std::string_view needle) {
  if (haystack.find(needle) == std::string::npos) {
    std::println(stderr, "  expected to find: {}\n  in: {}", needle, haystack);
    CHECK(false);
  }
}

std::string errors_k(std::string_view src) {
  auto r = compile(src, "s.kit");
  CHECK(!r.verifier_failed);
  REQUIRE(!r.ok());
  return r.error_text;
}

constexpr std::string_view kPoint = R"(import kit.collection.*; import kit.core.*;
struct Point(var x: Int, var y: Int) {
    fun sum(): Int = x + y
    fun bump() {
        x++
        this.y += 10
    }
    fun moved(dx: Int): Point = Point(x + dx, y)
}
)";

}  // namespace

// A struct's box and a primitive's carry an explicit link to the value they hold
// (docs/language/structs.md §4): written by kitc, read from the image, resolved
// by link(), printed and parsed back.
TEST(struct_box_links) {
  auto r = compile(R"(import kit.core.*;
struct P(var x: Int)
fun main(): Long {
    val a: Any = P(4)
    val b: Any = 5
    return (a as P).x.toLong() + (b as Int).toLong()
}
)", "s.kit");
  REQUIRE(r.ok());
  const Module& m = *r.module;
  const ClassInfo* box = m.find_class("P.__box");
  REQUIRE(box != nullptr);
  CHECK(box->box_of == Type::struct_("P"));
  CHECK_EQ(box->box_field, std::string("value"));
  CHECK_EQ(box->fields[box->box_field_index].name, std::string("value"));
  const StructInfo* st = m.find_struct("P");
  REQUIRE(st != nullptr);
  REQUIRE(st->box_class != kUnresolved);
  CHECK_EQ(m.classes[st->box_class].name, std::string("P.__box"));
  bool int_box = false;
  for (const ClassInfo& c : m.classes) int_box = int_box || (c.is_box() && c.box_of == Type::i32());
  CHECK(int_box);

}

TEST(struct_lang_generic_struct_errors) {
  const std::string e = errors_k(R"(
struct S<T>(val s: S<T>?, val t: T)
struct Pair<A, B>(var first: A, var second: B)
fun f(bytes: Array<UByte>) {
    val a = Array<Pair<String, Int>>(3)
    val b = Array<Pair<Int, Int>>(3)
    val c = Array<Pair<String?, Int>>(3)
    val v = bytes.asRef<Pair<String, Int>>(0)
    val w = bytes.asRef<Pair<Int, Int>>(0)
}
fun main() {}
)");
  expect_contains(e, "struct 'S<T>' cannot contain itself");
  expect_contains(e, "'Array<Pair<String, Int>>(n)' needs an initializer lambda");
  expect_contains(e, "'asRef' cannot view bytes as Pair<String, Int>, which holds references");
  CHECK(e.find("Array<Pair<Int, Int>>") == std::string::npos);
  CHECK(e.find("Array<Pair<String?, Int>>") == std::string::npos);
  CHECK(e.find("Pair<Int, Int>, which") == std::string::npos);
  expect_contains(errors_k("@StructLayout(LayoutKind.Explicit)\nstruct E<T>(@FieldOffset(0) val t: T)\nfun main() {}\n"),
                  "a generic struct cannot have an explicit layout");
  expect_contains(errors_k("struct B<T : Any>(val t: T)\nfun main() {}\n"), "a struct's type parameters cannot have bounds yet");
}

TEST(struct_lang_reference_field_errors) {
  const std::string e = errors_k(R"(
struct Named(var name: String, var n: Int)
struct Maybe(var name: String?, var n: Int)
@StructLayout(LayoutKind.Explicit)
struct Bad(@FieldOffset(4) val s: String, @FieldOffset(0) val n: Long)
fun f(bytes: Array<UByte>) {
    val a = Array<Named>(3)
    val b = Array<Maybe>(3)
    val v = bytes.asRef<Named>(0)
}
fun main() {}
)");
  expect_contains(e, "'Array<Named>(n)' needs an initializer lambda: zero bytes are not a valid Named");
  expect_contains(e, "'asRef' cannot view bytes as Named, which holds references");
  expect_contains(e, "reference field 's' must be at a multiple of 8");
  expect_contains(e, "overlaps field 's', and one of them holds a reference");
  CHECK(e.find("Array<Maybe>") == std::string::npos);  // nullable references start out null
}

TEST(struct_lang_errors) {
  const std::string e = errors_k(std::string(kPoint) + R"(
class C(val p: Point)
fun f(p: Point, c: C, a: ImmutableArray<Point>) {
    p.x = 1
    c.p.x = 2
    a[0].x = 3
    Point(1, 2).x = 4
    ref var r = c.p
    var w = Point(1, 2)
    val same = w == c
    val x: Int = w
    ref var alias = w
    val fn = { alias.x }
}
fun main() {}
)");
  expect_contains(e, "cannot assign to 'x': the struct is a copy or held by a 'val'");
  expect_contains(e, "'ref var' needs a struct that is stored");
  expect_contains(e, "operator '==' cannot be applied to Point and C");
  expect_contains(e, "a lambda cannot capture 'alias'");
  expect_contains(e, "type mismatch: expected Int, found Point");
  expect_contains(errors_k("struct S(val a: Int) {\n fun toString(): String = \"s\"\n}\nfun main() {}\n"),
                  "needs 'override'");
  expect_contains(errors_k("struct S(val a: Int) {\n operator fun equals(o: S): Boolean = true\n}\nfun main() {}\n"),
                  "needs 'fun hashCode(): ULong'");
  expect_contains(errors_k("struct S(val a: Int) {\n override fun equals(o: Any): Boolean = true\n}\nfun main() {}\n"),
                  "a struct method cannot be 'abstract', 'override' or 'final'");
  expect_contains(errors_k("struct A(val b: B)\nstruct B(val a: A)\nfun main() {}\n"), "cannot contain itself");
  CHECK(compile("struct S(val s: String)\nfun main() {}\n", "s.kit").ok());  // references are fields too
  expect_contains(errors_k("@StructLayout(LayoutKind.Explicit)\nstruct S(val a: Int)\nfun main() {}\n"),
                  "needs '@FieldOffset(n)'");
}

// S2: a local smart-cast from a box holds a reference; the struct read from it
// is a copy and cannot be written or aliased.
TEST(struct_lang_smart_cast_copies_are_values) {
  const std::string e = errors_k(R"(import kit.core.*;
struct In(var y: Int)
struct P(var x: Int, var i: In)
fun f(a0: Any, v: ValueType) {
    var a: Any = a0
    if (a is P) { a.x = 9 }
    if (a is P) { a.i.y = 3 }
    when (a) { is P -> a.x++ }
    if (v is P) { v.x += 1 }
    if (a is P) { ref var q = a }
}
fun main() {}
)");
  int copies = 0;
  for (auto at = e.find("cannot assign to 'x': the struct is a copy"); at != std::string::npos;
       at = e.find("cannot assign to 'x': the struct is a copy", at + 1))
    copies++;
  CHECK_EQ(copies, 3);
  expect_contains(e, "cannot assign to 'y': the struct is a copy");
  expect_contains(e, "'ref var' needs a struct that is stored");

}

// S4: `is` in a `when` branch follows the rules of `is`.
TEST(struct_lang_when_type_tests) {
  expect_contains(errors_k(R"(
struct P(val x: Int)
fun test(p: P): Boolean = when (p) {
    is P -> true
    else -> false
}
fun main() {}
)"),
                  "'is' requires a reference operand, found P");
  expect_contains(errors_k(R"(import kit.core.*;
struct P(val x: Int)
struct Q(val x: Int)
fun test(v: ValueType): Boolean = when (v) {
    is Q -> true
    !is P -> false
    else -> true
}
fun test2(n: Int): Boolean = when (n) {
    !is P -> true
    else -> false
}
fun main() {}
)"),
                  "'is' requires a reference operand, found Int");
}
TEST(struct_lang_boxing_errors) {
  const std::string e = errors_k(std::string(kPoint) + R"(
class C : ValueType
fun main() {
    val a: Any = Point(1, 2)
    val same = a == Point(1, 2)
    val n = 1
    val s = n is Point
}
)");
  expect_contains(e, "only structs derive from 'ValueType'");
  expect_contains(e, "operator '==' cannot be applied to Any and Point");
  expect_contains(e, "'is' requires a reference operand, found Int");
}

TEST(struct_lang_generic_errors) {
  const std::string e = errors_k(std::string(kPoint) + R"(
fun main() {
    val l = ArrayList<Point>()
    l[0].x = 5
}
)");
  expect_contains(e, "cannot assign to 'x': the struct is a copy");
}

// Operators and type tests on a boxed primitive.
TEST(struct_lang_primitive_boxing_errors) {
  const std::string e = errors_k("fun main() {\n val a: Any = 1\n val s = \"\"\n println(\"${a == 1} ${s is Int}\")\n}\n");
  expect_contains(e, "operator '==' cannot be applied to Any and Int");
  expect_contains(e, "String is never Int");
}

TEST(struct_lang_optional_errors) {
  const std::string e = errors_k(std::string(kPoint) + R"(
struct Line(val a: Line?)
val g: Point? = null
fun main() {
    g!!.x = 1
    var p: Point? = Point(1, 2)
    val q: Point? = Point(3, 4)
    if (p != null) {
        ref var r = p
    }
    ref var s = p!!
    if (q != null) q.x = 5
    q!!.y = 3
    println("${p == 1}")
}
)");
  expect_contains(e, "struct 'Line' cannot contain itself");
  expect_contains(e, "cannot assign to 'x': the struct is a copy");
  expect_contains(e, "cannot assign to 'x': the struct is a copy or held by a 'val'");
  expect_contains(e, "cannot assign to 'y': the struct is a copy or held by a 'val'");
  expect_contains(e, "'ref var' needs a struct that is stored");
  expect_contains(e, "operator '==' cannot be applied to Point and Int");
}
