#include "compiler/support.h"
#include "compiler/image_support.h"
#include "image/image.h"

// `constructor fun`s and object literals (docs/design/construction.md): classes and structs
// are built by functions that write `Person { name = n, age }`, which allocates and stores every field at once.

namespace {

// The IR of function `name`, as text.
std::string ir_of(const kit::Module& m, std::string_view name) {
  const kit::Function* f = m.find(std::string(name));
  REQUIRE(f != nullptr);
  std::string text;
  for (const kit::Block& b : f->blocks)
    for (const kit::Instr& in : b.instrs) text += kit::print_instr(*f, in) + "\n";
  return text;
}

}  // namespace

TEST(construction_values_evaluated_before_allocation) {
  const char* src = R"(
var order = ""
fun side(s: String, v: Int): Int { order = order + s; return v }
class Ord {
  val a: Int
  val b: Int
  val c: Int = side("c", 3)
  constructor fun new(): Ord = Ord { b = side("b", 2), a = side("a", 1) }
}
fun main() {
  val o = Ord()
  println(order)
  println(o.a + o.b * 10 + o.c * 100)
}
)";
  CHECK_EQ(run_output(src), std::string("bac\n321\n"));
  // Written fields in the order written, then the defaults, and only then the object.
  const std::string text = ir_of(compile_ok(src), "Ord::new");
  const auto b = text.find("\"b\"");
  const auto a = text.find("\"a\"");
  const auto c = text.find("\"c\"");
  const auto alloc = text.find("new Ord");
  REQUIRE(b != std::string::npos && a != std::string::npos && c != std::string::npos &&
          alloc != std::string::npos);
  CHECK(b < a);
  CHECK(a < c);
  CHECK(c < alloc);
}

TEST(construction_string_create_inlines_literal_only) {
  const auto m = compile_ok(R"(
import kit.core.*
fun literal(n: Int): String = String.create(n) { i -> i.toUByte() }
fun indirect(n: Int, init: (Int) -> UByte): String = String.create(n, init)
fun main() { println(literal(3)); println(indirect(3) { i -> i.toUByte() }) }
)");
  CHECK(contains(ir_of(m, "literal"), "new.inline"));
  CHECK(contains(ir_of(m, "indirect"), "String::create"));
}

TEST(construction_throwing_initializer_has_no_dead_store) {
  const char* src = R"(
import kit.core.*
fun bytes(n: Int): String = String.create(n) { i -> throw IllegalStateException("byte") }
class Fill {
  private inline val data: Array<Int>
  constructor fun bad(n: Int): Fill = Fill { data = Array<Int>(n) { i -> throw IllegalStateException("elem") } }
  val size: Int get() = data.size
}
fun main() {
  println(bytes(0).length)
  try { bytes(1); println(-1) } catch (e: IllegalStateException) { println(e.message) }
  println(Fill.bad(0).size)
  try { Fill.bad(1); println(-1) } catch (e: IllegalStateException) { println(e.message) }
}
)";
  CHECK_EQ(run_output(src), std::string("0\nbyte\n0\nelem\n"));
  const auto m = compile_ok(src);
  const std::string bytesIr = ir_of(m, "bytes");
  CHECK(contains(bytesIr, "new.inline"));
  CHECK(bytesIr.find("field.array.store") == std::string::npos);
  const std::string fillIr = ir_of(m, "Fill::bad");
  CHECK(contains(fillIr, "new.inline"));
  CHECK(fillIr.find("field.array.store") == std::string::npos);
}

