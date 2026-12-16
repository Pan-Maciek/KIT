#include "compiler/support.h"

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
