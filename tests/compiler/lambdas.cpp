#include "compiler/support.h"

TEST(front_lambda_basic_and_types) {
  std::string_view src = R"kit(
    trait Base { val v: Int }
    class Sub(val v: Int) : Base {
      fun ok() = v + 1
    }
    class Box<T>(val value: T)

    fun apply1(x: Int, f: (Int) -> Int): Int = f(x)
    fun applyNamed(x: Int, f: (arg: Int) -> Int): Int = f(x)
    fun runUnit(f: () -> Unit) { f() }

    fun makeRightAssoc(): (Int) -> (Int) -> Int = { a -> { b -> a * 10 + b } }

    fun main(): Int {
      val f0: () -> Int = { 7 }
      val f0b = { -> 8 }
      val f1: (Int) -> Int = { it + 1 }
      val f2: (Int, Int) -> Int = { a, b -> a * b }
      val fWild: (Int, Int, Int) -> Int = { _, mid, _ -> mid }
      val fFuncParam: ((Int) -> Int, Int) -> Int = { g: (Int) -> Int, x -> g(x) + 1 }
      val fUntyped = { a: Int, b: Int -> a - b }

      var side = 0
      runUnit {
        side += 5
        12345  // discarded by () -> Unit coercion
      }
      val noop: () -> Unit = {}
      noop()

      val s = Sub(9)
      val curried = makeRightAssoc()
      val boxed = Box<(Int) -> Int>({ it * 3 })

      return f0() + f0b() + apply1(10) { it * 2 } + applyNamed(4) { it + 3 } +
             f1(2) + f2(3, 4) + fWild(1, 5, 2) + fFuncParam(f1, 6) +
             fUntyped(20, 5) + side + s.ok() + curried(2)(3) + boxed.value(4)
    }
  )kit";
  // 7 + 8 + 20 + 7 + 3 + 12 + 5 + 8 + 15 + 5 + 10 + 23 + 12 = 135
  CHECK_EQ(run_int(src), 135);
}

TEST(front_lambda_trailing_and_invoke) {
  std::string_view src = R"kit(
    fun <T> wrap(x: T, f: (T) -> Int): Int = f(x)
    fun take1(x: Int, f: (Int) -> Int): Int = f(x)

    val topClosure: (Int) -> Int = { it + 100 }

    class Holder(val cb: (Int) -> Int, var dyn: (Int) -> Int) {
      fun callOwn(x: Int): Int = cb(x)
    }

    fun main(): Int {
      val h: Holder? = Holder({ it + 1 }, { it * 2 })
      val h2 = Holder({ it + 10 }, { it * 3 })

      // Nullable closure invocation + Elvis + smart cast
      var opt: ((Int) -> Int)? = null
      val a = opt?.invoke(5) ?: 99  // 99
      opt = { it * 4 }
      val b = opt?.invoke(5) ?: 0   // 20
      val c = if (opt != null) opt(6) else 0  // 24 (smart cast)
      val d = opt!!.invoke(7)       // 28

      // Chained InvokeExpr + array of functions + immediate invocation
      val makeFn: (Int) -> (Int) -> Int = { k -> { v -> k + v } }
      val arr = Array<(Int) -> Int>(3) { i -> { x: Int -> x + i * 10 } }
      val imm = { a0: Int, b0: Int -> a0 + b0 }(11, 22)

      // Trailing lambda on local closure & generic function & member call
      val higher: ((Int) -> Int) -> Int = { fn -> fn(9) }
      val rHigh = higher { it + 2 }  // 11
      val rGen = wrap<Int>(8) { it * 5 }  // 40
      val rInf = wrap(8) { it * 6 }  // 48
      val rTake = take1(3) { it + 4 }  // 7

      // Reassigning closure var during argument evaluation still invokes old closure
      var mutFn: (Int) -> Int = { it + 1 }
      val oldCalled = mutFn({ mutFn = { it + 1000 }; 5 }())  // 6 (calls +1, not +1000)
      val newCalled = mutFn(5)  // 1005

      // Function-valued property call via member access & own-class unqualified call
      val rProp = h2.cb(1) + h2.dyn(2) + (h?.cb(3) ?: 0) + h2.callOwn(4)  // 11 + 6 + 4 + 14 = 35
      var nullHolder: Holder? = null
      val rNullProp = nullHolder?.cb(3) ?: 77

      return topClosure(1) + a + b + c + d + makeFn(10)(5) + arr[2](3) + imm +
             rHigh + rGen + rInf + rTake + oldCalled + newCalled + rProp + rNullProp
    }
  )kit";
  // 101 + 99 + 20 + 24 + 28 + 15 + 23 + 33 + 11 + 40 + 48 + 7 + 6 + 1005 + 35 + 77 = 1572
  CHECK_EQ(run_int(src), 1572);
}

