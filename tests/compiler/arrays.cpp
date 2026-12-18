#include "compiler/support.h"

TEST(front_ir_roundtrip_objects_and_arrays) {
  Module m = compile_ok(read_example("linked_list.kit"));
  CHECK(m.find_class("Node") != nullptr);
  CHECK(m.find("Node::init") != nullptr);
}

TEST(front_examples_objects) {
  {
    auto r = compile(read_fixture("hello.kit"), "hello.kit");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    auto v = vm.call("main", {});
    REQUIRE(v.has_value());
    CHECK_EQ(out, "Hello, kit!\n");
  }
  {
    auto r = compile(read_example("linked_list.kit"), "linked_list.kit");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    std::vector<Value> args{Value::of_i32(300)};
    auto v = vm.call("main", args);
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i64(), 44850);
    CHECK_EQ(out, "0\n300\n44850\n");
  }
  {
    auto r = compile(read_example("binary_trees.kit"), "binary_trees.kit");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    std::vector<Value> args{Value::of_i32(6)};
    auto v = vm.call("main", args);
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i64(), 4398);
  }
  {
    auto r = compile(read_example("sort.kit"), "sort.kit");
    REQUIRE(r.ok());
    Vm vm(*r.module);
    std::string out;
    vm.capture_output = &out;
    std::vector<Value> args{Value::of_i32(50)};
    auto v = vm.call("main", args);
    REQUIRE(v.has_value());
    CHECK_EQ(v->as_i64(), -3224970318600070888LL);
    CHECK(contains(out, "false\n"));
    CHECK(contains(out, "true\n"));
  }
}
