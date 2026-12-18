// Ported from tests/compiler/comparison_chains.cpp: chained comparison runtime behaviour.

package language.comparison_chains

import kit.test.*

private fun chainRangeF(x: Int): Int = if (0 < x < 10) 1 else 0

private var chainEvalTrace = 0

private fun chainEvalV(x: Int): Int {
    chainEvalTrace = chainEvalTrace * 10 + x
    return x
}

private fun chainNothingF(x: Int): Int {
    if (0 < x < return 7) return 1
    return 2
}

@Test
fun chainRunRanges() {
    assertThat(chainRangeF(-1) * 10000 + chainRangeF(0) * 1000 + chainRangeF(1) * 100 + chainRangeF(9) * 10 + chainRangeF(10))
        .isEqualTo(110)
    val x = 3
    assertThat(3 <= x <= 3 && 10 > x >= 3 && !(10 > x > 3)).isTrue()
    val y = 5
    assertThat(0 < 1 <= 2 < y <= 5 < 6).isTrue()
    val p = 0.5
    assertThat(0 <= p <= 1 && 0.0 < p < 1.0).isTrue()
    val lx = 5L
    assertThat(0 < 1 < lx < 5000000000L).isTrue()
    val c = 'm'
    assertThat('a' <= c <= 'z').isTrue()
}

@Test
fun chainRunEvaluation() {
    // Each operand runs at most once, left to right, up to the first failing pair.
    chainEvalTrace = 0
    var ok = 0
    if (chainEvalV(1) < chainEvalV(2) < chainEvalV(3)) ok += 1
    if (chainEvalV(5) < chainEvalV(4) < chainEvalV(9)) ok += 10
    assertThat(chainEvalTrace * 100 + ok).isEqualTo(1235401)
}

@Test
fun chainRunMutatingOperands() {
    // An operand keeps the value it had when it was evaluated.
    var x = 1
    assertThat(x < x++ + 1 < x + 1 && x == 2).isTrue()
    var y = 5
    assertThat(0 < y <= y++ && y == 6).isTrue()
    var z = 5
    assertThat(9 > z >= z-- && z == 4).isTrue()
}

@Test
fun chainRunNothingOperand() {
    // The third operand runs, and returns, only if the first pair holds.
    assertThat(chainNothingF(5) * 10 + chainNothingF(-5)).isEqualTo(72)
}

@Test
fun chainLeavesEquality() {
    val a = false
    val b = false
    assertThat(a == b == true).isTrue()
    val x = 5
    assertThat(0 < x == x < 10).isTrue()
}
