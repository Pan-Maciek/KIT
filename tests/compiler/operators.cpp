#include "support.h"

// Operator functions: each operator syntax calls the member declared `operator`.

namespace {
const std::string kVec =
    "class V(val x: Int, val y: Int) {\n"
    "  operator fun plus(o: V): V = V(x + o.x, y + o.y)\n"
    "  operator fun minus(o: V): V = V(x - o.x, y - o.y)\n"
    "  operator fun times(k: Int): V = V(x * k, y * k)\n"
    "  operator fun div(k: Int): V = V(x / k, y / k)\n"
    "  operator fun rem(k: Int): V = V(x % k, y % k)\n"
    "  operator fun unaryMinus(): V = V(-x, -y)\n"
    "  operator fun unaryPlus(): V = V(x + 100, y)\n"
    "  operator fun not(): Boolean = x == 0 && y == 0\n"
    "  operator fun compareTo(o: V): Int = x - o.x\n"
    "}\n";
}

TEST(front_operator_arithmetic) {
  CHECK_EQ(run_int(kVec +
                   "fun main(): Int {\n"
                   "  val a = V(7, 9); val b = V(2, 3)\n"
                   "  val c = -((a + b) - b) * 3 / 2 % 7\n"
                   "  var r = c.x * 1000 + c.y * 100 + (+a).x\n"
                   "  if (!V(0, 0) && !!a && !a == false) r += 100000\n"
                   "  return r\n"
                   "}\n"),
           -3 * 1000 - 6 * 100 + 107 + 100000);
}

TEST(front_operator_comparison_and_chains) {
  CHECK_EQ(run_int(kVec +
                   "var trace = 0\n"
                   "fun v(n: Int): V { trace = trace * 10 + n; return V(n, 0) }\n"
                   "fun main(): Int {\n"
                   "  var r = 0\n"
                   "  if (v(1) < v(2) <= v(3)) r += 1\n"
                   "  if (v(5) < v(4) < v(9)) r += 2\n"
                   "  if (v(6) > v(7)) r += 4\n"
                   "  val ge = v(8) >= v(8)\n"
                   "  if (ge) r += 8\n"
                   "  return trace * 10 + r\n"
                   "}\n"),
           123546788 * 10 + 9);
}

TEST(front_operator_compound_assignment) {
  const std::string src = kVec +
      "class Bag { var n = 0; operator fun plusAssign(k: Int) { n += k } }\n"
      "class Holder(val bag: Bag) { var v: V = V(0, 0) }\n"
      "var global = V(1, 1)\n"
      "fun main(): Int {\n"
      "  var a = V(1, 2)\n"
      "  a += V(10, 10); a -= V(1, 1); a *= 3; a /= 2; a %= 7\n"
      "  val bag = Bag()\n"
      "  bag += 4\n"
      "  val h = Holder(bag)\n"
      "  h.bag += 1\n"
      "  h.v += V(2, 3)\n"
      "  global += V(1, 1)\n"
      "  var acc = V(0, 0)\n"
      "  val f = { acc += V(1, 0) }\n"
      "  f(); f()\n"
      "  val bags = Array(2) { Bag() }\n"
      "  bags[1] += 9\n"
      "  val arr = Array(2) { V(it, it) }\n"
      "  arr[1] += V(1, 1)\n"
      "  return a.x * 10000000 + a.y * 1000000 + bag.n * 100000 + h.v.y * 10000 + global.x * 1000 +\n"
      "         acc.x * 100 + bags[1].n * 10 + arr[1].x\n"
      "}\n";
  // a: (1,2) -> (11,12) -> (10,11) -> (30,33) -> (15,16) -> (1,2)
  CHECK_EQ(run_int(src), 12532292);
}

TEST(front_operator_indexing) {
  const std::string src =
      "class Grid {\n"
      "  val data: Array<Int> = Array<Int>(64)\n"
      "  operator fun get(i: Int, j: Int): Int = data[i * 4 + j]\n"
      "  operator fun get(i: Int, j: Int, k: Int): Int = data[i * 16 + j * 4 + k]\n"
      "  operator fun set(i: Int, j: Int, v: Int) { data[i * 4 + j] = v }\n"
      "  operator fun set(i: Int, j: Int, k: Int, v: Int) { data[i * 16 + j * 4 + k] = v }\n"
      "}\n"
      "var trace = 0\n"
      "fun i(n: Int): Int { trace = trace * 10 + n; return n }\n"
      "fun main(): Int {\n"
      "  val g = Grid()\n"
      "  g[1, 2] = 5\n"
      "  g[i(1), i(2)] += i(3)\n"
      "  g[3, 3, 3] = 7\n"
      "  g[3, 3, 3]++\n"
      "  val old = g[3, 3, 3]--\n"
      "  ++g[3, 3, 3,]\n"
      "  return trace * 10000 + g[1, 2] * 100 + old * 10 + g[3, 3, 3]\n"
      "}\n";
  CHECK_EQ(run_int(src), 1230000 + 800 + 80 + 8);
}

