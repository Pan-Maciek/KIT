// Vm tests for classes, arrays, strings and the print intrinsics.
// Every program runs twice: with a normal heap and in GC stress mode.

#include <bit>
#include <cmath>
#include <filesystem>
#include <limits>
#include <unistd.h>

#include "image/image.h"
#include "ir/builder.h"
#include "ir/verifier.h"
#include "runtime/object.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

Module finish(Module m) {
  auto linked = m.link();
  if (!linked) std::println(stderr, "  link: {}", linked.error());
  REQUIRE(linked.has_value());
  auto errs = verify(m);
  for (const auto& e : errs) std::println(stderr, "  verify: {}", e);
  REQUIRE(errs.empty());
  return m;
}

// Runs fn in both heap modes; checks that both agree and returns the result
// of the normal run (refs in it are only valid if `keep` is given).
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

Module make_all_fields_module() {
  Module m;
  Type all_ref = Type::ref_class("All");
  ClassInfo all;
  all.name = "All";
  all.fields.push_back({"b", Type::bool_(), false, {}});
  all.fields.push_back({"u", Type::u8(), false, {}});
  all.fields.push_back({"i", Type::i32(), false, {}});
  all.fields.push_back({"l", Type::i64(), false, {}});
  all.fields.push_back({"f", Type::f64(), false, {}});
  all.fields.push_back({"next", all_ref, false, {}});
  all.fields.push_back({"s", Type::ref_string(), false, {}});
  all.fields.push_back({"any", Type::ref(), false, {}});
  m.classes.push_back(std::move(all));

  {
    FunctionBuilder fb("make", all_ref);
    Reg o = fb.reg("o", all_ref);
    Reg b = fb.reg("b", Type::bool_());
    Reg i = fb.reg("i", Type::i32());
    Reg l = fb.reg("l", Type::i64());
    Reg f = fb.reg("f", Type::f64());
    Reg s = fb.reg("s", Type::ref_string());
    fb.at(fb.block("entry"));
    fb.new_object(o, "All");
    fb.const_bool(b, true);
    fb.field_store(Op::FieldStore, o, "All", "b", b, TypeKind::Bool);
    fb.const_i32(i, 513);
    fb.field_store(Op::FieldStore, o, "All", "u", i, TypeKind::U8);
    fb.const_i32(i, -7);
    fb.field_store(Op::FieldStore, o, "All", "i", i, TypeKind::I32);
    fb.const_i64(l, INT64_MIN);
    fb.field_store(Op::FieldStore, o, "All", "l", l, TypeKind::I64);
    fb.const_f64(f, 2.5);
    fb.field_store(Op::FieldStore, o, "All", "f", f, TypeKind::F64);
    fb.field_store(Op::FieldStore, o, "All", "next", o, TypeKind::Ref);
    fb.const_str(s, "field");
    fb.field_store(Op::FieldStore, o, "All", "s", s, TypeKind::Ref);
    fb.ret(o);
    m.functions.push_back(fb.finish());
  }
  auto add_getter = [&](std::string name, Type ret, std::string field, TypeKind mod) {
    FunctionBuilder fb(std::move(name), ret);
    Reg o = fb.reg("o", all_ref);
    Reg v = fb.reg("v", ret);
    fb.at(fb.block("entry"));
    fb.call(o, "make", {});
    fb.field_load(Op::FieldLoad, v, o, "All", std::move(field), mod);
    fb.ret(v);
    m.functions.push_back(fb.finish());
  };
  add_getter("get_bool", Type::bool_(), "b", TypeKind::Bool);
  add_getter("get_u8", Type::i32(), "u", TypeKind::U8);
  add_getter("get_i32", Type::i32(), "i", TypeKind::I32);
  add_getter("get_i64", Type::i64(), "l", TypeKind::I64);
  add_getter("get_f64", Type::f64(), "f", TypeKind::F64);

  {
    FunctionBuilder fb("self_ref", Type::bool_());
    Reg o = fb.reg("o", all_ref), n = fb.reg("n", all_ref), junk = fb.reg("junk", all_ref), b = fb.reg("b", Type::bool_());
    fb.at(fb.block("entry"));
    fb.call(o, "make", {});
    fb.new_object(junk, "All");
    fb.new_object(junk, "All");
    fb.field_load(Op::FieldLoad, n, o, "All", "next", TypeKind::Ref);
    fb.binary(Op::Eq, b, n, o, TypeKind::Ref);
    fb.ret(b);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("get_str", Type::i32());
    Reg o = fb.reg("o", all_ref), s = fb.reg("s", Type::ref_string()), n = fb.reg("n", Type::i32());
    fb.at(fb.block("entry"));
    fb.call(o, "make", {});
    fb.field_load(Op::FieldLoad, s, o, "All", "s", TypeKind::Ref);
    fb.unary(Op::StringLen, n, s);
    fb.ret(n);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("zeroed", Type::bool_());
    Reg o = fb.reg("o", all_ref);
    Reg b = fb.reg("b", Type::bool_());
    Reg i = fb.reg("i", Type::i32());
    Reg l = fb.reg("l", Type::i64());
    Reg f = fb.reg("f", Type::f64());
    Reg r = fb.reg("r", all_ref);
    Reg any = fb.reg("any", Type::ref());
    Reg ok = fb.reg("ok", Type::bool_());
    Reg t = fb.reg("t", Type::bool_());
    fb.at(fb.block("entry"));
    fb.new_object(o, "All");
    fb.field_load(Op::FieldLoad, b, o, "All", "b", TypeKind::Bool);
    fb.unary(Op::Not, ok, b);
    fb.field_load(Op::FieldLoad, i, o, "All", "u", TypeKind::U8);
    fb.binary_imm(Op::Eq, t, i, 0, TypeKind::I32);
    fb.binary(Op::And, ok, ok, t, TypeKind::Bool);
    fb.field_load(Op::FieldLoad, i, o, "All", "i", TypeKind::I32);
    fb.binary_imm(Op::Eq, t, i, 0, TypeKind::I32);
    fb.binary(Op::And, ok, ok, t, TypeKind::Bool);
    fb.field_load(Op::FieldLoad, l, o, "All", "l", TypeKind::I64);
    fb.binary_imm(Op::Eq, t, l, 0, TypeKind::I64);
    fb.binary(Op::And, ok, ok, t, TypeKind::Bool);
    fb.field_load(Op::FieldLoad, f, o, "All", "f", TypeKind::F64);
    fb.binary_imm_f64(Op::Eq, t, f, 0.0, TypeKind::F64);
    fb.binary(Op::And, ok, ok, t, TypeKind::Bool);
    fb.field_load(Op::FieldLoad, r, o, "All", "next", TypeKind::Ref);
    fb.field_load(Op::FieldLoad, any, o, "All", "any", TypeKind::Ref);
    fb.binary(Op::Eq, t, r, any, TypeKind::Ref);
    fb.binary(Op::And, ok, ok, t, TypeKind::Bool);
    fb.ret(ok);
    m.functions.push_back(fb.finish());
  }
  return finish(std::move(m));
}

}  // namespace