TEST(front_lambda_local_return_and_is_as) {
  std::string_view src = R"kit(
    fun runUnit(f: () -> Unit) = f()

    fun checkReturn(x: Int): Int {
      val f: (Int) -> Int = { n ->
        if (n < 0) return -n
        n * 2
      }
      val inferredRet = { n: Int ->
        if (n == 0) return 100
        n + 1
      }
      val inferredNullable = { n: Int ->
        if (n < 0) return null
        "ok"
      }
      var acc = 0
      runUnit {
        if (x == 0) {
          acc = 500
          return
        }
        acc = 10
      }
      val s = inferredNullable(-1)
      val sLen = if (s == null) 1 else 0
      return f(-3) + f(4) + inferredRet(0) + inferredRet(5) + acc + sLen
    }

    fun main(): Int {
      val fn: (Int) -> Int = { it + 1 }
      val opt: ((Int) -> Int)? = fn
      var ok = 0
      if (opt is (Int) -> Int) {
        val castFn = opt as (Int) -> Int
        ok += castFn(9)
      }
      val nOpt: ((Int) -> Int)? = null
      if (nOpt !is (Int) -> Int) ok += 1
      val safeCast = nOpt as? (Int) -> Int
      if (safeCast == null) ok += 1
      return checkReturn(0) + checkReturn(1) + ok
    }
  )kit";
  // checkReturn(0) = 3 + 8 + 100 + 6 + 500 + 1 = 618
  // checkReturn(1) = 3 + 8 + 100 + 6 + 10 + 1 = 128
  // ok = 10 + 1 + 1 = 12 -> total = 758
  CHECK_EQ(run_int(src), 758);
}

TEST(front_lambda_captures_and_boxing) {
  std::string_view src = R"kit(
    class Counter(val inc: (Int) -> Int, val get: () -> Int)

    fun makeCounter(start: Int): Counter {
      var x = start
      val i: (Int) -> Int = { delta ->
        x += delta
        x++
      }
      val g: () -> Int = { x }
      return Counter(i, g)
    }

    fun nestedTransitive(init: Int): Int {
      var sum = init
      val step = 2
      val outer: (Int) -> () -> Int = { mult ->
        val local = mult * step
        { ->
          sum += local
          sum
        }
      }
      val fn = outer(3)
      val a = fn()  // init + 6
      val b = fn()  // init + 12
      return a * 100 + b
    }

    fun loopCells(): Int {
      val fns = Array<() -> Int>(4) { { 0 } }
      var outerVar = 0
      for (i in 0 until 4) {
        var innerVar = i * 10
        fns[i] = {
          innerVar += 1
          outerVar += 1
          innerVar
        }
      }
      var sum = 0
      for (i in 0 until 4) sum += fns[i]()
      for (i in 0 until 4) sum += fns[i]()
      return sum * 100 + outerVar
    }

    fun boxedTypes(): Int {
      var b: Byte = 5.toByte()
      var d: Double = 2.5
      var s: String? = "hi"
      val f = { ->
        b = (b.toInt() + 1).toByte()
        d += 1.5
        s = if (s == null) "x" else "yo!"
      }
      f()
      return b.toInt() + d.toInt() + s!!.length
    }

    fun main(): Int {
      val c = makeCounter(10)
      val r1 = c.inc(5)  // returns old x+5=15, x becomes 16
      val r2 = c.get()   // 16
      return r1 * 1000000 + r2 * 10000 + nestedTransitive(1) + loopCells() + boxedTypes()
    }
  )kit";
  // r1=15, r2=16; nestedTransitive(1)=7*100+13=713; loopCells: (1+11+21+31)+(2+12+22+32)=132, outerVar=8 => 13208
  // boxedTypes: 6 + 4 + 3 = 13
  // Check exact sum carefully: 15*1000000 + 16*10000 + 713 + 13208 + 13 = 15173934
  CHECK_EQ(run_int(src), 15173934);
}

