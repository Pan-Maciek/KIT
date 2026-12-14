#include "compiler/support.h"

TEST(front_null_safety_operators) {
  const char* src = R"(
    class Node(val value: Int, val next: Node?) {
      fun twice(): Int = value * 2
      fun step(): Node? = next
      fun noop() {}
    }
    fun chain(n: Node?): Int = n?.next?.value ?: -1
    fun methodChain(n: Node?): Int = n?.step()?.twice() ?: -2
    fun assertChain(n: Node?): Int = n?.next?.value!!
    fun unitElvis(n: Node?): Int {
      n?.noop() ?: return 99
      return 1
    }
    fun identity(a: Node?, b: Node?): Int {
      var r = 0
      if (a === b) r += 1
      if (a !== b) r += 2
      if (a == b) r += 4
      if (a != null) r += 8
      if (null == b) r += 16
      return r
    }
    fun main(): Int {
      val tail = Node(7, null)
      val head = Node(3, tail)
      val none: Node? = null
      val s: String? = null
      val t: String? = "abcd"
      val c1 = chain(head)                  // 7
      val c2 = chain(tail)                  // -1
      val c3 = chain(none)                  // -1
      val m1 = methodChain(head)            // 14
      val m2 = methodChain(tail)            // -2
      val a1 = assertChain(head)            // 7
      val u1 = unitElvis(head)              // 1
      val u2 = unitElvis(none)              // 99
      val sl = (s?.length ?: 0) + (t?.length ?: 0)  // 4
      val id1 = identity(head, head)        // 1 + 4 + 8 = 13
      val id2 = identity(none, none)        // 1 + 4 + 16 = 21
      val id3 = identity(head, tail)        // 2 + 8 = 10
      val nn = (if (true) head else null)!!
      return c1 + c2 + c3 + m1 + m2 + a1 + u1 + u2 + sl + id1 + id2 + id3 + nn.value
    }
  )";
  CHECK_EQ(run_int(src), 7 - 1 - 1 + 14 - 2 + 7 + 1 + 99 + 4 + 13 + 21 + 10 + 3);
  CHECK(contains(runtime_error("class A(val x: Int)\nfun main(): Int { val a: A? = null; return a!!.x }"),
                 "null reference"));
  CHECK(contains(runtime_error("class A(val x: Int)\nfun main(): Int { val a: A? = null; return a?.x!! }"),
                 "null reference"));
  CHECK(contains(runtime_error("fun main(): Int { val x: Int = null!!; return x }"), "null reference"));
}

TEST(front_smart_casts) {
  const char* src = R"(
    class Box(val v: Int, var next: Box?)
    fun earlyReturn(a: Box?, b: Box?): Int {
      if (a == null || b == null) return -1
      return a.v + b.v
    }
    fun elvisReturn(a: Box?): Int {
      a ?: return -2
      return a.v
    }
    fun whenSmart(a: Box?): Int = when {
      a == null -> -3
      else -> a.v * 10
    }
    fun whileSmart(head: Box?): Int {
      var cur = head
      var sum = 0
      while (cur != null) {
        sum += cur.v
        cur = cur.next
      }
      return sum
    }
    fun andOr(a: Box?): Int = if (a != null && a.v > 5) a.v else 0
    fun afterAssert(a: Box?): Int {
      val unused = a!!
      return a.v
    }
    fun reassignNonNull(): Int {
      var a: Box? = null
      a = Box(9, null)
      return a.v
    }
    fun main(): Int {
      val b2 = Box(6, null)
      val b1 = Box(4, b2)
      return earlyReturn(b1, b2) + earlyReturn(b1, null) + elvisReturn(b1) + elvisReturn(null) +
             whenSmart(b1) + whenSmart(null) + whileSmart(b1) + andOr(b2) + andOr(b1) +
             afterAssert(b1) + reassignNonNull()
    }
  )";
  CHECK_EQ(run_int(src), 10 - 1 + 4 - 2 + 40 - 3 + 10 + 6 + 0 + 4 + 9);
}