TEST(objects_field_load_store_each_type) {
  Module m = make_all_fields_module();
  CHECK(run(m, "get_bool").as_bool());
  CHECK_EQ(run(m, "get_u8").as_i32(), 1);  // 513 & 0xff
  CHECK_EQ(run(m, "get_i32").as_i32(), -7);
  CHECK_EQ(run(m, "get_i64").as_i64(), std::numeric_limits<int64_t>::min());
  CHECK_EQ(run(m, "get_f64").as_f64(), 2.5);
  CHECK(run(m, "self_ref").as_bool());
  CHECK_EQ(run(m, "get_str").as_i32(), 5);
  CHECK(run(m, "zeroed").as_bool());
}

TEST(objects_arrays_each_element_type) {
  Module m;
  {
    FunctionBuilder fb("ints", Type::i64());
    Reg a = fb.reg("a", Type::ref_array(Type::i32()));
    Reg b = fb.reg("b", Type::ref_array(Type::i64()));
    Reg v = fb.reg("v", Type::i32()), w = fb.reg("w", Type::i64()), sum = fb.reg("sum", Type::i64()),
        k = fb.reg("k", Type::i32());
    fb.at(fb.block("entry"));
    fb.const_i32(k, 2);
    fb.unary(Op::ArrayNew, a, k, TypeKind::I32);
    fb.const_i32(v, INT32_MIN);
    fb.array_store_imm(Op::ArrayStore, a, 1, v, TypeKind::I32);
    fb.binary_imm(Op::ArrayLoad, v, a, 1, TypeKind::I32);
    fb.unary(Op::I32ToI64, sum, v);
    fb.binary_imm(Op::ArrayLoad, v, a, 0, TypeKind::I32);
    fb.unary(Op::I32ToI64, w, v);
    fb.binary(Op::Add, sum, sum, w, TypeKind::I64);
    fb.const_i32(k, 3);
    fb.unary(Op::ArrayNew, b, k, TypeKind::I64);
    fb.const_i64(w, INT64_MAX);
    fb.array_store_imm(Op::ArrayStore, b, 2, w, TypeKind::I64);
    fb.binary_imm(Op::ArrayLoad, w, b, 2, TypeKind::I64);
    fb.binary(Op::Add, sum, sum, w, TypeKind::I64);
    fb.ret(sum);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("floats", Type::f64());
    Reg a = fb.reg("a", Type::ref_array(Type::f64()));
    Reg f = fb.reg("f", Type::f64()), g = fb.reg("g", Type::f64()), k = fb.reg("k", Type::i32());
    fb.at(fb.block("entry"));
    fb.const_i32(k, 2);
    fb.unary(Op::ArrayNew, a, k, TypeKind::F64);
    fb.const_f64(f, -0.25);
    fb.array_store_imm(Op::ArrayStore, a, 0, f, TypeKind::F64);
    fb.binary_imm(Op::ArrayLoad, f, a, 0, TypeKind::F64);
    fb.binary_imm(Op::ArrayLoad, g, a, 1, TypeKind::F64);
    fb.binary(Op::Add, f, f, g, TypeKind::F64);
    fb.ret(f);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("bools", Type::bool_());
    Reg a = fb.reg("a", Type::ref_array(Type::bool_()));
    Reg t = fb.reg("t", Type::bool_()), x = fb.reg("x", Type::bool_()), k = fb.reg("k", Type::i32());
    fb.at(fb.block("entry"));
    fb.const_i32(k, 2);
    fb.unary(Op::ArrayNew, a, k, TypeKind::Bool);
    fb.const_bool(t, true);
    fb.array_store_imm(Op::ArrayStore, a, 1, t, TypeKind::Bool);
    fb.binary_imm(Op::ArrayLoad, t, a, 1, TypeKind::Bool);
    fb.binary_imm(Op::ArrayLoad, x, a, 0, TypeKind::Bool);
    fb.binary(Op::Xor, t, t, x, TypeKind::Bool);
    fb.ret(t);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("bytes", Type::i32());
    Reg a = fb.reg("a", Type::ref_array(Type::u8()));
    Reg v = fb.reg("v", Type::i32()), sum = fb.reg("sum", Type::i32()), k = fb.reg("k", Type::i32());
    fb.at(fb.block("entry"));
    fb.const_i32(k, 3);
    fb.unary(Op::ArrayNew, a, k, TypeKind::U8);
    fb.const_i32(v, -1);
    fb.array_store_imm(Op::ArrayStore, a, 0, v, TypeKind::U8);
    fb.const_i32(v, 128);
    fb.array_store_imm(Op::ArrayStore, a, 1, v, TypeKind::U8);
    fb.binary_imm(Op::ArrayLoad, v, a, 0, TypeKind::U8);
    fb.mov(sum, v);
    fb.binary_imm(Op::ArrayLoad, v, a, 1, TypeKind::U8);
    fb.binary(Op::Add, sum, sum, v, TypeKind::I32);
    fb.binary_imm(Op::ArrayLoad, v, a, 2, TypeKind::U8);
    fb.binary(Op::Add, sum, sum, v, TypeKind::I32);
    fb.ret(sum);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("empty", Type::i32());
    Reg a = fb.reg("a", Type::ref_array(Type::f64()));
    Reg n = fb.reg("n", Type::i32()), k = fb.reg("k", Type::i32());
    fb.at(fb.block("entry"));
    fb.const_i32(k, 0);
    fb.unary(Op::ArrayNew, a, k, TypeKind::F64);
    fb.unary(Op::ArrayLen, n, a);
    fb.ret(n);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("refs", Type::i32());
    Reg a = fb.reg("a", Type::ref_array(Type::ref_string()));
    Reg s = fb.reg("s", Type::ref_string());
    Reg row = fb.reg("row", Type::ref_array(Type::i32()));
    Reg mat = fb.reg("m", Type::ref_array(Type::ref_array(Type::i32())));
    Reg u = fb.reg("u", Type::ref_array(Type::ref()));
    Reg any = fb.reg("any", Type::ref());
    Reg k = fb.reg("k", Type::i32()), n = fb.reg("n", Type::i32()), t = fb.reg("t", Type::i32());
    fb.at(fb.block("entry"));
    fb.const_i32(k, 2);
    fb.unary(Op::ArrayNew, a, k, TypeKind::Ref);
    fb.const_str(s, "four");
    fb.array_store_imm(Op::ArrayStore, a, 1, s, TypeKind::Ref);
    fb.binary_imm(Op::ArrayLoad, s, a, 1, TypeKind::Ref);
    fb.unary(Op::StringLen, n, s);
    fb.const_i32(k, 2);
    fb.unary(Op::ArrayNew, mat, k, TypeKind::Ref);
    fb.const_i32(k, 5);
    fb.unary(Op::ArrayNew, row, k, TypeKind::I32);
    fb.array_store_imm(Op::ArrayStore, mat, 0, row, TypeKind::Ref);
    fb.binary_imm(Op::ArrayLoad, row, mat, 0, TypeKind::Ref);
    fb.unary(Op::ArrayLen, t, row);
    fb.binary(Op::Add, n, n, t, TypeKind::I32);
    fb.const_i32(k, 1);
    fb.unary(Op::ArrayNew, u, k, TypeKind::Ref);
    fb.binary_imm(Op::ArrayLoad, any, u, 0, TypeKind::Ref);
    fb.ret(n);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));
  CHECK_EQ(run(m, "ints").as_i64(), int64_t{9223372036854775807} - 2147483648LL);
  CHECK_EQ(run(m, "floats").as_f64(), -0.25);
  CHECK(run(m, "bools").as_bool());
  CHECK_EQ(run(m, "bytes").as_i32(), 255 + 128);
  CHECK_EQ(run(m, "empty").as_i32(), 0);
  CHECK_EQ(run(m, "refs").as_i32(), 9);
}

