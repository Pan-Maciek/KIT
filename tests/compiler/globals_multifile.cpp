#include "compiler/support.h"

TEST(front_top_level_globals) {
  const char* src = R"(
    class Box(val n: Int)
    val base = 100
    var counter = base + 5
    var tag: Int8 = -7
    val holder = Box(42)

    fun bump(d: Int): Int {
      counter += d
      val old = counter++
      val nw = ++counter
      return old * 1000 + nw
    }

    fun main(): Int {
      // Churn heap so GC moves `holder` stored in global.
      var i = 0
      while (i < 50) {
        val tmp = Box(i)
        i++
      }
      tag = -3
      val r = bump(2)  // counter: 105 -> 107, old=107 (108), nw=109
      return r + holder.n + tag.toInt()
    }
  )";
  CHECK_EQ(run_int(src), 107109 + 42 - 3);
}

TEST(front_external_fun_and_native) {
  const char* src = R"(import kit.core.*;
    @Native("kit.rt.stringBytes")
    external fun stringBytes(s: String): Array<UByte>

    @Native("kit.rt.stdoutWrite")
    external fun stdoutWrite(bytes: ReadOnlyArray<UByte>, len: Int)

    @Native("kit.rt.doubleToBytes")
    external fun doubleToBytes(d: Double): Array<UByte>

    @Native("kit.rt.parseDouble")
    external fun myParseDouble(bytes: ReadOnlyArray<UByte>, len: Int): Double

    fun main(): Double {
      val msg = "hi"
      stdoutWrite(stringBytes(msg), msg.length)
      val b = doubleToBytes(6.5)
      return myParseDouble(b, b.size)
    }
  )";
  Module m = compile_ok(src);
  Vm vm(m);
  std::string out;
  vm.capture_output = &out;
  auto r = vm.call("main", {});
  REQUIRE(r.has_value());
  CHECK_EQ(r->as_f64(), 6.5);
  CHECK_EQ(out, "hi");
}

TEST(front_private_visibility) {
  const char* ok_src = R"(
    class Secret(private val raw: Int) {
      private var bonus = 10
      private fun helper(): Int = raw + bonus
      fun reveal(): Int {
        bonus++
        return helper()
      }
    }
    fun main(): Int = Secret(31).reveal()
  )";
  CHECK_EQ(run_int(ok_src), 42);
}

TEST(front_char_type_and_ranges) {
  const char* src = R"(
    fun classify(c: Char): Int = when (c) {
      in '0'..'9' -> 1
      in 'a'..'z' -> 2
      '\n', '\t' -> 3
      '€' -> 4
      else -> 0
    }
    fun main(): Int {
      var count = 0
      for (c in 'a'..'z' step 2) count++
      val arr = arrayOf<Char>('A', 'Z', '\u0042')
      val buf = Array<Char>(2)
      buf[0] = 65.toChar()
      buf[1] = '€'
      val eq = if (arr[0] == buf[0] && arr[0] < arr[1]) 100 else 0
      return count + eq + arr[2].code + buf[1].toInt() + arr[0].toByte().toInt() +
             classify('5') * 10000 + classify('m') * 1000 + classify('\n') * 100 + classify('€') * 10
    }
  )";
  // count=13, eq=100, 'B'=66, '€'=8364, 'A'=65, classify=12340
  CHECK_EQ(run_int(src), 13 + 100 + 66 + 8364 + 65 + 12340);
}

TEST(front_multi_file_and_file_private) {
  std::vector<SourceFile> ok_files = {
      {"lib.kit", R"(
        val kFactor = 3
        private val kHidden = 7
        private fun helper(x: Int): Int = x + kHidden
        class Acc(val v: Int) {
          fun compute(): Int = helper(v) * kFactor
        }
      )"},
      {"app.kit", R"(
        fun main(): Int = Acc(5).compute() + kFactor
      )"},
  };
  auto r = compile(ok_files);
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call("main", {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), (5 + 7) * 3 + 3);

  // Accessing file-private declarations across files reports the caller's filename.
  std::vector<SourceFile> bad_files = {
      {"lib.kit", "private val secret = 1\nprivate fun hidden() = 2\nprivate class Priv\n"},
      {"app.kit", "fun main(p: Priv): Int = secret + hidden()\n"},
  };
  auto bad = compile(bad_files);
  REQUIRE(!bad.ok());
  CHECK(contains(bad.error_text, "app.kit:1:13: error: cannot access 'Priv': it is private in another file"));
  CHECK(contains(bad.error_text, "app.kit:1:26: error: cannot access 'secret': it is private in another file"));
  CHECK(contains(bad.error_text, "app.kit:1:35: error: cannot access 'hidden': it is private in another file"));
}

TEST(front_c_interop) {
  CHECK_EQ(run_int(R"(
    @C("native_add") external fun first(x: Int, y: Int): Int
    @C("native_add") external fun second(a: Int, b: Int): Int
    fun main() = second(first(-5, 7), 40)
  )"), 42);
}