TEST(front_lambda_this_and_generics) {
  std::string_view src = R"kit(
    trait BaseObj {
      val baseVal: Int
      fun compute(k: Int): Int = baseVal + k
    }

    class Worker(val baseVal: Int, var total: Int) : BaseObj {
      val initClosure: (Int) -> Int = { it + total }
      var viaInit = 0

      init {
        val f = { delta: Int -> total += delta }
        f(3)
        viaInit = total
      }

      fun makeUpdater(step: Int): () -> Int {
        return {
          total += step
          helper(total)
        }
      }

      fun callSuperInLambda(x: Int): Int {
        val f = { k: Int -> compute(k) }
        return f(x)
      }

      private fun helper(v: Int): Int = v + this.baseVal
    }

    class GenericBox<T>(var item: T, val makeEmpty: () -> T) {
      fun transformWithClosure(seed: Int): () -> T {
        var cur: T = item
        val toggle: () -> T = {
          val prev = cur
          cur = if (seed > 0) item else makeEmpty()
          prev
        }
        return toggle
      }

      fun <R> pipeBox(a: T, b: T, f: (T, T) -> R): R = f(a, b)
    }

    fun <A, B> pipe2(x: A, f: (A) -> B, g: (B) -> Int): Int = g(f(x))

    fun gcStressClosures(): Int {
      var acc = 0
      for (i in 0 until 50) {
        val label = "v"
        val f = { k: Int ->
          val tmp = BoxedStr(label)
          tmp.v.length + k
        }
        acc += f(i)
      }
      return acc
    }
    class BoxedStr(val v: String)

    fun main(): Int {
      val w = Worker(5, 10)  // init sets total=13, viaInit=13
      val up = w.makeUpdater(4)
      val u1 = up()  // total=17, helper=22
      val u2 = up()  // total=21, helper=26
      val sc = w.callSuperInLambda(7)  // 5+7=12
      val ic = w.initClosure(2)  // 2 + total(21) = 23

      val gb = GenericBox<String>("ok") { "empty" }
      val gfn = gb.transformWithClosure(0)
      val s1 = gfn()  // "ok"
      val s2 = gfn()  // "empty"
      val piped = gb.pipeBox("ab", "cde") { x, y -> x.length + y.length }  // 5

      val gbi = GenericBox<Int>(42) { 0 }
      val ig = gbi.transformWithClosure(1)()  // 42

      val p2 = pipe2(7, { it + 3 }, { it * 2 })  // 20

      return w.viaInit + u1 + u2 + sc + ic + s1.length + s2.length + piped + ig + p2 + gcStressClosures()
    }
  )kit";
  // 13 + 22 + 26 + 12 + 23 + 2 + 5 + 5 + 42 + 20 + (50 + 49*50/2 = 1275) = 170 + 1275 = 1445
  CHECK_EQ(run_int(src), 1445);
}

TEST(front_array_initializers) {
  std::string_view src = R"kit(
    fun <T> fillGeneric(n: Int, fn: (Int) -> T): Array<T> = Array<T>(n) { i -> fn(i) }

    fun main(): Int {
      val ints = Array<Int>(4) { it * it }
      val longs = Array<Long>(3) { it.toLong() * 10L }
      val doubles = Array<Double>(2) { (it + 1).toDouble() }
      val bools = Array<Boolean>(3) { it % 2 == 0 }
      val bytes = Array<Byte>(3) { (it + 1).toByte() }
      val chars = Array<Char>(2) { (65 + it).toChar() }

      val strs = Array(3) { i -> if (i == 0) "a" else "bc" }
      val explStrs: Array<String?> = Array(2) { if (it == 0) "x" else null }
      val genArr = fillGeneric<String>(3) { "k" }

      var n = 5
      val guardSize = Array<Int>(n) {
        n = 0  // mutating captured n must not truncate loop bound!
        it + 1
      }

      var sum = ints[3] + longs[2].toInt() + doubles[1].toInt() +
                (if (bools[0] && !bools[1]) 1 else 0) +
                bytes[2].toInt() + chars[1].code +
                strs[0].length + strs[2].length +
                (explStrs[0]?.length ?: 0) + (if (explStrs[1] == null) 1 else 0) +
                genArr[0].length + guardSize[4]
      return sum
    }
  )kit";
  // 9 + 20 + 2 + 1 + 3 + 66 + 1 + 2 + 1 + 1 + 1 + 5 = 112
  CHECK_EQ(run_int(src), 112);
}

