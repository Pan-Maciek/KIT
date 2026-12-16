// Structs and byrefs (docs/internals/ir.md "Structs"): layouts, copies, byref field
// access, byte views, the verifier's rules and image round trips. Every program
// runs with a normal heap and in GC stress mode.

#include <cstring>

#include "support/compile_helper.h"
#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

Module load(std::string_view src) {
  auto m = parse_module(src, "s.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  return std::move(*m);
}

int64_t run(const Module& m, std::string_view fn, std::vector<Value> args = {}) {
  int64_t result = 0;
  for (bool stress : {false, true}) {
    Vm vm(m, HeapOptions{.stress = stress});
    auto r = vm.call(fn, args);
    if (!r) std::println(stderr, "  runtime error (stress={}): {}", stress, r.error());
    REQUIRE(r.has_value());
    if (!stress) result = r->as_i64();
    else CHECK_EQ(r->as_i64(), result);
  }
  return result;
}

std::string run_error(const Module& m, std::string_view fn, std::vector<Value> args = {}) {
  Vm vm(m);
  auto r = vm.call(fn, args);
  REQUIRE(!r.has_value());
  return r.error();
}

void expect_contains(const std::string& haystack, std::string_view needle) {
  if (haystack.find(needle) == std::string::npos) {
    std::println(stderr, "  expected to find: {}\n  in: {}", needle, haystack);
    CHECK(false);
  }
}

constexpr std::string_view kStructs = R"(
struct Point size 8 align 4
  field x: i32 at 0
  field y: i32 at 4
end

struct Header size 12 align 4
  field tag: u8 at 0
  field flags: u8 at 1
  field length: u16 at 2
  field id: u32 at 4
  field on: bool at 8
  field all: i32 at 0
end

class Shape
  field pos: struct<Point>
  field name: i32
end

fun Point.sum(%this: byref<struct<Point>>): i32
  regs %px: byref<i32>, %py: byref<i32>, %x: i32, %y: i32, %r: i32
entry:
  %px = ref.field %this, Point::x
  %py = ref.field %this, Point::y
  %x = ref.load.i32 %px
  %y = ref.load.i32 %py
  %r = add.i32 %x, %y
  ret %r
end

fun Point.bump(%this: byref<struct<Point>>)
  regs %px: byref<i32>, %x: i32
entry:
  %px = ref.field %this, Point::x
  %x = ref.load.i32 %px
  %x = add.i32 %x, 1
  ref.store.i32 %px, %x
  ret
end

fun Point.make(%x: i32, %y: i32): struct<Point>
  regs %p: struct<Point>, %r: byref<struct<Point>>, %f: byref<i32>
entry:
  %r = ref.local %p
  %f = ref.field %r, Point::x
  ref.store.i32 %f, %x
  %f = ref.field %r, Point::y
  ref.store.i32 %f, %y
  ret %p
end

; A parameter is a copy: writing it does not change the caller's struct.
fun mutate_copy(%p: struct<Point>): i32
  regs %r: byref<struct<Point>>, %v: i32
entry:
  %r = ref.local %p
  call Point.bump(%r)
  %v = call Point.sum(%r)
  ret %v
end

fun copies(): i32
  regs %a: struct<Point>, %b: struct<Point>, %ra: byref<struct<Point>>, %rb: byref<struct<Point>>
  regs %x: i32, %y: i32, %s: i32, %t: i32, %u: i32, %k: i32
entry:
  %x = const.i32 3
  %y = const.i32 4
  %a = call Point.make(%x, %y)
  %b = mov %a
  %rb = ref.local %b
  call Point.bump(%rb)
  %s = call mutate_copy(%a)
  %ra = ref.local %a
  %t = call Point.sum(%ra)
  %u = call Point.sum(%rb)
  %k = mul.i32 %s, 10000
  %t = mul.i32 %t, 100
  %k = add.i32 %k, %t
  %k = add.i32 %k, %u
  ret %k
end

fun zeroed(): i32
  regs %a: struct<Point>, %r: byref<struct<Point>>, %v: i32
entry:
  %a = default
  %r = ref.local %a
  %v = call Point.sum(%r)
  ret %v
end

; Flat array of structs: in-place writes through byrefs, copies out, whole stores.
fun arrays(): i32
  regs %pts: ref<Array<struct<Point>>>, %n: i32, %i: i32, %r: byref<struct<Point>>, %px: byref<i32>
  regs %c: bool, %p: struct<Point>, %rp: byref<struct<Point>>, %acc: i32, %v: i32, %k: i32
  regs %imm1: i32
entry:
  %n = const.i32 100
  %pts = array.new.t %n
  %i = const.i32 0
  jmp fill
fill:
  %r = ref.elem %pts, %i
  %px = ref.field %r, Point::x
  ref.store.i32 %px, %i
  %px = ref.field %r, Point::y
  %k = mul.i32 %i, 2
  ref.store.i32 %px, %k
  %i = add.i32 %i, 1
  %c = lt.i32 %i, %n
  br %c, fill, copy
copy:
  %imm1 = const.i32 5
  %p = array.load.t %pts, %imm1
  %rp = ref.local %p
  call Point.bump(%rp)
  %imm1 = const.i32 0
  array.store.t %pts, %imm1, %p
  %acc = const.i32 0
  %i = const.i32 0
  jmp sum
sum:
  %r = ref.elem %pts, %i
  %v = call Point.sum(%r)
  %acc = add.i32 %acc, %v
  %i = add.i32 %i, 1
  %c = lt.i32 %i, %n
  br %c, sum, done
done:
  ret %acc
end

; A byref keeps the array alive (and follows it when it moves).
fun interior(): i32
  regs %pts: ref<Array<struct<Point>>>, %r: byref<struct<Point>>, %px: byref<i32>, %n: i32, %v: i32
  regs %g: ref<Array<i32>>, %i: i32, %c: bool
  regs %imm0: i32
entry:
  %n = const.i32 3
  %pts = array.new.t %n
  %r = ref.elem %pts, 2
  %px = ref.field %r, Point::y
  %pts = default
  %i = const.i32 0
  jmp churn
churn:
  %imm0 = const.i32 1000
  %g = array.new.i32 %imm0
  %i = add.i32 %i, 1
  %c = lt.i32 %i, 50
  br %c, churn, done
done:
  %v = const.i32 77
  ref.store.i32 %px, %v
  %v = ref.load.i32 %px
  ret %v
end

fun class_field(): i32
  regs %s: ref<Shape>, %r: byref<struct<Point>>, %p: struct<Point>, %q: struct<Point>, %rq: byref<struct<Point>>
  regs %x: i32, %y: i32, %v: i32, %w: i32
entry:
  %s = new Shape
  %x = const.i32 10
  %y = const.i32 20
  %p = call Point.make(%x, %y)
  field.store.t %s, Shape::pos, %p
  %r = ref.field %s, Shape::pos
  call Point.bump(%r)
  %q = field.load.t %s, Shape::pos
  call Point.bump(%r)
  %rq = ref.local %q
  %v = call Point.sum(%rq)
  %w = call Point.sum(%r)
  %v = mul.i32 %v, 100
  %v = add.i32 %v, %w
  ret %v
end

; Reads a header straight out of bytes, and writes back through the view.
fun view(): i64
  regs %b: ref<Array<u8>>, %h: byref<struct<Header>>, %t: byref<u8>, %u: byref<u16>, %w: byref<i32>, %o: byref<bool>
  regs %v: i32, %len: i32, %id: u32, %on: bool, %all: i32, %acc: i64, %k: i64, %x: i64
  regs %imm0: i32, %imm1: i32, %imm2: i32
entry:
  %imm0 = const.i32 32
  %b = array.new.u8 %imm0
  %v = const.i32 7
  %imm1 = const.i32 4
  array.store.u8 %b, %imm1, %v
  %v = const.i32 9
  %imm1 = const.i32 5
  array.store.u8 %b, %imm1, %v
  %imm1 = const.i32 6
  %imm2 = const.i32 200
  array.store.u8 %b, %imm1, %imm2
  %imm1 = const.i32 8
  %imm2 = const.i32 1
  array.store.u8 %b, %imm1, %imm2
  %imm1 = const.i32 12
  %imm2 = const.i32 5
  array.store.u8 %b, %imm1, %imm2
  %imm1 = const.i32 4
  %h = ref.view %b, %imm1
  %t = ref.field %h, Header::tag
  %v = ref.load.u8 %t
  %acc = i32.to.i64 %v
  %u = ref.field %h, Header::length
  %len = ref.load.u16 %u
  %k = i32.to.i64 %len
  %acc = mul.i64 %acc, 100000
  %acc = add.i64 %acc, %k
  %o = ref.field %h, Header::on
  %on = ref.load.bool %o
  br %on, yes, no
yes:
  %acc = mul.i64 %acc, 10
  %acc = add.i64 %acc, 1
  jmp write
no:
  %acc = mul.i64 %acc, 10
  jmp write
write:
  %w = ref.field %h, Header::all
  %all = const.i32 16909060
  ref.store.i32 %w, %all
  %imm1 = const.i32 4
  %v = array.load.u8 %b, %imm1
  %k = i32.to.i64 %v
  %acc = mul.i64 %acc, 100
  %acc = add.i64 %acc, %k
  ret %acc
end

fun view_copy(%off: i32): i32
  regs %b: ref<Array<u8>>, %h: byref<struct<Point>>, %p: struct<Point>, %r: byref<struct<Point>>, %v: i32
  regs %imm0: i32, %imm1: i32, %imm2: i32
entry:
  %imm0 = const.i32 16
  %b = array.new.u8 %imm0
  %imm1 = const.i32 0
  %imm2 = const.i32 1
  array.store.u8 %b, %imm1, %imm2
  %imm1 = const.i32 4
  %imm2 = const.i32 2
  array.store.u8 %b, %imm1, %imm2
  %imm1 = const.i32 8
  %imm2 = const.i32 3
  array.store.u8 %b, %imm1, %imm2
  %h = ref.view %b, %off
  %p = ref.load.t %h
  %r = ref.local %p
  %v = call Point.sum(%r)
  ret %v
end

fun hot(%n: i32): i64
  regs %p: struct<Point>, %q: struct<Point>, %r: byref<struct<Point>>, %i: i32, %x: i32, %y: i32, %c: bool, %v: i32
  regs %acc: i64, %k: i64
entry:
  %i = const.i32 0
  %acc = const.i64 0
  %x = const.i32 1
  %y = const.i32 2
  %p = call Point.make(%x, %y)
  jmp loop
loop:
  %q = mov %p
  %r = ref.local %q
  call Point.bump(%r)
  %v = call mutate_copy(%q)
  %k = i32.to.i64 %v
  %acc = add.i64 %acc, %k
  %i = add.i32 %i, 1
  %c = lt.i32 %i, %n
  br %c, loop, done
done:
  ret %acc
end

interface Taker
  virtual take(struct<Point>): struct<Point>
end

class Box
  iface Taker
  implement Taker::take[struct<Point>] = Box.take
end

fun Box.take(%this: ref<Box>, %p: struct<Point>): struct<Point>
  regs %r: byref<struct<Point>>
entry:
  %r = ref.local %p
  call Point.bump(%r)
  ret %p
end

fun virtual_call(): i32
  regs %b: ref<Box>, %t: ref<Taker>, %p: struct<Point>, %q: struct<Point>, %rp: byref<struct<Point>>, %rq: byref<struct<Point>>
  regs %x: i32, %y: i32, %a: i32, %c: i32
entry:
  %b = new Box
  %t = mov %b
  %x = const.i32 5
  %y = const.i32 6
  %p = call Point.make(%x, %y)
  %q = call.iface Taker::take(%t, %p)
  %rp = ref.local %p
  %rq = ref.local %q
  %a = call Point.sum(%rp)
  %c = call Point.sum(%rq)
  %a = mul.i32 %a, 100
  %a = add.i32 %a, %c
  ret %a
end
fun lam(%env: ref, %p: struct<Point>): struct<Point> captures i32
  regs %r: byref<struct<Point>>, %px: byref<i32>, %k: i32, %v: i32
entry:
  %r = ref.local %p
  %px = ref.field %r, Point::x
  %k = closure.cap %env, 0
  %v = ref.load.i32 %px
  %v = add.i32 %v, %k
  ref.store.i32 %px, %v
  ret %p
end

fun closure_call(): i32
  regs %f: ref<fn<(struct<Point>) -> struct<Point>>>, %p: struct<Point>, %q: struct<Point>
  regs %rp: byref<struct<Point>>, %rq: byref<struct<Point>>, %k: i32, %x: i32, %y: i32, %a: i32, %c: i32
entry:
  %k = const.i32 100
  %f = closure.new lam(%k) !site 1
  %x = const.i32 5
  %y = const.i32 6
  %p = call Point.make(%x, %y)
  %q = closure.call %f(%p)
  %rp = ref.local %p
  %rq = ref.local %q
  %a = call Point.sum(%rp)
  %c = call Point.sum(%rq)
  %a = mul.i32 %a, %k
  %a = add.i32 %a, %c
  ret %a
end
)";

}  // namespace

