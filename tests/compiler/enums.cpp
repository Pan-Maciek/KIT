#include "compiler/support.h"

TEST(front_enum_basic_and_when) {
  const char* src = R"(
    enum class Color {
      Red,
      Green,
      Blue,
    }
    val defaultColor = Color.Green
    val allCount = Color.entries.size

    fun score(c: Color): Int = when (c) {
      Color.Red -> 10
      Color.Green -> 20
      Color.Blue -> 30
    }

    fun scoreOpt(c: Color?): Int = when (c) {
      Color.Red -> 1
      Color.Green, Color.Blue -> 2
      null -> 9
    }

    fun main(): Int {
      var ok = 0
      if (Color.Red == Color.Red && Color.Red != Color.Blue) ok += 1
      if (Color.Red === Color.entries[0]) ok += 2
      if (Color.Red.ordinal == 0 && Color.Green.ordinal == 1 && Color.Blue.ordinal == 2) ok += 4
      if (Color.Red.name == "Red" && Color.Blue.name == "Blue") ok += 8
      if (defaultColor == Color.Green && allCount == 3) ok += 16
      var sum = 0
      for (c in Color.entries) sum += score(c)
      if (sum == 60) ok += 32
      if (scoreOpt(Color.Red) == 1 && scoreOpt(Color.Blue) == 2 && scoreOpt(null) == 9) ok += 64
      return ok
    }
  )";
  CHECK_EQ(run_int(src), 127);
}

TEST(front_enum_properties_methods_and_init) {
  const char* src = R"kit(
    enum class Op(val prec: Int, val sym: String, seed: Int) {
      Add(1, "+", 10),
      Sub(1, "-", 20),
      Mul(2, "*", 30);

      val weight = prec * 100 + seed + ordinal
      var hits = 0

      init {
        hits = name.length
      }

      fun describe(): String = name + "(" + sym + ")"
      fun bump(n: Int): Int {
        hits += n
        return hits
      }
    }

    fun main(): Int {
      var ok = 0
      if (Op.Add.weight == 110 && Op.Sub.weight == 121 && Op.Mul.weight == 232) ok += 1
      if (Op.Mul.describe() == "Mul(*)") ok += 2
      if (Op.Add.hits == 3 && Op.Add.bump(4) == 7 && Op.Add.hits == 7) ok += 4
      // Allocate garbage to trigger GC and verify enum singletons + strings survive intact.
      var i = 0
      while (i < 200) {
        val junk = Array<Int>(64)
        junk[0] = i
        i++
      }
      if (Op.Sub.describe() == "Sub(-)" && Op.Add.hits == 7 && Op.entries[2] === Op.Mul) ok += 8
      return ok
    }
  )kit";
  CHECK_EQ(run_int(src), 15);
}

TEST(front_enum_errors) {
  CHECK(contains(compile_err("enum class E { A, B }\nfun f(e: E): Int = when (e) { E.A -> 1 }"),
                 "must be exhaustive"));
  CHECK(contains(compile_err("enum class E { A, B }\nfun f(e: E?): Int = when (e) { E.A -> 1\n E.B -> 2 }"),
                 "must be exhaustive"));
  CHECK(contains(compile_err("enum class E { A }\nfun f() = E()"),
                 "enum class 'E' cannot be instantiated directly"));
  CHECK(contains(compile_err("enum class E { A, B }\nfun f() { E.A = E.B }"),
                 "'A' is a val and cannot be reassigned"));
  CHECK(contains(compile_err("enum class E { A, A }"),
                 "enum entry 'A' is already declared"));
  CHECK(contains(compile_err("enum class E { entries }"),
                 "reserved for the entries array"));
  CHECK(contains(compile_err("enum class E(val name: String) { A(\"x\") }"),
                 "property 'name' is already declared"));
  CHECK(contains(compile_err("enum class E(val x: Int) { A }"),
                 "no value passed for parameter 'x'"));
  CHECK(contains(compile_err("enum class E { A }\nfun f() = E.Nope"),
                 "unresolved enum entry 'Nope'"));
  CHECK(contains(compile_err("enum class E { A }\nfun f() = E?.A"),
                 "safe access '?.' cannot be used on enum class 'E'"));
  // Enum entries are initialized lazily on their own, so they may use top-level properties.
  CHECK_EQ(run_int("val base = 1\nenum class E(val x: Int) { A(base + 1) }\nfun main(): Int = E.A.x"), 2);
}
