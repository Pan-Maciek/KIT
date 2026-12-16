#include "compiler/support.h"

TEST(front_generics_classes_interfaces_functions) {
  const char* src = R"kit(
    trait Getter<T> {
      fun getValue(): T
    }

    class Holder<T>(var value: T) : Getter<T> {
      override fun getValue(): T = value
      fun <U> pairWith(other: U): (first: T, second: U) = (value, other)
    }

    class LabeledHolder<T>(var value: T, val label: String) : Getter<T> {
      override fun getValue(): T = value
      fun <U> pairWith(other: U): (first: T, second: U) = (value, other)
    }

    class Node<T>(val item: T, var next: Node<T>?)

    fun <T> identity(x: T): T = x

    fun <A, B> swap(p: (first: A, second: B)): (first: B, second: A) = (p.second, p.first)

    fun <T : Getter<Int>> doubleVal(g: T): Int = g.getValue() * 2

    fun sumNodes(head: Node<Int>?): Int {
      var cur = head
      var total = 0
      while (cur != null) {
        total += cur.item
        cur = cur.next
      }
      return total
    }

    fun main(): Int {
      val a = identity(10)
      val b = identity<String>("hi").length
      val h = LabeledHolder(21, "ans")
      val g: Getter<Int> = h
      val p = h.pairWith("kit")
      val sp = swap(p)
      val d = doubleVal(h)
      val list = Node(3, Node(4, Node(5, null)))
      // a=10, b=2, g=21, sp.first="kit"(3), sp.second=21, d=42, sum=12
      return a * 10000 + b * 1000 + g.getValue() * 10 + sp.first.length + sp.second + d + sumNodes(list)
    }
  )kit";
  CHECK_EQ(run_int(src), 10 * 10000 + 2 * 1000 + 21 * 10 + 3 + 21 + 42 + 12);
}

// Objects have no identity hash: a class that does not override hashCode()
// traps when hashed. Enum entries hash by ordinal.
TEST(front_hash_code_not_implemented) {
  const char* src = R"kit(import kit.collection.*;
    class Item
    enum class Color { Red, Green }
    enum class Own { A; override fun hashCode(): ULong = 5uL }
    fun <T> generic(x: T): ULong = hashOf(x)
    fun main(): Int {
      val none: Item? = null
      val set = HashSet<Color>()
      set.add(Color.Red)
      set.add(Color.Green)
      var r = 0
      if (hashOf(none) == 0uL && generic(none) == 0uL) r += 1
      if (hashOf(Color.Green) == 1uL && generic(Color.Green) == 1uL && Color.Green.hashCode() == 1uL) r += 10
      if (set.contains(Color.Green) && set.size() == 2 && hashOf(Own.A) == 5uL && generic(Own.A) == 5uL) r += 100
      if (Item().toString() == "Item") r += 1000
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 1111);
  const std::string item = "hashCode() is not implemented for Item";
  const std::string p = "import kit.collection.*; class Item\nfun <T> generic(x: T): ULong = hashOf(x)\n";
  CHECK(contains(runtime_error(p + "fun main() { hashOf(Item()) }"), item));
  CHECK(contains(runtime_error(p + "fun main() { generic(Item()) }"), item));
  CHECK(contains(runtime_error(p + "fun main() { Item().hashCode() }"), item));
  CHECK(contains(runtime_error(p + "fun main() { HashSet<Item>().add(Item()) }"), item));
  CHECK(contains(runtime_error("fun main() { hashOf(Array<Int>(1)) }"), "hashCode() is not implemented for Array"));
}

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
TEST(front_any_equals) {
  const char* src = R"kit(import kit.core.*;
    trait Shape
    class Circle(val r: Int) : Shape {
      operator fun equals(other: Circle): Boolean = r == other.r
      override fun hashCode(): ULong = r.toULong()
    }
    trait Base
    class BaseImpl : Base
    class Named(val name: String) : Base {
      operator fun equals(other: Named): Boolean = name == other.name
      override fun hashCode(): ULong = name.hashCode()
    }
    class Plain
    fun main(): Int {
      var r = 0
      val a: Shape = Circle(2)
      val b: Shape = Circle(2)
      if (a == b && a != Circle(3) && a.equals(b) && a.hashCode() == 2uL) r += 1
      val c: Base = Named("n")
      if (c == Named("n") && BaseImpl() != c) r += 2
      val s: Any = "te" + "xt"
      if (s == "text" && "text" == s && s.hashCode() == "text".hashCode()) r += 4
      if (Named("n") != "n" && "n" != Named("n")) r += 8
      val xs: Any = Array<Int>(1)
      if (xs == xs && xs != Array<Int>(1)) r += 16
      val p = Plain()
      val pa: Any = p
      if (p === pa && p.equals(pa) && !p.equals(Plain())) r += 32
      when (a) {
        Circle(2) -> r += 64
        else -> {}
      }
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 127);
}

