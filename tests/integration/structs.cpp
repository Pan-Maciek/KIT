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

// Step 3 of docs/language/structs.md §9: structs may hold references. The GC
// finds them in locals, class fields, arrays, boxes and captures, and stores of
// a struct into an old object mark its cards (run_k also runs in stress mode).
TEST(struct_lang_reference_fields) {
  CHECK_EQ(run_k(R"(import kit.collection.*; import kit.core.*;
class Node(val v: Int) { override fun hashCode(): ULong = v.toULong() }
struct Named(var name: String, var n: Int, var node: Node?)
struct Outer(var a: Named, var tag: Int)
class Holder(var item: Named, var maybe: Named?)
fun label(i: Int): String = "s" + i.toString()
fun main(): Long {
    var x = Named(label(1), 3, Node(7))
    var o = Outer(x, 1)
    val arr = Array<Named>(3) { Named(label(it), it, null) }
    val list = ArrayList<Named>()
    for (i in 0 until 300) list.add(Named(label(i), i, Node(i)))
    val set = HashSet<Named>()
    set.add(Named(label(5), 5, null))
    val any: Any = x
    val f = { x.name.length + o.a.n }
    val h = Holder(Named(label(9), 9, null), null)
    var bits = 0L
    if (x == Named(label(1), 3, x.node)) bits += 1L          // String content, Node identity
    if (x != Named(label(1), 3, Node(7))) bits += 2L
    if (x.hashCode() == Named(label(1), 3, x.node).hashCode()) bits += 4L
    if (set.contains(Named(label(5), 5, null))) bits += 8L
    if ((any as Named).name == "s1" && any is Named) bits += 16L
    if (arr[2].name == "s2" && arr[1].node == null) bits += 32L
    if (h.maybe == null && h.item.name == "s9") bits += 64L
    h.maybe = x
    arr[0].name = label(40)                                    // through a byref into the array
    ref var r = h.item
    r.node = Node(11)                                          // through a byref into the object
    var sum = 0L
    for (n in list) sum += (n.node!!.v + n.name.length).toLong()
    return bits * 1000000L + sum * 10L + (f() + arr[0].name.length + h.item.node!!.v + h.maybe!!.n).toLong()
}
)"),
           127 * 1000000LL + (44850LL + 1090) * 10 + (2 + 3) + 3 + 11 + 3);
}

// Young strings stored into structs that live in old objects and arrays: the
// stores (whole structs, and single fields through byrefs) mark cards, so the
// young collections that follow keep the strings.
TEST(struct_lang_reference_fields_old_to_young) {
  CHECK_EQ(run_k(R"(
struct Entry(var key: String, var value: String?)
class Table(var first: Entry, var count: Int)
fun main(): Long {
    val entries = Array<Entry>(64) { Entry("k" + it.toString(), null) }
    val table = Table(Entry("first", null), 0)
    var junk = 0
    for (round in 0 until 4) {
        for (i in 0 until 2000) junk += ("garbage" + i.toString()).length  // ages the array and the table
        for (i in 0 until 64) {
            if (i % 2 == 0) entries[i] = Entry("e" + i.toString(), "v" + round.toString())
            else entries[i].value = "w" + round.toString()
        }
        table.first = Entry("t" + round.toString(), "x")
        ref var f = table.first
        f.value = "y" + round.toString()
    }
    for (i in 0 until 4000) junk += ("more" + i.toString()).length
    var total = 0L
    for (e in entries) total += (e.key.length + e.value!!.length).toLong()
    return total * 100L + (table.first.key.length + table.first.value!!.length).toLong() + (junk - junk).toLong()
}
)"),
           (10 * 2 + 54 * 3 + 64 * 2) * 100LL + 4);
}

// Only in-place field writes through byrefs (`ref.store.ref`), so no whole-struct
// store marks the card for them.
TEST(struct_lang_reference_fields_in_place_old_to_young) {
  CHECK_EQ(run_k(R"(
struct Entry(var key: String, var value: String?)
fun main(): Long {
    val entries = Array<Entry>(64) { Entry("k" + it.toString(), null) }
    var junk = 0
    for (round in 0 until 4) {
        for (i in 0 until 2000) junk += ("garbage" + i.toString()).length  // ages the array
        for (i in 0 until 64) entries[i].value = "w" + round.toString()
        ref var e = entries[63]
        e.key = "z" + round.toString()
    }
    for (i in 0 until 4000) junk += ("more" + i.toString()).length
    var total = 0L
    for (e in entries) total += (e.key.length + e.value!!.length).toLong()
    return total + (junk - junk).toLong()
}
)"),
           (10 * 2 + 53 * 3 + 64 * 2) * 1LL + 2);
}

