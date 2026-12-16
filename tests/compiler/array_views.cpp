#include "compiler/support.h"

TEST(front_array_views) {
  CHECK_EQ(run_output(R"(import kit.core.*;
fun sum(a: ReadOnlyArray<Int>): Int {
    var s = 0
    for (x in a) s += x
    return s
}
fun <T> keep(a: ReadOnlyArray<T>): ImmutableArray<T> = a.toImmutableArray()
fun kind(x: Any): String = when (x) {
    is ImmutableArray<Int> -> "immutable"
    is Array<Int> -> "mutable"
    else -> "other"
}
fun over(a: ReadOnlyArray<Int>) = "view"
fun over(a: ImmutableArray<Int>) = "immutable"

fun main() {
    val m = arrayOf(1, 2, 3)
    val i = ImmutableArray<Int>(3) { it * 10 }
    println(sum(m) + sum(i))
    println(kind(m))
    println(kind(i))
    println(over(m))
    println(over(i))
    val a: Any = i
    println(a is ReadOnlyArray<Int>)
    println(a is ReadOnlyArray<Long>)
    println((a as? Array<Int>) == null)

    val copy = m.toImmutableArray()
    val view: ReadOnlyArray<Int> = m
    m[0] = 100
    println(copy[0])
    println(view[0])
    println(keep(i) === i)
    println(keep(view) === view)
    val back = i.toArray()
    back[1] = 7
    println(back[1] + i[1])

    val raw = Array<Byte>(2)
    raw[0] = (-1).toByte()
    val frozen = raw.unsafeFreeze()
    val same: Any = raw
    println(frozen[0].toInt())
    println(same === frozen)
    println(keep(arrayOf<String?>("x", null))[1])
    val none: Array<Int>? = null
    println(none?.toImmutableArray() == null)
    println(ImmutableArray<Long>(2)[1])
}
)"),
           std::string("36\nmutable\nimmutable\nview\nimmutable\ntrue\nfalse\ntrue\n1\n100\ntrue\nfalse\n17\n-1\n"
                       "true\nnull\ntrue\n0\n"));
}

TEST(front_array_view_errors) {
  std::string e = compile_err(R"(
fun main() {
    val i = ImmutableArray<Int>(3)
    val v: ReadOnlyArray<Int> = i
    i[0] = 1
    v[0] += 1
    val m: Array<Int> = v
    val n: ImmutableArray<Int> = Array<Int>(1)
    i.unsafeFreeze()
    val r = ReadOnlyArray<Int>(1)
}
)");
  CHECK(contains(e, "cannot assign to an element of ImmutableArray<Int>"));
  CHECK(contains(e, "cannot assign to an element of ReadOnlyArray<Int>"));
  CHECK(contains(e, "expected Array<Int>, found ReadOnlyArray<Int>"));
  CHECK(contains(e, "expected ImmutableArray<Int>, found Array<Int>"));
  CHECK(contains(e, "'unsafeFreeze' needs an Array"));
  CHECK(contains(e, "'ReadOnlyArray' cannot be constructed"));
}

TEST(front_std_reading_apis_take_any_array) {
  CHECK_EQ(run_output(R"(import kit.core.*;
fun main() {
    val bytes = "ok".toByteArray()
    val frozen = bytes.toImmutableArray()
    val view: ReadOnlyArray<UByte> = bytes
    println(try! stringFromBytes(frozen, frozen.size))
    println(try! stringFromBytes(view, view.size))
    println(isValidUtf8(frozen, 0, frozen.size))
}
)"),
           std::string("ok\nok\ntrue\n"));
}
