// Ported from tests/compiler/run_programs.cpp: source-level program runtime behaviour.

package language.run_programs

import kit.collection.*
import kit.core.*
import kit.test.*

private fun errorOf(body: () -> Unit): String = assertThrows(body).message

// --- recursion and loops ---

private fun fib(n: Int): Int = if (n < 2) n else fib(n - 1) + fib(n - 2)

private fun fact(n: Int): Long {
    var acc = 1L
    var i = 2
    while (i <= n) {
        acc *= i.toLong()
        i++
    }
    return acc
}

private fun factRec(n: Long): Long = if (n <= 1) 1 else n * factRec(n - 1)

private fun factorialForLoop(): Long {
    var a = 1L
    for (i in 1..20) a *= i.toLong()
    return a
}

private fun gcd(a: Int, b: Int): Int {
    var x = a
    var y = b
    while (y != 0) {
        val t = x % y
        x = y
        y = t
    }
    return x
}

private fun gcdRec(a: Long, b: Long): Long = if (b == 0L) a else gcdRec(b, a % b)

private fun countPrimesNested(limit: Int): Int {
    var count = 0
    var n = 1
    while (true) {
        n++
        if (n > limit) break
        var d = 2
        var prime = true
        while (d * d <= n) {
            if (n % d == 0) {
                prime = false
                break
            }
            d++
        }
        if (!prime) continue
        count += 1
    }
    return count
}

private fun countPrimesFor(): Int {
    var count = 0
    for (n in 2..1000) {
        var prime = true
        for (d in 2 until n) {
            if (d * d > n) break
            if (n % d != 0) continue
            prime = false
            break
        }
        if (prime) count++
    }
    return count
}

@Test
fun runFib() {
    assertThat(fib(20)).isEqualTo(6765)
    assertThat(fib(1)).isEqualTo(1)
}

@Test
fun factorialLong() {
    assertThat(fact(20) - factRec(20) + fact(15)).isEqualTo(1307674368000L)
    assertThat(factorialForLoop()).isEqualTo(2432902008176640000L)
}

@Test
fun gcdLoopAndRecursion() {
    assertThat(gcd(1071, 462) * 1000 + gcdRec(48L, 180L).toInt()).isEqualTo(21012)
}

@Test
fun primesNestedLoops() {
    assertThat(countPrimesNested(100)).isEqualTo(25)
    assertThat(countPrimesNested(10000)).isEqualTo(1229)
}

@Test
fun primesForLoops() {
    assertThat(countPrimesFor()).isEqualTo(168)
}

// --- when ---

private fun classify(x: Int): Int = when (x) {
    0 -> 100
    1, 2 -> 200
    in 3..5 -> 300
    !in 0..<100 -> 400
    else -> 500
}

private fun sign(x: Long): Int = when {
    x < 0 -> -1
    x == 0L -> 0
    else -> 1
}

private fun whenMain(): Int {
    var s = 0
    s += classify(0) + classify(2) + classify(4) + classify(50) + classify(-7) + classify(100)
    s += sign(-5L) * 10 + sign(0L) + sign(99L) * 1000
    when (s) {
        2000 -> s = 1
        else -> {
            s += 1
        }
    }
    return s
}

@Test
fun whenBranches() {
    // 100 + 200 + 300 + 500 + 400 + 400 = 1900; signs: -10 + 0 + 1000 = 990; then + 1
    assertThat(whenMain()).isEqualTo(2891)
}

enum class Color { Red, Green, Blue }

private fun rank(c: Color): Int = when (c) {
    Color.Red -> 1
    Color.Green -> 2
    Color.Blue -> 3
}

private fun code(c: Char): Int = when (c) {
    'a' -> 1
    'b', 'c' -> 2
    'd' -> 3
    else -> 4
}

private fun narrow(b: Byte): Int = when (b) {
    127 -> 1
    -1 -> 2
    0 -> 3
    else -> 4
}

private fun unsignedMatch(u: UInt): Int = when (u) {
    0u -> 1
    4294967295u -> 2
    1u -> 3
    else -> 4
}

private fun whenStatement(n: Int): Int {
    var r = 0
    when (n) {
        1 -> r = 1
        2, 3 -> r = 2
        4 -> r = 3
    }
    return r
}

@Test
fun whenSwitch() {
    // Every `switch` spelling: enum (ordinal keys), char, a branch with several
    // keys, narrow signed/unsigned keys, a non-matching statement `when`.
    val a = rank(Color.Red) + rank(Color.Green) * 10 + rank(Color.Blue) * 100
    val b = code('a') + code('c') * 10 + code('d') * 100 + code('z') * 1000
    val c = narrow(127.toByte()) + narrow(255.toByte()) * 10 + narrow(0.toByte()) * 100
    val d = unsignedMatch(0u) + unsignedMatch(4294967295u) * 10 + unsignedMatch(1u) * 100
    assertThat(a * 1000000 + b * 1000 + c - d - whenStatement(9) - 1)
        .isEqualTo(321 * 1000000 + 4321 * 1000 + 321 - 321 - 1)
}

