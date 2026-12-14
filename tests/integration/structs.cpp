// Structs and byrefs (docs/internals/ir.md "Structs"): layouts, copies, byref field
// access, byte views, the verifier's rules and image round trips. Every program
// runs with a normal heap and in GC stress mode.

#include <cstring>

#include "support/compile_helper.h"
#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/verifier.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

Module load(std::string_view src) {
  auto m = parse_module(src, "s.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  auto errs = verify(*m);
  for (const auto& e : errs) std::println(stderr, "  verify: {}", e);
  REQUIRE(errs.empty());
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

std::string verify_errors(std::string_view src) {
  auto m = parse_module(src, "s.kir");
  if (!m) return m.error();
  std::string all;
  for (const auto& e : verify(*m)) all += e + "\n";
  return all;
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

class Box
  virtual take(struct<Point>): struct<Point> = Box.take
end

fun Box.take(%this: ref<Box>, %p: struct<Point>): struct<Point>
  regs %r: byref<struct<Point>>
entry:
  %r = ref.local %p
  call Point.bump(%r)
  ret %p
end

fun virtual_call(): i32
  regs %b: ref<Box>, %p: struct<Point>, %q: struct<Point>, %rp: byref<struct<Point>>, %rq: byref<struct<Point>>
  regs %x: i32, %y: i32, %a: i32, %c: i32
entry:
  %b = new Box
  %x = const.i32 5
  %y = const.i32 6
  %p = call Point.make(%x, %y)
  %q = call.virt Box::take(%b, %p)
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
  auto loaded = image::load(image::save(m, {}), {});
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  CHECK_EQ(print_module(*loaded), text);
  CHECK(verify(*loaded).empty());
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

constexpr std::string_view kPoint = R"(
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

TEST(struct_lang_values_are_copied) {
  CHECK_EQ(run_point(R"(
fun bumped(p: Point): Int {
    var q = p
    q.bump()
    return q.sum() * 100 + p.sum()
}
fun main(): Long {
    var a = Point(1, 2)
    var b = a
    b.x = 100
    val c = Point(3, 4)
    c.bump()                    // on a copy: `c` is a val
    val d = c.moved(5)
    a.bump()
    return a.sum().toLong() * 100000000L + b.sum().toLong() * 100000L + (bumped(c) + c.sum() * 10000 + d.sum()).toLong()
}
)"),
           14 * 100000000LL + 102 * 100000LL + (1807 + 70000 + 12));
}

TEST(struct_lang_places) {
  CHECK_EQ(run_point(R"(
class Shape(var pos: Point, val origin: Point) {
    fun nudge() {
        pos.x += 1
        pos.bump()
        origin.bump()           // a copy
    }
}
fun main(): Long {
    val pts = Array<Point>(3)
    var n = 0
    pts[n++].x = 5
    pts[n].bump()
    ref var r = pts[2]
    r.y = 7
    r = Point(r.y, 9)
    var total = 0L
    for (p in pts) total += p.sum().toLong()
    val s = Shape(Point(1, 1), Point(5, 5))
    s.nudge()
    ref var p = s.pos
    p.x *= 10
    return total * 1000000L + n.toLong() * 100000L + (s.pos.x * 100 + s.pos.y).toLong() * 10L + s.origin.sum().toLong()
}
)"),
           (5 + 11 + 16) * 1000000LL + 100000 + (30 * 100 + 11) * 10 + 10);
}

TEST(struct_lang_nested) {
  CHECK_EQ(run_k(R"(
struct Vec(var x: Int, var y: Int) {
    fun bump() { x++; y++ }
}
struct Body(var pos: Vec, val origin: Vec, var id: Byte)
struct Seg(var a: Body, var len: Long)
class C(var s: Seg)
fun main(): Long {
    var o = Body(Vec(2, 3), Vec(4, 5), 6)
    var p = o.pos
    p.x = 50
    o.pos.y = 30
    o.pos.bump()
    o.origin.bump()              // a copy: `origin` is a val
    val c = C(Seg(o, 7))
    c.s.a.pos.x += 10
    ref var q = c.s.a.pos
    q.y *= 2
    val segs = Array<Seg>(2)
    segs[1].a.pos.bump()
    segs[0] = c.s
    return (o.pos.x * 100 + o.pos.y).toLong() * 1000000L + (o.origin.x * 10 + p.x).toLong() * 10000L +
        (segs[0].a.pos.x * 100 + segs[0].a.pos.y + segs[1].a.pos.x).toLong()
}
)"),
           331 * 1000000LL + 90 * 10000LL + 1300 + 62 + 1);
}

TEST(struct_lang_byte_views) {
  CHECK_EQ(run_k(R"(
@StructLayout(LayoutKind.Explicit)
struct Header(
    @FieldOffset(0) val tag: UByte,
    @FieldOffset(2) var length: UShort,
    @FieldOffset(4) var id: UInt,
    @FieldOffset(0) val word: Int,
)
fun main(): Long {
    val bytes = Array<UByte>(16)
    bytes[4] = 7u
    bytes[6] = 3u
    bytes[7] = 1u
    ref var h = bytes.asRef<Header>(4)
    val before = h.length.toLong()
    h.length = 513u
    bytes.asRef<Header>(4).id = 16909060u
    val copy = bytes.asRef<Header>(4)
    h.id = 1u
    return before * 100000000000L + bytes[6].toLong() * 10000000000L + bytes[7].toLong() * 1000000000L +
        copy.id.toLong() * 10L + h.id.toLong()
}
)"),
           259 * 100000000000LL + 1 * 10000000000LL + 2 * 1000000000LL + 16909060LL * 10 + 1);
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
    val n: Point? = null
    val x: Int = w
    ref var alias = w
    val fn = { alias.x }
}
fun main() {}
)");
  expect_contains(e, "cannot assign to 'x': the struct is a copy or held by a 'val'");
  expect_contains(e, "'ref var' needs a struct that is stored");
  expect_contains(e, "operator '==' cannot be applied to Point and C");
  expect_contains(e, "nullable structs are not supported yet");
  expect_contains(e, "a lambda cannot capture 'alias'");
  expect_contains(e, "type mismatch: expected Int, found Point");
  expect_contains(errors_k("struct S(val a: Int) {\n fun toString(): String = \"s\"\n}\nfun main() {}\n"),
                  "needs 'override'");
  expect_contains(errors_k("struct S(val a: Int) {\n operator fun equals(o: S): Boolean = true\n}\nfun main() {}\n"),
                  "needs 'fun hashCode(): ULong'");
  expect_contains(errors_k("struct S(val a: Int) {\n override fun equals(o: Any): Boolean = true\n}\nfun main() {}\n"),
                  "cannot be 'open', 'abstract', 'override'");
  expect_contains(errors_k("struct A(val b: B)\nstruct B(val a: A)\nfun main() {}\n"), "cannot contain itself");
  expect_contains(errors_k("struct S(val s: String)\nfun main() {}\n"), "a struct field must have a primitive or struct type");
  expect_contains(errors_k("@StructLayout(LayoutKind.Explicit)\nstruct S(val a: Int)\nfun main() {}\n"),
                  "needs '@FieldOffset(n)'");
}

TEST(struct_lang_generics) {
  CHECK_EQ(run_point(R"(
struct Big(var a: Long, var p: Point, var f: Double, var flag: Boolean, var b: Byte)
class Box<T>(var v: T) { fun get(): T = v }
interface Maker<T> { fun make(t: T): T }
class Twice : Maker<Point> { override fun make(t: Point): Point = Point(t.x * 2, t.y * 2) }
fun <T> make(m: Maker<T>, v: T): T = m.make(v)
fun <T> fill(a: Array<T>, v: T) { for (i in 0 until a.size) a[i] = v }
fun <T> same(a: T, b: T): Boolean = a == b
fun <T> hash(a: T): ULong = hashOf(a)
fun <T> count(l: ArrayList<T>, v: T): Long { var n = 0L; for (e in l) if (e == v) n += 1L; return n }
fun main(): Long {
    val l = ArrayList<Point>()
    for (i in 0 until 10) l.add(Point(i, i * 2))
    var copy = l[3]
    copy.x = 100
    var r = (l[3].x + copy.x).toLong()             // 103: get returns a copy
    r = r * 100L + l.indexOf(Point(5, 10)).toLong()  // 5
    val box = Box(Point(1, 2))
    val got = box.get()
    box.v.y = 7
    r = r * 100L + (box.v.y * 10 + got.y).toLong()   // 72
    r = r * 100L + make(Twice(), Point(3, 4)).y.toLong()  // 8
    val a = Array<Point>(3)
    fill(a, Point(7, 8))
    a[2].x = 1
    r = r * 1000L + (a[0].x * 100 + a[2].x * 10 + a[1].y).toLong()  // 718
    // Field by field: NaN equals NaN here, as for a Double type argument.
    val big = Big(1L, Point(2, 3), 0.0 / 0.0, true, (-1).toByte())
    val bigs = ArrayList<Big>()
    bigs.add(big)
    bigs.add(big)
    var other = big
    other.p.y = 100
    r = r * 10L + count(bigs, big)                   // 2
    r = r * 10L + count(bigs, other)                 // 0
    r = r * 10L + (if (same(big, big) && !same(big, other) && hash(big) == hash(bigs[1])) 1L else 0L)
    val set = HashSet<Point>()
    set.add(Point(1, 1))
    set.add(Point(1, 1))
    set.add(Point(2, 2))
    r = r * 10L + set.size().toLong()                // 2
    val (first, n) = (Point(4, 5), 6)
    return r * 100L + (first.x * 10 + n).toLong()    // 46
}
)"),
           103'05'72'08'718'2'0'1'2'46LL);
}

TEST(struct_lang_closures) {
  CHECK_EQ(run_point(R"(
fun <T> holder(v: T): () -> T = { v }
fun <T> replace(v: T, w: T): T { var x = v; val set = { x = w }; set(); return x }
fun apply(p: Point, f: (Point) -> Point): Point = f(p)
fun main(): Long {
    val k = Point(10, 20)
    val f = apply(Point(1, 1)) { a -> Point(a.x + k.x, a.y + k.y) }
    var r = (f.x * 100 + f.y).toLong()               // 1121
    var v = Point(1, 1)
    val bump = { v.x += 10 }
    bump()
    bump()
    v.y = 3
    val see = { v.x * 10 + v.y }
    r = r * 1000L + see().toLong()                   // 213
    v = Point(4, 5)
    r = r * 100L + see().toLong()                    // 45: a captured var is shared
    var c = Point(1, 2)
    val h = holder(c)
    c.x = 9
    r = r * 10L + h().x.toLong()                     // 1: the closure has a copy
    r = r * 10L + replace(Point(1, 2), Point(3, 4)).y.toLong()  // 4
    val l = ArrayList<Point>()
    l.add(Point(1, 2))
    l.add(Point(3, 4))
    var sx = 0
    l.forEach { p -> sx += p.x }
    r = r * 10L + sx.toLong()                        // 4
    return r * 100L + l.map { p -> Point(p.y, p.x) }[1].x.toLong()  // 4
}
)"),
           1121'213'45'1'4'4'04LL);
}

TEST(struct_lang_generics_hot) {
  // Enough iterations for the optimizing tier to look at these functions.
  CHECK_EQ(run_point(R"(
struct Wide(var a: Long, var p: Point, var c: Long)
fun <T> holder(v: T): () -> T = { v }
fun main(): Long {
    val l = ArrayList<Wide>()
    var sum = 0L
    for (i in 0 until 20000) {
        var w = Wide(i.toLong(), Point(i, -i), 7L)
        val get = { w.a + w.c + w.p.x.toLong() }
        w.p.x += 1
        sum += get()
        l.add(w)
        if (l.size() > 50) l.clear()
        sum += holder(w)().a
    }
    return sum
}
)"),
           600'170'000LL - 40'000LL);
}

TEST(struct_lang_value_type_methods) {
  CHECK_EQ(run_point(R"K(
struct Key(var x: Int, var tag: Int) {  // equal by x only
    operator fun equals(other: Key): Boolean = x == other.x
    override fun hashCode(): ULong = x.toULong()
}
struct Outer(var k: Key, var n: Int)
struct Named(var v: Int) {
    override fun toString(): String = "N$v"
}
fun <T> same(a: T, b: T): Boolean = a == b
fun <T> hash(a: T): ULong = hashOf(a)
fun flag(b: Boolean, bit: Long): Long = if (b) bit else 0L
fun main(): Long {
    val p = Point(1, 2)
    val a = Key(1, 10)
    val b = Key(1, 20)
    // Field by field: inherited.
    var r = flag(p == Point(1, 2), 1L) + flag(p != Point(2, 1), 2L) + flag(p.equals(Point(1, 2)), 4L) +
        flag(p.hashCode() == 994uL && hashOf(p) == hash(p), 8L) + flag("$p".endsWith("Point"), 16L)
    // Declared: in direct, generic and nested comparisons.
    r += flag(a == b && a.equals(b) && same(a, b), 32L) + flag(hashOf(a) == 1uL && hash(b) == 1uL, 64L) +
        flag(Outer(a, 1) == Outer(b, 1) && !same(Outer(a, 1), Outer(b, 2)), 128L) +
        flag(Outer(a, 1).hashCode() == 993uL && hash(Outer(b, 1)) == 993uL, 256L) +
        flag("${Named(3)}" == "N3" && Named(3).toString() == "N3", 512L)
    when (b) {
        a -> r += 1024L
        else -> {}
    }
    val set = HashSet<Outer>()
    set.add(Outer(a, 1))
    set.add(Outer(b, 1))
    set.add(Outer(b, 2))
    var n = 0
    for (i in 0 until 20000) {
        val o = Outer(Key(i % 7, i), 0)
        if (o == Outer(Key(3, 0), 0)) n += 1
        if (same(o, Outer(Key(3, 0), 0))) n += 1
    }
    return r * 100000L + set.size().toLong() * 10000L + n.toLong()
}
)K"),
           2047LL * 100000 + 20000 + 5714);
}

TEST(struct_lang_boxing) {
  CHECK_EQ(run_point(R"K(
struct Key(var x: Int, var tag: Int) {
    operator fun equals(other: Key): Boolean = x == other.x
    override fun hashCode(): ULong = x.toULong()
    override fun toString(): String = "Key($x)"
}
class Holder(var item: Any, var v: ValueType?)
fun pick(a: Any): Long = 1L
fun pick(a: Point): Long = 2L
fun only(a: Any): Long = 3L
fun only(a: Int): Long = 4L
fun ret(p: Point): Any = p
fun kind(a: Any?): Long = when (a) {
    is Point -> (a.x * 10 + a.y).toLong()
    is Key -> 100L + a.tag.toLong()
    else -> 0L
}
fun flag(b: Boolean, bit: Long): Long = if (b) bit else 0L
fun main(): Long {
    val p = Point(1, 2)
    var a: Any = p
    var r = flag("$a".endsWith("Point") && a.hashCode() == p.hashCode(), 1L) +
        flag(a.equals(p) && !a.equals(Point(2, 1)) && !a.equals("x") && !a.equals(Key(1, 2)), 2L) +
        flag(a is Point && a !is Key && a is ValueType && a is Any, 4L)
    var q = a as Point                     // unboxing copies
    q.x = 50
    r += flag((a as Point).x == 1 && q.x == 50, 8L)
    if (a is Point) r += flag(a.x + a.y == 3, 16L)
    a = Key(7, 8)
    r += flag("$a" == "Key(7)" && a.equals(Key(7, 100)) && a.hashCode() == 7uL, 32L) +
        flag(pick(p) == 2L && only(p) == 3L, 64L) + flag(kind(ret(p)) == 12L && kind(a) == 108L && kind(null) == 0L, 128L)
    val h = Holder(p, null)
    h.item = Key(2, 3)
    h.v = p
    r += flag(kind(h.item) == 103L && kind(h.v) == 12L, 256L)
    val c = a.hashCode() == 7uL
    val chosen: Any = if (c) Point(3, 4) else "s"
    val other: Any = when { c -> "s"; else -> Point(1, 2) }
    val missing: Any? = null
    val supplier: () -> Any = { Point(5, 6) }
    r += flag(kind(chosen) == 34L && kind(other) == 0L && kind(missing ?: Point(2, 2)) == 22L &&
        kind(supplier()) == 56L, 512L)
    val l = ArrayList<Any>()
    l.add(p)
    l.add(Key(1, 1))
    l.add("s")
    r += flag(l.contains(Point(1, 2)) && l.indexOf(Key(1, 9)) == 1, 1024L)
    val set = HashSet<Any>()
    set.add(p)
    set.add(Point(1, 2))
    set.add(Key(1, 2))
    set.add(Key(1, 3))
    var n = 0
    for (i in 0 until 20000) {
        val o: Any = Point(i, 1)
        if (o is Point) n += o.y
    }
    return r * 100000L + set.size().toLong() * 100000000L + n.toLong()
}
)K"),
           2047LL * 100000 + 2 * 100000000LL + 20000);
}

TEST(struct_lang_boxing_errors) {
  const std::string e = errors_k(std::string(kPoint) + R"(
class C : ValueType()
fun main() {
    val a: Any = Point(1, 2)
    val b = a as? Point
    val same = a == Point(1, 2)
    val n = 1
    val s = n is Point
}
)");
  expect_contains(e, "only structs derive from 'ValueType'");
  expect_contains(e, "'as?' cannot produce a struct");
  expect_contains(e, "operator '==' cannot be applied to Any and Point");
  expect_contains(e, "'is' requires a reference operand, found Int");
  CHECK_EQ(run_point("fun main(): Long { val x: Any = Point(1, 2); return (x as Point).y.toLong() }\n"), 2);
}

TEST(struct_lang_generic_errors) {
  const std::string e = errors_k(std::string(kPoint) + R"(
fun <T> opt(v: T): T? = null
fun main() {
    val m = HashMap<Int, Point>()
    opt(Point(1, 2))
    val l = ArrayList<Point>()
    l[0].x = 5
}
)");
  expect_contains(e, "nullable structs are not supported yet ('Point?' is needed here)");
  expect_contains(e, "cannot assign to 'x': the struct is a copy");
}

TEST(struct_equality_functions) {
  // Named in the struct's declaration; the text and image forms keep them.
  const char* src = R"(
struct P size 8 align 4
  field x: i32 at 0
  field y: i32 at 4
  equals P.eq
end
abstract class Any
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
  expect_contains(verify_errors("struct P size 4 align 4\n  field x: i32 at 0\n  hash f\nend\nfun f()\nentry:\n  ret\nend\n"),
                  "does not have the signature of its hash function");
}

TEST(struct_verifier_rejects) {
  auto with_struct = [](std::string_view body) {
    return std::string("struct P size 8 align 4\n  field x: i32 at 0\n  field y: i32 at 4\nend\n") + std::string(body);
  };
  expect_contains(verify_errors("struct P size 4 align 4\n  field x: i64 at 0\nend\n"), "past the size");
  expect_contains(verify_errors("struct P size 6 align 4\n  field x: i32 at 0\nend\n"), "not a multiple");
  expect_contains(verify_errors("struct P size 8 align 8\n  field x: ref<P> at 0\nend\n"), "unknown class");
  expect_contains(verify_errors("class C\n  field v: i32\nend\nstruct P size 8 align 8\n  field x: ref<C> at 0\nend\n"),
                  "only primitives and structs are allowed");
  // Byrefs cannot leave the frame.
  expect_contains(verify_errors(with_struct("fun f(%p: byref<struct<P>>): byref<struct<P>>\nentry:\n  ret %p\nend\n")),
                  "cannot return a byref");
  expect_contains(verify_errors(with_struct("class C\n  field r: byref<i32>\nend\n")), "has type byref<i32>");
  expect_contains(verify_errors(with_struct("fun f()\n  regs %a: ref<Array<byref<i32>>>\nentry:\n  ret\nend\n")),
                  "array of byrefs");
  expect_contains(verify_errors(with_struct("fun f()\n  regs %r: byref<struct<P>>, %v: struct<P>\nentry:\n"
                                            "  %v = ref.load.t %r\n  ret\nend\n")),
                  "read before it is written");
  // Readonly class fields give no byref.
  expect_contains(verify_errors(with_struct("class C\n  field p: struct<P> readonly\nend\n"
                                            "fun f(%c: ref<C>)\n  regs %r: byref<struct<P>>\nentry:\n"
                                            "  %r = ref.field %c, C::p\n  ret\nend\n")),
                  "is readonly");
  // Views only over mutable byte arrays.
  expect_contains(verify_errors(with_struct("fun f(%b: ref<ImmutableArray<u8>>)\n  regs %r: byref<struct<P>>, %z: i32\nentry:\n"
                                            "  %z = const.i32 0\n  %r = ref.view %b, %z\n  ret\nend\n")),
                  "needs a mutable array");
  // Fields of a struct are reached through byrefs.
  expect_contains(verify_errors(with_struct("fun f(%c: ref)\n  regs %v: i32\nentry:\n  %v = field.load.i32 %c, P::x\n"
                                            "  ret\nend\n")),
                  "use 'ref.field'");
  // Widths follow the field.
  expect_contains(verify_errors(with_struct("fun f(%r: byref<i32>)\n  regs %v: i64\nentry:\n  %v = ref.load.i64 %r\n"
                                            "  ret\nend\n")),
                  "accesses i64");
}
