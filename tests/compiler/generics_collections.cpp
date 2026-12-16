#include "compiler/support.h"

// Objects have no identity hash: a class that does not override hashCode()
// traps when hashed. Enum entries hash by ordinal.
// Any is the supertype of every reference: classes, interfaces, String,
// arrays and function values; `is` / `as` get the object back.
TEST(front_any) {
  const char* src = R"kit(import kit.collection.*; import kit.core.*;
    trait Named { fun name(): String }
    class A(val x: Int) : Named { override fun name(): String = "a" }
    fun pick(first: Boolean, a: Any, s: String): Any = if (first) a else s
    fun kind(v: Any?): Int = when (v) {
      null -> 1
      is A -> 2
      is String -> 3
      is Array<Int> -> 4
      else -> 5
    }
    fun main(): Int {
      val a = A(7)
      val named: Named = a
      val f: () -> Int = { 1 }
      val items = ArrayList<Any>()
      items.add(a)
      items.add("s")
      items.add(Array<Int>(1))
      items.add(f)
      items.add(named)
      var r = 0
      for (i in 0 until items.size()) r = r * 10 + kind(items[i])
      val got = pick(true, a, "s")
      if (got === a && items.contains(a) && got is Any) r = r * 10 + (got as A).x
      return r * 10 + kind(null)
    }
  )kit";
  CHECK_EQ(run_int(src), 2345271);
  CHECK(contains(compile_err("fun f(a: Any): String = a"), "String"));
  CHECK(contains(compile_err("class Any"), "'Any' cannot be used as a class name"));
  CHECK(contains(compile_err("class P { fun equals(other: P): Boolean = true }"), "declare 'operator fun equals'"));
  CHECK(contains(compile_err("class P { fun hashCode(): ULong = 1uL }"), "needs 'override'"));
  CHECK(contains(compile_err("fun <T : Any> f(x: T) {}"), "'Any' is not supported as a bound yet"));
}

// Named tuples, `type` aliases and destructuring.
TEST(front_tuples) {
  const char* src = R"kit(import kit.collection.*; import kit.core.*;
    type Point = (x: Int, y: Int)
    type Size = (w: Int, h: Int)
    val origin: Point = (0, 0)
    fun sum(p: (x: Int, y: Int)): Int = p.x + p.y
    fun swap(p: Point): Point = (p.y, p.x)
    fun <T> first(p: (x: T, y: T)): T = p.x
    fun main(): Int {
      var r = 0
      val (a, b) = (1, 2)
      if (a == 1 && b == 2) r += 1
      if (sum((3, 4)) == 7 && sum((x = 5, y = 6)) == 11) r += 2
      if (swap((1, 2)) == (2, 1) && (2, 1) == swap((1, 2))) r += 4
      if (first((7, 8)) == 7 && first((x = "a", y = "b")) == "a") r += 8
      val set = HashSet<Point>()
      set.add((0, 0))
      set.add(origin)
      if (set.size() == 1) r += 16
      val p: Any = origin
      val s: Size = (0, 0)
      val q: Any = s
      if (p is Point && p !is Size && p != q) r += 32
      var none: Point? = null
      if ((none?.x ?: -1) == -1) r += 64
      var (c, d) = swap((1, 2))
      val inc = { c += 10 }
      inc()
      if (c == 12 && d == 1) r += 128
      val (inner, _) = ((1, 2), "x")
      val (e, f) = inner
      if (e + f == 3) r += 256
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 511);
  const std::string t = "type P = (x: Int, y: Int)\ntype S = (w: Int, h: Int)\n";
  CHECK(contains(compile_err(t + "fun f(p: P): S = p"), "expected (w: Int, h: Int), found (x: Int, y: Int)"));
  CHECK(contains(compile_err(t + "fun f(p: P) = p === p"), "they have no identity"));
  CHECK(contains(compile_err(t + "fun f(p: P) { val (a, b, c) = p }"), "has 2 fields, but 3 names"));
  CHECK(contains(compile_err(t + "fun f(p: P) { p.x = 1 }"), "cannot be reassigned"));
  CHECK(contains(compile_err("fun f() { val (a, b) = 1 }"), "only tuples can be destructured"));
  CHECK(contains(compile_err("fun f() { val p = (x = 1, 2) }"), "name every field"));
  CHECK(contains(compile_err("fun f(p: (x: Int)) {}"), "at least two fields"));
  CHECK(contains(compile_err("type A = B\ntype B = A"), "refers to itself"));
  CHECK(contains(compile_err("typealias A = Int"), "write 'type Name = Type'"));
}

