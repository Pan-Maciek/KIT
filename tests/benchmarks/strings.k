// String-heavy workload: building, templates, splitting, searching, hashing, parsing.
// Build: build-rel/kit build --image-only tests/benchmarks/strings.k -o /tmp/claude/strings.kimg
// Run:   build-rel/kitrt --image /tmp/claude/strings.kimg -- 200000
import kit.collection.*
import kit.core.*

fun buildLine(i: Int): String = "item-$i:${i * 7},name=x${i and 15}"

fun builder(rounds: Int): Int {
    var total = 0
    for (r in 0 until rounds) {
        val sb = StringBuilder()
        for (j in 0 until 8) {
            sb.append(j + r).append(',').append("field").append(' ')
        }
        total += sb.toString().length
    }
    return total
}

fun templates(rounds: Int): Int {
    var total = 0
    for (i in 0 until rounds) total += buildLine(i).length
    return total
}

fun splitting(text: String, rounds: Int): Int {
    var total = 0
    for (r in 0 until rounds) {
        val parts = text.split(',')
        total += parts.size()
        total += text.lines().size()
        total += text.splitWhitespace().size()
    }
    return total
}

fun searching(text: String, rounds: Int): Int {
    var total = 0
    for (r in 0 until rounds) {
        total += text.indexOf("name=x9")
        if ("item-7" in text) total++
        if (text.startsWith("item-0")) total++
        total += text.trim().length
    }
    return total
}

fun hashing(keys: ArrayList<String>, rounds: Int): Int {
    var h = 0uL
    for (r in 0 until rounds) {
        for (i in 0 until keys.size()) h += keys[i].hashCode()
    }
    return (h and 0xFFFFFFuL).toInt()
}

fun parsing(keys: ArrayList<String>, rounds: Int): Int {
    var total = 0
    for (r in 0 until rounds) {
        for (i in 0 until keys.size()) {
            val s = stringOf(i * 31 + r)
            val v = try? parseInt(s) ?: 0
            total += v and 255
        }
    }
    return total
}

// `phase` 0 runs everything; 1..6 runs one workload (builder, templates, splitting, searching, hashing, parsing).
fun main(rounds: Int, phase: Int): Int {
    val keys = ArrayList<String>()
    for (i in 0 until 256) keys.add(buildLine(i))
    val sb = StringBuilder()
    for (i in 0 until 200) sb.append(buildLine(i)).append('\n')
    val text = sb.toString()
    var total = 0
    if (phase == 0 || phase == 1) total += builder(rounds)
    if (phase == 0 || phase == 2) total += templates(rounds)
    if (phase == 0 || phase == 3) total += splitting(text, rounds / 100)
    if (phase == 0 || phase == 4) total += searching(text, rounds / 100)
    if (phase == 0 || phase == 5) total += hashing(keys, rounds / 100)
    if (phase == 0 || phase == 6) total += parsing(keys, rounds / 100)
    return total
}
