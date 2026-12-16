#include "compiler/support.h"

TEST(front_unsigned_arithmetic_and_conversions) {
  CHECK_EQ(run_output(R"(
    fun main() {
      val max = 4294967295u
      val big = 18446744073709551615uL
      println("${max + 1u} ${max / 2u} ${max > 1u} ${max shr 28} ${max.inv()}")
      println("$big ${big % 10u} ${big shr 60}")
      println("${(-1).toUInt()} ${(-1).toULong()} ${max.toLong()} ${max.toInt()} ${3.9e9.toUInt()}")
      println("${200.toUByte().toByte()} ${40000.toShort()} ${(-1).toShort().toUShort()} ${big.toUByte()}")
    }
  )"),
           std::string("0 2147483647 true 15 0\n"
                       "18446744073709551615 5 15\n"
                       "4294967295 18446744073709551615 4294967295 -1 3900000000\n"
                       "-56 -25536 65535 255\n"));
}

TEST(front_sized_ints_in_storage_generics_and_ranges) {
  CHECK_EQ(run_output(R"(import kit.collection.*;
    class Box(var a: UByte, var b: Short, var d: UInt, var c: Byte)
    class Cell<T>(var v: T)
    fun main() {
      val x = Box(255u, -32768, 4294967295u, -128)
      x.d += 2u
      println("${x.a} ${x.b} ${x.d} ${x.c}")
      val a = arrayOf<Short>(-1, 2)
      println("${a[0]} ${a[0] < a[1]} ${Cell(200.toUByte()).v}")
      val m = HashMap<UInt, String>()
      m[4294967295u] = "max"
      println(m[4294967295u])
      for (i in 4294967290u..4294967295u step 4u) println(i)
      for (i in 5u downTo 0u step 2u) println(i)
    }
  )"),
           std::string("255 -32768 1 -128\n-1 true 200\nmax\n4294967290\n4294967294\n5\n3\n1\n"));
}

TEST(front_sized_int_errors) {
  CHECK(contains(compile_err("fun main() { val a: UByte = 256 }"), "integer literal 256 is out of range for UByte"));
  CHECK(contains(compile_err("fun main() { val a: UInt = -1 }"), "integer literal -1 is out of range for UInt"));
  CHECK(contains(compile_err("fun main() { val a = -1u }"), "unary operator cannot be applied to an unsigned literal"));
  CHECK(contains(compile_err("fun main() { val a = 1u; val b = -a }"), "unary operator cannot be applied to UInt"));
  CHECK(contains(compile_err("fun main() { val a: Short = 1; val b = a + a }"),
                 "operator '+' cannot be applied to Short and Short"));
  CHECK(contains(compile_err("fun main() { val a: Int = 5u }"), "type mismatch"));
}

TEST(front_double_bits) {
  // The f64 bit pattern the binary encoder stores for double constants.
  CHECK_EQ(run_output(R"(import kit.core.*;
    fun main() {
      println("${doubleToBits(1.0)} ${doubleToBits(0.0)} ${doubleToBits(2.5)}")
      println("${doubleToBits(-0.0)} ${doubleToBits(0.1)} ${doubleToBits(-2.0)}")
    }
  )"),
           std::string("4607182418800017408 0 4612811918334230528\n"
                       "-9223372036854775808 4591870180066957722 -4611686018427387904\n"));
}
