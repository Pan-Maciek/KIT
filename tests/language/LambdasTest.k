// Ported from tests/compiler/lambdas.cpp: lambda, array-initializer and
// higher-order collection runtime behaviour.

package language.lambdas

import kit.collection.*
import kit.core.*
import kit.test.*

trait BasicBase { val v: Int }
class BasicSub(val v: Int) : BasicBase {
    fun ok() = v + 1
}
class BasicBox<T>(val value: T)

private fun basicApply1(x: Int, f: (Int) -> Int): Int = f(x)
private fun basicApplyNamed(x: Int, f: (arg: Int) -> Int): Int = f(x)
private fun basicRunUnit(f: () -> Unit) { f() }

private fun basicMakeRightAssoc(): (Int) -> (Int) -> Int = { a -> { b -> a * 10 + b } }

@Test
fun lambdaBasicAndTypes() {
    val f0: () -> Int = { 7 }
    val f0b = { -> 8 }
    val f1: (Int) -> Int = { it + 1 }
    val f2: (Int, Int) -> Int = { a, b -> a * b }
    val fWild: (Int, Int, Int) -> Int = { _, mid, _ -> mid }
    val fFuncParam: ((Int) -> Int, Int) -> Int = { g: (Int) -> Int, x -> g(x) + 1 }
    val fUntyped = { a: Int, b: Int -> a - b }

    var side = 0
    basicRunUnit {
        side += 5
        12345  // discarded by () -> Unit coercion
    }
    val noop: () -> Unit = {}
    noop()

    val s = BasicSub(9)
    val curried = basicMakeRightAssoc()
    val boxed = BasicBox<(Int) -> Int>({ it * 3 })

    val result = f0() + f0b() + basicApply1(10) { it * 2 } + basicApplyNamed(4) { it + 3 } +
        f1(2) + f2(3, 4) + fWild(1, 5, 2) + fFuncParam(f1, 6) +
        fUntyped(20, 5) + side + s.ok() + curried(2)(3) + boxed.value(4)
    assertThat(result).isEqualTo(135)
}

private fun <T> trailingWrap(x: T, f: (T) -> Int): Int = f(x)
private fun trailingTake1(x: Int, f: (Int) -> Int): Int = f(x)

private val trailingTopClosure: (Int) -> Int = { it + 100 }

class TrailingHolder(val cb: (Int) -> Int, var dyn: (Int) -> Int) {
    fun callOwn(x: Int): Int = cb(x)
}

@Test
fun lambdaTrailingAndInvoke() {
    val h: TrailingHolder? = TrailingHolder({ it + 1 }, { it * 2 })
    val h2 = TrailingHolder({ it + 10 }, { it * 3 })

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
    val rGen = trailingWrap<Int>(8) { it * 5 }  // 40
    val rInf = trailingWrap(8) { it * 6 }  // 48
    val rTake = trailingTake1(3) { it + 4 }  // 7

    // Reassigning closure var during argument evaluation still invokes old closure
    var mutFn: (Int) -> Int = { it + 1 }
    val oldCalled = mutFn({ mutFn = { it + 1000 }; 5 }())  // 6 (calls +1, not +1000)
    val newCalled = mutFn(5)  // 1005

    // Function-valued property call via member access & own-class unqualified call
    val rProp = h2.cb(1) + h2.dyn(2) + (h?.cb(3) ?: 0) + h2.callOwn(4)  // 11 + 6 + 4 + 14 = 35
    var nullHolder: TrailingHolder? = null
    val rNullProp = nullHolder?.cb(3) ?: 77

    val result = trailingTopClosure(1) + a + b + c + d + makeFn(10)(5) + arr[2](3) + imm +
        rHigh + rGen + rInf + rTake + oldCalled + newCalled + rProp + rNullProp
    assertThat(result).isEqualTo(1572)
}

private fun localReturnRunUnit(f: () -> Unit) = f()

