#include "compiler/support.h"

TEST(front_sdk_string_methods_and_ops) {
  const char* src = R"(import kit.core.*;
    fun matchKw(s: String?): Int = when (s) {
      "fun" -> 1
      "class", "val" -> 2
      null -> 3
      else -> 0
    }
    fun main(): Int {
      val a = "hello"
      val b = " world"
      val c = a + b
      var ok = 0
      if (c == "hello world") ok += 1
      if (c != "hello") ok += 2
      if (a.substring(1, 4) == "ell") ok += 4
      if (c.substring(6) == "world") ok += 8
      if (c.startsWith("hello") && !c.startsWith("world")) ok += 16
      if (c.endsWith("world") && !c.endsWith("hello")) ok += 32
      if (c.contains("lo wo") && !c.contains("xyz")) ok += 64
      if (c.indexOf('w') == 6 && c.indexOf('z') == -1) ok += 128
      if (a.compareTo("hf") < 0 && a.compareTo("hello") == 0 && b.compareTo(" a") > 0) ok += 256
      if (c.hashCode() == ("hello" + " world").hashCode()) ok += 512
      if (a.byteAt(0) == 104.toUByte() && !a.isEmpty() && "".isEmpty()) ok += 1024
      val nullS: String? = null
      if (nullS == null && !(nullS == "x") && nullS != "x") ok += 2048
      val raw = a.toByteArray()
      val rebuilt = try? stringFromBytes(raw, raw.size)
      if (rebuilt == "hello") ok += 4096
      val badUtf8 = arrayOf<UByte>(255u, 254u)
      if ((try? stringFromBytes(badUtf8, 2)) == null) ok += 8192
      val w = matchKw("fun") * 1000 + matchKw("val") * 100 + matchKw(null) * 10 + matchKw("other")
      return ok * 10000 + w
    }
  )";
  CHECK_EQ(run_int(src), 16383 * 10000 + 1230);
  // String.byteAt out-of-bounds (including at `length`, one past the last byte) must trap.
  CHECK(contains(runtime_error("fun main(): Int = \"hi\".byteAt(2).toInt()"), "out of bounds"));
  CHECK(contains(runtime_error("fun main(): String = \"hi\".substring(1, 5)"), "out of bounds"));
}

TEST(front_sdk_string_substring_utf8) {
  const char* src = R"(
    fun main(): Int {
      val s1 = "héllo"
      val s2 = "a€b"
      val s3 = "😀x"
      var ok = 0
      if (s1.substring(0, 1) == "h" && s1.substring(1, 3) == "é" && s1.substring(3, 6) == "llo") ok += 1
      if (s1.substring(1) == "éllo" && s1.substring(0, 0) == "" && s1.substring(6, 6) == "") ok += 2
      if (s2.substring(0, 1) == "a" && s2.substring(1, 4) == "€" && s2.substring(4, 5) == "b") ok += 4
      if (s2.substring(1) == "€b" && s3.substring(0, 4) == "😀" && s3.substring(4, 5) == "x") ok += 8
      if (s3.substring(4) == "x") ok += 16
      return ok
    }
  )";
  CHECK_EQ(run_int(src), 31);
  CHECK(contains(runtime_error("fun main(): String = \"héllo\".substring(2, 4)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"héllo\".substring(0, 2)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"héllo\".substring(2, 2)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"a€b\".substring(2, 4)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"a€b\".substring(1, 3)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"😀x\".substring(1, 4)"), "UTF-8 character boundary"));
  CHECK(contains(runtime_error("fun main(): String = \"😀x\".substring(0, 3)"), "UTF-8 character boundary"));
}

TEST(front_sdk_string_builder_and_formatting) {
  const char* src = R"(import kit.core.*;
    fun main(): Int {
      val sb = StringBuilder()
      sb.append("nums:")
      sb.append(0)
      sb.append(',')
      sb.append(-2147483648)
      sb.append(',')
      sb.append(-9223372036854775808L)
      sb.append(',')
      sb.append(1234567890123L)
      sb.append(',')
      sb.append(1.5)
      sb.append(',')
      sb.append(true)
      sb.append(',')
      sb.append('€')
      sb.append(0x1F600.toChar())
      val s = sb.toString()
      val want = "nums:0,-2147483648,-9223372036854775808,1234567890123,1.5,true,€\uD83D\uDE00"
      var ok = 0
      if (s == want) ok += 1
      if ((try! parseInt("-42")) == -42) ok += 2
      if ((try! parseLong("9000000000")) == 9000000000L) ok += 4
      if ((try! parseDouble("3.25")) == 3.25) ok += 8
      sb.clear()
      sb.appendLine("line1")
      if (sb.toString() == "line1\n") ok += 16
      return ok
    }
  )";
  CHECK_EQ(run_int(src), 31);
}

