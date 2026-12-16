// Square root by Newton's method, in Double.
//   kit run tests/data/programs/sqrt.k   -> 1.414213562373095

fun abs(x: Double): Double = if (x < 0) -x else x

fun converge(initial: Double, improve: (Double) -> Double): Double {
    var guess = initial
    do {
        val next = improve(guess)
        val delta = abs(next - guess)
        guess = next
    } while (delta > 1e-15 * guess)
    return guess
}

fun sqrt(x: Double): Double {
    if (x == 0.0) return 0.0
    return converge(x / 2) { guess -> (guess + x / guess) / 2 }
}

fun main(): Double = sqrt(2.0)