private fun localReturnCheckReturn(x: Int): Int {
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
    localReturnRunUnit {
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

@Test
fun lambdaLocalReturnAndIsAs() {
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
    val result = localReturnCheckReturn(0) + localReturnCheckReturn(1) + ok
    assertThat(result).isEqualTo(758)
}

class CaptureCounter(val inc: (Int) -> Int, val get: () -> Int)

private fun makeCaptureCounter(start: Int): CaptureCounter {
    var x = start
    val i: (Int) -> Int = { delta ->
        x += delta
        x++
    }
    val g: () -> Int = { x }
    return CaptureCounter(i, g)
}

private fun captureNestedTransitive(init: Int): Int {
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

private fun captureLoopCells(): Int {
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

private fun captureBoxedTypes(): Int {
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

@Test
fun lambdaCapturesAndBoxing() {
    val c = makeCaptureCounter(10)
    val r1 = c.inc(5)  // returns old x+5=15, x becomes 16
    val r2 = c.get()   // 16
    val result = r1 * 1000000 + r2 * 10000 + captureNestedTransitive(1) + captureLoopCells() + captureBoxedTypes()
    assertThat(result).isEqualTo(15173934)
}

trait LambdaThisBaseObj {
    val baseVal: Int
    fun compute(k: Int): Int = baseVal + k
}

class LambdaThisWorker(val baseVal: Int, var total: Int) : LambdaThisBaseObj {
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

class LambdaThisGenericBox<T>(var item: T, val makeEmpty: () -> T) {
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

private fun <A, B> lambdaThisPipe2(x: A, f: (A) -> B, g: (B) -> Int): Int = g(f(x))

private fun lambdaThisGcStressClosures(): Int {
    var acc = 0
    for (i in 0 until 50) {
        val label = "v"
        val f = { k: Int ->
            val tmp = LambdaThisBoxedStr(label)
            tmp.v.length + k
        }
        acc += f(i)
    }
    return acc
}

class LambdaThisBoxedStr(val v: String)

@Test
fun lambdaThisAndGenerics() {
    val w = LambdaThisWorker(5, 10)  // init sets total=13, viaInit=13
    val up = w.makeUpdater(4)
    val u1 = up()  // total=17, helper=22
    val u2 = up()  // total=21, helper=26
    val sc = w.callSuperInLambda(7)  // 5+7=12
    val ic = w.initClosure(2)  // 2 + total(21) = 23

    val gb = LambdaThisGenericBox<String>("ok") { "empty" }
    val gfn = gb.transformWithClosure(0)
    val s1 = gfn()  // "ok"
    val s2 = gfn()  // "empty"
    val piped = gb.pipeBox("ab", "cde") { x, y -> x.length + y.length }  // 5

    val gbi = LambdaThisGenericBox<Int>(42) { 0 }
    val ig = gbi.transformWithClosure(1)()  // 42

    val p2 = lambdaThisPipe2(7, { it + 3 }, { it * 2 })  // 20

    val result = w.viaInit + u1 + u2 + sc + ic + s1.length + s2.length + piped + ig + p2 + lambdaThisGcStressClosures()
    assertThat(result).isEqualTo(1445)
}

private fun <T> arrayFillGeneric(n: Int, fn: (Int) -> T): Array<T> = Array<T>(n) { i -> fn(i) }

@Test
fun arrayInitializers() {
    val ints = Array<Int>(4) { it * it }
    val longs = Array<Long>(3) { it.toLong() * 10L }
    val doubles = Array<Double>(2) { (it + 1).toDouble() }
    val bools = Array<Boolean>(3) { it % 2 == 0 }
    val bytes = Array<Byte>(3) { (it + 1).toByte() }
    val chars = Array<Char>(2) { (65 + it).toChar() }

    val strs = Array(3) { i -> if (i == 0) "a" else "bc" }
    val explStrs: Array<String?> = Array(2) { if (it == 0) "x" else null }
    val genArr = arrayFillGeneric<String>(3) { "k" }

    var n = 5
    val guardSize = Array<Int>(n) {
        n = 0  // mutating captured n must not truncate loop bound!
        it + 1
    }

    val sum = ints[3] + longs[2].toInt() + doubles[1].toInt() +
        (if (bools[0] && !bools[1]) 1 else 0) +
        bytes[2].toInt() + chars[1].code +
        strs[0].length + strs[2].length +
        (explStrs[0]?.length ?: 0) + (if (explStrs[1] == null) 1 else 0) +
        genArr[0].length + guardSize[4]
    assertThat(sum).isEqualTo(112)
}

class ListItem(val name: String, val score: Int)

@Test
fun listHigherOrderHelpers() {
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
    val items = arrayListOf<ListItem>()
    items.add(ListItem("a", 5))
    items.add(ListItem("bb", 15))
    items.add(ListItem("ccc", 25))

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

    val result = sumForEach * 10000 + chained * 100 + strFold.length * 10 + optCount * 1000000 + flags
    assertThat(result).isEqualTo(3222315)
}

// Ported from integration/closures.cpp (closures_zero_capture_singleton, call_many):
// non-capturing lambdas called in a loop, and a capturing cell updated through a closure.
@Test
fun closuresCallInLoop() {
    val f: (Int) -> Int = { x -> x + 7 }
    var sum = 0
    for (i in 0 until 100) sum += f(i)
    assertThat(sum).isEqualTo(5650)
}

@Test
fun closuresCaptureMutableCell() {
    var n = 0
    val step: (Int) -> Int = { d -> n += d; n }
    step(3)
    step(4)
    assertThat(n).isEqualTo(7)
}

// ---- ported from tests/integration/closures.cpp ----------------------------

class CcCell(var n: Int)
class CcPair(val inc: () -> Int, val read: () -> Int)

private fun ccMakeStep(start: Int, delta: Int): CcPair {
    var n = start
    return CcPair({ n += delta; n }, { n })
}

private fun ccEscapingCell(): Int {
    val p = ccMakeStep(10, 5)
    val a = p.inc()
    val b = p.inc()
    val c = p.read()
    return a + b + c
}

private fun ccMixedAndLastUse(): Int {
    val one = 1
    val c0 = one + 1
    val s = "hello"
    val d = 4.0
    val cell = CcCell(3)
    val flag = true
    val add1: (Int) -> Int = { x -> x + 1 }
    val m: (Int) -> Int = { x ->
        var acc = c0 + s.length + d.toInt() + cell.n + add1(x)
        if (flag) acc += 1
        acc
    }
    return m(10) + m(10)
}

private fun ccLargeClosure(): Int {
    val a0 = 7
    val a1 = CcCell(100)
    val a2 = 7
    val a3 = CcCell(200)
    val a4 = 7
    val a5 = 7
    val a6 = 7
    val a7 = 7
    val a8 = 7
    val a9 = 7
    val a10 = 7
    val a11 = 7
    val a12 = 7
    val a13 = 7
    val a14 = 30
    val a15 = 40
    val f: () -> Int = {
        // every value is captured; only some contribute to the result
        val unused = a4 + a5 + a6 + a7 + a8 + a9 + a10 + a11 + a12 + a13
        a0 + a2 + a1.n + a3.n + a14 + a15 + (unused - unused)
    }
    return f()
}

@Test
fun closuresCapturesCellsAndLargeEnvironments() {
    assertThat(ccEscapingCell()).isEqualTo(55)
    assertThat(ccMixedAndLastUse()).isEqualTo(52)
    assertThat(ccLargeClosure()).isEqualTo(384)
}

class CcBox<T>(var v: T)

private fun <T> ccMakeSwapper(init: T): (T) -> T {
    val b = CcBox<T>(init)
    return { next ->
        val old = b.v
        b.v = next
        old
    }
}

private fun ccGenericClosures(): Int {
    val fi = ccMakeSwapper<Int>(10)
    val a = fi(25)
    val b = fi(99)
    val fs = ccMakeSwapper<String>("kit")
    fs("closure")
    val r2 = fs("done")
    return a + b + r2.length
}

private fun ccMakeMul(k: Int): (Int) -> Int = { x -> k * x }
private fun ccApplyTwice(f: (Int) -> Int, x: Int): Int = f(f(x))

private fun ccHigherOrderArray(): Int {
    val arr = Array<((Int) -> Int)?>(2) { null }
    arr[0] = ccMakeMul(2)
    arr[1] = ccMakeMul(3)
    return ccApplyTwice(arr[0]!!, 5) + ccApplyTwice(arr[1]!!, 5)
}

private fun ccVoidClosure(): Int {
    val b = CcBox<Int>(100)
    val f: (Int) -> Unit = { d -> b.v += d }
    f(23)
    return b.v
}

private fun ccTypeOps(doCastFail: Boolean): Int {
    val f: Any = { x: CcBox<Int>? -> CcBox<Int>(77) }
    if (f !is (CcBox<Int>?) -> CcBox<Int>) return -1
    if (f is CcBox<Int>) return -1
    if (f is (Long) -> Int) return -1
    if (f is (CcBox<Int>) -> CcBox<Int>?) return -1
    val casted = f as (CcBox<Int>?) -> CcBox<Int>
    val ans = casted(CcBox<Int>(1)).v
    val nothing: Any? = null
    if (nothing is (Int) -> Int) return -1
    val nullCast = nothing as ((Int) -> Int)?
    if (nullCast != null) return -1
    if (doCastFail) {
        val bad = f as (Int) -> Int
        return bad(0)
    }
    return ans
}

private fun <T> ccCallDeferred(runBad: Boolean, x: T): Int {
    if (runBad) {
        val f: (T) -> T = { v -> v }
        f(x)
    }
    return 42
}

@Test
fun closuresHigherOrderGenericsAndTypeOps() {
    assertThat(ccGenericClosures()).isEqualTo(42)
    assertThat(ccHigherOrderArray()).isEqualTo(65)
    assertThat(ccVoidClosure()).isEqualTo(123)
    assertThat(ccTypeOps(false)).isEqualTo(77)
    val e = assertThrows { ccTypeOps(true) }
    assertThat(e.message).isEqualTo(
        "cannot cast fn<(language.lambdas.CcBox<i32>?) -> language.lambdas.CcBox<i32>> to fn<(i32) -> i32>")
    assertThat(ccCallDeferred<Int>(false, 1)).isEqualTo(42)
    assertThat(ccCallDeferred<Int>(true, 1)).isEqualTo(42)
}

private fun ccCallDiv(d: Int): Int {
    val k = 100
    val f: (Int) -> Int = { x -> k / x }
    return f(d)
}

class CcSelf(var fn: ((Int) -> Int)?)

private fun ccRec(n: Int): Int {
    val self = CcSelf(null)
    val f: (Int) -> Int = { m -> if (m <= 0) 0 else self.fn!!(m - 1) + 1 }
    self.fn = f
    return f(n)
}

@Test
fun closuresErrorsAndRecursion() {
    val e = assertThrows { ccCallDiv(0) }
    assertThat(e.message.contains("division by zero")).isTrue()
    assertThat(e.stackTrace.contains(".ccCallDiv.__lam")).isTrue()
    assertThat(e.stackTrace.contains(".ccCallDiv (")).isTrue()
    assertThat(ccRec(10)).isEqualTo(10)
}
