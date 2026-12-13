#include "compiler/support.h"

TEST(front_sdk_string_methods_and_ops) {
  const char* src = R"(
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
      val rebuilt = stringFromBytes(raw, raw.size)
      if (rebuilt == "hello") ok += 4096
      val badUtf8 = arrayOf<UByte>(255u, 254u)
      if (stringFromBytes(badUtf8, 2) == null) ok += 8192
      val w = matchKw("fun") * 1000 + matchKw("val") * 100 + matchKw(null) * 10 + matchKw("other")
      return ok * 10000 + w
    }
  )";
  CHECK_EQ(run_int(src), 16383 * 10000 + 1230);
  // String.byteAt out-of-bounds (including at `length`, the hidden NUL) must trap.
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
  const char* src = R"(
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
      if (parseInt("-42") == -42) ok += 2
      if (parseLong("9000000000") == 9000000000L) ok += 4
      if (parseDouble("3.25") == 3.25) ok += 8
      sb.clear()
      sb.appendLine("line1")
      if (sb.toString() == "line1\n") ok += 16
      return ok
    }
  )";
  CHECK_EQ(run_int(src), 31);
}

TEST(front_sdk_io_file_and_exit) {
  namespace fs = std::filesystem;
  fs::path tmp = fs::temp_directory_path() / std::format("kit_sdk_io_{}.txt", ::getpid());
  std::string p = tmp.string();
  const char* src = R"(
    fun runIo(path: String): Int {
      print("out:")
      eprintln("err1")
      val f = File(path)
      if (!f.writeText("hello from kit!\n")) return -1
      val got = f.readText() ?: return -2
      if (got != "hello from kit!\n") return -3
      print(got)
      if (File("/nonexistent/kit/path_99999").readText() != null) return -4
      return got.length
    }
    fun exitEarly(code: Int): Int {
      val s: String = File("/nonexistent/kit/path_99999").readText() ?: exitProcess(code)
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

TEST(front_stdlib_is_a_module) {
  // std is not compiled into the program's part: the program declares only
  // its own functions and is linked with the prebuilt std part.
  Module m = compile_ok(read_example("gcd.k"));
  Module own = without_std(m);
  CHECK(own.classes.empty());
  CHECK_EQ(own.functions.size(), 4u);
  CHECK(m.find_class("[std]ArrayList") != nullptr);
  CHECK_EQ(m.functions.size(), own.functions.size() + std_module_part().functions.size());
}
