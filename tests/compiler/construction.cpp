#include "compiler/support.h"
#include "compiler/image_support.h"
#include "image/image.h"
#include "ir/printer.h"

// `constructor fun`s and object literals (docs/design/object-construction.md, stage 2): classes and structs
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

TEST(construction_named_overloaded_and_new) {
  CHECK_EQ(run_output(R"(
class Person {
  val name: String
  var age: Int
  constructor fun new(name: String): Person = Person { name = name, age = 1 }
  constructor fun of(name: String, age: Int): Person = Person { name, age }
  constructor fun of(age: Int): Person = Person { name = "anon", age }
  constructor fun twin(p: Person): Person {
    val a = p.age + 100
    return Person { name = p.name, age = a }
  }
  fun show(): String = "$name:$age"
}
fun main() {
  println(Person("bob").show())
  println(Person.of("al", 4).show())
  println(Person.of(9).show())
  println(Person.twin(Person.of("z", 2)).show())
}
)"),
           std::string("bob:1\nal:4\nanon:9\nz:102\n"));
}

TEST(construction_literal_forms_defaults_and_lateinit) {
  CHECK_EQ(run_output(R"(
class Cfg {
  val name: String
  val size: Int = 10
  var flag: Boolean = false
  lateinit var note: String
  constructor fun plain(name: String): Cfg = Cfg { name }
  constructor fun big(name: String): Cfg = Cfg { name = name, size = 99, flag = true }
  constructor fun multi(name: String): Cfg = Cfg {
    name
    size = 7,
    flag = true,
  }
  fun show(): String = "$name $size $flag"
}
class Empty {
  var n: Int = 3
  constructor fun new(): Empty = Empty { }
  constructor fun braces(): Empty = Empty {}
}
fun main() {
  println(Cfg.plain("a").show())
  println(Cfg.big("b").show())
  println(Cfg.multi("c").show())
  println(Empty().n + Empty.braces().n)
}
)"),
           std::string("a 10 false\nb 99 true\nc 7 true\n6\n"));
}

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

TEST(construction_failable_constructors) {
  CHECK_EQ(run_output(R"(
error object Bad
error object Zero
class Item {
  val label: String
  constructor fun new(label: String): Item = Item { label }
  constructor fun checked(label: String): Bad!Item {
    if (label == "") return Bad
    return Item { label = label }
  }
  constructor fun maybe(label: String): Item? {
    if (label == "") return null
    return Item { label }
  }
  constructor fun trapping(n: Int): !Item {
    if (n < 0) return Zero
    return Item { label = "t" + n.toString() }
  }
}
fun main() {
  println(Item.maybe("")?.label ?: "none")
  println(Item.maybe("q")?.label ?: "some")
  val r = try Item.checked("") catch { else -> Item("fallback") }
  println(r.label)
  println((try Item.checked("ok") catch { else -> Item("bad") }).label)
  println((try Item.trapping(3) catch { else -> Item("bad") }).label)
  try Item.trapping(-1) catch { is Zero -> println("zero") }
}
)"),
           std::string("none\nq\nfallback\nok\nt3\nzero\n"));
}

