#include "compiler/support.h"

TEST(front_run_fib) {
  const char* src =
      "fun fib(n: Int): Int = if (n < 2) n else fib(n - 1) + fib(n - 2)\n"
      "fun main(n: Int): Int = fib(n)\n";
  CHECK_EQ(run_int(src, {Value::of_i32(20)}), 6765);
  CHECK_EQ(run_int(src, {Value::of_i32(1)}), 1);
}

TEST(front_run_factorial_long) {
  const char* src = R"(
    fun fact(n: Int): Long {
      var acc = 1L
      var i = 2
      while (i <= n) {
        acc *= i.toLong()
        i++
      }
      return acc
    }
    fun factRec(n: Long): Long = if (n <= 1) 1 else n * factRec(n - 1)
    fun main(): Long = fact(20) - factRec(20) + fact(15)
  )";
  CHECK_EQ(run_long(src), 1307674368000LL);
  CHECK_EQ(run_long("fun main(): Long { var a = 1L; for (i in 1..20) a *= i.toLong(); return a }"),
           2432902008176640000LL);
}

TEST(front_run_gcd) {
  const char* src = R"(
    fun gcd(a: Int, b: Int): Int {
      var x = a
      var y = b
      while (y != 0) {
        val t = x % y
        x = y
        y = t
      }
      return x
    }
    fun gcdRec(a: Long, b: Long): Long = if (b == 0L) a else gcdRec(b, a % b)
    fun main(): Int = gcd(1071, 462) * 1000 + gcdRec(48L, 180L).toInt()
  )";
  CHECK_EQ(run_int(src), 21012);
}

TEST(front_run_primes_nested_loops) {
  const char* src = R"(
    fun main(limit: Int): Int {
      var count = 0
      var n = 1
      while (true) {
        n++
        if (n > limit) break
        var d = 2
        var prime = true
        while (d * d <= n) {
          if (n % d == 0) {
            prime = false
            break
          }
          d++
        }
        if (!prime) continue
        count += 1
      }
      return count
    }
  )";
  CHECK_EQ(run_int(src, {Value::of_i32(100)}), 25);
  CHECK_EQ(run_int(src, {Value::of_i32(10000)}), 1229);
}

TEST(front_run_primes_for_loops) {
  const char* src = R"(
    fun main(): Int {
      var count = 0
      for (n in 2..1000) {
        var prime = true
        for (d in 2 until n) {
          if (d * d > n) break
          if (n % d != 0) continue
          prime = false
          break
        }
        if (prime) count++
      }
      return count
    }
  )";
  CHECK_EQ(run_int(src), 168);
}

TEST(front_run_when) {
  const char* src = R"(
    fun classify(x: Int): Int = when (x) {
      0 -> 100
      1, 2 -> 200
      in 3..5 -> 300
      !in 0..<100 -> 400
      else -> 500
    }
    fun sign(x: Long): Int = when {
      x < 0 -> -1
      x == 0L -> 0
      else -> 1
    }
    fun main(): Int {
      var s = 0
      s += classify(0) + classify(2) + classify(4) + classify(50) + classify(-7) + classify(100)
      s += sign(-5L) * 10 + sign(0L) + sign(99L) * 1000
      when (s) {
        2000 -> s = 1
        else -> {
          s += 1
        }
      }
      return s
    }
  )";
  // 100 + 200 + 300 + 500 + 400 + 400 = 1900; signs: -10 + 0 + 1000 = 990; then + 1
  CHECK_EQ(run_int(src), 2891);
}

TEST(front_run_when_switch) {
  // Every `switch` spelling: enum (ordinal keys), char, a branch with several
  // keys, narrow signed/unsigned keys, a non-matching statement `when`.
  const char* src = R"(
    enum class Color { Red, Green, Blue }

    fun rank(c: Color): Int = when (c) {
      Color.Red -> 1
      Color.Green -> 2
      Color.Blue -> 3
    }

    fun code(c: Char): Int = when (c) {
      'a' -> 1
      'b', 'c' -> 2
      'd' -> 3
      else -> 4
    }

    fun narrow(b: Byte): Int = when (b) {
      127 -> 1
      -1 -> 2
      0 -> 3
      else -> 4
    }

    fun unsigned(u: UInt): Int = when (u) {
      0u -> 1
      4294967295u -> 2
      1u -> 3
      else -> 4
    }

    fun statement(n: Int): Int {
      var r = 0
      when (n) {
        1 -> r = 1
        2, 3 -> r = 2
        4 -> r = 3
      }
      return r
    }

    fun main(): Int {
      val a = rank(Color.Red) + rank(Color.Green) * 10 + rank(Color.Blue) * 100
      val b = code('a') + code('c') * 10 + code('d') * 100 + code('z') * 1000
      val c = narrow(127.toByte()) + narrow(255.toByte()) * 10 + narrow(0.toByte()) * 100
      val d = unsigned(0u) + unsigned(4294967295u) * 10 + unsigned(1u) * 100
      return a * 1000000 + b * 1000 + c - d - statement(9) - 1
    }
  )";
  CHECK_EQ(run_int(src), 321 * 1000000 + 4321 * 1000 + 321 - 321 - 1);
}

