#include "compiler/support.h"

TEST(front_classes_basic_and_methods) {
  const char* src = R"(
    class Vec2(val x: Int, var y: Int) {
      val sum = x + y
      var scaled: Int = sum * 2
      init {
        scaled += 1
      }
      fun dot(other: Vec2): Int = x * other.x + this.y * other.y
      fun shift(dx: Int, dy: Int) {
        y += dy
        scaled = (x + y) * 2
        bump(dx)
      }
      fun bump(d: Int) {
        this.scaled += d
      }
      fun total() = dot(this) + scaled
    }
    fun main(): Int {
      val a = Vec2(3, 4)
      val b = Vec2(1, 2)
      val before = a.sum * 1000 + a.scaled  // 7*1000 + 15 = 7015
      a.shift(5, 2)                         // y=6, scaled=(3+6)*2+5=23
      return before * 10000 + a.dot(b) * 100 + a.total()  // dot=3+12=15, total=9+36+23=68
    }
  )";
  CHECK_EQ(run_int(src), 7015 * 10000 + 15 * 100 + 68);
}

TEST(front_classes_ctor_params_and_init_order) {
  // Plain ctor params vs val/var ctor properties, init block ordering, and
  // mutating a `var` ctor property inside `init`.
  const char* src = R"(
    class Box(seed: Int, var count: Int, val tag: Byte) {
      val first = seed + count
      init {
        count = count * 10
        this.count++
      }
      val second = count + first
      val seed = seed * 2
      fun readTag(): Int = tag.toInt()
    }
    fun main(): Int {
      val b = Box(3, 4, -10)
      // first = 3+4 = 7; count = 41; second = 41+7 = 48; seed = 6; tag = -10
      return b.first * 100000 + b.count * 1000 + b.second * 10 + b.seed + b.readTag()
    }
  )";
  CHECK_EQ(run_int(src), 7 * 100000 + 41 * 1000 + 48 * 10 + 6 - 10);
  // A Byte field is stored as i8 in IR.
  Module bm = compile_ok("class B(var x: Byte)\nfun main(): Int { val b = B(-128); b.x = -5; return b.x.toInt() }");
  const ClassInfo* bc = bm.find_class("B");
  REQUIRE(bc != nullptr);
  REQUIRE(bc->fields.size() == 1u);
  CHECK_EQ(bc->fields[0].name, std::string("x"));
  CHECK(bc->fields[0].type == Type::i8());
  CHECK_EQ(run_int("class B(var x: Byte)\nfun main(): Int { val b = B(-128); b.x = -5; return b.x.toInt() }"), -5);
}

TEST(front_classes_forward_and_mutual_refs) {
  const char* src = R"(
    fun main(): Int = makeA(10).read()
    fun makeA(v: Int) = A(B(v))
    class A(val b: B) {
      val doubled = b.n * 2
      fun read() = doubled + b.back(this)
    }
    class B(val n: Int) {
      fun back(a: A): Int = a.doubled + n
    }
  )";
  CHECK_EQ(run_int(src), 20 + 20 + 10);
}

TEST(front_classes_property_incdec_and_compound) {
  const char* src = R"(
    class Counter(var n: Int) {
      fun step(): Int {
        n += 3
        val old = n++
        val nw = ++this.n
        return old * 100 + nw
      }
    }
    fun main(): Int {
      val c = Counter(1)
      val r = c.step()     // n: 1 -> 4, old=4 (n=5), nw=6 (n=6) -> 406
      c.n *= 2             // n = 12
      val p = c.n--        // p=12, n=11
      return r * 10000 + p * 100 + c.n
    }
  )";
  CHECK_EQ(run_int(src), 406 * 10000 + 12 * 100 + 11);
}

TEST(front_classes_errors) {
  CHECK(contains(compile_err("data class A"), "the 'data' modifier is not supported yet"));
  CHECK(contains(compile_err("class A : B"), "unresolved supertype 'B'"));
  CHECK(contains(compile_err("class A { fun init() {} }"), "a method cannot be named 'init'"));
  CHECK(contains(compile_err("class String"), "'String' cannot be used as a class name"));
  CHECK(contains(compile_err("class A\nclass A"), "class 'A' is already declared"));
  CHECK(contains(compile_err("class A\nfun A() {}"), "conflicts with the constructor of class 'A'"));
  CHECK(contains(compile_err("class A(val x: Int) { val x = 1 }"), "property 'x' is already declared"));
  CHECK(contains(compile_err("class A(val x: Int) { init { x = 2 } }"), "'x' is a val and cannot be reassigned"));
  CHECK(contains(compile_err("class A { val a = b; val b = 1 }"), "must be initialized before it is used"));
  CHECK(contains(compile_err("class A { init { x = 2 }; var x = 1 }"), "must be initialized before it is used"));
  CHECK(contains(compile_err("class A { init { this.x = 2 }; var x = 1 }"), "must be initialized before it is used"));
  CHECK(contains(compile_err("class A { init { return } }"), "'return' is not allowed in a class initializer"));
  CHECK(contains(compile_err("fun main() = this"), "'this' is not defined in this context"));
  CHECK(contains(compile_err("class A(val x: Int) { fun m() = 1 }\nfun main(a: A) = a.m"), "'m' is a method; call it with '()'"));
  CHECK(contains(compile_err("class A(val x: Int)\nfun main(a: A) = a.x()"), "'x' is a property of A, not a method"));
}