// Generic structs (docs/language/structs.md §3): one sequential layout per instantiation, in arrays, class
// fields, other structs, captures and optionals; generated equality and hashing; generic boxes.
TEST(struct_lang_generic_structs) {
  CHECK_EQ(run_k(R"(import kit.core.*; struct Pair<A, B>(var first: A, var second: B) {
    fun swapped(): Pair<B, A> = Pair(second, first)
    fun setFirst(a: A) { first = a }
}
struct Point(var x: Int, var y: Int)
struct Line(val from: Pair<Int, Int>, val to: Pair<Byte, Long>)
class Holder<T>(var p: Pair<T, Int>)
fun <T> dup(x: T): Pair<T, T> = Pair(x, x)
fun <T> firstOf(p: Pair<T, T>): T = p.first
fun main(): Long {
    var total = 0L
    // arrays of generic structs, with references inside
    val arr = Array<Pair<String, Int>>(50) { Pair("s" + it.toString(), it) }
    for (round in 0 until 3) {
        for (i in 0 until 2000) total += ("g" + i.toString()).length.toLong() - ("g" + i.toString()).length.toLong()
        for (i in 0 until 50) arr[i].first = "r" + round.toString() + "x" + i.toString()
    }
    for (p in arr) total += (p.first.length + p.second).toLong()                    // (10*4 + 40*5) + 1225 = 1465
    // a non-generic struct holding instantiations
    val l = Line(Pair(1, 2), Pair(3.toByte(), 4000000000L))
    total += (l.from.first + l.from.second + l.to.first.toInt()).toLong() + l.to.second  // 6 + 4e9
    // class fields and generic functions
    val h = Holder<String>(Pair("abc", 7))
    h.p.second += 1
    total += (h.p.first.length + h.p.second).toLong()                               // 11
    val d = dup(Point(5, 6))
    total += (firstOf(d).x + d.second.y).toLong()                                   // 11
    // equality, hashing and boxing
    val a = Pair("k", 1)
    val b = Pair("k" + "", 1)
    if (a == b) total += 100L
    if (a.hashCode() == b.hashCode()) total += 200L
    val any: Any = a
    val anyB: Any = b
    if (any == anyB) total += 2000L
    if (any is Pair<String, Int>) total += 1000L
    val back = any as Pair<String, Int>
    total += back.second.toLong()                                                   // 1
    // methods that mutate, captures, optionals
    var m = Pair(1, "x")
    m.setFirst(41)
    val f = { m.first + 1 }
    total += f().toLong()                                                           // 42
    val o: Pair<Int, Int>? = if (total > 0L) Pair(9, 10) else null
    total += (o?.second ?: 0).toLong()                                              // 10
    return total
}
)"),
           4000004846LL);
}

TEST(struct_lang_generic_struct_nesting) {
  CHECK_EQ(run_k(R"(struct Pair<A, B>(var first: A, var second: B)
struct Twice<T>(var both: Pair<T, T>, var count: Int, var extra: T?)
fun main(): Long {
    var total = 0L
    val ts = Array<Twice<String>>(20) { Twice(Pair("a" + it.toString(), "b"), it, if (it % 2 == 0) null else "e") }
    for (round in 0 until 3) {
        for (i in 0 until 3000) total += ("junk" + i.toString()).length.toLong() * 0L
        for (i in 0 until 20) {
            ts[i].both.second = "bb" + round.toString()
            ts[i].extra = if (i % 2 == 0) "x" + round.toString() else null
        }
    }
    for (t in ts) total += (t.both.first.length + t.both.second.length + t.count + (t.extra?.length ?: 100)).toLong()
    // 10*2+10*3 + 20*3 + 190 + 10*2 + 10*100 = 50+60+190+20+1000 = 1320
    val ti = Twice(Pair(1, 2), 3, 4)
    val tn = Twice(Pair(1, 2), 3, null)
    total += (ti.both.first + ti.both.second + ti.count + (ti.extra ?: 0) + (tn.extra ?: 50)).toLong()   // 60
    val nested = Pair(Pair(1.toByte(), 2L), Pair(3, 4))
    total += nested.first.second + nested.second.first.toLong()                                        // 5
    if (ti == Twice(Pair(1, 2), 3, 4)) total += 1000L
    if (ti != tn) total += 2000L
    return total
}
)"),
           4385LL);
}