TEST(objects_string_literals_and_print) {
  Module m;
  {
    FunctionBuilder fb("main", Type::ref_string());
    Reg s = fb.reg("s", Type::ref_string());
    Reg i = fb.reg("i", Type::i32()), l = fb.reg("l", Type::i64()), f = fb.reg("f", Type::f64()),
        b = fb.reg("b", Type::bool_()), n = fb.reg("n", Type::ref_string().or_null());
    fb.at(fb.block("entry"));
    fb.const_str(s, std::string("a\tb\n\"q\" \\ A\0z \xc3\xa9", 16));
    fb.effect(Op::Print, s, TypeKind::Ref);
    fb.unary(Op::StringLen, i, s);
    fb.effect(Op::Print, i, TypeKind::I32);
    fb.const_i64(l, -5000000000LL);
    fb.effect(Op::Print, l, TypeKind::I64);
    fb.const_f64(f, 0.1);
    fb.effect(Op::Print, f, TypeKind::F64);
    fb.const_f64(f, -std::numeric_limits<double>::infinity());
    fb.effect(Op::Print, f, TypeKind::F64);
    fb.const_bool(b, false);
    fb.effect(Op::Print, b, TypeKind::Bool);
    fb.effect(Op::Print, n, TypeKind::Ref);
    fb.ret(s);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));
  std::string out;
  Vm vm(m);
  vm.capture_output = &out;
  auto r = vm.call("main", {});
  REQUIRE(r.has_value());
  auto* s = reinterpret_cast<StringObject*>(r->bits);
  std::string expected_str("a\tb\n\"q\" \\ A\0z \xc3\xa9", 16);
  CHECK_EQ(s->view(), std::string_view(expected_str));
  CHECK_EQ(s->c_str()[s->byte_length], '\0');
  CHECK(vm.heap().in_image(s));
  CHECK(!vm.heap().in_heap(s));
  CHECK(s->mt() == vm.types().string_mt());
  CHECK_EQ(out, expected_str + "\n16\n-5000000000\n0.1\n-inf\nfalse\nnull\n");
  // Same output under stress.
  run(m, "main", {}, &out);
}