TEST(construction_inline_array_forwarding) {
  const auto m = compile_ok(R"(
class Buffer {
  private inline val cells: Array<Int>
  constructor fun new(n: Int, f: (Int) -> Int): Buffer = Buffer { cells = Array<Int>(n, f) }
  constructor fun make(n: Int, f: (Int) -> Int): Buffer = Buffer { cells = Array<Int>(n, f) }
  constructor fun extra(n: Int, f: (Int) -> Int): Buffer = Buffer { cells = Array<Int>(n + 1, f) }
  fun at(i: Int): Int = cells[i]
}
class Tagged {
  val tag: Int = 7
  private inline val cells: Array<Int>
  constructor fun new(n: Int, f: (Int) -> Int): Tagged = Tagged { cells = Array<Int>(n, f) }
}
fun tagged(): Tagged = Tagged(3) { i -> i }
fun named(): Buffer = Buffer.make(3) { i -> i + 1 }
fun direct(): Buffer = Buffer(3) { i -> i + 2 }
fun changed(): Buffer = Buffer.extra(3) { i -> i }
fun early(): Buffer = Buffer.make(3) { i -> if (i == 1) { return 7 }; i }
fun main(): Int = named().at(1) + direct().at(1) + changed().at(3) + early().at(1) + tagged().tag
)");
  for (auto name : {"named", "direct"}) {
    const auto ir = ir_of(m, name);
    CHECK(contains(ir, "new.inline"));
    CHECK(contains(ir, "field.array.store.i32"));
    CHECK(ir.find("closure.new") == std::string::npos);
    CHECK(ir.find("closure.call") == std::string::npos);
  }
  CHECK(contains(ir_of(m, "tagged"), "Tagged::new"));
  CHECK(contains(ir_of(m, "changed"), "Buffer::extra"));
  CHECK(contains(ir_of(m, "early"), "Buffer::make"));
}

TEST(construction_visibility) {
  CHECK_EQ(run_int(R"(
class A {
  val x: Int
  private constructor fun secret(): A = A { x = 41 }
  internal constructor fun mid(): A = A { x = 1 }
  constructor fun new(): A = A.secret()
}
fun main(): Int = A().x + A.mid().x
)"),
           42);
}

TEST(construction_generic_classes) {
  CHECK_EQ(run_output(R"(
class Box<T> {
  val value: T
  constructor fun new(value: T): Box<T> = Box { value }
  constructor fun of(v: T): Box<T> = Box<T> { value = v }
  constructor fun pair(a: T, b: T): Box<T> = Box { value = a }
  constructor fun pair(a: T): Box<T> = Box { value = a }
  fun get(): T = value
}
fun main() {
  println(Box(3).get())
  println(Box<Int>(4).get())
  println(Box.of(5).get())
  println(Box<Int>.of(6).get())
  println(Box.of<Int>(7).get())
  val b: Box<Long> = Box.of(8L)
  println(b.get())
  println(Box<String>.pair("s", "t").get())
  println(Box.pair(9, 1).get())
}
)"),
           std::string("3\n4\n5\n6\n7\n8\ns\n9\n"));
}

TEST(construction_structs) {
  CHECK_EQ(run_int(R"(
struct Pt {
  val x: Int
  val y: Int
  constructor fun new(x: Int, y: Int): Pt = Pt { x, y }
  constructor fun origin(): Pt = Pt { x = 0, y = 0 }
  fun sum(): Int = x + y
}
fun main(): Int = Pt(1, 2).sum() * 10 + Pt.origin().sum()
)"),
           30);
  CHECK_EQ(run_int(R"(
@StructLayout(LayoutKind.Explicit)
struct S {
  @FieldOffset(0) val a: Int
  @FieldOffset(4) val b: Int
  constructor fun new(a: Int, b: Int): S = S { a, b }
}
fun main(): Int { val s = S(1, 2); return s.a + s.b * 10 }
)"),
           21);
  CHECK_EQ(run_int(R"(
struct G<T> {
  val a: T
  val b: T
  constructor fun new(a: T, b: T): G<T> = G { a, b }
  constructor fun twice(a: T): G<T> = G<T> { a = a, b = a }
}
fun main(): Int { val s = G(1, 2); val t = G.twice(5); return s.a + s.b * 10 + t.b * 100 }
)"),
           521);
}

