// kit run tests/data/programs/fizzbuzz.k 100   -> 2705
// Each matching rule contributes its points. Unmatched numbers score themselves.
enum class Rule(val divisor: Int, val points: Int) {
    Fizz(3, 1), Buzz(5, 2);

    fun matches(n: Int): Boolean = n % divisor == 0
}

fun main(n: Int): Int {
    val rules = Rule.entries
    var total = 0
    for (i in 1..n) {
        var score = 0
        for (rule in rules) if (rule.matches(i)) score += rule.points
        total += if (score == 0) i else score
    }
    return total
}
