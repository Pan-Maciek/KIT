// Ported from tests/compiler/lexer.cpp: lexer runtime behaviour.

package language.lexer

import kit.core.*
import kit.test.*

private fun lexSq(x: Int) = x * x

private fun lexOperators(): Int {
    var acc = 0
    for (i in 1..4) acc += i
    for (i in 1..<4) acc += i
    var k = 10
    k--
    k %= 7
    val cond = (k == 2 && !(k != 2)) || false
    val ok = cond && (k <= 2 && 3 >= k)
    val d = when (k) {
        2 -> 100
        else -> 0
    }
    return if (ok) acc + d else -1
}

private fun lexNumbersInt(): Int = 1_000 + 0xFF + 0b101 + 7
private fun lexNumbersLong(): Long = 42L + 1_000L
private fun lexNumbersDouble(): Double = 1.5 + .5 + 2.5e-3 + 1e2

private fun lexRangeVsDouble(): Long {
    var s = 0L
    for (i in 1..10) s += i.toLong()
    return s + 1.toLong()
}

private fun lexKeywords(): Int {
    val until = 3
    var step = 4
    var s = 0
    for (i in 1..until) {
        s += when (i) {
            in 1..2 -> step
            else -> 10
        }
    }
    return if (true) s else 0
}

@Test
fun lexerBasic() {
    assertThat(lexSq(7)).isEqualTo(49)
}

@Test
fun lexerOperators() {
    assertThat(lexOperators()).isEqualTo(116)
}

@Test
fun lexerNumbers() {
    assertThat(lexNumbersInt()).isEqualTo(1000 + 255 + 5 + 7)
    assertThat(lexNumbersLong()).isEqualTo(1042L)
    assertThat(lexNumbersDouble()).isCloseTo(102.0025, 1e-12)
}

@Test
fun lexerRangeVsDouble() {
    // `1..10` is a range, not the double `1.` followed by `.10`; `1.toLong()` is a call.
    assertThat(lexRangeVsDouble()).isEqualTo(56L)
}

@Test
fun lexerKeywords() {
    assertThat(lexKeywords()).isEqualTo(18)
}