TEST(objects_runtime_errors) {
  Module m;
  Type p_null = Type::ref_class("P").or_null();
  Type p_ref = Type::ref_class("P");
  ClassInfo pc;
  pc.name = "P";
  pc.fields.push_back({"x", Type::i32(), false, {}});
  pc.fields.push_back({"p", p_null, false, {}});
  m.classes.push_back(std::move(pc));

  {
    FunctionBuilder fb("null_field", Type::i32());
    Reg o = fb.reg("o", p_null), v = fb.reg("v", Type::i32());
    fb.at(fb.block("entry"));
    fb.field_load(Op::FieldLoad, v, o, "P", "x", TypeKind::I32);
    fb.ret(v);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("null_store", Type::void_());
    Reg o = fb.reg("o", p_null), v = fb.reg("v", Type::i32());
    fb.at(fb.block("entry"));
    fb.field_store(Op::FieldStore, o, "P", "x", v, TypeKind::I32);
    fb.ret();
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("null_ref_store", Type::void_());
    Reg o = fb.reg("o", p_null);
    fb.at(fb.block("entry"));
    fb.field_store(Op::FieldStore, o, "P", "p", o, TypeKind::Ref);
    fb.ret();
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("inner", Type::i32());
    Reg a = fb.param("a", Type::ref_array(Type::i32())), i = fb.param("i", Type::i32()),
        v = fb.reg("v", Type::i32());
    fb.at(fb.block("entry"));
    fb.binary(Op::ArrayLoad, v, a, i, TypeKind::I32);
    fb.ret(v);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("oob", Type::i32());
    Reg i = fb.param("i", Type::i32());
    Reg a = fb.reg("a", Type::ref_array(Type::i32())), v = fb.reg("v", Type::i32()), k = fb.reg("k", Type::i32());
    fb.at(fb.block("entry"));
    fb.const_i32(k, 3);
    fb.unary(Op::ArrayNew, a, k, TypeKind::I32);
    fb.call(v, "inner", {a, i});
    fb.ret(v);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("oob_store", Type::void_());
    Reg i = fb.param("i", Type::i32());
    Reg a = fb.reg("a", Type::ref_array(p_null)), p = fb.reg("p", p_null), k = fb.reg("k", Type::i32());
    fb.at(fb.block("entry"));
    fb.const_i32(k, 2);
    fb.unary(Op::ArrayNew, a, k, TypeKind::Ref);
    fb.array_store(Op::ArrayStore, a, i, p, TypeKind::Ref);
    fb.ret();
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("null_len", Type::i32());
    Reg a = fb.reg("a", Type::ref_array(Type::u8()).or_null()), v = fb.reg("v", Type::i32());
    fb.at(fb.block("entry"));
    fb.unary(Op::ArrayLen, v, a);
    fb.ret(v);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("null_strlen", Type::i32());
    Reg s = fb.reg("s", Type::ref_string().or_null()), v = fb.reg("v", Type::i32());
    fb.at(fb.block("entry"));
    fb.unary(Op::StringLen, v, s);
    fb.ret(v);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("neg_len", Type::i32());
    Reg n = fb.param("n", Type::i32()), a = fb.reg("a", Type::ref_array(Type::bool_()));
    fb.at(fb.block("entry"));
    fb.unary(Op::ArrayNew, a, n, TypeKind::Bool);
    fb.ret(n);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("check_nn", p_ref);
    Reg o = fb.param("o", p_null), p = fb.reg("p", p_ref);
    fb.at(fb.block("entry"));
    fb.unary(Op::NonNull, p, o);
    fb.ret(p);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("nonnull_trap", Type::i32());
    Reg make = fb.param("make", Type::bool_());
    Reg n = fb.reg("n", p_null), p = fb.reg("p", p_ref), v = fb.reg("v", Type::i32());
    BlockId entry = fb.block("entry"), mk = fb.block("make"), call = fb.block("call");
    fb.at(entry);
    fb.br(make, mk, call);
    fb.at(mk);
    fb.new_object(p, "P");
    fb.const_i32(v, 41);
    fb.field_store(Op::FieldStore, p, "P", "x", v, TypeKind::I32);
    fb.mov(n, p);
    fb.jmp(call);
    fb.at(call);
    fb.call(p, "check_nn", {n});
    fb.field_load(Op::FieldLoad, v, p, "P", "x", TypeKind::I32);
    fb.ret(v);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));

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
  Module m;
  ClassInfo pc;
  pc.name = "P";
  pc.fields.push_back({"x", Type::i32(), false, {}});
  m.classes.push_back(std::move(pc));
  {
    FunctionBuilder fb("is_null", Type::bool_());
    Reg p = fb.param("p", Type::ref_class("P").or_null());
    Reg n = fb.reg("n", Type::ref_class("P").or_null()), b = fb.reg("b", Type::bool_());
    fb.at(fb.block("entry"));
    fb.const_null(n);
    fb.binary(Op::Eq, b, p, n, TypeKind::Ref);
    fb.ret(b);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));
  CHECK(run(m, "is_null", {Value::null()}).as_bool());
  auto v = parse_value(Type::ref_class("P"), "null");
  REQUIRE(v.has_value());
  CHECK(run(m, "is_null", {*v}).as_bool());
}