private fun whenValSubject(x: Int): Int = when (val y = x * 2) {
    in 0..10 -> y
    else -> -y
}

private fun whenBooleanSubject(b: Boolean): Int = when (b) {
    true -> 1
    false -> 2
}

@Test
fun whenSubjectValAndBoolean() {
    assertThat(whenValSubject(3) * 100 + whenValSubject(20) + whenBooleanSubject(true) * 10000 + whenBooleanSubject(false) * 100000)
        .isEqualTo(600 - 40 + 10000 + 200000)
}

// --- expressions and evaluation order ---

private fun shortCircuitMain(): Int {
    var calls = 0
    var order = 0
    val r1 = (++calls > 100) && (++calls > 0)       // rhs skipped
    val r2 = (++calls > 0) || (++calls > 0)         // rhs skipped
    val r3 = (++calls > 0) && (++calls > 100)       // both evaluated
    var x = 1
    order = order * 10 + x++   // 1
    order = order * 10 + x++   // 2
    order = order * 10 + ++x   // 4
    // left to right: the lhs value is taken before the rhs side effects
    val y = x + x++            // 4 + 4
    val z = x-- - x            // 5 - 4
    if (r1 || !r2 || r3) return -1
    return calls * 1000000 + order * 1000 + y * 10 + z
}

private fun shortCircuitFalseAnd(): Int {
    val z = 0
    return if (false && 1 / z == 0 || true) 7 else 8
}

private fun shortCircuitTrueOr(): Int {
    val z = 0
    val b = true || 1 / z == 0
    return if (b) 1 else 0
}

@Test
fun shortCircuitOrder() {
    // Side effects through ++ show both evaluation order and short-circuiting.
    assertThat(shortCircuitMain()).isEqualTo(4 * 1000000 + 124 * 1000 + 80 + 1)
    // The rhs of `false && ...` must not run (it would divide by zero).
    assertThat(shortCircuitFalseAnd()).isEqualTo(7)
    assertThat(shortCircuitTrueOr()).isEqualTo(1)
}

// --- doubles ---

private fun sqrtNewton(x: Double): Double {
    var g = x / 2
    var i = 0
    while (i < 50) {
        g = (g + x / g) / 2.0
        i++
    }
    return g
}

private fun doubleMathMain(): Double = sqrtNewton(2.0) * 1e3 + 0.5 % 0.3

private fun doubleMutating(): Double {
    var d = 1.5
    d++
    d *= 2
    d -= 0.5
    return -d
}

@Test
fun doubleMath() {
    assertThat(doubleMathMain()).isCloseTo(1414.4135623730951, 1e-9)
    val inf = 1.0 / 0.0
    assertThat(inf).isInfinite()
    assertTrue(inf > 0.0, "1.0 / 0.0 is positive infinity")
    assertThat(-2.5 * 4).isEqualTo(-10.0)
    assertThat((7.9).toInt() + (-7.9).toInt() + 1e30.toInt() / 1000000).isEqualTo(2147)
    assertThat(3.99.toLong()).isEqualTo(3L)
    assertThat(7.toDouble() / 2).isEqualTo(3.5)
    val nan = 0.0 / 0.0
    assertTrue(nan != nan && !(nan == nan), "NaN is not equal to itself")
    assertThat(doubleMutating()).isEqualTo(-4.5)
}

// --- integer semantics ---

private fun intMinLiteral() = -2147483648
private fun longMinExpression(): Long = -9223372036854775807L - 1
private fun longMinLiteral(): Long = -9223372036854775808L
private fun inferredLongLiteral() = 2147483648
private fun longFromIntLiteral(): Long = 5
private fun longWithUnderscores(): Long {
    val x: Long = 1_000_000
    return x * 1_000_000
}
private fun intUnaryOps(): Int {
    val x = 5
    return -x + +x - -x
}
private fun intDivideByZero(): Int {
    val z = 0
    return 1 / z
}

@Test
fun integerSemantics() {
    assertThat(-7 / 2).isEqualTo(-3)
    assertThat(-7 % 3).isEqualTo(-1)
    assertThat(2147483647 + 1).isEqualTo(-2147483647 - 1)
    assertThat(intMinLiteral()).isEqualTo(-2147483647 - 1)
    assertThat(longMinExpression()).isEqualTo(-9223372036854775807L - 1)
    assertThat(longMinLiteral()).isEqualTo(-9223372036854775807L - 1)
    assertThat(inferredLongLiteral()).isEqualTo(2147483648L)
    assertThat(longFromIntLiteral()).isEqualTo(5L)
    assertThat(longWithUnderscores()).isEqualTo(1000000000000L)
    assertThat(intUnaryOps()).isEqualTo(5)
    assertThat(errorOf { val q = intDivideByZero() }).contains("division by zero")
}

