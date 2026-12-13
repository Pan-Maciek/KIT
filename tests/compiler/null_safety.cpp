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
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?) = a?.x"),
                 "nullable Int is not supported yet"));
  CHECK(contains(compile_err("fun f(c: Boolean) = if (c) 1 else null"),
                 "nullable Int is not supported yet"));
  // Reassignment invalidates smart cast.
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A?): Int { var p = a; if (p != null) { p = null; return p.x }; return 0 }"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed"));
  // Loop assignment invalidates smart cast on loop entry.
  CHECK(contains(compile_err("class A(val x: Int)\nfun f(a: A): Int { var p: A? = a; while (true) { val v = p.x; p = null }; return 0 }"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed"));
}
