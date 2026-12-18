// VM traps, host calls and image strings. Language behaviour lives in tests/language/ObjectsTest.kit.

#include <bit>
#include <cmath>
#include <filesystem>
#include <limits>
#include <unistd.h>

#include "support/fixture.h"
#include "runtime/object.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

// Runs fn in both heap modes; checks that both agree and returns the result
// of the normal run. Only primitive results can outlive the VM.
Value run(const Module& m, std::string_view fn, std::vector<Value> args = {}, std::string* out = nullptr) {
  Value result;
  for (bool stress : {false, true}) {
    Vm vm(m, HeapOptions{.stress = stress});
    std::string captured;
    vm.capture_output = &captured;
    auto r = vm.call(fn, args);
    if (!r) std::println(stderr, "  runtime error (stress={}): {}", stress, r.error());
    REQUIRE(r.has_value());
    if (!stress) {
      result = *r;
      if (out) *out = captured;
    } else {
      if (!r->type.is_ref()) CHECK_EQ(r->bits, result.bits);
      if (out) CHECK_EQ(captured, *out);
    }
  }
  return result;
}

std::string run_error(const Module& m, std::string_view fn, std::vector<Value> args = {}) {
  Vm vm(m);
  auto r = vm.call(fn, args);
  REQUIRE(!r.has_value());
  return r.error();
}

void expect_contains(const std::string& haystack, std::string_view needle) {
  if (haystack.find(needle) == std::string::npos) {
    std::println(stderr, "  expected to find: {}\n  in: {}", needle, haystack);
    CHECK(false);
  }
}

}  // namespace

TEST(objects_string_literals_and_print) {
  Module m = kit::test::fixture([](Module& m) {
    m.functions.push_back({.name = "main",
                           .ret = Type::ref_string(),
                           .regs = {{"s", Type::ref_string()},
                                    {"i", Type::i32()},
                                    {"l", Type::i64()},
                                    {"f", Type::f64()},
                                    {"b", Type::bool_()},
                                    {"n", Type::ref_string().or_null()}},
                           .blocks = {{"entry",
                                       {{.op = Op::ConstStr, .dst = 0},
                                        {.op = Op::Print, .mod = kit::test::mod(TypeKind::Ref), .a = 0},
                                        {.op = Op::StringLen, .dst = 1, .a = 0},
                                        {.op = Op::Print, .mod = kit::test::mod(TypeKind::I32), .a = 1},
                                        {.op = Op::ConstI64, .dst = 2},
                                        {.op = Op::Print, .mod = kit::test::mod(TypeKind::I64), .a = 2},
                                        {.op = Op::ConstF64, .dst = 3, .imm = 1},
                                        {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 3},
                                        {.op = Op::ConstF64, .dst = 3, .imm = 2},
                                        {.op = Op::Print, .mod = kit::test::mod(TypeKind::F64), .a = 3},
                                        {.op = Op::ConstBool, .dst = 4},
                                        {.op = Op::Print, .mod = kit::test::mod(TypeKind::Bool), .a = 4},
                                        {.op = Op::Print, .mod = kit::test::mod(TypeKind::Ref), .a = 5},
                                        {.op = Op::Ret, .a = 0}}}},
                           .calls = {},
                           .members = {},
                           .globals = {},
                           .type_ops = {},
                           .strings = {std::string("a\tb\n\"q\" \\ A\000z é", 16)},
                           .consts = {-5000000000, 4591870180066957722, -4503599627370496},
                           .switches = {}});
  });
  std::string out;
  Vm vm(m);
  vm.capture_output = &out;
  auto r = vm.call("main", {});
  REQUIRE(r.has_value());
  auto* s = reinterpret_cast<StringObject*>(r->bits);
  std::string expected_str("a\tb\n\"q\" \\ A\0z \xc3\xa9", 16);
  CHECK_EQ(s->view(), std::string_view(expected_str));
  CHECK(vm.heap().in_image(s));
  CHECK(!vm.heap().in_heap(s));
  CHECK(s->mt(vm.types().mt_base()) == vm.types().string_mt());
  CHECK_EQ(out, expected_str + "\n16\n-5000000000\n0.1\n-inf\nfalse\nnull\n");
  // Same output under stress.
  run(m, "main", {}, &out);
}