TEST(front_run_when_subject_val_and_boolean) {
  const char* src = R"(
    fun f(x: Int): Int = when (val y = x * 2) {
      in 0..10 -> y
      else -> -y
    }
    fun g(b: Boolean): Int = when (b) {
      true -> 1
      false -> 2
    }
    fun main(): Int = f(3) * 100 + f(20) + g(true) * 10000 + g(false) * 100000
  )";
  CHECK_EQ(run_int(src), 600 - 40 + 10000 + 200000);
}

TEST(front_run_short_circuit_order) {
  // Side effects through ++ show both evaluation order and short-circuiting.
  const char* src = R"(
    fun main(): Int {
      var calls = 0
      var order = 0
      val r1 = (++calls > 100) && (++calls > 0)       // rhs skipped
      val r2 = (++calls > 0) || (++calls > 0)         // rhs skipped
      val r3 = (++calls > 0) && (++calls > 100)       // both evaluated
      var x = 1
      order = order * 10 + x++   // 1
      order = order * 10 + x++   // 2
      order = order * 10 + ++x   // 4
      // left to right: the lhs value is taken before the rhs side effects
      val y = x + x++            // 4 + 4
      val z = x-- - x            // 5 - 4
      if (r1 || !r2 || r3) return -1
      return calls * 1000000 + order * 1000 + y * 10 + z
    }
  )";
  CHECK_EQ(run_int(src), 4 * 1000000 + 124 * 1000 + 80 + 1);
  // The rhs of `false && ...` must not run (it would divide by zero).
  CHECK_EQ(run_int("fun main(): Int { val z = 0; return if (false && 1 / z == 0 || true) 7 else 8 }"), 7);
  CHECK_EQ(run_int("fun main(): Int { val z = 0; val b = true || 1 / z == 0; return if (b) 1 else 0 }"), 1);
}

TEST(front_run_double_math) {
  const char* src = R"(
    fun sqrt(x: Double): Double {
      var g = x / 2
      var i = 0
      while (i < 50) {
        g = (g + x / g) / 2.0
        i++
      }
      return g
    }
    fun main(): Double = sqrt(2.0) * 1e3 + 0.5 % 0.3
  )";
  CHECK(std::fabs(run_double(src) - (std::sqrt(2.0) * 1e3 + std::fmod(0.5, 0.3))) < 1e-9);
  CHECK_EQ(run_double("fun main() = 1.0 / 0.0"), INFINITY);
  CHECK_EQ(run_double("fun main(): Double = -2.5 * 4"), -10.0);
  CHECK_EQ(run_int("fun main() = (7.9).toInt() + (-7.9).toInt() + 1e30.toInt() / 1000000"), 2147);
  CHECK_EQ(run_long("fun main() = 3.99.toLong()"), 3);
  CHECK_EQ(run_double("fun main() = 7.toDouble() / 2"), 3.5);
  CHECK(run_bool("fun main(): Boolean { val nan = 0.0 / 0.0; return nan != nan && !(nan == nan) }"));
  CHECK_EQ(run_double("fun main(): Double { var d = 1.5; d++; d *= 2; d -= 0.5; return -d }"), -4.5);
}