TEST(struct_copy_semantics) {
  Module m = load(kStructs);
  // mutate_copy sees 4+4 = 8; `a` stays 3+4 = 7; `b` was bumped to 4+4 = 8.
  CHECK_EQ(run(m, "copies"), 8 * 10000 + 7 * 100 + 8);
  CHECK_EQ(run(m, "zeroed"), 0);
}

TEST(struct_arrays_and_byrefs) {
  Module m = load(kStructs);
  // Sum of i + 2i over 0..99, with element 0 replaced by element 5 bumped: (6 + 10).
  CHECK_EQ(run(m, "arrays"), 3 * 4950 + 16);
  CHECK_EQ(run(m, "interior"), 77);
}

TEST(struct_in_class_and_virtual_calls) {
  Module m = load(kStructs);
  // q was copied after one bump (11 + 20), the field then had two (12 + 20).
  CHECK_EQ(run(m, "class_field"), 31 * 100 + 32);
  CHECK_EQ(run(m, "virtual_call"), 11 * 100 + 12);
  CHECK_EQ(run(m, "closure_call"), 11 * 100 + 111);
}

TEST(struct_byte_views) {
  Module m = load(kStructs);
  // tag 7, length 200*256 + 0... : the bytes 7, 9, 200, 0 at offset 4.
  CHECK_EQ(run(m, "view"), ((7 * 100000 + 200) * 10 + 1) * 100 + 4);
  CHECK_EQ(run(m, "view_copy", {Value::of_i32(0)}), 3);
  CHECK_EQ(run(m, "view_copy", {Value::of_i32(4)}), 5);
  CHECK_EQ(run(m, "view_copy", {Value::of_i32(8)}), 3);
  expect_contains(run_error(m, "view_copy", {Value::of_i32(9)}),
                  "byte view of 8 bytes at offset 9 is out of bounds for length 16");
  expect_contains(run_error(m, "view_copy", {Value::of_i32(-1)}), "offset -1 is out of bounds");
}

