#include "compiler/support.h"

TEST(front_arrays_primitive_and_ref) {
  const char* src = R"(
    class Item(val k: Int)
    fun main(): Int {
      val ints = Array<Int>(4)
      for (i in ints.indices) ints[i] = i * 10
      ints[2] += 5
      val post = ints[2]++
      val pre = ++ints[3]

      val longs = arrayOf<Long>(100L, 200L)
      val dbls = arrayOf<Double>(1.5, 2.5)
      val bools = arrayOf<Boolean>(true, false, true)
      val bytes = arrayOf<Byte>(-128, -1, 0, 127)
      val bsum = bytes[0].toInt() + bytes[1].toInt() + bytes[2].toInt() + bytes[3].toInt()

      val items = arrayOfNulls<Item>(3)
      items[0] = Item(11)
      items[2] = Item(22)
      var isum = 0
      for (it in items) isum += it?.k ?: 1

      val strs = arrayOf("a", "bc", "def")
      var slen = 0
      for (s in strs) slen += s.length

      val nested: Array<Array<Int>> = arrayOf(arrayOf<Int>(1, 2), arrayOf<Int>(3, 4))
      var nsum = 0
      for (row in nested) {
        for (v in row) nsum += v
      }

      var bcount = 0
      for (b in bools) if (b) bcount++

      val empty = arrayOf<Int>()
      return ints.size * 100000 + ints.lastIndex * 10000 + post * 100 + pre +
             (longs[0] + longs[1]).toInt() + (dbls[0] + dbls[1]).toInt() +
             bsum + isum + slen + nsum + bcount + empty.lastIndex
    }
  )";
  // ints.size=4, ints.lastIndex=3, post=25, pre=31, longs=300, dbls=4, bsum=-2, isum=34, slen=6, nsum=10, bcount=2, empty.lastIndex=-1
  CHECK_EQ(run_int(src), 4 * 100000 + 3 * 10000 + 25 * 100 + 31 + 300 + 4 - 2 + 34 + 6 + 10 + 2 - 1);
  CHECK(contains(runtime_error("fun main(): Int { val a = Array<Int>(2); return a[2] }"), "out of bounds"));
  CHECK(contains(runtime_error("fun main(): Int { val a = Array<Int>(-1); return a.size }"), "negative"));
}

TEST(front_primitive_array_spellings) {
  // Primitive elements: annotations, constructors, literals and `is`.
  const char* src = R"(
    fun first(a: Array<Int>): Int = a[0]
    fun main(): Int {
      val a: Array<Int> = Array<Int>(2) { it + 5 }
      val b = arrayOf(1, 2)
      val c = Array(3) { it.toLong() }
      val d = Array<Char>(1) { 'a' }
      val x: Any = c
      val same = if (x is Array<Long> && x !is Array<Int>) 1000 else 0
      val e = arrayOf<Double>(1, 2)
      val z = Array<Long>(3)
      return same + first(a) + first(b) * 100 + c[2].toInt() * 10 + d[0].code + e[1].toInt() + z.size
    }
  )";
  CHECK_EQ(run_int(src), 1000 + 5 + 100 + 20 + 97 + 2 + 3);
}

TEST(front_array_errors) {
  CHECK(contains(compile_err("fun f(a: IntArray) {}"), "unresolved type 'IntArray'"));
  CHECK(contains(compile_err("fun f() = arrayOf()"), "cannot infer the element type of 'arrayOf'"));
  CHECK(contains(compile_err("fun f() = arrayOfNulls<Int>(3)"), "not supported (it would box its elements)"));
  CHECK(contains(compile_err("fun f() = Array(3)"), "needs an initializer lambda"));
  CHECK(contains(compile_err("fun f(a: Array<Int>) { a.size = 5 }"), "'size' is a val and cannot be reassigned"));
  CHECK(contains(compile_err("fun f(a: Array<Int>?) = a[0]"), "only safe (?.) or non-null asserted (!!.)"));
  CHECK(contains(compile_err("fun f(a: Array<Int>) = a.indices"), "'indices' can only be used as a 'for' loop iterable"));
}

TEST(front_nothing_targets_and_null_edge_cases) {
  // Nothing-typed assignment/incdec targets and null branches must lower to valid IR.
  const char* src = R"(
    class Box(var x: Int)
    fun assignIndex(a: Array<Int>): Int {
      a[return 11] = 99
      return 0
    }
    fun assignField(): Int {
      (return 22).x = 99
    }
    fun incIndex(a: Array<Int>): Int {
      a[return 33]++
      return 0
    }
    fun nullIf(c: Boolean): Box? = if (c) null else null
    fun main(): Int {
      val a = Array<Int>(1)
      val n = nullIf(true)
      val extra = if (n == null) 1 else 0
      return assignIndex(a) + assignField() + incIndex(a) + extra
    }
  )";
  CHECK_EQ(run_int(src), 11 + 22 + 33 + 1);
}

TEST(front_ir_roundtrip_objects_and_arrays) {
  Module m = compile_ok(read_example("linked_list.k"));
  std::string text = print_module(m);
  CHECK(contains(text, "class Node"));
  CHECK(contains(text, "fun Node::init("));
  auto reparsed = parse_module(text, "ll.kir");
  if (!reparsed) std::println(stderr, "  {}\n{}", reparsed.error(), text);
  REQUIRE(reparsed.has_value());
  CHECK(*reparsed == m);
}

TEST(front_examples_objects) {
  {
    auto r = compile(read_example("hello.k"), "hello.k");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    auto v = vm.call("main", {});
    REQUIRE(v.has_value());
    CHECK_EQ(out, "Hello, kit!\n");
  }
  {
    auto r = compile(read_example("linked_list.k"), "linked_list.k");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    std::vector<Value> args{Value::of_i32(300)};
    auto v = vm.call("main", args);
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i64(), 44850);
    CHECK_EQ(out, "0\n300\n44850\n");
  }
  {
    auto r = compile(read_example("binary_trees.k"), "binary_trees.k");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    std::vector<Value> args{Value::of_i32(6)};
    auto v = vm.call("main", args);
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i64(), 4398);
  }
  {
    auto r = compile(read_example("sort.k"), "sort.k");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    std::vector<Value> args{Value::of_i32(50)};
    auto v = vm.call("main", args);
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i64(), -3224970318600070888LL);
    CHECK(contains(out, "false\n"));
    CHECK(contains(out, "true\n"));
  }
}