TEST(objects_globals_and_gc_roots) {
  Module m;
  Type node_ref = Type::ref_class("Node");
  m.globals.push_back({"g_i32", Type::i32(), "", {}});
  m.globals.push_back({"g_i64", Type::i64(), "", {}});
  m.globals.push_back({"g_f64", Type::f64(), "", {}});
  m.globals.push_back({"g_bool", Type::bool_(), "", {}});
  m.globals.push_back({"g_u8", Type::u8(), "", {}});
  m.globals.push_back({"g_node", node_ref, "", {}});
  ClassInfo node;
  node.name = "Node";
  node.fields.push_back({"value", Type::i32(), false, {}});
  node.fields.push_back({"next", node_ref, false, {}});
  m.classes.push_back(std::move(node));

  {
    FunctionBuilder fb("__kit_init", Type::void_());
    Reg n = fb.reg("n", node_ref), v = fb.reg("v", Type::i32()), b = fb.reg("b", Type::bool_());
    fb.at(fb.block("entry"));
    fb.new_object(n, "Node");
    fb.const_i32(v, 77);
    fb.field_store(Op::FieldStore, n, "Node", "value", v, TypeKind::I32);
    fb.global_store(Op::GlobalStore, "g_node", n, TypeKind::Ref);
    fb.const_i32(v, 300);
    fb.global_store(Op::GlobalStore, "g_u8", v, TypeKind::U8);
    fb.const_bool(b, true);
    fb.global_store(Op::GlobalStore, "g_bool", b, TypeKind::Bool);
    fb.ret();
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("churn", Type::void_());
    Reg n = fb.param("n", Type::i32()), i = fb.reg("i", Type::i32()), c = fb.reg("c", Type::bool_()),
        tmp = fb.reg("tmp", node_ref);
    BlockId entry = fb.block("entry"), loop = fb.block("loop"), body = fb.block("body"), done = fb.block("done");
    fb.at(entry);
    fb.const_i32(i, 0);
    fb.jmp(loop);
    fb.at(loop);
    fb.binary(Op::Lt, c, i, n, TypeKind::I32);
    fb.br(c, body, done);
    fb.at(body);
    fb.new_object(tmp, "Node");
    fb.binary_imm(Op::Add, i, i, 1, TypeKind::I32);
    fb.jmp(loop);
    fb.at(done);
    fb.ret();
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("main", Type::i32());
    Reg n = fb.reg("n", node_ref), v = fb.reg("v", Type::i32()), u = fb.reg("u", Type::i32()),
        b = fb.reg("b", Type::bool_()), l = fb.reg("l", Type::i64()), d = fb.reg("d", Type::f64()),
        k = fb.reg("k", Type::i32());
    BlockId entry = fb.block("entry"), add_more = fb.block("add_more"), done = fb.block("done");
    fb.at(entry);
    fb.const_i32(k, 50);
    fb.call(kNoReg, "churn", {k});
    fb.global_load(Op::GlobalLoad, n, "g_node", TypeKind::Ref);
    fb.field_load(Op::FieldLoad, v, n, "Node", "value", TypeKind::I32);
    fb.global_load(Op::GlobalLoad, u, "g_u8", TypeKind::U8);
    fb.global_load(Op::GlobalLoad, b, "g_bool", TypeKind::Bool);
    fb.const_i64(l, 5);
    fb.global_store(Op::GlobalStore, "g_i64", l, TypeKind::I64);
    fb.global_load(Op::GlobalLoad, l, "g_i64", TypeKind::I64);
    fb.const_f64(d, 2.5);
    fb.global_store(Op::GlobalStore, "g_f64", d, TypeKind::F64);
    fb.global_load(Op::GlobalLoad, d, "g_f64", TypeKind::F64);
    fb.binary(Op::Add, v, v, u, TypeKind::I32);
    fb.br(b, add_more, done);
    fb.at(add_more);
    fb.unary(Op::I64ToI32, k, l);
    fb.binary(Op::Add, v, v, k, TypeKind::I32);
    fb.unary(Op::F64ToI32, k, d);
    fb.binary(Op::Add, v, v, k, TypeKind::I32);
    fb.global_store(Op::GlobalStore, "g_i32", v, TypeKind::I32);
    fb.global_load(Op::GlobalLoad, v, "g_i32", TypeKind::I32);
    fb.jmp(done);
    fb.at(done);
    fb.ret(v);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));
  auto loaded = image::load_verified(image::save(m));
  REQUIRE(loaded.has_value());
  CHECK(*loaded == m);
  // 77 + (300 & 0xFF = 44) + 5 + 2 = 128; also runs under --gc-stress in run().
  CHECK_EQ(run(m, "main", {}).as_i32(), 128);
}