TEST(front_run_integer_semantics) {
  CHECK_EQ(run_int("fun main() = -7 / 2"), -3);
  CHECK_EQ(run_int("fun main() = -7 % 3"), -1);
  CHECK_EQ(run_int("fun main() = 2147483647 + 1"), INT32_MIN);
  CHECK_EQ(run_int("fun main() = -2147483648"), INT32_MIN);
  CHECK_EQ(run_long("fun main() = -9223372036854775807L - 1"), INT64_MIN);
  CHECK_EQ(run_long("fun main() = -9223372036854775808L"), INT64_MIN);
  CHECK_EQ(run_long("fun main() = 2147483648"), 2147483648LL);
  CHECK_EQ(run_long("fun main(): Long = 5"), 5);
  CHECK_EQ(run_long("fun main(): Long { val x: Long = 1_000_000; return x * 1_000_000 }"), 1000000000000LL);
  CHECK_EQ(run_int("fun main(): Int { val x = 5; return -x + +x - -x }"), 5);
  CHECK(contains(runtime_error("fun main(): Int { val z = 0; return 1 / z }"), "division by zero"));
}

TEST(front_run_bitwise) {
  CHECK_EQ(run_int("fun main() = (0xF0 and 0x3C) or 1"), 0x31);
  CHECK_EQ(run_int("fun main() = 0xFF xor 0x0F"), 0xF0);
  CHECK_EQ(run_int("fun main() = 1 shl 10"), 1024);
  CHECK_EQ(run_int("fun main() = -16 shr 2"), -4);
  CHECK_EQ(run_int("fun main() = -1 ushr 28"), 15);
  CHECK_EQ(run_int("fun main() = 5.inv()"), -6);
  CHECK_EQ(run_long("fun main() = 1L shl 40"), 1LL << 40);
  CHECK_EQ(run_long("fun main(): Long { val s = 33; return 1L shl s }"), 1LL << 33);
  CHECK_EQ(run_long("fun main() = 0xFFL.inv() and 0xFFFFL"), 0xFF00);
  CHECK_EQ(run_int("fun main() = 0b1010.and(0b0110)"), 2);
  // Infix calls bind tighter than comparison, looser than arithmetic.
  CHECK(run_bool("fun main() = 1 shl 2 + 1 == 8"));
  CHECK(run_bool("fun main() = (true xor false) and true.not().not()"));
}

TEST(front_run_ranges) {
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 1..10) s += i; return s }"), 55);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 1 until 10) s += i; return s }"), 45);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 1..<10) s += i; return s }"), 45);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 10 downTo 1) s = s * 2 + i % 2; return s }"), 341);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 0..10 step 3) s = s * 10 + i; return s }"), 369);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 10 downTo 0 step 4) s = s * 100 + i; return s }"), 100602);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 1 until 10 step 4) s = s * 10 + i; return s }"), 159);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 5..1) s++; for (i in 1 until 1) s++; return s }"), 0);
  // No overflow at the ends of the type's range.
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 2147483640..2147483647) s++; return s }"), 8);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in -2147483648 until -2147483645) s++; "
                   "for (i in -2147483646 downTo -2147483648 step 2) s += 10; return s }"),
           23);
  CHECK_EQ(run_int("fun main(): Int { var s = 0; for (i in 2147483600..2147483647 step 10) s++; return s }"), 5);
  CHECK_EQ(run_long("fun main(): Long { var s = 0L; for (i in 1L..100000L step 7L) s += i; return s }"), 714278571LL);
  // Bounds are evaluated once, before the loop.
  CHECK_EQ(run_int("fun main(): Int { var n = 3; var s = 0; for (i in 0..n) { n += 10; s++ }; return s * 100 + n }"), 443);
  CHECK(contains(runtime_error("fun main(): Int { var s = 0; val k = 0; for (i in 0..10 step k) s++; return s }"),
                 "division by zero"));
  CHECK(run_bool("fun main(): Boolean { val x = 5; return x in 1..5 && x !in 1 until 5 && x in 9 downTo 5 }"));
  CHECK(run_bool("fun main(): Boolean { val x = 5L; val lo = 6L; return x !in lo..10L }"));
}

TEST(front_run_do_while) {
  const char* src = R"(
    fun main(): Int {
      var i = 0
      var s = 0
      do {
        val sq = i * i
        s += sq
        i++
        if (i == 2) continue
      } while (sq < 50)   // the condition sees the body's locals
      return s * 100 + i
    }
  )";
  // squares of 0..8: sum = 204, i = 9
  CHECK_EQ(run_int(src), 20409);
}