// --- bitwise ---

@Test
fun bitwise() {
    assertThat((0xF0 and 0x3C) or 1).isEqualTo(0x31)
    assertThat(0xFF xor 0x0F).isEqualTo(0xF0)
    assertThat(1 shl 10).isEqualTo(1024)
    assertThat(-16 shr 2).isEqualTo(-4)
    assertThat(-1 ushr 28).isEqualTo(15)
    assertThat(5.inv()).isEqualTo(-6)
    assertThat(1L shl 40).isEqualTo(1099511627776L)
    val s = 33
    assertThat(1L shl s).isEqualTo(8589934592L)
    assertThat(0xFFL.inv() and 0xFFFFL).isEqualTo(0xFF00L)
    assertThat(0b1010.and(0b0110)).isEqualTo(2)
    // Infix calls bind tighter than comparison, looser than arithmetic.
    assertThat(1 shl 2 + 1 == 8).isTrue()
    assertThat((true xor false) and true.not().not()).isTrue()
}

// --- ranges ---

private fun rangeSum(lo: Int, hi: Int): Int {
    var s = 0
    for (i in lo..hi) s += i
    return s
}

private fun rangeUntilSum(lo: Int, hi: Int): Int {
    var s = 0
    for (i in lo until hi) s += i
    return s
}

private fun rangeUntilExclusiveSum(lo: Int, hi: Int): Int {
    var s = 0
    for (i in lo..<hi) s += i
    return s
}

private fun rangeDownToBuild(): Int {
    var s = 0
    for (i in 10 downTo 1) s = s * 2 + i % 2
    return s
}

private fun rangeStepBuild(): Int {
    var s = 0
    for (i in 0..10 step 3) s = s * 10 + i
    return s
}

private fun rangeDownToStepBuild(): Int {
    var s = 0
    for (i in 10 downTo 0 step 4) s = s * 100 + i
    return s
}

private fun rangeUntilStepBuild(): Int {
    var s = 0
    for (i in 1 until 10 step 4) s = s * 10 + i
    return s
}

private fun emptyRanges(): Int {
    var s = 0
    for (i in 5..1) s++
    for (i in 1 until 1) s++
    return s
}

private fun maxIntRange(): Int {
    var s = 0
    for (i in 2147483640..2147483647) s++
    return s
}

private fun minIntRanges(): Int {
    var s = 0
    for (i in -2147483648 until -2147483645) s++
    for (i in -2147483646 downTo -2147483648 step 2) s += 10
    return s
}

private fun maxIntSteppedRange(): Int {
    var s = 0
    for (i in 2147483600..2147483647 step 10) s++
    return s
}

private fun longRange(): Long {
    var s = 0L
    for (i in 1L..100000L step 7L) s += i
    return s
}

private fun rangeBoundsEvaluatedOnce(): Int {
    var n = 3
    var s = 0
    for (i in 0..n) {
        n += 10
        s++
    }
    return s * 100 + n
}

private fun rangeStepZero(): Int {
    var s = 0
    val k = 0
    for (i in 0..10 step k) s++
    return s
}

private fun rangeContainsInt(): Boolean {
    val x = 5
    return x in 1..5 && x !in 1 until 5 && x in 9 downTo 5
}

private fun rangeContainsLong(): Boolean {
    val x = 5L
    val lo = 6L
    return x !in lo..10L
}

@Test
fun ranges() {
    assertThat(rangeSum(1, 10)).isEqualTo(55)
    assertThat(rangeUntilSum(1, 10)).isEqualTo(45)
    assertThat(rangeUntilExclusiveSum(1, 10)).isEqualTo(45)
    assertThat(rangeDownToBuild()).isEqualTo(341)
    assertThat(rangeStepBuild()).isEqualTo(369)
    assertThat(rangeDownToStepBuild()).isEqualTo(100602)
    assertThat(rangeUntilStepBuild()).isEqualTo(159)
    assertThat(emptyRanges()).isEqualTo(0)
    // No overflow at the ends of the type's range.
    assertThat(maxIntRange()).isEqualTo(8)
    assertThat(minIntRanges()).isEqualTo(23)
    assertThat(maxIntSteppedRange()).isEqualTo(5)
    assertThat(longRange()).isEqualTo(714278571L)
    // Bounds are evaluated once, before the loop.
    assertThat(rangeBoundsEvaluatedOnce()).isEqualTo(443)
    assertThat(errorOf { val q = rangeStepZero() }).contains("division by zero")
    assertThat(rangeContainsInt()).isTrue()
    assertThat(rangeContainsLong()).isTrue()
}

