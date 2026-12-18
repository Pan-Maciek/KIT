// Ported from tests/compiler/newlines.cpp: newline and semicolon parsing behaviour.

package language.newlines

import kit.test.*

private fun newlineOperatorContinuation(): Int {
    val x = 1 +
        2
    return x
}

private fun newlineLeadingMinusIsStatement(): Int {
    var x = 1
    -2
    return x
}

private fun newlineLeadingAndOr(): Int {
    val b = true
        && false
    return if (b) 1 else 0
}

private fun newlineInsideParens(): Int {
    val x = (1
    + 2)
    return x
}

private fun newlineLeadingElseAndDot(): Int {
    val x = if (false) 1
    else 2
    return x
        .toLong()
        .toInt()
}

private fun newlineSemicolonCompoundAssign(): Int {
    var x = 1; x += 2; return x
}

private fun newlineSemicolonIfElse(): Int {
    var x = 0; if (x == 0) x = 5; else x = 6; return x
}

private fun newlineBareReturn(): Unit {
    return
}

@Test
fun newlineRules() {
    // A binary operator at the end of a line continues the expression; at the
    // start of the next line it does not (except && and ||, which may lead).
    assertThat(newlineOperatorContinuation()).isEqualTo(3)
    assertThat(newlineLeadingMinusIsStatement()).isEqualTo(1)
    assertThat(newlineLeadingAndOr()).isEqualTo(0)
    // Inside parentheses newlines are insignificant.
    assertThat(newlineInsideParens()).isEqualTo(3)
    // `else` and `.` may start a line.
    assertThat(newlineLeadingElseAndDot()).isEqualTo(2)
    // Semicolons.
    assertThat(newlineSemicolonCompoundAssign()).isEqualTo(3)
    assertThat(newlineSemicolonIfElse()).isEqualTo(5)
    // `return` followed by a newline returns nothing.
    newlineBareReturn()
}