// `==` on Doubles is IEEE; through a type parameter NaN equals NaN, so it can be
// found again in a collection.
TEST(front_nan_equality) {
  const char* src = R"kit(import kit.collection.*;
    fun <T> same(a: T, b: T): Boolean = a == b
    fun main(): Int {
      val nan = 0.0 / 0.0
      val xs = ArrayList<Double>()
      xs.add(nan)
      val set = HashSet<Double>()
      set.add(nan)
      set.add(nan)
      set.add(0.0)
      var r = 0
      if (nan != nan) r += 1
      if (same(nan, nan) && !same(nan, 1.0) && same(0.0, -0.0)) r += 2
      if (xs.contains(nan)) r += 4
      if (set.size() == 2 && set.contains(nan) && set.contains(-0.0)) r += 8
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 15);
}

// Tuples and std's lists, sets and maps compare and hash by contents.
TEST(front_std_content_equality) {
  const char* src = R"kit(import kit.collection.*; import kit.core.*;
    fun list(a: String, b: String): ArrayList<String> {
      val l = ArrayList<String>()
      l.add(a)
      l.add(b)
      return l
    }
    fun main(): Int {
      var r = 0
      if (("a", 1) == ("a", 1) && ("a", 1) != ("a", 2)) r += 1
      val a = list("x", "y")
      val b: List<String> = list("x", "y")
      if (a == b && b == a && a != list("y", "x") && a !== b && a.hashCode() == b.hashCode()) r += 2
      val s = HashSet<Int>()
      val t = HashSet<Int>()
      for (i in 0 until 20) s.add(i)
      for (i in 0 until 20) t.add(19 - i)
      if (s == t && s.hashCode() == t.hashCode()) r += 4
      t.remove(3)
      if (s != t) r += 8
      val m = HashMap<String, String>()
      val n = HashMap<String, String>()
      m["k"] = "v"
      n["k"] = "v"
      val view: Map<String, String> = n
      if (m == view && m.hashCode() == view.hashCode()) r += 16
      n["k"] = "w"
      if (m != n) r += 32
      val keys = HashMap<(a: Int, b: Int), String>()
      keys[(1, 2)] = "found"
      val nested = HashSet<List<String>>()
      nested.add(a)
      if (keys.containsKey((1, 2)) && nested.contains(b)) r += 64
      val any: Any = a
      if (any == b && a != s) r += 128
      return r
    }
  )kit";
  CHECK_EQ(run_int(src), 255);
}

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

TEST(front_collections_arraylist) {
  const char* src = R"kit(import kit.collection.*;
    fun sumList(xs: List<Int>): Int {
      var s = 0
      for (x in xs) s += x
      return s
    }

    fun main(): Int {
      val ints: MutableList<Int> = ArrayList()
      for (i in 1..20) ints.add(i)  // triggers multiple grows past cap 8 -> 16 -> 32
      ints[0] = 100                 // was 1
      ints[1] += 50                 // was 2 -> 52
      ints[2]++                     // was 3 -> 4
      val removed = ints.removeAt(19) // 20
      val has100 = if (ints.contains(100)) 1 else 0
      val idx52 = ints.indexOf(52)  // 1

      val strs = arrayListOf<String>()
      strs.add("alpha")
      strs.add("beta")
      strs.addAt(1, "mid")
      val popped = strs.pop()       // "beta"
      var strLen = 0
      for (s in strs) strLen += s.length // "alpha"(5) + "mid"(3) = 8

      val nested = ArrayList<ArrayList<Int>>()
      val inner = ArrayList<Int>()
      inner.add(7)
      inner.add(8)
      nested.add(inner)
      val nestedSum = nested[0][0] + nested[0][1]  // 15

      // ints sum: 100 + 52 + 4 + (4..19 = 184) = 340
      val total = sumList(ints)
      ints.clear()
      val cleared = if (ints.isEmpty() && strs.size() == 2 && popped == "beta") 1 else 0
      return total * 10000 + removed * 100 + strLen + nestedSum + has100 + idx52 + cleared
    }
  )kit";
  CHECK_EQ(run_int(src), 340 * 10000 + 20 * 100 + 8 + 15 + 1 + 1 + 1);
}

