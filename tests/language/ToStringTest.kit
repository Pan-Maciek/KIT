// Ported from tests/compiler/to_string.cpp: default and user `toString` output.

package demo

import kit.core.*
import kit.test.*

class Plain(private val secret: Int)
class Box<T>(val v: T)
class Named { override fun toString(): String = "named" }
trait Base { override fun toString(): String = "base" }
class Sub : Base { override fun toString(): String = "sub of demo.Sub" }
enum class Color { Red, Green }

@Test
fun toStringFormats() {
    assertThat(captureOutput {
        println("${Plain(1)} ${Box<Int>(1)} ${Sub()}")
        println("${Color.Green} ${Color.Red.toString()}")
        val any: Any = (1, "two")
        println(any.toString())
        val none: String? = null
        println("${(x = -5, y = (true, 2.5), z = 10000000000L)} ${(none, Named())}")
        val array: Any = arrayOf<Int>(1)
        println("${arrayOf<Int>(1)} $array")
    }).isEqualTo(
        "demo.Plain demo.Box sub of demo.Sub\n" +
        "Green Red\n" +
        "(1, two)\n" +
        "(x = -5, y = (true, 2.5), z = 10000000000) (null, named)\n" +
        "Array Array\n"
    )
}
