interface Shape {
    fun area(): Int
}

open class Base(val n: Int) {
    open fun value(): Int = n
}

class Derived(m: Int) : Base(m) {
    override fun value(): Int = n * 2
}

class Square(val side: Int) : Shape {
    override fun area(): Int = side * side
}

class Box(val v: Int) {
    operator fun equals(other: Box): Boolean = other.v == v
    override fun hashCode(): ULong = 1u
}

fun apply(f: (Int) -> Int, x: Int): Int = f(x)

fun main(args: Array<String>) {
    var count = 0
    val add = { x: Int -> x + count }
    count = 3
    val b: Base = Derived(4)
    val s: Shape = Square(5)
    println(apply(add, 2))
    println(b.value())
    println(s.area())
    println(Box(1) == Box(1))
    val xs = ArrayList<Int>()
    xs.add(9)
    println(xs.size())
}