// --- do/while, if, unit and Nothing ---

private fun doWhileMain(): Int {
    var i = 0
    var s = 0
    do {
        val sq = i * i
        s += sq
        i++
        if (i == 2) continue
    } while (sq < 50)   // the condition sees the body's locals
    return s * 100 + i
}

@Test
fun doWhile() {
    // squares of 0..8: sum = 204, i = 9
    assertThat(doWhileMain()).isEqualTo(20409)
}

private fun pickIfBlock(a: Int, b: Int): Int {
    val m = if (a > b) {
        val d = a - b
        d * 10
    } else if (a == b) 0 else {
        -1
    }
    return m
}

private fun ifStatementNoElse(): Int {
    var x = 1
    if (x > 0) x = 7
    if (x > 100) {
        x = 0
    }
    return x
}

@Test
fun ifAndBlockValues() {
    assertThat(pickIfBlock(5, 2) * 10000 + pickIfBlock(3, 3) * 100 + pickIfBlock(1, 9))
        .isEqualTo(300000 + 0 - 1)
    // if as a statement without else; assignment as a branch.
    assertThat(ifStatementNoElse()).isEqualTo(7)
}

private fun nop() {}
private fun twice(x: Int) = x * 2

private fun early(x: Int): Int {
    if (x > 10) return 10
    val y = if (x < 0) return -1 else x * 3
    return y
}

private fun loopForever(): Int {
    var i = 0
    while (true) {
        i++
        if (i == 5) return i
    }
}

private fun pickDo(c: Boolean): Int {
    do {
        return 3
    } while (c)
}

private fun unitAndNothingMain(): Int {
    nop()
    val u = nop()
    return early(20) * 10000 + early(-5) * 1000 + early(2) * 100 + loopForever() + twice(1) + pickDo(true) * 0
}

@Test
fun unitAndNothing() {
    assertThat(unitAndNothingMain()).isEqualTo(100000 - 1000 + 600 + 5 + 2)
}

private fun deadCodeF(x: Int): Int {
    while (true) {
        if (x > 0) {
            break
            val dead = x + 1
        }
        return 0
        var y = 1
        y++
    }
    return x + (return 5)
}

@Test
fun deadCode() {
    // Code after return/break is unreachable but must still lower to valid IR.
    assertThat(deadCodeF(3) * 10 + deadCodeF(-1)).isEqualTo(50)
}

// --- calls, inference and scopes ---

private fun forwardMain(): Int = forwardA(3)
private fun forwardA(n: Int) = forwardB(n) + 1
private fun forwardB(n: Int) = forwardC(n) * 2
private fun forwardC(n: Int): Int = n + when (forwardIsOdd(n)) { true -> 100; false -> 0 }
private fun forwardIsOdd(n: Int): Boolean = if (n == 0) false else forwardIsEven(n - 1)
private fun forwardIsEven(n: Int): Boolean = if (n == 0) true else forwardIsOdd(n - 1)

@Test
fun forwardCallsAndInference() {
    assertThat(forwardMain()).isEqualTo((3 + 100) * 2 + 1)
}

private fun shadowingMain(): Int {
    val x = 1
    var total = 0
    if (true) {
        val x = 10
        total += x
    }
    for (i in 1..2) {
        val x = i * 100
        total += x
    }
    return total + x
}

@Test
fun shadowingAndScopes() {
    assertThat(shadowingMain()).isEqualTo(10 + 300 + 1)
}

private fun assignBool(): Boolean {
    var b = false
    val c = true
    b = c && !b
    return b
}

private fun assignIf(): Int {
    var x = 3
    x = if (x > 0) x * x + x else 0
    return x
}

private fun assignCompoundPostInc(): Int {
    var x = 3
    x += x++
    return x
}

private fun assignWhen(): Int {
    var x = 2
    x = when (x) {
        2 -> x + 40
        else -> 0
    }
    return x
}

private fun assignNestedIf(): Int {
    var x = 2
    x = x + if (true) {
        x = 10
        1
    } else 0
    return x
}

@Test
fun assignmentIntoSelf() {
    // The old value of the target must be read before it is overwritten.
    assertThat(assignBool()).isTrue()
    assertThat(assignIf()).isEqualTo(12)
    assertThat(assignCompoundPostInc()).isEqualTo(6)
    assertThat(assignWhen()).isEqualTo(42)
    assertThat(assignNestedIf()).isEqualTo(3)
}
