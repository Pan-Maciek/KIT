#include "compiler/support.h"

TEST(front_lazy_init_runs_on_first_use) {
  // A file's initializer runs on the first access to one of its properties, not before main.
  std::vector<SourceFile> files = {
      {"a.kit", "package a\nfun loud(): String {\n  println(\"init a\")\n  return \"hi\"\n}\nval greeting = loud()\nval other = 2\n"},
      {"m.kit", "fun main() {\n  println(\"main\")\n  println(a.greeting)\n  println(a.other)\n  println(a.greeting)\n}\n"},
  };
  auto r = compile_files(files);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  std::string out;
  vm.capture_output = &out;
  REQUIRE(vm.call("main", {}).has_value());
  CHECK_EQ(out, std::string("main\ninit a\nhi\n2\nhi\n"));
}

TEST(front_lazy_init_helpers_and_stores) {
  // A helper called by the initializer may read properties already set.
  CHECK_EQ(run_int("val x = 21\nval y = twice()\nfun twice(): Int = x * 2\nfun main(): Int = y"), 42);
  // A store before the first read still runs the initializer first, then stores.
  std::vector<SourceFile> files = {
      {"a.kit", "package a\nfun start(): Int {\n  println(\"init\")\n  return 1\n}\nvar counter = start()\n"},
      {"m.kit", "fun main(): Int {\n  a.counter = 10\n  a.counter += 1\n  return a.counter\n}\n"},
  };
  auto r = compile_files(files);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  std::string out;
  vm.capture_output = &out;
  auto v = vm.call("main", {});
  REQUIRE(v.has_value());
  CHECK_EQ(v->as_i32(), 11);
  CHECK_EQ(out, std::string("init\n"));
}

TEST(front_lazy_init_cycles_are_runtime_errors) {
  // Across files: a needs b, b needs a.
  {
    auto r = compile_files({{"a.kit", "package a\nval x: Int = b.y + 1\n"},
                            {"b.kit", "package b\nval y: Int = a.x + 1\n"},
                            {"m.kit", "fun main(): Int = a.x\n"}});
    REQUIRE(r.ok());
    Vm vm(*r.module);
    auto v = vm.call("main", {});
    REQUIRE(!v.has_value());
    CHECK(contains(v.error(), "cyclic initialization: 'a.x' is used before its initializer"));
  }
  // In one file, through a helper that reads a property declared later.
  CHECK(contains(runtime_error("val y = getZ()\nval z = 5\nfun getZ(): Int = z\nfun main(): Int = y"),
                 "cyclic initialization: 'z' is used before its initializer"));
}