TEST(front_sdk_parse_numbers_and_utf8_errors) {
  std::string out = run_output(R"KIT(import kit.core.*;
    fun pl(s: String): String {
      val v = try parseLong(s) catch {
        is InvalidNumber -> return "invalid"
        is NumberOverflow -> return "overflow"
      }
      return "$v"
    }
    fun pi(s: String): String {
      val v = try parseInt(s) catch {
        is InvalidNumber -> return "invalid"
        is NumberOverflow -> return "overflow"
      }
      return "$v"
    }
    // "ok" when the text parses to `want`.
    fun pd(s: String, want: Double): String {
      val v = try parseDouble(s) catch {
        is InvalidNumber -> return "invalid"
        is NumberOverflow -> return "overflow"
      }
      return if (v == want) "ok" else "got $v"
    }
    fun main() {
      for (s in arrayOf("0", "-0", "+5", "-42", "007", "9223372036854775807", "-9223372036854775808",
                        "9223372036854775808", "-9223372036854775809", "99999999999999999999",
                        "", "-", "+", "abc", "12x", " 1", "1 ", "--1", "+-1", "1.5", "99999999999999999999x"))
        println("long '$s': ${pl(s)}")
      for (s in arrayOf("-2147483648", "2147483647", "2147483648", "-2147483649", "9999999999", "99999999999999999999",
                        "", "-", "x", "12x"))
        println("int '$s': ${pi(s)}")
      println(pd("3.25", 3.25))
      println(pd("-0.5", -0.5))
      println(pd("+1.5", 1.5))
      println(pd("42", 42.0))
      println(pd("1e3", 1000.0))
      println(pd("1.5E-2", 0.015))
      println(pd("2.5e+2", 250.0))
      println(pd("1e-400", 0.0))
      println(pd("1e400", 0.0))
      println(pd("-1e400", 0.0))
      println(pd("", 0.0))
      println(pd("-", 0.0))
      println(pd("+", 0.0))
      println(pd("+-1", 0.0))
      println(pd("abc", 0.0))
      println(pd("1.5x", 0.0))
      println(pd(" 1.5", 0.0))
      println(pd("1.5 ", 0.0))
      println((try? parseInt("12")) == 12)
      println((try? parseInt("x")) == null)
      println((try! parseLong("-9223372036854775808")) == -9223372036854775807L - 1L)
      val good = "ok".toByteArray()
      val bad = arrayOf<UByte>(0xC3u, 0x28u)
      println(try! stringFromBytes(good, good.size))
      println(try stringFromBytes(bad, 2) catch { is InvalidUtf8 -> "InvalidUtf8" })
      println((try? stringFromBytes(bad, 2)) == null)
      println(try? stringFromBytes(bad, 2) ?: "fallback")
    }
  )KIT");
  std::string want;
  auto add = [&](const std::string& kind, const char* s, const char* r) {
    want += kind + " '" + s + "': " + r + "\n";
  };
  const std::pair<const char*, const char*> longs[] = {
      {"0", "0"}, {"-0", "0"}, {"+5", "5"}, {"-42", "-42"}, {"007", "7"},
      {"9223372036854775807", "9223372036854775807"}, {"-9223372036854775808", "-9223372036854775808"},
      {"9223372036854775808", "overflow"}, {"-9223372036854775809", "overflow"},
      {"99999999999999999999", "overflow"}, {"", "invalid"}, {"-", "invalid"}, {"+", "invalid"},
      {"abc", "invalid"}, {"12x", "invalid"}, {" 1", "invalid"}, {"1 ", "invalid"}, {"--1", "invalid"},
      {"+-1", "invalid"}, {"1.5", "invalid"}, {"99999999999999999999x", "invalid"}};
  for (auto [s, r] : longs) add("long", s, r);
  const std::pair<const char*, const char*> ints[] = {
      {"-2147483648", "-2147483648"}, {"2147483647", "2147483647"}, {"2147483648", "overflow"},
      {"-2147483649", "overflow"}, {"9999999999", "overflow"}, {"99999999999999999999", "overflow"},
      {"", "invalid"}, {"-", "invalid"}, {"x", "invalid"}, {"12x", "invalid"}};
  for (auto [s, r] : ints) add("int", s, r);
  want += "ok\nok\nok\nok\nok\nok\nok\nok\n"            // valid doubles, and 1e-400 underflowing to 0
          "overflow\noverflow\n"                           // 1e400, -1e400
          "invalid\ninvalid\ninvalid\ninvalid\ninvalid\n"  // "", "-", "+", "+-1", "abc"
          "invalid\ninvalid\ninvalid\n"                    // "1.5x", " 1.5", "1.5 "
          "true\ntrue\ntrue\n"
          "ok\nInvalidUtf8\ntrue\nfallback\n";
  CHECK_EQ(out, want);
}

