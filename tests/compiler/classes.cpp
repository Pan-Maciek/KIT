#include "compiler/support.h"

TEST(front_classes_ctor_params_and_init_order) {
  // Plain ctor params vs val/var ctor properties, and field initializer ordering:
  // a field initializer sees the parameters and the earlier fields as values.
  const char* src = R"(
    class Box(seed: Int, var count: Int, val tag: Int8) {
      val first = seed + count
      val scaled = count * 10 + 1
      val second = scaled + first
      val seed = seed * 2
      fun readTag(): Int = tag.toInt()
    }
    fun main(): Int {
      val b = Box(3, 4, -10)
      // first = 3+4 = 7; count = 4; scaled = 41; second = 41+7 = 48; seed = 6; tag = -10
      return b.first * 100000 + b.scaled * 1000 + b.second * 10 + b.seed + b.readTag() + b.count
    }
  )";
  CHECK_EQ(run_int(src), 7 * 100000 + 41 * 1000 + 48 * 10 + 6 - 10 + 4);
  // An Int8 field is stored as i8 in IR.
  Module bm = compile_ok("class B(var x: Int8)\nfun main(): Int { val b = B(-128); b.x = -5; return b.x.toInt() }");
  const ClassInfo* bc = bm.find_class("B");
  REQUIRE(bc != nullptr);
  REQUIRE(bc->fields.size() == 1u);
  CHECK_EQ(bc->fields[0].name, std::string("x"));
  CHECK(bc->fields[0].type == Type::i8());
  CHECK_EQ(run_int("class B(var x: Int8)\nfun main(): Int { val b = B(-128); b.x = -5; return b.x.toInt() }"), -5);
}