TEST(struct_hot_code) {
  Module m = load(kStructs);
  // Enough iterations to tier up (and through OSR) with struct and byref registers.
  // q = (2, 2), then mutate_copy adds one more: 3 + 2 = 5 per iteration.
  CHECK_EQ(run(m, "hot", {Value::of_i32(100000)}), 500000);
}

TEST(struct_print_and_image_round_trip) {
  Module m = load(kStructs);
  const std::string text = print_module(m);
  auto again = parse_module(text, "again.kir");
  REQUIRE(again.has_value());
  CHECK_EQ(print_module(*again), text);
  CHECK(*again == m);
}

namespace {

// A .k program's `main(): Long`, normal and in GC stress mode.
int64_t run_k(std::string_view src) {
  auto r = compile(src, "s.k");
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  CHECK(!r.verifier_failed);
  REQUIRE(r.ok());
  return run(*r.module, "main");
}

std::string errors_k(std::string_view src) {
  auto r = compile(src, "s.k");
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

int64_t run_point(std::string_view body) { return run_k(std::string(kPoint) + std::string(body)); }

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
)", "s.k");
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
  CHECK(print_module(m).find("  box struct<P> value\n") != std::string::npos);
  CHECK_EQ(run(m, "main"), 9);

  constexpr std::string_view kBoxText = R"(struct P size 4 align 4
  field x: i32 at 0
end

interface Any
end

class P.__box
  box struct<P> value
  field value: struct<P>
  iface Any
end
)";
  auto parsed = parse_module(kBoxText, "box.kir");
  if (!parsed) std::println(stderr, "  {}", parsed.error());
  REQUIRE(parsed.has_value());
  CHECK(parsed->find_class("P.__box")->box_of == Type::struct_("P"));
  CHECK_EQ(parsed->structs[0].box_class, parsed->class_index("P.__box"));
  CHECK_EQ(print_module(*parsed), std::string(kBoxText));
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
  CHECK(compile("struct S(val s: String)\nfun main() {}\n", "s.k").ok());  // references are fields too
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
  CHECK_EQ(run_k(R"(import kit.core.*;
struct P(var x: Int)
fun main(): Int {
    var a: Any = P(1)
    var p = a as P
    p.x = 9
    var n = 0
    if (a is P) n = a.x
    return p.x * 100 + (a as P).x * 10 + n
}
)"),
           911);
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
  CHECK_EQ(run_k(R"(import kit.core.*;
struct P(val x: Int)
struct Q(val y: Int)
var evals = 0
fun pick(a: Any?): Any? { evals++; return a }
fun t(a: Any?): Int {
    if (a is P) {
        return when (a) {      // tests the box `a` already holds
            is P -> a.x
            else -> 0
        }
    }
    return when (pick(a)) {
        null -> -2
        !is P -> when (a) {
            is Q -> a.y
            else -> -1
        }
        else -> 5
    }
}
fun main(): Int = t(P(7)) * 10000 + t(Q(3)) * 1000 + (t("s") + 2) * 100 + (t(null) + 3) * 10 + evals
)"),
           7 * 10000LL + 3 * 1000LL + 1 * 100LL + 1 * 10LL + 3);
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
  CHECK_EQ(run_point("fun main(): Long { val x: Any = Point(1, 2); return (x as Point).y.toLong() }\n"), 2);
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