// `operator fun equals`: `==`, `!=`, `when` and generic collections use it.
TEST(front_operator_equals) {
  const char* src = R"kit(import kit.collection.*;
    trait PointLike {
      val x: Int
      operator fun equals(other: PointLike): Boolean = x == other.x
      override fun hashCode(): ULong = x.toULong()
    }
    class Point(val x: Int) : PointLike
    class Pixel(val x: Int, val color: Int) : PointLike
    trait Length {
      fun mm(): Int
      operator fun equals(other: Length): Boolean = mm() == other.mm()
      override fun hashCode(): ULong = mm().toULong()
    }
    class Meters(val n: Int) : Length { override fun mm(): Int = n * 1000 }
    class Millis(val n: Int) : Length { override fun mm(): Int = n }
    class Box<T>(val item: T) {
      operator fun equals(other: Box<T>): Boolean = item == other.item
      override fun hashCode(): ULong = hashOf(item)
    }
    trait Id {
      fun id(): Int
      operator fun equals(other: Id): Boolean = id() == other.id()
      override fun hashCode(): ULong
    }
    class User(val n: Int) : Id {
      override fun id(): Int = n
      override fun hashCode(): ULong = n.toULong()
    }
    fun main(): Int {
      var r = 0
      val none: Point? = null
      if (Point(1) == Point(1) && Point(1) != Point(2)) r += 1
      if (none != Point(1) && Point(1) != none && none == null) r += 2
      if (Point(1) == Pixel(1, 5) && Pixel(1, 5) == Point(1)) r += 4
      val set = HashSet<PointLike>()
      set.add(Point(3))
      set.add(Point(3))
      if (set.size() == 1 && set.contains(Pixel(3, 0))) r += 8
      val lengths = ArrayList<Length>()
      lengths.add(Meters(1))
      if (Meters(1) == Millis(1000) && lengths.contains(Millis(1000))) r += 16
      val boxes = HashMap<Box<String>, String>()
      boxes[Box("a")] = "found"
      if (Box("a") == Box("a") && Box(1) != Box(2) && boxes.containsKey(Box("a"))) r += 32
      val users = HashSet<User>()
      users.add(User(7))
      if (User(7) == User(7) && users.contains(User(7))) r += 64
      when (Point(4)) {
        Point(4) -> r += 128
        else -> {}
      }
      if (Point(1) !== Point(1)) r += 256
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 511);
  const std::string p = "class P(val x: Int) {\n override fun hashCode(): ULong = x.toULong()\n";
  CHECK(contains(compile_err("class P { operator fun equals(other: P): Boolean = true }"), "needs 'fun hashCode(): ULong'"));
  CHECK(contains(compile_err(p + "operator fun equals(other: String): Boolean = true }"), "must have type P"));
  CHECK(contains(compile_err("class P { operator fun same(other: P): Boolean = true }"), "'operator' is only allowed on member functions named"));
}

// Any.equals / Any.hashCode: `==` dispatches on the object when the static type
// does not decide, and every reference, arrays included, has both.
// `==` on Doubles is IEEE; through a type parameter NaN equals NaN, so it can be
// found again in a collection.
// Tuples and std's lists, sets and maps compare and hash by contents.
TEST(front_generics_errors) {
  CHECK(contains(compile_err("class A<T>\nfun f(x: A) {}"), "expects 1 type argument, got 0"));
  CHECK(contains(compile_err("class A<T>\nfun f(x: A<Int, String>) {}"), "expects 1 type argument, got 2"));
  CHECK(contains(compile_err("class A<T, T>"), "duplicate type parameter 'T'"));
  CHECK(contains(compile_err("enum class E<T> { A }"), "enum classes cannot have type parameters"));
  CHECK(contains(compile_err("trait Base\nclass Other\nfun <T : Base> f(x: T) {}\nfun g() = f(Other())"),
                 "does not satisfy upper bound Base"));
  CHECK(contains(compile_err("fun <T> empty(): ArrayList<T> = ArrayList()\nfun main() { empty() }"),
                 "cannot infer type argument for 'T'"));
  CHECK(contains(compile_err("class Wrap<T>(val x: T)\nclass Bad<T>(val next: Bad<Wrap<T>>?)\nfun main() { val b = Bad<Int>(null) }"),
                 "nests too deeply"));
  CHECK(contains(compile_err("fun <T> f(x: T): Any? { val y: T? = x; return y }"), "type mismatch"));
  CHECK(contains(compile_err("fun <T> f(x: T?) = x === null"), "operator '===' cannot be applied"));
}