// `call.t` on an instantiation calls the struct's generic equality functions with its arguments.
TEST(struct_lang_generic_structs_in_collections) {
  CHECK_EQ(run_k(R"(import kit.collection.*; struct Pair<A, B>(val first: A, val second: B)
fun main(): Long {
    val m = HashMap<Pair<String, Int>, Long>()
    for (i in 0 until 200) m[Pair("k" + (i % 50).toString(), i % 3)] = i.toLong()
    var total = m.size().toLong() * 1000000L
    val probe = m[Pair("k7", 1)] ?: -1L
    total += probe
    val xs = ArrayList<Pair<Int, Double>>()
    for (i in 0 until 100) xs.add(Pair(i, i.toDouble() * 0.5))
    var s = 0.0
    for (p in xs) s += p.second
    total += s.toLong() * 10L
    if (xs.contains(Pair(3, 1.5))) total += 7L
    return total
}
)"),
           150024914LL);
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


// S1: a by-value argument is the value when it was evaluated, even if a later
// argument calls a method that writes the same struct in place.
TEST(struct_lang_arguments_snapshot_before_writes) {
  CHECK_EQ(run_k(R"(
struct P(var x: Int) {
    fun bump(): Int { x++; return x }
    fun bumped(): P { x++; return this }
}
struct O(var p: P)
fun first(a: P, ignored: Int): Int = a.x
fun main(): Int {
    var p = P(1)
    val direct = first(p, p.bump())          // 1, then p.x = 2
    ref var q = p
    val alias = first(p, q.bump())           // 2, then p.x = 3
    var o = O(P(5))
    val nested = first(o.p, o.p.bump())      // 5, then o.p.x = 6
    var s = P(3)
    val same = if (s == s.bumped()) 1 else 0 // 3 vs 4, then s.x = 4
    val sum = s.x + s.bump()                 // 4 + 5
    return direct * 1000000 + alias * 100000 + p.x * 10000 + nested * 1000 + o.p.x * 100 +
        same * 10 + (sum - s.x)
}
)"),
           1 * 1000000LL + 2 * 100000LL + 3 * 10000LL + 5 * 1000LL + 6 * 100LL + 0 + (9 - 5));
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

// S3: a `when` value condition picks the same equality as `==`.
TEST(struct_lang_when_uses_generic_equality) {
  CHECK_EQ(run_k(R"(
struct P(val x: Int)
struct N(val p: P, val k: Int)
struct Key(var x: Int, var tag: Int) {  // equal by x only
    operator fun equals(other: Key): Boolean = x == other.x
    override fun hashCode(): ULong = x.toULong()
}
class Box(val v: Int)
var calls = 0
fun <T> same(a: T, b: T): Boolean = when (a) {
    b -> true
    else -> false
}
fun <T> counted(a: T): T { calls++; return a }
fun <T> once(a: T, b: T, c: T): Int = when (counted(a)) {
    b -> 1
    c -> 2
    else -> 3
}
fun main(): Int {
    val box = Box(1)
    var bits = 0
    if (same(1, 1)) bits += 1
    if (!same(1, 2)) bits += 2
    if (same(box, box) && !same(box, Box(1))) bits += 4
    if (same(P(1), P(1)) && !same(P(1), P(2))) bits += 8
    if (same(N(P(1), 2), N(P(1), 2)) && !same(N(P(1), 2), N(P(3), 2))) bits += 16
    if (same(Key(1, 5), Key(1, 7)) && !same(Key(1, 5), Key(2, 5))) bits += 32
    if (same("a" + "b", "ab")) bits += 64
    val k = Key(4, 0)
    val r = when (k) { Key(4, 9) -> 1; else -> 0 }
    return bits * 1000 + once(P(2), P(1), P(2)) * 100 + calls * 10 + r
}
)"),
           127 * 1000LL + 2 * 100 + 1 * 10 + 1);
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
TEST(struct_lang_generics) {
  CHECK_EQ(run_point(R"(
struct Big(var a: Long, var p: Point, var f: Double, var flag: Boolean, var b: Byte)
class Box<T>(var v: T) { fun get(): T = v }
trait Maker<T> { fun make(t: T): T }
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

// `P?` keeps the struct at the start of the value and a presence byte in padding (`Padded`, `Tail`, `Nest`)
// or after it (`Point`). `main` returns the number of the first check that fails, or 0.
TEST(struct_lang_optional) {
  CHECK_EQ(run_point(R"(
struct Padded(val a: Byte, val b: Int)
struct Tail(val a: Long, val b: Boolean)
struct Nest(val p: Padded, val c: Short)
struct Seg(var p: Padded)
struct Mod(val v: Int) {
    operator fun equals(other: Mod): Boolean = v % 10 == other.v % 10
    override fun hashCode(): ULong = (v % 10).toULong()
}
class Holder(var p: Point?, var q: Padded?)
class Node(var seg: Nest?)
fun find(i: Int): Point? = if (i % 3 == 0) null else Point(i, i * 2)
fun pad(i: Int): Padded? = if (i % 3 == 0) null else Padded(i.toByte(), i)
fun <T> first(xs: ArrayList<T>, i: Int): T? = if (i < xs.size()) xs[i] else null
fun <T> same(a: T?, b: T?): Boolean = a == b
fun show(p: Point?): String = if (p == null) "-" else "${p.x}:${p.y}"

fun locals(): Boolean {
    var p: Point? = null
    if (p != null || p?.x != null || show(p) != "-" || "$p" != "null") return false
    p = Point(1, 2)
    p?.bump()
    if (show(p) != "2:12" || "$p" != "Point") return false
    if (p == null) return false
    var copy = p
    copy.x = 9
    return show(p) == "2:12" && p!!.sum() == 14 && p?.sum() == 14
}
// The struct inside a `P?` is written through wherever the `P?` is stored writably.
fun writes(): Boolean {
    var p: Point? = Point(1, 2)
    if (p != null) {
        p.x = 20
        p.x += 1
        p.x++
        p.bump()
    }
    p!!.y += 1
    if (show(p) != "23:13") return false
    val h = Holder(find(1), Padded(1.toByte(), 2))
    h.p?.bump()
    h.p!!.x += 100
    val hn: Holder? = h
    hn?.p?.bump()
    if (show(h.p) != "103:22") return false
    h.p = null
    h.p?.bump()
    val a = Array<Point?>(2)
    a[0] = find(1)
    a[0]?.bump()
    a[0]!!.x += 5
    a[1]?.bump()
    var c: Point? = find(1)
    val get = { show(c) }
    c?.bump()
    c!!.x += 3
    val v: Point? = find(1)
    v?.bump()  // a `val` keeps its value
    val n: Seg? = Seg(Padded(1.toByte(), 2))
    var m = n
    if (m != null) m.p = Padded(4.toByte(), 5)
    return show(h.p) == "-" && show(a[0]) == "7:12" && a[1] == null && get() == "5:12" && show(v) == "1:2" &&
        n!!.p.b == 2 && m!!.p.b == 5
}
fun equality(): Boolean {
    val a: Point? = find(1)
    val m: Mod? = Mod(3)
    val none: Mod? = null
    return a == find(1) && a == Point(1, 2) && Point(1, 2) == a && a != find(2) && find(3) == find(6) &&
        a != null && find(3) == null && same(pad(5), pad(5)) && !same(pad(5), pad(3)) &&
        m == Mod(13) && m != none && none == none && same(m, Mod(23)) && !same(m, none) &&
        same<Mod>(null, null) && hashOf(m) == hashOf(Mod(13)) && hashOf(none) == 0uL &&
        hashOf(find(3)) == 0uL && hashOf(a) == hashOf(Point(1, 2))
}
fun layouts(): Boolean {
    val t: Tail? = Tail(7L, true)
    val n: Nest? = Nest(Padded(1.toByte(), 2), 3.toShort())
    val node: Node? = Node(n)
    if (t!!.a != 7L || !t!!.b || n!!.c.toInt() != 3) return false
    if (node?.seg?.p?.b != 2 || node?.seg?.c?.toInt() != 3) return false
    node!!.seg = null
    return node?.seg?.p?.b == null && pad(5)!!.a.toInt() == 5 && pad(5)!!.b == 5
}
fun containers(): Boolean {
    val a = Array<Point?>(5)
    for (i in 0 until 4) a[i] = find(i)
    var s = ""
    for (p in a) s = s + show(p) + ","
    val z = arrayOfNulls<Padded>(2)
    z[1] = pad(4)
    val l = ArrayList<Point?>()
    for (i in 0 until 4) l.add(find(i))
    val pts = ArrayList<Point>()
    pts.add(Point(5, 6))
    val map = HashMap<String, Point>()
    map["a"] = Point(7, 8)
    return s == "-,1:2,2:4,-,-," && z[0] == null && z[1]!!.b == 4 && l.contains(find(2)) && l.contains(null) &&
        !l.contains(Point(3, 6)) && show(l[1]) == "1:2" && show(first(pts, 0)) == "5:6" &&
        show(first(pts, 1)) == "-" && show(map["a"]) == "7:8" && show(map["b"]) == "-"
}
fun casts(): Boolean {
    val a: Any = Point(3, 4)
    val s: Any? = "s"
    val none: Any? = null
    return show(a as? Point) == "3:4" && (s as? Point) == null && (none as? Point) == null
}
fun captures(): Boolean {
    var c: Point? = find(1)
    val get = { show(c) }
    c = find(2)
    val h = Holder(null, pad(1))
    val before = "${show(h.p)}/${h.q?.b}"
    h.p = find(2)
    h.q = null
    return get() == "2:4" && before == "-/1" && show(h.p) == "2:4" && h.q == null
}
fun hot(): Long {
    var sum = 0L
    val keep = ArrayList<Holder>()
    for (i in 0 until 20000) {
        val h = Holder(find(i), pad(i))
        val f = { h.p?.y ?: 1 }
        sum += (f() + (h.q?.b ?: 0)).toLong()
        if (i % 1000 == 0) keep.add(h)
    }
    return if (show(keep[1].p) == "1000:2000") sum else 0L
}
fun main(): Long {
    if (!locals()) return 1L
    if (!equality()) return 2L
    if (!layouts()) return 3L
    if (!containers()) return 4L
    if (!captures()) return 5L
    if (!casts()) return 7L
    if (!writes()) return 8L
    var want = 0L
    for (i in 0 until 20000) want += if (i % 3 == 0) 1L else 3L * i.toLong()
    return if (hot() == want) 0L else 6L
}
)"),
           0);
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

TEST(struct_lang_optional_fields_and_globals) {
  CHECK_EQ(run_point(R"(
struct Pad(val a: Byte, val b: Int)
struct Q(var i: Int?, var d: Double?, var p: Point?, var pad: Pad?, val tail: Byte)
struct Deep(var q: Q?, var n: Long)
struct Mod(val v: Int) {
    operator fun equals(other: Mod): Boolean = v % 10 == other.v % 10
    override fun hashCode(): ULong = (v % 10).toULong()
}
struct W(var m: Mod?)
class H(var q: Q)
var gi: Int? = null
var gp: Point? = Point(1, 2)
var gs: Point = Point(3, 4)
val gv: Point = Point(5, 6)
var gd: Deep = Deep(null, 9L)

fun s(p: Point?): String = if (p == null) "-" else "${p.x},${p.y}"
fun sq(q: Q): String = "${q.i} ${q.d} ${s(q.p)} ${q.pad?.b} ${q.tail.toInt()}"
fun empty(): Q = Q(null, null, null, null, 7.toByte())
fun full(): Q = Q(1, 2.5, Point(8, 9), Pad(1.toByte(), 2), 7.toByte())

fun fields(): Boolean {
    if (sq(empty()) != "null null - null 7" || sq(full()) != "1 2.5 8,9 2 7") return false
    if (empty() != empty() || full() != full() || full() == empty() || hashOf(full()) != hashOf(full())) return false
    val h = H(empty())
    h.q.i = 3
    h.q.p = Point(1, 1)
    h.q.p?.bump()
    h.q.p!!.x += 10
    if (sq(h.q) != "3 null 12,11 null 7") return false
    val a = Array<Q>(2)
    a[1] = full()
    a[1].p?.bump()
    return sq(a[0]) == "null null - null 0" && sq(a[1]) == "1 2.5 9,19 2 7" &&
        W(Mod(3)) == W(Mod(13)) && W(Mod(3)) != W(null) && W(null) == W(null) &&
        hashOf(W(Mod(3))) == hashOf(W(Mod(23)))
}
fun globals(): Boolean {
    if (gi != null || s(gp) != "1,2" || s(gs) != "3,4" || gv.sum() != 11 || gd.q != null || gd.n != 9L) return false
    gi = 5
    gp!!.x = 10
    gs.x = 30
    gs.bump()
    gv.bump()  // a `val` keeps its value
    if (gi != 5 || s(gp) != "10,2" || s(gs) != "31,14" || s(gv) != "5,6") return false
    gp = null
    gp?.bump()
    gd.q = full()
    gd.q!!.i = 42
    gd.q!!.p!!.y = 43
    gd.n++
    if (gp != null || sq(gd.q!!) != "42 2.5 8,43 2 7" || gd.n != 10L) return false
    gp = Point(0, 0)
    gp?.bump()
    ref var r = gs
    r.x = 77
    var t = 0L
    for (i in 0 until 20000) {
        gs = Point(i, i)
        gp = if (i % 2 == 0) Point(i, 0) else null
        t += (gs.x + (gp?.x ?: 0)).toLong()
    }
    return t == 299980000L
}
fun main(): Long {
    if (!fields()) return 1L
    if (!globals()) return 2L
    return 0L
}
)"),
           0);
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