TEST(front_null_safety_errors) {
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?) = a.x"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed on a nullable receiver of type A?"));
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?): A = a"),
                 "type mismatch: expected A, found A?"));
  CHECK(contains(compile_err("class A\nfun f(): A = null"),
                 "null cannot be a value of the non-null type A"));
  CHECK(contains(compile_err("fun f(a: Int?): Int = a + 1"), "operator '+' cannot be applied to Int? and Int"));
  CHECK(contains(compile_err("fun f(a: Int?): Int = a"), "type mismatch: expected Int, found Int?"));
  CHECK(contains(compile_err("fun f(a: Int?): Long? = a"), "type mismatch: expected Long?, found Int?"));
  CHECK(contains(compile_err("fun f(a: Int?, b: Long?) = a == b"), "operator '==' cannot be applied to Int? and Long?"));
  CHECK(contains(compile_err("var x: Int? = null"), "a top-level property cannot have type Int? yet"));
  CHECK(contains(compile_err("struct S(val x: Int?)"), "a struct field cannot have type Int? yet"));
  // Reassignment invalidates smart cast.
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?): Int { var p = a; if (p != null) { p = null; return p.x }; return 0 }"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed"));
  // Loop assignment invalidates smart cast on loop entry.
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A): Int { var p: A? = a; while (true) { val v = p.x; p = null }; return 0 }"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed"));
}

// `Int?` and friends are inline optional values. `main` returns the number of the
// first check that fails, or 0.
TEST(front_nullable_primitives) {
  const char* src = R"kit(
    class Holder(var a: Int?, var b: Long?) {
      var c: Double? = null
      fun get(): Int? = a
    }
    class Node(val value: Long?, val next: Node?) {
      fun peek(): Long? = next?.value
    }
    interface Source { fun next(): Int? }
    class Count(var n: Int) : Source {
      override fun next(): Int? {
        if (n == 0) return null
        n--
        return n
      }
    }
    fun maybe(n: Int): Int? = if (n > 0) n else null
    fun show(x: Int?): String = "$x"
    fun early(x: Int?): Int { val v = x ?: return -1; return v * 2 }
    fun guard(x: Int?): Int { if (x == null) return -1; return x * 2 }
    fun <T> id(x: T): T = x
    fun <T> has(a: T, b: T): Boolean { val l = ArrayList<T>(); l.add(a); return l.contains(b) }
    fun apply(f: (Int?) -> Int?, x: Int?): Int? = f(x)
    fun pick(b: Boolean?): Int = if (b == true) 1 else if (b == false) 2 else 3
    fun drain(s: Source): Int {
      var total = 0
      var v = s.next()
      while (v != null) {
        total += v
        v = s.next()
      }
      return total
    }
    fun locals(): Boolean {
      var x: Int? = null
      if (x != null || show(x) != "null") return false
      x = 1
      x += 2
      x++
      while (x < 10) x += 1  // the smart cast holds through the loop
      if (x++ != 10 || ++x != 12) return false
      x = 5
      return x + 1 == 6 && show(x) == "5" && show(maybe(-1)) == "null"
    }
    fun fields(): Boolean {
      val h = Holder(1, null)
      if ("${h.a} ${h.b} ${h.c} ${h.get()}" != "1 null null 1") return false
      h.b = 9L
      h.c = 1.5
      h.a = null
      val o: Holder? = h
      return "${h.a} ${h.b} ${h.c} ${h.get()} ${o?.a} ${o?.b} ${o?.get()} ${o?.a ?: -1}" ==
        "null 9 1.5 null null 9 null -1" && o?.b!! == 9L
    }
    fun chains(): Boolean {
      val n = Node(null, Node(7L, null))
      val s: String? = "abc"
      val none: String? = null
      return "${n.value} ${n.peek()} ${n.next?.value} ${n.next?.next?.value} ${n.next?.peek()}" ==
          "null 7 7 null null" &&
        "${n.next?.value?.toInt()} ${n.value?.toInt()} ${s?.length} ${none?.length}" == "7 null 3 null" &&
        n.next?.value!! + 1L == 8L
    }
    fun arrays(): Boolean {
      val a = Array<Int?>(4) { if (it % 2 == 0) it else null }
      a[1] = 100
      a[0] = null
      var t = ""
      for (v in a) t = t + "$v,"
      val z = arrayOfNulls<Int>(2)
      val w = arrayOf(1, null, 3)
      val l = ArrayList<Int?>()
      l.add(1)
      l.add(null)
      return t == "null,100,2,null," && "${z[0]} ${w[0]} ${w[1]} ${w[2]} ${l[0]} ${l[1]}" == "null 1 null 3 1 null"
    }
    fun whens(x: Int?): Int = when (x) {
      null -> 0
      1 -> 10
      else -> 20
    }
    fun captures(): Boolean {
      var c: Int? = 1
      val clear = { c = null }
      val before = show(c)
      clear()
      return before == "1" && c == null
    }
    fun hot(): Long {
      var sum = 0L
      for (i in 0 until 100000) {
        val m = maybe(i % 3)
        if (m != null) sum += m.toLong()
      }
      return sum
    }
    fun main(): Int {
      if (!locals()) return 1
      if (!fields()) return 2
      if (!chains()) return 3
      if (!arrays()) return 4
      if (!captures()) return 5
      val y: Int? = maybe(3)
      if (!(y == 3 && y != null && y != 4 && y == maybe(3) && maybe(0) == maybe(-1))) return 6
      if (whens(null) != 0 || whens(1) != 10 || whens(7) != 20) return 7
      if (early(3) != 6 || early(null) != -1 || guard(4) != 8 || guard(null) != -1) return 8
      if (id(y) != 3 || !has<Int?>(null, null) || has<Int?>(1, null) || !has<Int?>(2, 2)) return 9
      if (apply({ x -> if (x == null) 0 else null }, null) != 0 || apply({ x -> x }, null) != null) return 10
      if (pick(true) != 1 || pick(false) != 2 || pick(null) != 3) return 11
      if (drain(Count(5)) != 10) return 12
      val u: UByte? = 200u
      var d: Double? = 2.5
      val shown = "$u ${d?.toInt()} ${d ?: 1.0}"
      d = null
      if (shown != "200 2 2.5" || "${d?.toInt()} ${d ?: 1.0}" != "null 1.0") return 13
      val t = (maybe(3), maybe(0))
      if ("$t" != "(3, null)" || t != (maybe(3), maybe(0))) return 14
      if (hot() != 99999L) return 15
      return 0
    }
  )kit";
  Module m = compile_ok(src);
  for (bool stress : {false, true}) {
    Vm vm(m, HeapOptions{.stress = stress});
    auto r = vm.call("main", {});
    if (!r) std::println(stderr, "  runtime error (stress={}): {}", stress, r.error());
    REQUIRE(r.has_value());
    CHECK_EQ(r->as_i64(), 0);
  }
  CHECK(contains(runtime_error("fun main(): Int { var x: Int? = null; return x!! }"), "null reference"));
}