// kitc emits generic IR (docs/internals/ir.md "Generics"): one ArrayList class with a
// type parameter and one body per method, whatever it is instantiated with.
TEST(front_kitc_generics_emitted_once) {
  const char* src = R"kit(import kit.collection.*;
    fun main(): Int {
      val a = ArrayList<String>()
      a.add("x")
      val b = ArrayList<Int>()
      b.add(2)
      val m = HashMap<String, String>()
      m["k"] = "v"
      return a.size() + b.get(0) + m.size()
    }
  )kit";
  Module m = compile_ok(src);
  int array_lists = 0;
  for (const ClassInfo& c : m.classes) {
    CHECK(c.name.find(".G.") == std::string::npos);
    if (c.name == "[std]ArrayList") {
      ++array_lists;
      CHECK_EQ(c.type_params.size(), 1u);
    }
  }
  CHECK_EQ(array_lists, 1);
  int adds = 0;
  for (const Function& f : m.functions) {
    CHECK(f.name.find(".G.") == std::string::npos);
    if (f.name == "[std]ArrayList::add") {
      ++adds;
      CHECK_EQ(f.num_this_tparams, 1);
    }
  }
  CHECK_EQ(adds, 1);
  const ClassInfo* hm = m.find_class("[std]HashMap");
  REQUIRE(hm != nullptr);
  REQUIRE(hm->type_params.size() == 2u);
  CHECK_EQ(hm->type_params[0].name, std::string("K"));
  CHECK_EQ(hm->type_params[1].name, std::string("V"));
  const Function* main_fn = m.find("main");
  REQUIRE(main_fn != nullptr);
  bool saw_add_str = false, saw_add_i32 = false, saw_eq = false, saw_hash = false;
  for (const Function& fn : m.functions) {
    for (const Block& b : fn.blocks) {
      for (const Instr& in : b.instrs) {
        if (in.op == Op::Call && in.imm >= 0 && static_cast<std::size_t>(in.imm) < fn.calls.size()) {
          const CallInfo& ci = fn.calls[static_cast<std::size_t>(in.imm)];
          if (&fn == main_fn && ci.callee == "[std]ArrayList::add" && ci.method.empty() &&
              ci.sig == "[ref<[std]ArrayList<#0>>, #0]") {
            if (ci.type_args == std::vector<Type>{Type::ref_string()}) saw_add_str = true;
            if (ci.type_args == std::vector<Type>{Type::i32()}) saw_add_i32 = true;
          }
        }
        if (in.op == Op::CallT && in.imm >= 0 && static_cast<std::size_t>(in.imm) < fn.calls.size()) {
          const CallInfo& ci = fn.calls[static_cast<std::size_t>(in.imm)];
          if (ci.callee == "Any" && ci.method == "equals" && ci.sig == "[ref<Any>]") saw_eq = true;
          if (ci.callee == "Any" && ci.method == "hashCode" && ci.sig == "[]") saw_hash = true;
        }
      }
    }
  }
  CHECK(saw_add_str);
  CHECK(saw_add_i32);
  // Generic code compares and hashes through Any's signed method declarations.
  CHECK(saw_eq);
  CHECK(saw_hash);
  Vm vm(m);
  auto v = vm.call("main", {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 4);
}

// Open, abstract, override and interface methods with their own type parameters:
// each (receiver class, type arguments) pair runs its own body.
TEST(front_generic_virtual_errors) {
  CHECK_EQ(count_of(compile_err("trait I { fun f(): Int }\nclass C : I { override fun f(): Long = 1L }"),
                    "return type of 'f' is Long"),
           1u);
  CHECK(contains(compile_err("trait I { fun <R> m(r: R): R }\nclass A : I { override fun <R, S> m(r: R): R = r }"),
                 "overrides nothing"));
  CHECK(contains(compile_err("trait B { fun <T> g(t: T): Int = 1 }\n"
                             "class C : B { override fun <T> g(t: T): Long = 1L }"),
                 "return type of 'g' is Long, expected Int"));
  CHECK(contains(compile_err("trait B { fun <T> g(t: T): Int = 1 }\nclass D : B { fun <T> g(t: T): Int = 2 }"),
                 "implements trait method and needs 'override'"));
  CHECK(contains(compile_err("trait B { final fun <T> f(t: T): T = t }\nclass C : B { override fun <T> f(t: T): T = t }"),
                 "cannot override final method 'B.f'"));
  CHECK(contains(compile_err("trait Base\ntrait J { fun <R : Base> m(r: R): Int }\n"
                             "class E : J { override fun <R> m(r: R): Int = 1 }"),
                 "needs the bound of 'R'"));
  CHECK(contains(compile_err("trait J { fun <R> m(r: R): Int }\nclass F : J"), "does not implement 'J.m'"));
}