TEST(construction_inline_arrays) {
  const char* src = R"(
class Buf {
  private inline val data: ImmutableArray<UByte>
  val tag: Int = 7
  constructor fun zeros(n: Int): Buf = Buf { data = ImmutableArray<UByte>(n) }
  constructor fun counted(n: Int): Buf = Buf { data = ImmutableArray<UByte>(n) { i -> (i * 2).toUByte() } }
  constructor fun copy(src: ReadOnlyArray<UByte>, from: Int, len: Int): Buf =
    Buf { data = ImmutableArray<UByte>.copyOf(src, from, len) }
  constructor fun slice(other: Buf, from: Int, len: Int): Buf =
    Buf { data = ImmutableArray.copyOf(other.data, from, len) }
  constructor fun cat(a: Buf, b: Buf): Buf = Buf { data = ImmutableArray<UByte>.copyConcat(a.data, b.data) }
  constructor fun joined(a: ReadOnlyArray<UByte>, b: Buf): Buf = Buf { data = ImmutableArray<UByte>.copyConcat(a, b.data) }
  fun at(i: Int): Int = data[i].toInt()
  val size: Int get() = data.size
}
fun main() {
  val z = Buf.zeros(3)
  println(z.size)
  println(z.at(2))
  val c = Buf.counted(4)
  println(c.at(3))
  val d = Buf.copy(arrayOf<UByte>(9u, 8u, 7u, 6u).toImmutableArray(), 1, 2)
  println(d.at(0))
  println(d.tag)
  val e = Buf.cat(c, d)
  println(e.size)
  println(e.at(5))
  val s = Buf.slice(c, 1, 2)
  println(s.at(0) * 10 + s.at(1))
  val j = Buf.joined(arrayOf<UByte>(1u, 2u).toImmutableArray(), d)
  println(j.size)
  println(j.at(1) * 10 + j.at(2))
}
)";
  CHECK_EQ(run_output(src), std::string("3\n0\n6\n8\n7\n6\n7\n24\n4\n28\n"));
  // The lambda fills the array in place: no closure object is made or called.
  kit::Module m = compile_ok(src);
  const std::string counted = ir_of(m, "Buf::counted");
  CHECK(contains(counted, "new.inline"));
  CHECK(contains(counted, "field.array.store.u8"));
  CHECK(counted.find("closure.new") == std::string::npos);
  CHECK(counted.find("closure.call") == std::string::npos);
  // `copyOf` and `copyConcat` read the sources with checked loads.
  CHECK(contains(ir_of(m, "Buf::copy"), "array.load.u8"));
  CHECK(contains(ir_of(m, "Buf::slice"), "field.array.load.u8"));
  CHECK_EQ(count_of(ir_of(m, "Buf::cat"), "field.array.store.u8"), 2u);
  // A lambda that is not written out still works (through the closure).
  CHECK_EQ(run_int(R"(
class Buf {
  private inline val data: Array<Int>
  constructor fun with(n: Int, f: (Int) -> Int): Buf = Buf { data = Array<Int>(n, f) }
  constructor fun early(n: Int): Buf = Buf { data = Array<Int>(n) { i ->
    if (i > 1) { return 5 }
    i
  } }
  fun at(i: Int): Int = data[i]
}
fun main(): Int = Buf.with(3) { i -> i + 10 }.at(2) * 10 + Buf.early(4).at(3) + Buf.early(4).at(1)
)"),
           126);
}

TEST(construction_ir_names_and_image_roundtrip) {
  const char* src = R"(
class Person {
  val name: String
  constructor fun new(name: String): Person = Person { name }
  constructor fun named(name: String): Person = Person { name }
}
fun main(): Int = Person("a").name.length + Person.named("bc").name.length
)";
  kit::Module m = compile_ok(src);
  CHECK(m.find("Person::new") != nullptr);
  CHECK(m.find("Person::named") != nullptr);
  CHECK(m.find("Person::init") == nullptr);
  // The binary image keeps them: `new` is also an instruction name, and still a function name.
  auto kimg = compile_kimg(std::array{SourceFile{"t.kit", src}});
  REQUIRE(kimg.has_value());
  auto loaded = kit::image::load(*kimg);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  CHECK(loaded->find("Person::new") != nullptr);
  const auto* main = loaded->find("main");
  REQUIRE(main);
  CHECK(std::ranges::any_of(main->calls, [](const kit::CallInfo& call) { return call.callee == "Person::new"; }));
  kit::Vm vm(*loaded);
  auto r = vm.call("main", {});
  REQUIRE(r.has_value());
  CHECK_EQ(r->as_i32(), 3);
}
