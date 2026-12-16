// Ported from tests/compiler/operators.cpp: source-level operator runtime behaviour.

package language.operators

import kit.collection.*
import kit.core.*
import kit.test.*

class OpVec(val x: Int, val y: Int) {
    operator fun plus(o: OpVec): OpVec = OpVec(x + o.x, y + o.y)
    operator fun minus(o: OpVec): OpVec = OpVec(x - o.x, y - o.y)
    operator fun times(k: Int): OpVec = OpVec(x * k, y * k)
    operator fun div(k: Int): OpVec = OpVec(x / k, y / k)
    operator fun rem(k: Int): OpVec = OpVec(x % k, y % k)
    operator fun unaryMinus(): OpVec = OpVec(-x, -y)
    operator fun unaryPlus(): OpVec = OpVec(x + 100, y)
    operator fun not(): Boolean = x == 0 && y == 0
    operator fun compareTo(o: OpVec): Int = x - o.x
}

private var opChainTrace = 0

private fun chainV(n: Int): OpVec {
    opChainTrace = opChainTrace * 10 + n
    return OpVec(n, 0)
}

@Test
fun operatorArithmetic() {
    val a = OpVec(7, 9)
    val b = OpVec(2, 3)
    val c = -((a + b) - b) * 3 / 2 % 7
    var r = c.x * 1000 + c.y * 100 + (+a).x
    if (!OpVec(0, 0) && !!a && !a == false) r += 100000
    assertThat(r).isEqualTo(-3 * 1000 - 6 * 100 + 107 + 100000)
}

@Test
fun operatorComparisonAndChains() {
    opChainTrace = 0
    var r = 0
    if (chainV(1) < chainV(2) <= chainV(3)) r += 1
    if (chainV(5) < chainV(4) < chainV(9)) r += 2
    if (chainV(6) > chainV(7)) r += 4
    val ge = chainV(8) >= chainV(8)
    if (ge) r += 8
    assertThat(opChainTrace * 10 + r).isEqualTo(123546788 * 10 + 9)
}

class OpBag {
    var n = 0
    operator fun plusAssign(k: Int) {
        n += k
    }
}

class OpHolder(val bag: OpBag) {
    var v: OpVec = OpVec(0, 0)
}

private var opGlobal = OpVec(1, 1)

@Test
fun operatorCompoundAssignment() {
    opGlobal = OpVec(1, 1)
    var a = OpVec(1, 2)
    a += OpVec(10, 10)
    a -= OpVec(1, 1)
    a *= 3
    a /= 2
    a %= 7
    val bag = OpBag()
    bag += 4
    val h = OpHolder(bag)
    h.bag += 1
    h.v += OpVec(2, 3)
    opGlobal += OpVec(1, 1)
    var acc = OpVec(0, 0)
    val f = { acc += OpVec(1, 0) }
    f()
    f()
    val bags = Array(2) { OpBag() }
    bags[1] += 9
    val arr = Array(2) { OpVec(it, it) }
    arr[1] += OpVec(1, 1)
    val r = a.x * 10000000 + a.y * 1000000 + bag.n * 100000 + h.v.y * 10000 + opGlobal.x * 1000 +
        acc.x * 100 + bags[1].n * 10 + arr[1].x
    // a: (1,2) -> (11,12) -> (10,11) -> (30,33) -> (15,16) -> (1,2)
    assertThat(r).isEqualTo(12532292)
}

class OpGrid {
    val data: Array<Int> = Array<Int>(64)
    operator fun get(i: Int, j: Int): Int = data[i * 4 + j]
    operator fun get(i: Int, j: Int, k: Int): Int = data[i * 16 + j * 4 + k]
    operator fun set(i: Int, j: Int, v: Int) {
        data[i * 4 + j] = v
    }
    operator fun set(i: Int, j: Int, k: Int, v: Int) {
        data[i * 16 + j * 4 + k] = v
    }
}

private var opIndexTrace = 0

private fun gridIndex(n: Int): Int {
    opIndexTrace = opIndexTrace * 10 + n
    return n
}

@Test
fun operatorIndexing() {
    opIndexTrace = 0
    val g = OpGrid()
    g[1, 2] = 5
    g[gridIndex(1), gridIndex(2)] += gridIndex(3)
    g[3, 3, 3] = 7
    g[3, 3, 3]++
    val old = g[3, 3, 3]--
    ++g[3, 3, 3,]
    val r = opIndexTrace * 10000 + g[1, 2] * 100 + old * 10 + g[3, 3, 3]
    assertThat(r).isEqualTo(1230000 + 800 + 80 + 8)
}

class OpEven {
    operator fun contains(n: Int): Boolean = n % 2 == 0
}

class OpMul(val k: Int) {
    operator fun invoke(n: Int): Int = n * k
}

class OpInvokeHolder {
    val m: OpMul = OpMul(5)
    fun run(): Int = m(2)
}

private val opTriple = OpMul(3)

private fun opMake(): OpMul = OpMul(7)

@Test
fun operatorContainsAndInvoke() {
    val e = OpEven()
    var r = 0
    if (4 in e) r += 1
    if (3 in e) r += 2
    if (3 !in e) r += 4
    when (6) {
        in e -> r += 8
        else -> {}
    }
    when (7) {
        !in e -> r += 16
        else -> {}
    }
    if ("b" in "abc") r += 32
    val d = OpMul(2)
    val result = r * 1000000 + d(1) * 100000 + opTriple(1) * 10000 + opMake()(1) * 1000 +
        OpInvokeHolder().run() * 10 + OpInvokeHolder().m(1)
    assertThat(result).isEqualTo(61 * 1000000 + 200000 + 30000 + 7000 + 100 + 5)
}

@Test
fun operatorContainsTuple() {
    val s = HashSet<(a: Int, b: Long)>()
    s.add((1, 2))
    assertThat(if ((1, 2) in s && (2, 1) !in s) 1 else 0).isEqualTo(1)
}

trait OpNum<T> {
    operator fun plus(o: T): T
    operator fun compareTo(o: T): Int
}

class OpN(val v: Int) : OpNum<OpN> {
    override fun plus(o: OpN): OpN = OpN(v + o.v)
    override fun compareTo(o: OpN): Int = v - o.v
}

struct OpP(var x: Int) {
    operator fun plus(o: OpP): OpP = OpP(x + o.x)
    operator fun get(i: Int): Int = x + i
    operator fun set(i: Int, v: Int) {
        x = v + i
    }
}

private fun <T : OpNum<T>> opSum(a: T, b: T): T = a + b

private fun <T : OpNum<T>> opMax(a: T, b: T): T = if (a > b) a else b

@Test
fun operatorTraitsGenericsStructs() {
    var p = OpP(1)
    p += OpP(2)
    p[1] += 100
    val ps = Array(1) { OpP(0) }
    ps[0] += OpP(4)
    ps[0][0] = 5
    val r = opSum(OpN(1), OpN(2)).v * 100000 + opMax(OpN(4), OpN(9)).v * 10000 + p.x * 10 + ps[0].x
    assertThat(r).isEqualTo(300000 + 90000 + 1050 + 5)
}