TEST(construction_visibility) {
  CHECK(contains(compile_err(R"(
class A {
  val x: Int
  private constructor fun secret(): A = A { x = 1 }
  constructor fun new(): A = A.secret()
}
fun main() { A.secret() }
)"),
                 "cannot access 'secret': it is private in 'A'"));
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

TEST(construction_errors) {
  auto err = [](std::string_view decls, std::string_view main = "fun main() {}") {
    return compile_err(std::string(decls) + "\n" + std::string(main) + "\n");
  };
  // Constructor functions replace the primary constructor and `init` blocks.
  CHECK(contains(err("class A(val x: Int) { constructor fun new(): A = A { x = 1 } }"),
                 "declares 'constructor fun's, so it cannot also have a primary constructor"));
  CHECK(contains(err("class A { val x: Int\n init { }\n constructor fun new(): A = A { x = 1 } }"),
                 "so it cannot have 'init' blocks"));
  CHECK(contains(err("class A { val x: Int\n constructor fun new(): A = A { x = this.x } }"),
                 "'this' is not defined in this context"));
  CHECK(contains(err("class A { val x: Int\n fun f(): Int = 1\n constructor fun new(): A = A { x = f() } }"),
                 "unresolved reference 'f'"));
  // The literal is a constructor function's.
  CHECK(contains(err("class A { val x: Int\n constructor fun new(): A = A { x = 1 } }",
                     "fun main() { val a = A { x = 1 } }"),
                 "error:"));
  CHECK(contains(err("class A { val x: Int\n val y: Int\n constructor fun new(): A = A { x = 1 } }"),
                 "does not set the field 'y' of 'A'"));
  CHECK(contains(err("class A { val x: Int\n constructor fun new(): A = A { x = 1, x = 2 } }"),
                 "the field 'x' is set more than once"));
  CHECK(contains(err("class A { val x: Int\n constructor fun new(): A = A { x = 1, z = 2 } }"),
                 "'A' has no field 'z'"));
  CHECK(contains(err("class A { val x: Int\n val c: Int get() = 1\n constructor fun new(): A = A { x = 1, c = 2 } }"),
                 "'c' is computed, not a field"));
  CHECK(contains(err("class A { val x: Int\n constructor fun new(): A = A { x = \"s\" } }"),
                 "type mismatch: expected Int, found String"));
  CHECK(contains(err("class A { val x: Int\n constructor fun new(y: Int): A = A { x = 1, y } }"),
                 "'A' has no field 'y'"));
  CHECK(contains(err("class A { val x: Int\n constructor fun new(): A = A { x } }"),
                 "needs a local variable or parameter named 'x'"));
  CHECK(contains(err("class A { val x: Int\n constructor fun new(): Int = 1 }"),
                 "a constructor function of 'A' returns"));
  CHECK(contains(err("class A { val x: Int\n constructor fun new() = A { x = 1 } }"),
                 "must declare its return type"));
  CHECK(contains(err("class A { val x: Int\n constructor fun a(): A = A { x = 1 }\n constructor fun a(): A = A { x = 2 } }"),
                 "conflicting overloads: constructor function 'a'"));
  // Calling them.
  CHECK(contains(err("class A { val x: Int\n fun m(): Int = 1\n constructor fun new(): A = A { x = 1 } }",
                     "fun main() { A.m() }"),
                 "method 'm' on 'A' requires a receiver"));
  CHECK(contains(err("class A { val x: Int\n constructor fun of(): A = A { x = 1 } }", "fun main() { A() }"),
                 "class 'A' has no 'new' constructor; use one of its named constructors"));
  CHECK(contains(err("class A { val x: Int\n constructor fun new(): A = A { x = 1 } }", "fun main() { A.nope() }"),
                 "'A' has no constructor function 'nope'"));
  // Not allowed on these.
  CHECK(contains(err("enum class E { A;\n constructor fun new(): E = E { } }"),
                 "an enum class cannot have 'constructor fun's"));
  CHECK(contains(err("trait T { constructor fun new(): T = T { } }"), "a trait cannot have a 'constructor fun'"));
  CHECK(contains(err("trait T(p: Int)\nclass A : T(1) { val x: Int\n constructor fun new(): A = A { x = 1 } }"),
                 "a class with constructor functions cannot pass trait parameters yet"));
  // A field without an initializer still needs a constructor function.
  CHECK(contains(err("class A { val x: Int }"), "property 'x' must be initialized"));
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
  CHECK(contains(compile_err(R"(
class Box<T> {
  val value: T
  constructor fun many(v: T): Box<T> = Box { value = v }
  constructor fun many(v: String): Box<T> = Box { value = v }
}
fun main() { Box.many(1) }
)"),
                 "overloaded: write the type arguments"));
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
  CHECK(contains(compile_err("struct S(val a: Int) { constructor fun new(): S = S { a = 1 } }\nfun main() {}"),
                 "cannot also have a primary constructor"));
  CHECK(contains(compile_err("struct S { val a: Int = 1 }\nfun main() {}"),
                 "needs a primary constructor '(val x: T, ...)' or 'constructor fun's"));
  CHECK(contains(compile_err("struct S { val a: Int\n val b: Int\n constructor fun new(a: Int): S = S { a } }\nfun main() {}"),
                 "does not set the field 'b' of 'S'"));
}

TEST(construction_traits) {
  CHECK_EQ(run_output(R"(
trait Named {
  val label: String
  var hits: Int = 0
  fun describe(): String = "$label/$hits"
}
trait Counter {
  var n: Int = 10
  init { n = n + 1 }
}
class Item : Named, Counter {
  override val label: String
  val extra: Int = 5
  constructor fun new(label: String): Item = Item { label }
  constructor fun hit(label: String, hits: Int): Item = Item { label, hits }
  fun count(): Int = n
}
class Wrap : Named by inner {
  val inner: Item
  constructor fun new(inner: Item): Wrap = Wrap { inner }
}
fun main() {
  val i = Item("x")
  println(i.describe())
  println(i.count())
  println(i.extra)
  val j = Item.hit("y", 4)
  println(j.describe())
  println(j.count())
  println(Wrap(j).describe())
}
)"),
           std::string("x/0\n11\n5\ny/4\n11\ny/4\n"));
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
  CHECK(contains(compile_err(R"(
class Buf {
  private inline val data: Array<Int>
  constructor fun with(n: Int): Buf = Buf { data = intArray(n) }
}
fun intArray(n: Int): Array<Int> = Array<Int>(n)
fun main() {}
)"),
                 "must be 'Array<T>(n)'"));
  CHECK(contains(compile_err(R"(
class Buf {
  private inline val data: Array<Int>
  constructor fun with(n: Int): Buf = Buf { }
}
fun main() {}
)"),
                 "does not set the field 'data' of 'Buf'"));
}

TEST(construction_disambiguation) {
  // `Person { x }` is an object literal in a constructor function of Person, and a call with a trailing lambda
  // elsewhere; `Person({ ... })` always passes a lambda.
  CHECK_EQ(run_int(R"(
class Runner {
  val n: Int
  constructor fun new(n: Int): Runner = Runner { n }
}
fun run(f: () -> Int): Int = f()
fun main(): Int {
  val a = 3
  val b = 4
  var r = 0
  if (a < b) r += 1
  val x = run { a + b }
  return r + x * 10 + Runner(a).n * 100
}
)"),
           371);
  CHECK_EQ(run_int(R"(
class Hold {
  val f: () -> Int
  constructor fun new(f: () -> Int): Hold = Hold { f }
  constructor fun fixed(): Hold = Hold({ 7 })
  constructor fun literal(): Hold = Hold { f = { 8 } }
}
fun main(): Int = Hold.fixed().f() * 10 + Hold.literal().f()
)"),
           78);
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
  const std::string text = kit::print_module(m);
  CHECK(contains(text, "fun Person::new("));
  // The binary image keeps them: `new` is also an instruction name, and still a function name.
  auto kimg = compile_kimg(std::array{SourceFile{"t.k", src}});
  REQUIRE(kimg.has_value());
  auto loaded = kit::image::load(*kimg);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  CHECK(loaded->find("Person::new") != nullptr);
  const std::string again = kit::print_module(*loaded);
  CHECK(contains(again, "fun Person::new("));
  CHECK(contains(again, "call Person::new["));
  kit::Vm vm(*loaded);
  auto r = vm.call("main", {});
  REQUIRE(r.has_value());
  CHECK_EQ(r->as_i32(), 3);
}
