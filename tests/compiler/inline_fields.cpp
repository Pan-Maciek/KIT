#include "compiler/support.h"

// `private inline val` primitive arrays (docs/design/inline-fields.md, stage 1A): the array lives in the
// object itself, after the fixed fields.

TEST(front_inline_array_diagnostics) {
  auto err = [](const char* cls) {
    return compile_err(std::string(cls) + "\nfun main(): Int = 0\n");
  };
  CHECK(contains(err("open class A(n: Int) { private inline val a = Array<Int>(n) }"),
                 "'open' is not supported"));
  CHECK(contains(err("abstract class A(n: Int) { private inline val a = Array<Int>(n) }"),
                 "'abstract' is not supported"));
  CHECK(contains(err("trait A { private inline val a: Array<Int> = Array<Int>(1) }"),
                 "a trait cannot have an 'inline' property"));
  CHECK(contains(err("class A<T>(n: Int) { private inline val a = Array<Int>(n) }"),
                 "cannot be declared in a generic class"));
  CHECK(contains(err("class A(n: Int) {\n private inline val a = Array<Int>(n)\n private inline val b = Array<Int>(n) }"),
                 "only one 'inline' property"));
  CHECK(contains(err("class A(n: Int) { private inline val a = arrayOfNulls<String>(n) }"),
                 "'Array' or 'ImmutableArray' of a primitive type"));
  CHECK(contains(err("class A(n: Int) { private inline val a = Array<Int?>(n) { null } }"),
                 "of a primitive type"));
  CHECK(contains(err("class A(n: Int) { private inline val a: Array<Int>? = Array<Int>(n) }"),
                 "of a primitive type"));
  CHECK(contains(err("class A(n: Int) { private inline val a: ReadOnlyArray<Int> = Array<Int>(n) }"),
                 "of a primitive type"));
  CHECK(contains(err("class A(n: Int) { private inline var a = Array<Int>(n) }"),
                 "only allowed on 'private val'"));
  CHECK(contains(err("class A(n: Int) { inline val a = Array<Int>(n) }"), "must be 'private'"));
  CHECK(contains(err("class A(n: Int) { private inline val a: Array<Int> }"), "must be initialized"));
  CHECK(contains(err("fun make(n: Int): Array<Int> = Array<Int>(n)\n"
                     "class A(n: Int) { private inline val a = make(n) }"),
                 "must be 'Array<T>(n)'"));
  CHECK(contains(err("class A(n: Int) { val m = 2\n private inline val a = Array<Int>(m) }"),
                 "cannot use 'this'"));
  CHECK(contains(err("class A(n: Int) { fun n2(): Int = 2\n private inline val a = Array<Int>(n2()) }"),
                 "cannot use 'this'"));
  // A class with an inline array is final: nothing can extend any class.
  CHECK(contains(err("class A(n: Int) { private inline val a = Array<Int>(n) }\nclass B(n: Int) : A(n)"),
                 "cannot inherit from class 'A'; classes are final"));
}

TEST(front_inline_array_escapes) {
  auto err = [](const char* body) {
    return compile_err(std::string("class A(n: Int) {\n  private inline val a = Array<Int>(n)\n") + body +
                       "\n}\nfun main(): Int = 0\n");
  };
  const char* msg = "can only be indexed, iterated";
  CHECK(contains(err("  fun f(): Array<Int> = a"), msg));
  CHECK(contains(err("  fun f(): Int { val x = a\n return x[0] }"), msg));
  CHECK(contains(err("  fun f(): Int = take(a)\n  fun take(x: Array<Int>): Int = x[0]"), msg));
  CHECK(contains(err("  fun f(): Int = this.a.toList().size"), msg));
  CHECK(contains(err("  fun f(): Int { val g = { a[0] }\n return g() }\n  fun h(): Any = a"), msg));
  CHECK(contains(err("  fun f(): Boolean = a == a"), msg));
  CHECK(contains(err("  fun f() { a = Array<Int>(1) }"), "val"));
}

TEST(front_inline_array_runtime) {
  CHECK_EQ(run_output(R"(
class Bytes(val tag: Int, n: Int) {
    val extra: Long = 7L
    private inline val data = Array<UByte>(n) { i -> (i * 3).toUByte() }
    fun count(): Int = data.size
    fun last(): Int = data.lastIndex
    fun put(i: Int, v: Int) { data[i] = v.toUByte() }
    fun sum(): Int {
        var s = 0
        for (b in data) s += b.toInt()
        return s
    }
    fun indexSum(): Int {
        var s = 0
        for (i in data.indices) s += i
        return s
    }
    fun extraPlusTag(): Long = extra + tag.toLong()
}
class Ints(n: Int) {
    private inline val a = Array<Int>(n)
    fun fill() { for (i in 0 until a.size) a[i] = i * i; a[0] += 5; a[1]++ }
    fun at(i: Int): Int = a[i]
}
class Doubles(val label: Int, n: Int) {
    private inline val d = Array<Double>(n) { i -> i.toDouble() / 2.0 }
    fun sum(): Double { var s = 0.0; for (x in d) s += x; return s }
}
class Frozen(n: Int) {
    val k: Int = n
    private inline val a: ImmutableArray<UByte> = ImmutableArray<UByte>(n) { i -> (i + 1).toUByte() }
    fun total(): Int { var s = 0; for (x in a) s += x.toInt(); return s + a.size * 1000 + a.lastIndex }
}
fun main() {
    val b = Bytes(1, 10)
    b.put(2, 100)
    println(b.count())
    println(b.last())
    println(b.sum())
    println(b.indexSum())
    println(b.extraPlusTag())
    val c = Ints(5)
    c.fill()
    println(c.at(0) + c.at(1) + c.at(4))
    println(Doubles(3, 5).sum())
    println(Frozen(4).total())
    println(Bytes(0, 0).count())
}
)"), "10\n9\n229\n45\n8\n23\n5.0\n4013\n0\n");
}

TEST(front_inline_array_bounds) {
  const char* cls = "class A(n: Int) { private inline val a = Array<Int>(n)\n fun at(i: Int): Int = a[i] }\n";
  CHECK(contains(runtime_error(std::string(cls) + "fun main(): Int = A(3).at(3)"), "out of bounds"));
  CHECK(contains(runtime_error(std::string(cls) + "fun main(): Int = A(3).at(-1)"), "out of bounds"));
  CHECK(contains(runtime_error(std::string(cls) + "fun main(): Int = A(-1).at(0)"), "negative"));
}

// Many objects of different lengths, some kept alive across collections: the scavenger and the compactor
// must size each by its own length.
TEST(front_inline_array_gc) {
  CHECK_EQ(run_int(R"(import kit.core.*;
class Cell(id: Int, n: Int) {
    val tag: Int = id
    private inline val v = Array<Int>(n) { i -> id * 100 + i }
    fun check(): Int {
        var s = 0
        for (i in v.indices) {
            if (v[i] != tag * 100 + i) return -1
            s += 1
        }
        return s
    }
}
fun main(): Int {
    val keep = Array<Cell?>(64) { null }
    val last = Array<Int>(64) { -1 }
    var total = 0
    var expected = 0
    for (round in 0 until 3000) {
        keep[round % 64] = Cell(round % 64, round % 17)
        last[round % 64] = round
        if (round % 50 == 0) {
            for (j in 0 until 64) {
                val x = keep[j]
                if (x != null) {
                    val r = x.check()
                    if (r < 0) return -1000 - j
                    total += r
                    expected += last[j] % 17
                }
            }
        }
    }
    return if (total == expected && total > 0) 1 else 0
}
)"), 1);
}