TEST(front_collections_hashmap) {
  const char* src = R"kit(import kit.collection.*; import kit.core.*;
    enum class Color { Red, Green, Blue }

    class IntBox(var value: Int)

    class Key(val id: Int) {
      override fun hashCode(): ULong = (id * 31).toULong()
    }

    fun lookup(m: Map<String, String>, k: String): String = m.getOrDefault(k, "none")

    fun main(): Int {
      val m: MutableMap<String, String> = HashMap()
      // Insert 40 entries to exercise multiple rehashes (16 -> 32 -> 64).
      for (i in 0 until 40) {
        val k = "k" + stringOf(i)
        val v = "v" + stringOf(i * 10)
        m[k] = v
      }
      // Overwrite existing entry.
      val old = m.put("k5", "five")
      // Remove half of entries to exercise tombstones + re-insertion.
      for (i in 0 until 20) {
        m.remove("k" + stringOf(i * 2))
      }
      // Re-insert some deleted keys.
      m["k0"] = "zero"
      m["k2"] = "two"

      var ok = 0
      if (old == "v50") ok += 1
      if (m["k5"] == "five") ok += 2
      if (m["k0"] == "zero") ok += 4
      if (m["k4"] == null) ok += 8
      if (lookup(m, "k39") == "v390") ok += 16
      if (lookup(m, "missing") == "none") ok += 32
      if (m.size() == 22 && m.keys().size() == 22 && m.values().size() == 22) ok += 64

      // Int keys + IntBox values.
      val im = hashMapOf<Int, IntBox>()
      for (i in 0 until 30) im[i] = IntBox(i * i)
      val sq = im[12]?.value ?: -1  // 144

      // Enum keys.
      val em = HashMap<Color, String>()
      em[Color.Red] = "r"
      em[Color.Blue] = "b"
      if (em[Color.Red] == "r" && em[Color.Green] == null) ok += 128

      // Custom key with hashCode().
      val k1 = Key(7)
      val km = HashMap<Key, String>()
      km[k1] = "seven"
      if (km[k1] == "seven") ok += 256

      m.clear()
      if (m.isEmpty()) ok += 512

      return ok * 1000 + sq
    }
  )kit";
  CHECK_EQ(run_int(src), (1 + 2 + 4 + 8 + 16 + 32 + 64 + 128 + 256 + 512) * 1000 + 144);
}

// Open, abstract, override and interface methods with their own type parameters:
// each (receiver class, type arguments) pair runs its own body.
TEST(front_generic_virtual_methods) {
  const char* src = R"kit(import kit.collection.*;
    trait Source<T> {
      fun get(): T
      fun <R> map(f: (T) -> R): R = f(get())
      fun <R> twice(r: R): ArrayList<R>
    }
    trait Named<T> : Source<T>

    class Ints(val n: Int) : Named<Int> {
      override fun get(): Int = n
      override fun <A> twice(r: A): ArrayList<A> {
        val out = ArrayList<A>()
        out.add(r)
        out.add(r)
        return out
      }
    }
    class Loud : Named<Int> {
      override fun get(): Int = 2
      override fun <R> map(f: (Int) -> R): R = f(100)
      override fun <B> twice(r: B): ArrayList<B> {
        val out = ArrayList<B>()
        out.add(r)
        out.add(r)
        out.add(r)
        return out
      }
    }
    class Text<T>(val value: T) : Named<T> {
      override fun get(): T = value
      override fun <R> twice(r: R): ArrayList<R> = ArrayList<R>()
    }

    trait Shape {
      fun <U> pick(a: U, b: U): U
      fun <U> tag(a: U): Int = 1
      fun <U> callTag(a: U): Int = tag(a)
    }
    class First : Shape {
      override fun <V> pick(a: V, b: V): V = a
    }
    class Second : Shape {
      override fun <W> pick(a: W, b: W): W = b
      override fun <W> tag(a: W): Int = 11
    }

    fun use(s: Source<Int>): Int =
      s.map { it * 3 } + s.map { "x$it" }.length + s.twice(1).size() + s.twice("a").size()

    fun shape(s: Shape): Int =
      s.pick(3, 4) * 1000 + s.pick("a", "bb").length * 100 + s.tag(0) + s.callTag("z")

    fun main(): Int {
      var sum = 0
      val sources = ArrayList<Source<Int>>()
      sources.add(Ints(7))
      sources.add(Loud())
      sources.add(Text<Int>(1))
      // Often enough for the optimizing tier to bet on a receiver and be wrong.
      for (i in 0 until 3000) sum += use(sources[i % 3])
      val t = Text<String>("abc")
      sum += t.map { it.length }
      return if (shape(First()) == 3102 && shape(Second()) == 4222) sum else -1
    }
  )kit";
  const int ints = 21 + 2 + 2 + 2, loud = 300 + 4 + 3 + 3, text = 3 + 2 + 0 + 0;
  CHECK_EQ(run_int(src), 1000 * (ints + loud + text) + 3);
}

TEST(front_generic_virtual_list_defaults) {
  // `List<T>.map` returns a list that has a `map` of its own: instance slots
  // are declared only where a class derives from the instance.
  const char* src = R"kit(import kit.collection.*;
    class Three : List<Int> {
      override fun size(): Int = 3
      override fun get(index: Int): Int = index + 1
      override fun isEmpty(): Boolean = false
      override fun contains(element: Int): Boolean = indexOf(element) >= 0
      override fun indexOf(element: Int): Int = indexOfFirst({ it == element })
      override fun hashCode(): ULong = 3UL
      override fun <R, error E = {}> map(transform: (Int) -> E!R): E!List<R> {
        val out = ArrayList<R>()
        out.add(try transform(100))
        return out
      }
    }
    fun total(l: List<Int>): Int = l.fold(0) { a, b -> a + b }
    fun main(): Int {
      val l: List<Int> = Three()
      val mapped = l.map { it * 2 }.map { "v$it" }
      var sum = total(l) * 1000 + mapped.get(0).length * 100 + mapped.size() * 10
      if (l.contains(2) && l.all { it > 0 } && l.none { it > 3 }) sum += l.filter { it > 1 }.size()
      return sum
    }
  )kit";
  CHECK_EQ(run_int(src), 6000 + 400 + 10 + 2);
}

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
