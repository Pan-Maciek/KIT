// Square root by Newton's method, in Double.
//   kit run examples/sqrt.k   -> 1.414213562373095

fun abs(x: Double): Double = if (x < 0) -x else x

fun sqrt(x: Double): Double {
    if (x == 0.0) return 0.0
    var guess = x / 2
    do {
        val next = (guess + x / guess) / 2
        val delta = abs(next - guess)
        guess = next
    } while (delta > 1e-15 * guess)
    return guess
}

fun main(): Double = sqrt(2.0)