TEST(objects_extern_natives_and_exit) {
  namespace fs = std::filesystem;
  fs::path tmp = fs::temp_directory_path() / std::format("kit_native_test_{}.txt", ::getpid());
  std::string path_str = tmp.string();

  Module m;
  Type u8_arr = Type::ref_array(Type::u8());
  Type u8_ro = Type::ref_array(Type::u8(), ArrayKind::ReadOnly);
  m.functions.push_back(FunctionBuilder::make_extern("kit.rt.stdoutWrite", {{"bytes", u8_ro}, {"len", Type::i32()}}, Type::void_()));
  m.functions.push_back(FunctionBuilder::make_extern("kit.rt.stderrWrite", {{"bytes", u8_ro}, {"len", Type::i32()}}, Type::void_()));
  m.functions.push_back(FunctionBuilder::make_extern("kit.rt.writeFile",
      {{"path", u8_ro}, {"plen", Type::i32()}, {"data", u8_ro}, {"dlen", Type::i32()}}, Type::bool_()));
  m.functions.push_back(FunctionBuilder::make_extern("kit.rt.readFile",
      {{"path", u8_ro}, {"plen", Type::i32()}}, u8_arr.or_null()));
  m.functions.push_back(FunctionBuilder::make_extern("kit.rt.doubleToBytes", {{"d", Type::f64()}}, u8_arr));
  m.functions.push_back(FunctionBuilder::make_extern("kit.rt.parseDouble",
      {{"bytes", u8_ro}, {"len", Type::i32()}}, Type::f64()));
  m.functions.push_back(FunctionBuilder::make_extern("kit.rt.stringBytes", {{"s", Type::ref_string()}}, u8_arr));
  m.functions.push_back(FunctionBuilder::make_extern("kit.rt.stringFromBytes",
      {{"bytes", u8_ro}, {"len", Type::i32()}}, Type::ref_string().or_null()));
  m.functions.push_back(FunctionBuilder::make_extern("kit.rt.exit", {{"code", Type::i32()}}, Type::void_()));

  {
    FunctionBuilder fb("test_io", Type::f64());
    Reg path = fb.param("path", Type::ref_string());
    Reg pb = fb.reg("pb", u8_arr), plen = fb.reg("plen", Type::i32()), s = fb.reg("s", Type::ref_string()),
        sb = fb.reg("sb", u8_arr), slen = fb.reg("slen", Type::i32()), ok = fb.reg("ok", Type::bool_()),
        rd = fb.reg("rd", u8_arr.or_null()), rdn = fb.reg("rdn", u8_arr), rlen = fb.reg("rlen", Type::i32()),
        rs = fb.reg("rs", Type::ref_string().or_null()), rsn = fb.reg("rsn", Type::ref_string()),
        db = fb.reg("db", u8_arr), dlen = fb.reg("dlen", Type::i32()), d = fb.reg("d", Type::f64()),
        missing = fb.reg("missing", Type::ref_string()), mb = fb.reg("mb", u8_arr),
        mres = fb.reg("mres", u8_arr.or_null());
    fb.at(fb.block("entry"));
    fb.call(pb, "kit.rt.stringBytes", {path});
    fb.unary(Op::StringLen, plen, path);
    fb.const_str(s, "hello io");
    fb.call(sb, "kit.rt.stringBytes", {s});
    fb.unary(Op::StringLen, slen, s);
    fb.call(kNoReg, "kit.rt.stdoutWrite", {sb, slen});
    fb.call(kNoReg, "kit.rt.stderrWrite", {sb, slen});
    fb.call(ok, "kit.rt.writeFile", {pb, plen, sb, slen});
    fb.call(rd, "kit.rt.readFile", {pb, plen});
    fb.unary(Op::NonNull, rdn, rd);
    fb.unary(Op::ArrayLen, rlen, rdn);
    fb.call(rs, "kit.rt.stringFromBytes", {rdn, rlen});
    fb.unary(Op::NonNull, rsn, rs);
    fb.effect(Op::Print, rsn, TypeKind::Ref);
    fb.const_str(missing, "/nonexistent/kit/path/definitely_missing_12345");
    fb.call(mb, "kit.rt.stringBytes", {missing});
    fb.unary(Op::StringLen, slen, missing);
    fb.call(mres, "kit.rt.readFile", {mb, slen});
    fb.const_f64(d, 3.25);
    fb.call(db, "kit.rt.doubleToBytes", {d});
    fb.unary(Op::ArrayLen, dlen, db);
    fb.call(d, "kit.rt.parseDouble", {db, dlen});
    fb.ret(d);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("test_exit", Type::i32());
    Reg c = fb.reg("c", Type::i32());
    fb.at(fb.block("entry"));
    fb.const_i32(c, 42);
    fb.call(kNoReg, "kit.rt.exit", {c});
    fb.const_i32(c, 99);
    fb.ret(c);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("dir_read_is_null", Type::bool_());
    Reg path = fb.param("path", Type::ref_string());
    Reg pb = fb.reg("pb", u8_arr), plen = fb.reg("plen", Type::i32()),
        res = fb.reg("res", u8_arr.or_null()), rnull = fb.reg("null", u8_arr.or_null()),
        same = fb.reg("same", Type::bool_());
    fb.at(fb.block("entry"));
    fb.call(pb, "kit.rt.stringBytes", {path});
    fb.unary(Op::StringLen, plen, path);
    fb.call(res, "kit.rt.readFile", {pb, plen});
    fb.const_null(rnull);
    fb.binary(Op::Eq, same, res, rnull, TypeKind::Ref);
    fb.ret(same);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));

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

  // Runtime rejects extern with wrong signature; verifier rejects global type mismatch.
  Module bad_sig;
  bad_sig.functions.push_back(FunctionBuilder::make_extern("kit.rt.exit", {{"code", Type::i64()}}, Type::void_()));
  {
    FunctionBuilder fb("main", Type::void_());
    Reg x = fb.reg("x", Type::i64());
    fb.at(fb.block("entry"));
    fb.call(kNoReg, "kit.rt.exit", {x});
    fb.ret();
    bad_sig.functions.push_back(fb.finish());
  }
  bad_sig = finish(std::move(bad_sig));
  expect_contains(run_error(bad_sig, "main"), "does not match runtime binding");

  Module bad_glob;
  bad_glob.globals.push_back({"g", Type::i32(), "", {}});
  {
    FunctionBuilder fb("main", Type::i64());
    Reg x = fb.reg("x", Type::i64());
    fb.at(fb.block("entry"));
    fb.global_load(Op::GlobalLoad, x, "g", TypeKind::I64);
    fb.ret(x);
    bad_glob.functions.push_back(fb.finish());
  }
  REQUIRE(bad_glob.link().has_value());
  CHECK(!verify(bad_glob).empty());
}