TEST(front_operator_contains_and_invoke) {
  const std::string src =
      "class Even { operator fun contains(n: Int): Boolean = n % 2 == 0 }\n"
      "class Mul(val k: Int) { operator fun invoke(n: Int): Int = n * k }\n"
      "class Holder { val m: Mul = Mul(5); fun run(): Int = m(2) }\n"
      "val triple = Mul(3)\n"
      "fun make(): Mul = Mul(7)\n"
      "fun main(): Int {\n"
      "  val e = Even()\n"
      "  var r = 0\n"
      "  if (4 in e) r += 1\n"
      "  if (3 in e) r += 2\n"
      "  if (3 !in e) r += 4\n"
      "  when (6) { in e -> r += 8\n else -> {} }\n"
      "  when (7) { !in e -> r += 16\n else -> {} }\n"
      "  if (\"b\" in \"abc\") r += 32\n"
      "  val d = Mul(2)\n"
      "  return r * 1000000 + d(1) * 100000 + triple(1) * 10000 + make()(1) * 1000 + Holder().run() * 10 +\n"
      "         Holder().m(1)\n"
      "}\n";
  CHECK_EQ(run_int(src), 61 * 1000000 + 200000 + 30000 + 7000 + 100 + 5);
}

TEST(front_operator_contains_tuple) {
  CHECK_EQ(run_int("import kit.collection.*; fun main(): Int {\n"
                   "  val s = HashSet<(a: Int, b: Long)>()\n"
                   "  s.add((1, 2))\n"
                   "  return if ((1, 2) in s && (2, 1) !in s) 1 else 0\n"
                   "}\n"),
           1);
}

TEST(front_operator_traits_generics_structs) {
  const std::string src =
      "trait Num<T> { operator fun plus(o: T): T\n operator fun compareTo(o: T): Int }\n"
      "class N(val v: Int) : Num<N> {\n"
      "  override fun plus(o: N): N = N(v + o.v)\n"
      "  override fun compareTo(o: N): Int = v - o.v\n"
      "}\n"
      "struct P(var x: Int) {\n"
      "  operator fun plus(o: P): P = P(x + o.x)\n"
      "  operator fun get(i: Int): Int = x + i\n"
      "  operator fun set(i: Int, v: Int) { x = v + i }\n"
      "}\n"
      "fun <T : Num<T>> sum(a: T, b: T): T = a + b\n"
      "fun <T : Num<T>> max(a: T, b: T): T = if (a > b) a else b\n"
      "fun main(): Int {\n"
      "  var p = P(1)\n"
      "  p += P(2)\n"
      "  p[1] += 100\n"
      "  val ps = Array(1) { P(0) }\n"
      "  ps[0] += P(4)\n"
      "  ps[0][0] = 5\n"
      "  return sum(N(1), N(2)).v * 100000 + max(N(4), N(9)).v * 10000 + p.x * 10 + ps[0].x\n"
      "}\n";
  CHECK_EQ(run_int(src), 300000 + 90000 + 1050 + 5);
}

TEST(front_operator_errors) {
  const std::string v = "class V {\n";
  CHECK(contains(compile_err(v + "fun plus(o: V): V = o }\nfun f() { V() + V() }"), "must be declared 'operator'"));
  CHECK(contains(compile_err(v + "fun get(i: Int): Int = i }\nfun f() { V()[0] }"), "must be declared 'operator'"));
  CHECK(contains(compile_err(v + "operator fun foo() {} }"), "only allowed on member functions named"));
  CHECK(contains(compile_err("operator fun plus(a: Int): Int = a"), "only allowed on member functions"));
  CHECK(contains(compile_err(v + "operator fun plus(): V = this }"), "takes one parameter"));
  CHECK(contains(compile_err(v + "operator fun set(i: Int) {} }"), "at least two parameters"));
  CHECK(contains(compile_err(v + "operator fun contains(o: V): Int = 0 }\nfun f() { V() in V() }"),
                 "must return Boolean"));
  CHECK(contains(compile_err(v + "operator fun compareTo(o: V): Boolean = true }\nfun f() { V() < V() }"),
                 "must return Int"));
  CHECK(contains(compile_err(v + "operator fun plus(o: V): V = o\n operator fun plusAssign(o: V) {} }\n"
                             "fun f() { var a = V(); a += a }"),
                 "is ambiguous"));
  CHECK(contains(compile_err(v + "operator fun plus(o: V): V = o }\nfun f() { val a = V(); a += a }"),
                 "is a val and cannot be reassigned"));
  CHECK(contains(compile_err(v + "operator fun set(i: Int, o: V) {} }\nfun f() { V()[0] += 1 }"),
                 "does not support compound indexed assignment"));
  CHECK(contains(compile_err(v + "operator fun get(i: Int): Int = i }\nfun f() { V()[0] += 1 }"),
                 "does not support compound indexed assignment"));
  CHECK(contains(compile_err("fun f() { Array<Int>(1)[0, 1] }"), "takes one index"));
}