TEST(objects_runtime_errors) {
  Module m = kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "P", .fields = {{"x", Type::i32()}, {"p", Type::ref_class("P").or_null()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "null_field";
      fn.ret = Type::i32();
      fn.regs = {{"o", Type::ref_class("P").or_null()}, {"v", Type::i32()}};
      fn.blocks = {
          {"entry",
           {{.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "P", .field = "x"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "null_store";
      fn.regs = {{"o", Type::ref_class("P").or_null()}, {"v", Type::i32()}};
      fn.blocks = {
          {"entry", {{.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 0, .c = 1}, {.op = Op::Ret}}}};
      fn.members = {{.cls = "P", .field = "x"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "null_ref_store";
      fn.regs = {{"o", Type::ref_class("P").or_null()}};
      fn.blocks = {
          {"entry", {{.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 0, .c = 0}, {.op = Op::Ret}}}};
      fn.members = {{.cls = "P", .field = "p"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "inner";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.regs = {{"a", Type::ref_array(Type::i32())}, {"i", Type::i32()}, {"v", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ArrayLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 2, .a = 0, .b = 1},
                     {.op = Op::Ret, .a = 2}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "oob";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"i", Type::i32()}, {"a", Type::ref_array(Type::i32())}, {"v", Type::i32()}, {"k", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 3, .imm = 3},
                     {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::I32), .dst = 1, .a = 3},
                     {.op = Op::Call, .dst = 2},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "inner", .args = {1, 0}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "oob_store";
      fn.num_params = 1;
      fn.regs = {{"i", Type::i32()},
                 {"a", Type::ref_array(Type::ref_class("P").or_null())},
                 {"p", Type::ref_class("P").or_null()},
                 {"k", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 3, .imm = 2},
                     {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Ref), .dst = 1, .a = 3},
                     {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Ref), .a = 1, .b = 0, .c = 2},
                     {.op = Op::Ret}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "null_len";
      fn.ret = Type::i32();
      fn.regs = {{"a", Type::ref_array(Type::u8()).or_null()}, {"v", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ArrayLen, .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "null_strlen";
      fn.ret = Type::i32();
      fn.regs = {{"s", Type::ref_string().or_null()}, {"v", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::StringLen, .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "neg_len";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()}, {"a", Type::ref_array(Type::bool_())}};
      fn.blocks = {
          {"entry",
           {{.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Bool), .dst = 1, .a = 0}, {.op = Op::Ret, .a = 0}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "check_nn";
      fn.ret = Type::ref_class("P");
      fn.num_params = 1;
      fn.regs = {{"o", Type::ref_class("P").or_null()}, {"p", Type::ref_class("P")}};
      fn.blocks = {{"entry", {{.op = Op::NonNull, .dst = 1, .a = 0}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "nonnull_trap";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"make", Type::bool_()},
                 {"n", Type::ref_class("P").or_null()},
                 {"p", Type::ref_class("P")},
                 {"v", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::Br, .a = 0, .b = 1, .c = 2}}},
                   {"make",
                    {{.op = Op::New, .dst = 2},
                     {.op = Op::ConstI32, .dst = 3, .imm = 41},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::I32), .a = 2, .c = 3, .imm = 1},
                     {.op = Op::Mov, .dst = 1, .a = 2},
                     {.op = Op::Jmp, .b = 2}}},
                   {"call",
                    {{.op = Op::Call, .dst = 2},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .imm = 1},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "check_nn", .args = {1}}};
      fn.members = {{.cls = "P", .field = ""}, {.cls = "P", .field = "x"}};
    }
  });

  expect_contains(run_error(m, "null_field"), "null reference in 'field.load.i32'\n  at null_field (block 'entry')");
  expect_contains(run_error(m, "null_store"), "null reference in 'field.store.i32'");
  expect_contains(run_error(m, "null_ref_store"), "null reference in 'field.store.ref'");
  expect_contains(run_error(m, "oob", {Value::of_i32(3)}),
                  "array index 3 out of bounds for length 3\n  at inner (block 'entry')\n  at oob (block 'entry')");
  expect_contains(run_error(m, "oob", {Value::of_i32(-1)}), "array index -1 out of bounds for length 3");
  CHECK_EQ(run(m, "oob", {Value::of_i32(2)}).as_i32(), 0);
  expect_contains(run_error(m, "oob_store", {Value::of_i32(2)}), "array index 2 out of bounds for length 2");
  expect_contains(run_error(m, "null_len"), "null reference in 'array.len'");
  expect_contains(run_error(m, "null_strlen"), "null reference in 'string.len'");
  expect_contains(run_error(m, "neg_len", {Value::of_i32(-1)}), "negative array length -1");
  CHECK_EQ(run(m, "neg_len", {Value::of_i32(0)}).as_i32(), 0);
  // nonnull: the value itself if non-null, else the null-reference trap (as for `!!`).
  CHECK_EQ(run(m, "nonnull_trap", {Value::of_bool(true)}).as_i32(), 41);
  expect_contains(run_error(m, "nonnull_trap", {Value::of_bool(false)}),
                  "null reference in 'nonnull'\n  at check_nn (block 'entry')\n  at nonnull_trap (block 'call')");
}

TEST(objects_null_arguments_from_host) {
  Module m = kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "P", .fields = {{"x", Type::i32()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "is_null";
      fn.ret = Type::bool_();
      fn.num_params = 1;
      fn.regs = {{"p", Type::ref_class("P").or_null()}, {"n", Type::ref_class("P").or_null()}, {"b", Type::bool_()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstNull, .dst = 1},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 2, .a = 0, .b = 1},
                     {.op = Op::Ret, .a = 2}}}};
    }
  });
  CHECK(run(m, "is_null", {Value::null()}).as_bool());
  auto v = parse_value(Type::ref_class("P"), "null");
  REQUIRE(v.has_value());
  CHECK(run(m, "is_null", {*v}).as_bool());
}

TEST(objects_extern_natives_and_exit) {
  namespace fs = std::filesystem;
  fs::path tmp = fs::temp_directory_path() / std::format("kit_native_test_{}.txt", ::getpid());
  std::string path_str = tmp.string();

  Module m = kit::test::fixture([](Module& m) {
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "kit.rt.stdoutWrite";
      fn.num_params = 2;
      fn.binding_kind = BindingKind::Native;
      fn.regs = {{"bytes", Type::ref_array(Type::u8(), ArrayKind::ReadOnly)}, {"len", Type::i32()}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "kit.rt.stderrWrite";
      fn.num_params = 2;
      fn.binding_kind = BindingKind::Native;
      fn.regs = {{"bytes", Type::ref_array(Type::u8(), ArrayKind::ReadOnly)}, {"len", Type::i32()}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "kit.rt.writeFile";
      fn.ret = Type::bool_();
      fn.num_params = 4;
      fn.binding_kind = BindingKind::Native;
      fn.regs = {{"path", Type::ref_array(Type::u8(), ArrayKind::ReadOnly)},
                 {"plen", Type::i32()},
                 {"data", Type::ref_array(Type::u8(), ArrayKind::ReadOnly)},
                 {"dlen", Type::i32()}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "kit.rt.readFile";
      fn.ret = Type::ref_array(Type::u8()).or_null();
      fn.num_params = 2;
      fn.binding_kind = BindingKind::Native;
      fn.regs = {{"path", Type::ref_array(Type::u8(), ArrayKind::ReadOnly)}, {"plen", Type::i32()}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "kit.rt.doubleToBytes";
      fn.ret = Type::ref_array(Type::u8());
      fn.num_params = 1;
      fn.binding_kind = BindingKind::Native;
      fn.regs = {{"d", Type::f64()}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "kit.rt.parseDouble";
      fn.ret = Type::f64();
      fn.num_params = 2;
      fn.binding_kind = BindingKind::Native;
      fn.regs = {{"bytes", Type::ref_array(Type::u8(), ArrayKind::ReadOnly)}, {"len", Type::i32()}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "kit.rt.stringBytes";
      fn.ret = Type::ref_array(Type::u8());
      fn.num_params = 1;
      fn.binding_kind = BindingKind::Native;
      fn.regs = {{"s", Type::ref_string()}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "kit.rt.stringFromBytes";
      fn.ret = Type::ref_string().or_null();
      fn.num_params = 2;
      fn.binding_kind = BindingKind::Native;
      fn.regs = {{"bytes", Type::ref_array(Type::u8(), ArrayKind::ReadOnly)}, {"len", Type::i32()}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "exitProcess";
      fn.num_params = 1;
      fn.binding_kind = BindingKind::Intrinsic;
      fn.regs = {{"code", Type::i32()}};
      fn.binding_name = "exit";
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "test_io";
      fn.ret = Type::f64();
      fn.num_params = 1;
      fn.regs = {{"path", Type::ref_string()},
                 {"pb", Type::ref_array(Type::u8())},
                 {"plen", Type::i32()},
                 {"s", Type::ref_string()},
                 {"sb", Type::ref_array(Type::u8())},
                 {"slen", Type::i32()},
                 {"ok", Type::bool_()},
                 {"rd", Type::ref_array(Type::u8()).or_null()},
                 {"rdn", Type::ref_array(Type::u8())},
                 {"rlen", Type::i32()},
                 {"rs", Type::ref_string().or_null()},
                 {"rsn", Type::ref_string()},
                 {"db", Type::ref_array(Type::u8())},
                 {"dlen", Type::i32()},
                 {"d", Type::f64()},
                 {"missing", Type::ref_string()},
                 {"mb", Type::ref_array(Type::u8())},
                 {"mres", Type::ref_array(Type::u8()).or_null()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Call, .dst = 1},
                     {.op = Op::StringLen, .dst = 2, .a = 0},
                     {.op = Op::ConstStr, .dst = 3},
                     {.op = Op::Call, .dst = 4, .imm = 1},
                     {.op = Op::StringLen, .dst = 5, .a = 3},
                     {.op = Op::Call, .imm = 2},
                     {.op = Op::Call, .imm = 3},
                     {.op = Op::Call, .dst = 6, .imm = 4},
                     {.op = Op::Call, .dst = 7, .imm = 5},
                     {.op = Op::NonNull, .dst = 8, .a = 7},
                     {.op = Op::ArrayLen, .dst = 9, .a = 8},
                     {.op = Op::Call, .dst = 10, .imm = 6},
                     {.op = Op::NonNull, .dst = 11, .a = 10},
                     {.op = Op::Print, .mod = kit::test::mod(TypeKind::Ref), .a = 11},
                     {.op = Op::ConstStr, .dst = 15, .imm = 1},
                     {.op = Op::Call, .dst = 16, .imm = 7},
                     {.op = Op::StringLen, .dst = 5, .a = 15},
                     {.op = Op::Call, .dst = 17, .imm = 8},
                     {.op = Op::ConstF64, .dst = 14},
                     {.op = Op::Call, .dst = 12, .imm = 9},
                     {.op = Op::ArrayLen, .dst = 13, .a = 12},
                     {.op = Op::Call, .dst = 14, .imm = 10},
                     {.op = Op::Ret, .a = 14}}}};
      fn.calls = {
          {.callee = "kit.rt.stringBytes", .args = {0}},        {.callee = "kit.rt.stringBytes", .args = {3}},
          {.callee = "kit.rt.stdoutWrite", .args = {4, 5}},     {.callee = "kit.rt.stderrWrite", .args = {4, 5}},
          {.callee = "kit.rt.writeFile", .args = {1, 2, 4, 5}}, {.callee = "kit.rt.readFile", .args = {1, 2}},
          {.callee = "kit.rt.stringFromBytes", .args = {8, 9}}, {.callee = "kit.rt.stringBytes", .args = {15}},
          {.callee = "kit.rt.readFile", .args = {16, 5}},       {.callee = "kit.rt.doubleToBytes", .args = {14}},
          {.callee = "kit.rt.parseDouble", .args = {12, 13}}};
      fn.strings = {"hello io", "/nonexistent/kit/path/definitely_missing_12345"};
      fn.consts = {4614500768194494464};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "test_exit";
      fn.ret = Type::i32();
      fn.regs = {{"c", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 0, .imm = 42},
                     {.op = Op::Call},
                     {.op = Op::ConstI32, .dst = 0, .imm = 99},
                     {.op = Op::Ret, .a = 0}}}};
      fn.calls = {{.callee = "exitProcess", .args = {0}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "dir_read_is_null";
      fn.ret = Type::bool_();
      fn.num_params = 1;
      fn.regs = {{"path", Type::ref_string()},
                 {"pb", Type::ref_array(Type::u8())},
                 {"plen", Type::i32()},
                 {"res", Type::ref_array(Type::u8()).or_null()},
                 {"null", Type::ref_array(Type::u8()).or_null()},
                 {"same", Type::bool_()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Call, .dst = 1},
                     {.op = Op::StringLen, .dst = 2, .a = 0},
                     {.op = Op::Call, .dst = 3, .imm = 1},
                     {.op = Op::ConstNull, .dst = 4},
                     {.op = Op::Eq, .mod = kit::test::mod(TypeKind::Ref), .dst = 5, .a = 3, .b = 4},
                     {.op = Op::Ret, .a = 5}}}};
      fn.calls = {{.callee = "kit.rt.stringBytes", .args = {0}}, {.callee = "kit.rt.readFile", .args = {1, 2}}};
    }
  });

  {
    HeapOptions opts;
    opts.stress = true;
    Vm vm(m, opts);
    std::string out, err;
    vm.capture_output = &out;
    vm.capture_stderr = &err;
    HandleScope scope(vm.heap());
    StringObject* ps = vm.heap().alloc_string(vm.types().string_mt(), path_str);
    REQUIRE(ps != nullptr);
    std::vector<Value> args{Value{Type::ref_string(), reinterpret_cast<uint64_t>(ps)}};
    auto r = vm.call("test_io", args);
    if (!r) std::println(stderr, "  {}", r.error());
    REQUIRE(r.has_value());
    CHECK_EQ(r->as_f64(), 3.25);
    CHECK_EQ(out, "hello iohello io\n");
    CHECK_EQ(err, "hello io");

    // A directory opens as an ifstream but is not a readable file.
    fs::path dir = tmp.parent_path();
    StringObject* ds = vm.heap().alloc_string(vm.types().string_mt(), dir.string());
    REQUIRE(ds != nullptr);
    std::vector<Value> dargs{Value{Type::ref_string(), reinterpret_cast<uint64_t>(ds)}};
    auto d = vm.call("dir_read_is_null", dargs);
    if (!d) std::println(stderr, "  {}", d.error());
    REQUIRE(d.has_value());
    CHECK(d->as_bool());
  }
  {
    Vm vm(m);
    auto r = vm.call("test_exit", {});
    REQUIRE(r.has_value());
    REQUIRE(vm.exit_code().has_value());
    int32_t code = *vm.exit_code();
    CHECK_EQ(code, 42);
  }
  fs::remove(tmp);

  // Runtime rejects extern with wrong signature.
  Module bad_sig = kit::test::fixture([](Module& m) {
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "kit.rt.stdoutWrite";
      fn.num_params = 1;
      fn.binding_kind = BindingKind::Native;
      fn.regs = {{"code", Type::i64()}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "main";
      fn.regs = {{"x", Type::i64()}};
      fn.blocks = {{"entry", {{.op = Op::Call}, {.op = Op::Ret}}}};
      fn.calls = {{.callee = "kit.rt.stdoutWrite", .args = {0}}};
    }
  });
  expect_contains(run_error(bad_sig, "main"), "does not match runtime binding");
}
