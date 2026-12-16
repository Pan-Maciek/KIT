import kit.core.*
fun pick(flag: Boolean): String? = if (flag) null else "x"

fun main(args: Array<String>) {
    val a: Long = 5000000000L
    val d: Double = 2.5
    val c: Char = 'q'
    val b: Byte = 7
    val u: UInt = 9u
    val t: Boolean = true
    val s: String = "text"
    val n: String? = pick(t)
    println(a)
    println(d)
    println(b)
    println(u)
    println(t)
    println(s)
    println(n)
}