// A primitive converts to `Any` by boxing, and `is`, `as` and smart casts read it back. `main` returns the
// number of the first check that fails, or 0.
TEST(struct_lang_primitive_boxing) {
  CHECK_EQ(run_point(R"(
class H(var a: Any?)
var g: Any = 0
fun id(a: Any): Any = a
fun show(a: Any?): String = "$a"
fun pick(x: Int): String = "int"
fun pick(x: Any): String = "any"
fun kind(a: Any?): String = when (a) {
    null -> "null"
    is Int -> "Int ${a + 1}"
    is Long -> "Long ${a * 2L}"
    is Double -> "Double ${a + 0.5}"
    is Boolean -> "Boolean ${!a}"
    is Char -> "Char $a"
    is Byte -> "Byte $a"
    is UByte -> "UByte $a"
    is Short -> "Short $a"
    is UShort -> "UShort $a"
    is UInt -> "UInt $a"
    is ULong -> "ULong $a"
    is String -> "String $a"
    is Point -> "Point ${a.x}"
    else -> "other"
}

fun kinds(): Boolean {
    var s = ""
    for (x in arrayOf<Any?>(null, 1, 2L, 1.5, true, 'c', (-3).toByte(), 200.toUByte(), (-4).toShort(),
        500.toUShort(), 7u, 8uL, "s", Point(9, 0), H(null))) s = s + kind(x) + ";"
    return s == "null;Int 2;Long 4;Double 2.0;Boolean false;Char c;Byte -3;UByte 200;Short -4;UShort 500;" +
        "UInt 7;ULong 8;String s;Point 9;other;"
}
fun conversions(): Boolean {
    val a: Any = 1
    if (!(a is Int && a !is Long && a.equals(1) && !a.equals(2) && !(a as Any).equals(1L) && a.hashCode() == hashOf(1))) return false
    if (pick(1) != "int" || pick(a as Any) != "any" || "${id(5)}${show(null)}${show(3)}" != "5null3") return false
    if (1.toString() + 'c'.toString() + 2.5.toString() != "1c2.5" || !5.equals(5) || 5.equals(6) ||
        5.hashCode() != hashOf(5)) return false
    var k: Int? = null
    if (k?.toString() != null) return false
    k = 3
    if (k?.toString() != "3" || k.toString() != "3") return false
    var i: Int? = null
    val none: Any? = i
    if (show(i) != "null") return false
    i = 4
    val some: Any? = i
    val elvis: Any? = i ?: "none"
    var p: Point? = null
    if (kind(p) != "null") return false
    p = Point(2, 0)
    val boxed: Any? = p
    g = 10
    val h = H(1.5)
    h.a = 'z'
    val pickIf: Any = if (g is Int) 2 else "no"
    val f: () -> Any = { 7 }
    return none == null && "$some $elvis" == "4 4" && kind(boxed) == "Point 2" && g as Int == 10 &&
        (g as? Long) == null && (g as? Int) == 10 && kind(h.a) == "Char z" && "$pickIf ${f()}" == "2 7"
}
fun collections(): Boolean {
    val l = ArrayList<Any>()
    l.add(1)
    l.add("two")
    val s = HashSet<Any>()
    s.add(1)
    s.add(1)
    s.add(1L)
    s.add(0.0 / 0.0)
    s.add(0.0 / 0.0)
    val m = HashMap<Any, Int>()
    m[1] = 2
    var sum = 0L
    val keep = ArrayList<Any>()
    for (n in 0 until 20000) {
        val v: Any = n
        if (v is Int) sum += v.toLong()
        if (n % 1000 == 0) keep.add(v)
    }
    return l.contains(1) && !l.contains(3) && s.size() == 3 && s.contains(1) && m[1] == 2 && m[2] == null &&
        sum == 199990000L && keep[3].equals(3000)
}
fun main(): Long {
    if (!kinds()) return 1L
    if (!conversions()) return 2L
    if (!collections()) return 3L
    return 0L
}
)"),
           0);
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

TEST(struct_equality_functions) {
  // Named in the struct's declaration; the text and image forms keep them.
  const char* src = R"(
struct P size 8 align 4
  field x: i32 at 0
  field y: i32 at 4
  equals P.eq
end
interface Any
  virtual equals(ref<Any>): bool
  virtual hashCode(): u64
end
fun P.eq(%a: struct<P>, %b: struct<P>): bool
  regs %r: bool
entry:
  %r = const.bool true
  ret %r
end
fun main(): i64
  regs %a: struct<P>, %b: struct<P>, %ra: byref<struct<P>>, %x: byref<i32>, %one: i32, %e: bool, %n: i64
entry:
  %a = default
  %b = default
  %ra = ref.local %b
  %x = ref.field %ra, P::x
  %one = const.i32 1
  ref.store.i32 %x, %one
  %e = call.t Any::equals(%a, %b)
  br %e, yes, no
yes:
  %n = const.i64 1
  ret %n
no:
  %n = const.i64 0
  ret %n
end
)";
  CHECK_EQ(run(load(src), "main", {}), 1);
}