TEST(front_lambda_errors) {
  CHECK(contains(compile_err("fun f() { while (true) { val g = { break } } }"),
                 "'break' cannot cross a lambda boundary"));
  CHECK(contains(compile_err("fun f() { while (true) { val g = { continue } } }"),
                 "'continue' cannot cross a lambda boundary"));
  CHECK(contains(compile_err("fun f(cb: (() -> Int)?) = cb()"),
                 "cannot directly invoke nullable function type"));
  CHECK(contains(compile_err("class C(val cb: (() -> Int)?)\nfun f(c: C) = c.cb()"),
                 "cannot directly invoke nullable function property"));
  CHECK(contains(compile_err("fun f() { val g = { x -> x + 1 } }"),
                 "cannot infer type for lambda parameter 'x'"));
  CHECK(contains(compile_err("fun g(f: (Int, Int) -> Int) = f(1, 2)\nfun main() = g { it }"),
                 "expected 2 parameters for lambda"));
  CHECK(contains(compile_err("fun g(f: (Int) -> Int) = f(1)\nfun main() = g { a, b -> a + b }"),
                 "lambda has 2 parameters, expected 1"));
  CHECK(contains(compile_err("fun f() { val g: (Int) -> Int = { x: String -> 1 } }"),
                 "expected parameter of type Int, found String"));
  CHECK(contains(compile_err("fun f() { val g: () -> Unit = { x: Unit -> } }"),
                 "lambda has 1 parameter, expected 0"));
  CHECK(contains(compile_err("fun f() { val g = { x: Unit -> 1 } }"),
                 "parameters of type Unit are not supported"));
  CHECK(contains(compile_err("fun f(): Int { var s: String? = \"hi\"; val g = { s = null }; val k = { s.length }; return 0 }"),
                 "only safe (?.) or non-null asserted (!!.) calls are allowed"));
}

TEST(front_list_higher_order_helpers) {
  std::string_view src = R"kit(import kit.collection.*; import kit.core.*;
    class Item(val name: String, val score: Int)

    fun main(): Int {
      val nums = arrayListOf<Int>()
      for (i in 1..6) nums.add(i)

      var sumForEach = 0
      nums.forEach { sumForEach += it }  // 21

      val chained = nums
        .filter { it % 2 == 0 }
        .map { it * 10 }
        .fold(0) { acc, x -> acc + x }  // (2 + 4 + 6) * 10 = 120

      val mappedStr = nums.filter { it <= 3 }.map { "v" + stringOf(it) }
      val strFold = mappedStr.fold("") { acc, s -> acc + s }  // "v1v2v3" (len 6)

      // Expected-type inference on ArrayList<String?> from map { ... }
      val optMapped: List<String?> = nums.map { if (it % 2 == 0) "even" else null }
      var optCount = 0
      optMapped.forEach { if (it != null) optCount++ }  // 3

      // any / all / none / indexOfFirst on custom class list and empty list
      val items = arrayListOf<Item>()
      items.add(Item("a", 5))
      items.add(Item("bb", 15))
      items.add(Item("ccc", 25))

      var flags = 0
      if (items.any { it.score > 20 }) flags += 1
      if (!items.any { it.score > 100 }) flags += 2
      if (items.all { it.score >= 5 }) flags += 4
      if (!items.all { it.score >= 10 }) flags += 8
      if (items.none { it.score < 0 }) flags += 16
      if (!items.none { it.score == 15 }) flags += 32
      val idxHit = items.indexOfFirst { it.name == "bb" }  // 1
      val idxMiss = items.indexOfFirst { it.name == "z" }  // -1
      if (idxHit == 1 && idxMiss == -1) flags += 64

      val empty = arrayListOf<Int>()
      if (!empty.any { it > 0 } && empty.all { it > 0 } && empty.none { it > 0 } && empty.indexOfFirst { it > 0 } == -1) {
        flags += 128
      }

      return sumForEach * 10000 + chained * 100 + strFold.length * 10 + optCount * 1000000 + flags
    }
  )kit";
  // optCount=3 => 3000000; sumForEach=21 => 210000; chained=120 => 12000; strFold.length=6 => 60; flags=255
  // 3000000 + 210000 + 12000 + 60 + 255 = 3222315
  CHECK_EQ(run_int(src), 3222315);
}
