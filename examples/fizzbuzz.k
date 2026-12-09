// FizzBuzz without strings (there is no printing yet): each number scores
// 1 for "Fizz", 2 for "Buzz", 3 for "FizzBuzz" and the number itself
// otherwise, and main returns the total.
//   kit run examples/fizzbuzz.k 100   -> 2705

fun score(i: Int): Int = when {
    i % 15 == 0 -> 3
    i % 3 == 0 -> 1
    i % 5 == 0 -> 2
    else -> i
}

fun main(n: Int): Int {
    var total = 0
    for (i in 1..n) total += score(i)
    return total
}