TEST(front_sdk_io_file_and_exit) {
  namespace fs = std::filesystem;
  fs::path tmp = fs::temp_directory_path() / std::format("kit_sdk_io_{}.txt", ::getpid());
  std::string p = tmp.string();
  const char* src = R"(import kit.io.*;
    fun runIo(path: String): Int {
      print("out:")
      eprintln("err1")
      val f = File(path)
      try f.writeText("hello from kit!\n") catch { else -> return -1 }
      val got = try? f.readText() ?: return -2
      if (got != "hello from kit!\n") return -3
      print(got)
      if ((try? File("/nonexistent/kit/path_99999").readText()) != null) return -4
      return got.length
    }
    fun exitEarly(code: Int): Int {
      val s: String = try? File("/nonexistent/kit/path_99999").readText() ?: exitProcess(code)
      return s.length
    }
  )";
  Module m = compile_ok(src);
  {
    Vm vm(m);
    std::string out, err;
    vm.capture_output = &out;
    vm.capture_stderr = &err;
    HandleScope scope(vm.heap());
    StringObject* ps = vm.heap().alloc_string(vm.types().string_mt(), p);
    REQUIRE(ps != nullptr);
    std::vector<Value> args{Value{Type::ref_string(), reinterpret_cast<uint64_t>(ps)}};
    auto r = vm.call("runIo", args);
    REQUIRE(r.has_value());
    CHECK_EQ(r->as_i32(), 16);
    CHECK_EQ(out, "out:hello from kit!\n");
    CHECK_EQ(err, "err1\n");
  }
  {
    Vm vm(m);
    std::vector<Value> args{Value::of_i32(7)};
    auto r = vm.call("exitEarly", args);
    REQUIRE(r.has_value());
    REQUIRE(vm.exit_code().has_value());
    int32_t code = *vm.exit_code();
    CHECK_EQ(code, 7);
  }
  fs::remove(tmp);
}

TEST(front_sdk_io_stdin_flush_cwd) {
  const char* src = R"(import kit.core.*; import kit.io.*;
    fun emptyCase() {
      val buf = Array<UByte>(4)
      println("n=${try! readStdin(buf, 4)}")
      println("text=[${try! readStdinText()}]")
    }
    fun chunks() {
      val buf = Array<UByte>(3)
      while (true) {
        val n = try! readStdin(buf, 3)
        if (n == 0) {
          println("end")
          break
        }
        println("$n:${try! stringFromBytes(buf, n)}")
      }
    }
    fun textCase() {
      val t = try! readStdinText()
      println(t)
    }
    fun badCase() {
      val r = try readStdinText() catch {
        is InvalidUtf8 -> "InvalidUtf8"
        else -> "other"
      }
      println(r)
    }
    fun cwdCase() {
      println(try! currentDir())
      flushStdout()
      print("after\n")
      flushStdout()
    }
  )";
  Module m = compile_ok(src);
  // Runs `fn` on a fresh Vm whose stdin is `input`, and returns what it printed.
  auto run = [&](const char* fn, const std::string& input) {
    std::string in = input;
    std::string out;
    Vm vm(m);
    vm.capture_output = &out;
    vm.inject_stdin = &in;
    std::vector<Value> no_args;
    auto r = vm.call(fn, no_args);
    REQUIRE(r.has_value());
    return out;
  };
  CHECK_EQ(run("emptyCase", ""), "n=0\ntext=[]\n");
  CHECK_EQ(run("chunks", "abcdefg"), "3:abc\n3:def\n1:g\nend\n");
  CHECK_EQ(run("textCase", "hello € 😀\n"), "hello € 😀\n\n");
  CHECK_EQ(run("badCase", std::string("\xC3\x28", 2)), "InvalidUtf8\n");
  CHECK_EQ(run("cwdCase", ""), std::filesystem::current_path().string() + "\nafter\n");
}

TEST(front_stdlib_is_a_module) {
  // std is not compiled into the program's part: the program declares only
  // its own functions and is linked with the prebuilt std part.
  Module m = compile_ok(read_fixture("gcd.k"));
  Module own = without_std(m);
  CHECK(own.classes.empty());
  CHECK_EQ(own.functions.size(), 4u);
  CHECK(m.find_class("[std]ArrayList") != nullptr);
  CHECK_EQ(m.functions.size(), own.functions.size() + std_module_part().functions.size());
}
