// Overloading (docs/language/overloading.md): run with `kit test`.

import kit.collection.*
import kit.core.*
import kit.test.*
fun kind(n: Int): String = "int"
fun kind(n: Long): String = "long"
fun kind(s: String): String = "string"
fun kind(s: String?): String = "string?"
fun <T> kind(value: T): String = "other"

fun abs(n: Int): Int = if (n < 0) -n else n
fun abs(n: Long): Long = if (n < 0L) -n else n

fun <U> kindInGeneric(u: U): String = kind(u)

fun total(a: Int): Int = a
fun total(a: Int, b: Int): Int = a + b
fun total(a: Long, b: Long): Long = a + b

fun apply(x: Int, f: (Int) -> Int): Int = f(x)
fun apply(x: Long, f: (Long) -> Long): Long = f(x)

fun <T> first(items: ArrayList<T>): String = "list"
fun first(s: String): String = "string"

trait Sink {
    fun put(n: Int): String
    fun put(s: String): String
}

trait Base : Sink {
    override fun put(n: Int): String = "Base int"
    override fun put(s: String): String = "Base string"
    fun id(): String = "base"
}

class PlainBase : Base

class Derived : Base {
    override fun put(n: Int): String = "Derived int"
    fun put(b: Boolean): String = "Derived boolean"
    fun id(prefix: String): String = prefix + id()
    override fun id(): String = "derived"
    fun both(): String = put(1) + ", " + put(true) + ", " + put(2)
}

class Box<T>(val v: T) {
    fun show(other: T): String = "same"
    fun show(): String = "none"
    fun <U> with(u: U): String = "generic"
    fun with(n: Int, m: Int): String = "two"
}

@Test fun picksByStaticType() {
    val maybe: String? = "a"
    assertThat(kind(1)).isEqualTo("int")
    assertThat(kind(1L)).isEqualTo("long")
    assertThat(kind("a")).isEqualTo("string")
    assertThat(kind(maybe)).isEqualTo("string")
    assertThat(kind(true)).isEqualTo("other")
    assertThat(kind(PlainBase())).isEqualTo("other")
}

@Test fun genericCodePicksStatically() {
    assertThat(kindInGeneric(1)).isEqualTo("other")
}

@Test fun returnFollowsParameter() {
    assertThat(abs(-2)).isEqualTo(2)
    assertThat(abs(-2L)).isEqualTo(2L)
}

@Test fun arityAndLambdas() {
    assertThat(total(1)).isEqualTo(1)
    assertThat(total(1, 2)).isEqualTo(3)
    assertThat(total(1L, 2L)).isEqualTo(3L)
    assertThat(apply(2) { it * 3 }).isEqualTo(6)
    assertThat(apply(2L) { it * 4L }).isEqualTo(8L)
    assertThat(first(ArrayList<Int>())).isEqualTo("list")
    assertThat(first("x")).isEqualTo("string")
}

@Test fun methods() {
    val d = Derived()
    val b: Base = d
    val s: Sink = d
    assertThat(b.put(1)).isEqualTo("Derived int")
    assertThat(s.put(1)).isEqualTo("Derived int")
    assertThat(s.put("x")).isEqualTo("Base string")
    assertThat(d.put(true)).isEqualTo("Derived boolean")
    assertThat(b.id()).isEqualTo("derived")
    assertThat(d.id("> ")).isEqualTo("> derived")
    assertThat(d.both()).isEqualTo("Derived int, Derived boolean, Derived int")
}

@Test fun genericClass() {
    val box = Box<String>("a")
    assertThat(box.show("b")).isEqualTo("same")
    assertThat(box.show()).isEqualTo("none")
    assertThat(box.with(1)).isEqualTo("generic")
    assertThat(box.with(1, 2)).isEqualTo("two")
}