TEST(front_run_if_and_block_values) {
  const char* src = R"(
    fun pick(a: Int, b: Int): Int {
      val m = if (a > b) {
        val d = a - b
        d * 10
      } else if (a == b) 0 else {
        -1
      }
      return m
    }
    fun main(): Int = pick(5, 2) * 10000 + pick(3, 3) * 100 + pick(1, 9)
  )";
  CHECK_EQ(run_int(src), 300000 + 0 - 1);
  // if as a statement without else; assignment as a branch.
  CHECK_EQ(run_int("fun main(): Int { var x = 1; if (x > 0) x = 7; if (x > 100) { x = 0 }; return x }"), 7);
}

TEST(front_run_unit_and_nothing) {
  const char* src = R"(
    fun nop() {}
    fun twice(x: Int) = x * 2
    fun early(x: Int): Int {
      if (x > 10) return 10
      val y = if (x < 0) return -1 else x * 3
      return y
    }
    fun loopForever(): Int {
      var i = 0
      while (true) {
        i++
        if (i == 5) return i
      }
    }
    fun pickDo(c: Boolean): Int {
      do {
        return 3
      } while (c)
    }
    fun main(): Int {
      nop()
      val u = nop()
      return early(20) * 10000 + early(-5) * 1000 + early(2) * 100 + loopForever() + twice(1) + pickDo(true) * 0
    }
  )";
  CHECK_EQ(run_int(src), 100000 - 1000 + 600 + 5 + 2);
}

TEST(front_run_dead_code) {
  // Code after return/break is unreachable but must still lower to valid IR.
  const char* src = R"(
    fun f(x: Int): Int {
      while (true) {
        if (x > 0) {
          break
          val dead = x + 1
        }
        return 0
        var y = 1
        y++
      }
      return x + (return 5)
    }
    fun main(): Int = f(3) * 10 + f(-1)
  )";
  CHECK_EQ(run_int(src), 50);
}

TEST(front_run_forward_calls_and_inference) {
  const char* src = R"(
    fun main(): Int = a(3)
    fun a(n: Int) = b(n) + 1
    fun b(n: Int) = c(n) * 2
    fun c(n: Int): Int = n + when (isOdd(n)) { true -> 100; false -> 0 }
    fun isOdd(n: Int): Boolean = if (n == 0) false else isEven(n - 1)
    fun isEven(n: Int): Boolean = if (n == 0) true else isOdd(n - 1)
  )";
  CHECK_EQ(run_int(src), (3 + 100) * 2 + 1);
}

TEST(front_run_shadowing_and_scopes) {
  const char* src = R"(
    fun main(): Int {
      val x = 1
      var total = 0
      if (true) {
        val x = 10
        total += x
      }
      for (i in 1..2) {
        val x = i * 100
        total += x
      }
      return total + x
    }
  )";
  CHECK_EQ(run_int(src), 10 + 300 + 1);
}

TEST(front_run_assignment_into_self) {
  // The old value of the target must be read before it is overwritten.
  CHECK(run_bool("fun main(): Boolean { var b = false; val c = true; b = c && !b; return b }"));
  CHECK_EQ(run_int("fun main(): Int { var x = 3; x = if (x > 0) x * x + x else 0; return x }"), 12);
  CHECK_EQ(run_int("fun main(): Int { var x = 3; x += x++; return x }"), 6);
  CHECK_EQ(run_int("fun main(): Int { var x = 2; x = when (x) { 2 -> x + 40; else -> 0 }; return x }"), 42);
  CHECK_EQ(run_int("fun main(): Int { var x = 2; x = x + if (true) { x = 10; 1 } else 0; return x }"), 3);
}

TEST(front_run_main_args_and_types) {
  CHECK(run("fun main(a: Long, b: Double, c: Boolean): Double = if (c) a.toDouble() * b else 0.0", "main",
            {Value::of_i64(3), Value::of_f64(1.5), Value::of_bool(true)})
            .as_f64() == 4.5);
  CHECK(run("fun main() {}").type.is_void());
}

TEST(front_run_misc_syntax) {
  // Trailing commas, a declared Nothing return type, and calls to it.
  const char* src = R"(
    fun hang(): Nothing {
      while (true) {}
    }
    fun add(a: Int, b: Int,): Int = a + b
    fun pick(x: Int): Int {
      if (x > 0) return add(x, 1,)
      hang()
    }
    fun main(): Int = pick(41)
  )";
  CHECK_EQ(run_int(src), 42);
  CHECK(contains(compile_err("fun f(): Nothing { return }"), "must return a value of type Nothing"));
}