TEST(ir_inheritance_interfaces_vtable_and_casts) {
  Module m;
  ClassInfo named;
  named.name = "Named";
  named.is_interface = true;
  named.vdecls.push_back({"tag", {}, Type::i32(), "", {}});
  m.classes.push_back(std::move(named));

  ClassInfo described;
  described.name = "Described";
  described.is_interface = true;
  described.super_interfaces = {"Named"};
  described.super_interface_args = {{}};
  described.vdecls.push_back({"score", {Type::i32()}, Type::i32(), "", {}});
  m.classes.push_back(std::move(described));

  ClassInfo base;
  base.name = "Base";
  base.is_abstract = true;
  base.fields.push_back({"id", Type::i32(), false, {}});
  base.fields.push_back({"label", Type::ref_string(), false, {}});
  base.vdecls.push_back({"kind", {}, Type::i32(), "", {}});
  base.vdecls.push_back({"bonus", {}, Type::i32(), "Base.bonus", {}});
  IfaceImplInfo base_named;
  base_named.iface = "Named";
  base_named.entries.push_back({"tag", "[]", ""});
  base.iface_impls.push_back(std::move(base_named));
  m.classes.push_back(std::move(base));

  Type sub_ref = Type::ref_class("Sub"), base_ref = Type::ref_class("Base"),
       named_ref = Type::ref_class("Named"), desc_ref = Type::ref_class("Described");
  ClassInfo sub;
  sub.name = "Sub";
  sub.parent = "Base";
  sub.fields.push_back({"extra", Type::i32(), false, {}});
  sub.fields.push_back({"child", sub_ref, false, {}});
  sub.overrides.push_back({"Base", "kind", "[]", "Sub.kind"});
  IfaceImplInfo sub_named;
  sub_named.iface = "Named";
  sub_named.entries.push_back({"tag", "[]", "Sub.tag"});
  sub.iface_impls.push_back(std::move(sub_named));
  IfaceImplInfo sub_desc;
  sub_desc.iface = "Described";
  sub_desc.entries.push_back({"score", "[i32]", "Sub.score"});
  sub.iface_impls.push_back(std::move(sub_desc));
  m.classes.push_back(std::move(sub));

  {
    FunctionBuilder fb("Base.bonus", Type::i32());
    Reg self = fb.param("self", base_ref), x = fb.reg("x", Type::i32());
    fb.at(fb.block("entry"));
    fb.field_load(Op::FieldLoad, x, self, "Base", "id", TypeKind::I32);
    fb.ret(x);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("Sub.kind", Type::i32());
    Reg self = fb.param("self", sub_ref), a = fb.reg("a", Type::i32()), b = fb.reg("b", Type::i32()),
        r = fb.reg("r", Type::i32());
    fb.at(fb.block("entry"));
    fb.field_load(Op::FieldLoad, a, self, "Base", "id", TypeKind::I32);
    fb.field_load(Op::FieldLoad, b, self, "Sub", "extra", TypeKind::I32);
    fb.binary(Op::Add, r, a, b, TypeKind::I32);
    fb.ret(r);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("Sub.tag", Type::i32());
    Reg self = fb.param("self", sub_ref), s = fb.reg("s", Type::ref_string()), n = fb.reg("n", Type::i32());
    fb.at(fb.block("entry"));
    fb.field_load(Op::FieldLoad, s, self, "Base", "label", TypeKind::Ref);
    fb.unary(Op::StringLen, n, s);
    fb.ret(n);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("Sub.score", Type::i32());
    Reg self = fb.param("self", sub_ref), mul = fb.param("mul", Type::i32()), k = fb.reg("k", Type::i32()),
        r = fb.reg("r", Type::i32());
    fb.at(fb.block("entry"));
    fb.call_virt(k, "Base", "kind", {self});
    fb.binary(Op::Mul, r, k, mul, TypeKind::I32);
    fb.ret(r);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("run_all", Type::i32());
    Reg s = fb.reg("s", sub_ref), b = fb.reg("b", base_ref), n = fb.reg("n", named_ref), d = fb.reg("d", desc_ref),
        st = fb.reg("st", Type::ref_string()), v1 = fb.reg("v1", Type::i32()), v2 = fb.reg("v2", Type::i32()),
        v3 = fb.reg("v3", Type::i32()), v4 = fb.reg("v4", Type::i32()), ok1 = fb.reg("ok1", Type::bool_()),
        ok2 = fb.reg("ok2", Type::bool_()), ok3 = fb.reg("ok3", Type::bool_()), ok4 = fb.reg("ok4", Type::bool_()),
        nullb = fb.reg("nullb", base_ref.or_null()), back = fb.reg("back", sub_ref),
        res = fb.reg("res", Type::i32());
    BlockId entry = fb.block("entry"), t1 = fb.block("t1"), t2 = fb.block("t2"), t3 = fb.block("t3"),
            good = fb.block("good"), bad = fb.block("bad");
    fb.at(entry);
    fb.new_object(s, "Sub");
    fb.const_i32(v1, 7);
    fb.field_store(Op::FieldStore, s, "Base", "id", v1, TypeKind::I32);
    fb.const_str(st, "hello");
    fb.field_store(Op::FieldStore, s, "Base", "label", st, TypeKind::Ref);
    fb.const_i32(v2, 3);
    fb.field_store(Op::FieldStore, s, "Sub", "extra", v2, TypeKind::I32);
    fb.field_store(Op::FieldStore, s, "Sub", "child", s, TypeKind::Ref);
    fb.mov(b, s);
    fb.mov(n, s);
    fb.mov(d, s);
    fb.call_virt(v1, "Base", "kind", {b});
    fb.call_virt(v2, "Base", "bonus", {b});
    fb.call_iface(v3, "Named", "tag", {n});
    fb.const_i32(v4, 4);
    fb.call_iface(v4, "Described", "score", {d, v4});
    fb.is_type(ok1, b, sub_ref);
    fb.is_type(ok2, b, desc_ref);
    fb.is_type(ok3, nullb, sub_ref);
    fb.cast(back, b, sub_ref);
    fb.binary(Op::Eq, ok4, back, s, TypeKind::Ref);
    fb.binary(Op::Add, res, v1, v2, TypeKind::I32);
    fb.binary(Op::Add, res, res, v3, TypeKind::I32);
    fb.binary(Op::Add, res, res, v4, TypeKind::I32);
    fb.br(ok1, t1, bad);
    fb.at(t1);
    fb.br(ok2, t2, bad);
    fb.at(t2);
    fb.br(ok3, bad, t3);
    fb.at(t3);
    fb.br(ok4, good, bad);
    fb.at(good);
    fb.ret(res);
    fb.at(bad);
    fb.const_i32(res, -1);
    fb.ret(res);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("bad_cast", Type::ref_string());
    Reg s = fb.reg("s", sub_ref), b = fb.reg("b", base_ref), bad = fb.reg("bad", Type::ref_string());
    fb.at(fb.block("entry"));
    fb.new_object(s, "Sub");
    fb.mov(b, s);
    fb.cast(bad, b, Type::ref_string());
    fb.ret(bad);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));

  // Image round-trip.
  auto bytes = image::save(m);
  auto loaded = image::load_verified(bytes);
  if (!loaded) std::println(stderr, "image load error: {}", loaded.error());
  REQUIRE(loaded.has_value());
  CHECK(*loaded == m);

  // Execute under GC stress: v1=10, v2=7, v3=5, v4=40 -> 62.
  HeapOptions opts;
  opts.stress = true;
  Vm vm(*loaded, opts);
  auto r = vm.call("run_all", {});
  if (!r) std::println(stderr, "run_all error: {}", r.error());
  REQUIRE(r.has_value());
  CHECK_EQ(r->as_i32(), 62);

  // Failed cast traps cleanly.
  expect_contains(run_error(*loaded, "bad_cast"), "cannot cast Sub to String");

  // Verifier rejections: instantiating abstract class or inheritance cycle.
  Module bad_new_abs;
  ClassInfo abs_a;
  abs_a.name = "A";
  abs_a.is_abstract = true;
  bad_new_abs.classes.push_back(std::move(abs_a));
  {
    FunctionBuilder fb("f", Type::ref_class("A"));
    Reg a = fb.reg("a", Type::ref_class("A"));
    fb.at(fb.block("entry"));
    fb.new_object(a, "A");
    fb.ret(a);
    bad_new_abs.functions.push_back(fb.finish());
  }
  REQUIRE(bad_new_abs.link().has_value());
  CHECK(!verify(bad_new_abs).empty());

  Module bad_cycle;
  ClassInfo ca, cb;
  ca.name = "A";
  ca.parent = "B";
  cb.name = "B";
  cb.parent = "A";
  bad_cycle.classes.push_back(std::move(ca));
  bad_cycle.classes.push_back(std::move(cb));
  CHECK(!bad_cycle.link().has_value() || !verify(bad_cycle).empty());
}
