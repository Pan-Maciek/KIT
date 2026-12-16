#include "compiler/support.h"

TEST(front_sized_int_errors) {
  CHECK(contains(compile_err("fun main() { val a: UByte = 256 }"), "integer literal 256 is out of range for UByte"));
  CHECK(contains(compile_err("fun main() { val a: UInt = -1 }"), "integer literal -1 is out of range for UInt"));
  CHECK(contains(compile_err("fun main() { val a = -1u }"), "unary operator cannot be applied to an unsigned literal"));
  CHECK(contains(compile_err("fun main() { val a = 1u; val b = -a }"), "unary operator cannot be applied to UInt"));
  CHECK(contains(compile_err("fun main() { val a: Short = 1; val b = a + a }"),
                 "operator '+' cannot be applied to Short and Short"));
  CHECK(contains(compile_err("fun main() { val a: Int = 5u }"), "type mismatch"));
}