// `T?` of an unbounded type parameter is an optional of whatever T is: a null
// reference, or an inline value for a primitive argument.
TEST(front_nullable_type_parameters) {
  const char* src = R"kit(
    class Box<T>(var v: T) {
      var last: T? = null
      fun put(x: T): T? {
        val old = last
        last = x
        return old
      }
      fun getOr(d: T): T = last ?: d
      fun has(): Boolean = last != null
      fun same(o: T): Boolean = last == o
      fun force(): T = last!!
    }
    fun <T> firstOr(l: List<T>): T? { if (l.size() == 0) return null; return l.get(0) }
    fun <T> isNull(x: T?): Boolean = x == null
    fun <T> pick(x: T?, y: T): T { if (x == null) return y; return x }
    fun <T> describe(x: T?): Int = when (x) { null -> 0; else -> 1 }
    fun ints(): Boolean {
      val b = Box<Int>(1)
      if (b.has() || b.getOr(9) != 9 || b.put(3) != null || b.put(4) != 3) return false
      return b.same(4) && b.force() == 4 && "${b.last}" == "4"
    }
    fun refs(): Boolean {
      val b = Box("x")
      if (b.has() || b.getOr("d") != "d" || b.put("a") != null) return false
      return b.same("a") && b.force() == "a" && b.put("b") == "a"
    }
    fun nullables(): Boolean {
      val b = Box<Int?>(null)
      return b.put(null) == null && b.put(5) == null && b.last == 5 && b.same(5)
    }
    fun maps(): Boolean {
      val m = HashMap<String, Int>()
      if (m.put("a", 1) != null || m.put("a", 2) != 1 || m.get("a") != 2 || m.get("b") != null) return false
      if (m.remove("a") != 2 || m.get("a") != null) return false
      for (i in 0 until 100) m["k$i"] = i
      var sum = 0
      for (i in 0 until 200) sum += m.get("k$i") ?: 0
      val d = HashMap<Long, Double>()
      d[1L] = 2.5
      return sum == 4950 && m == m && "${d.get(1L)} ${d.get(2L)}" == "2.5 null"
    }
    fun main(): Int {
      if (!ints()) return 1
      if (!refs()) return 2
      if (!nullables()) return 3
      if (!maps()) return 4
      if (firstOr(ArrayList<Int>()) != null || !isNull<Int>(null) || isNull(3)) return 5
      if (pick(null, 4) != 4 || pick(5, 4) != 5 || describe<Long>(null) != 0 || describe(1L) != 1) return 6
      return 0
    }
  )kit";
  Module m = compile_ok(src);
  for (bool stress : {false, true}) {
    Vm vm(m, HeapOptions{.stress = stress});
    auto r = vm.call("main", {});
    if (!r) std::println(stderr, "  runtime error (stress={}): {}", stress, r.error());
    REQUIRE(r.has_value());
    CHECK_EQ(r->as_i64(), 0);
  }
}
