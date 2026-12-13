// VM tests: build IR + verify + run.

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <unistd.h>

#include "image/image.h"
#include "ir/builder.h"
#include "ir/verifier.h"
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

Module finish_one(Function fn) {
  Module m;
  m.functions.push_back(std::move(fn));
  return finish(std::move(m));
}

Value run(const Module& m, std::string_view fn, std::vector<Value> args = {}) {
  Vm vm(m);
  auto r = vm.call(fn, args);
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  return *r;
}

}  // namespace

TEST(vm_fib_recursive) {
  FunctionBuilder fb("fib", Type::i32());
  Reg n = fb.param("n", Type::i32());
  Reg c = fb.reg("c", Type::bool_());
  Reg a = fb.reg("a", Type::i32());
  Reg b = fb.reg("b", Type::i32());
  Reg t = fb.reg("t", Type::i32());
  BlockId entry = fb.block("entry"), base = fb.block("base"), rec = fb.block("rec");
  fb.at(entry);
  fb.binary_imm(Op::Lt, c, n, 2, TypeKind::I32);
  fb.br(c, base, rec);
  fb.at(base);
  fb.ret(n);
  fb.at(rec);
  fb.binary_imm(Op::Sub, t, n, 1, TypeKind::I32);
  fb.call(a, "fib", {t});
  fb.binary_imm(Op::Sub, t, n, 2, TypeKind::I32);
  fb.call(b, "fib", {t});
  fb.binary(Op::Add, a, a, b, TypeKind::I32);
  fb.ret(a);
  Module m = finish_one(fb.finish());

  CHECK_EQ(run(m, "fib", {Value::of_i32(0)}).as_i32(), 0);
  CHECK_EQ(run(m, "fib", {Value::of_i32(1)}).as_i32(), 1);
  CHECK_EQ(run(m, "fib", {Value::of_i32(10)}).as_i32(), 55);
  CHECK_EQ(run(m, "fib", {Value::of_i32(20)}).as_i32(), 6765);
  Value v = run(m, "fib", {Value::of_i32(25)});
  CHECK(v.type == Type::i32());
  CHECK_EQ(v.as_i32(), 75025);
}

TEST(vm_sum_to) {
  FunctionBuilder fb("sum_to", Type::i32());
  Reg n = fb.param("n", Type::i32());
  Reg total = fb.reg("total", Type::i32());
  Reg i = fb.reg("i", Type::i32());
  Reg c = fb.reg("c", Type::bool_());
  BlockId entry = fb.block("entry"), loop = fb.block("loop"), body = fb.block("body"), exit = fb.block("exit");
  fb.at(entry);
  fb.const_i32(total, 0);
  fb.const_i32(i, 0);
  fb.jmp(loop);
  fb.at(loop);
  fb.binary(Op::Le, c, i, n, TypeKind::I32);
  fb.br(c, body, exit);
  fb.at(body);
  fb.binary(Op::Add, total, total, i, TypeKind::I32);
  fb.binary_imm(Op::Add, i, i, 1, TypeKind::I32);
  fb.jmp(loop);
  fb.at(exit);
  fb.ret(total);
  Module m = finish_one(fb.finish());

  CHECK_EQ(run(m, "sum_to", {Value::of_i32(100)}).as_i32(), 5050);
  CHECK_EQ(run(m, "sum_to", {Value::of_i32(0)}).as_i32(), 0);
  CHECK_EQ(run(m, "sum_to", {Value::of_i32(-5)}).as_i32(), 0);
}

TEST(vm_i64_loop) {
  Module m;
  {
    FunctionBuilder fb("fact", Type::i64());
    Reg n = fb.param("n", Type::i64());
    Reg acc = fb.reg("acc", Type::i64());
    Reg c = fb.reg("c", Type::bool_());
    BlockId entry = fb.block("entry"), loop = fb.block("loop"), body = fb.block("body"), done = fb.block("done");
    fb.at(entry);
    fb.const_i64(acc, 1);
    fb.jmp(loop);
    fb.at(loop);
    fb.binary_imm(Op::Le, c, n, 1, TypeKind::I64);
    fb.br(c, done, body);
    fb.at(body);
    fb.binary(Op::Mul, acc, acc, n, TypeKind::I64);
    fb.binary_imm(Op::Sub, n, n, 1, TypeKind::I64);
    fb.jmp(loop);
    fb.at(done);
    fb.ret(acc);
    m.functions.push_back(fb.finish());
  }
  {
    // sum of i*i for i in [0, n) with a large stride to exceed 32 bits
    FunctionBuilder fb("big", Type::i64());
    Reg n = fb.param("n", Type::i64());
    Reg i = fb.reg("i", Type::i64());
    Reg s = fb.reg("s", Type::i64());
    Reg sq = fb.reg("sq", Type::i64());
    Reg c = fb.reg("c", Type::bool_());
    BlockId entry = fb.block("entry"), loop = fb.block("loop"), body = fb.block("body"), done = fb.block("done");
    fb.at(entry);
    fb.jmp(loop);
    fb.at(loop);
    fb.binary(Op::Lt, c, i, n, TypeKind::I64);
    fb.br(c, body, done);
    fb.at(body);
    fb.binary(Op::Mul, sq, i, i, TypeKind::I64);
    fb.binary(Op::Add, s, s, sq, TypeKind::I64);
    fb.binary_imm(Op::Add, i, i, 1, TypeKind::I64);
    fb.jmp(loop);
    fb.at(done);
    fb.ret(s);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));
  CHECK_EQ(run(m, "fact", {Value::of_i64(20)}).as_i64(), 2432902008176640000LL);
  // registers start zeroed: %i and %s are never explicitly initialized
  CHECK_EQ(run(m, "big", {Value::of_i64(100000)}).as_i64(), 333328333350000LL);
}

TEST(vm_f64_arithmetic) {
  Module m;
  {
    FunctionBuilder fb("calc", Type::f64());
    Reg x = fb.param("x", Type::f64());
    Reg a = fb.reg("a", Type::f64());
    Reg b = fb.reg("b", Type::f64());
    fb.at(fb.block("entry"));
    fb.binary_imm_f64(Op::Mul, a, x, 4.0, TypeKind::F64);
    fb.binary_imm_f64(Op::Sub, a, a, 0.5, TypeKind::F64);
    fb.binary_imm_f64(Op::Div, a, a, 2.0, TypeKind::F64);
    fb.binary_imm_f64(Op::Rem, b, a, 1.0, TypeKind::F64);
    fb.binary(Op::Add, a, a, b, TypeKind::F64);
    fb.unary(Op::Neg, a, a, TypeKind::F64);
    fb.ret(a);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("cmp", Type::bool_());
    Reg x = fb.param("x", Type::f64());
    Reg y = fb.param("y", Type::f64());
    Reg lt = fb.reg("lt", Type::bool_());
    Reg eq = fb.reg("eq", Type::bool_());
    Reg r = fb.reg("r", Type::bool_());
    fb.at(fb.block("entry"));
    fb.binary(Op::Lt, lt, x, y, TypeKind::F64);
    fb.binary(Op::Eq, eq, x, y, TypeKind::F64);
    fb.binary(Op::Or, r, lt, eq, TypeKind::Bool);
    fb.ret(r);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("div0", Type::f64());
    Reg x = fb.param("x", Type::f64());
    fb.at(fb.block("entry"));
    fb.binary_imm_f64(Op::Div, x, x, 0.0, TypeKind::F64);
    fb.ret(x);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));
  // (1.5*4 - 0.5)/2 = 2.75; 2.75 % 1 = 0.75; 2.75 + 0.75 = 3.5; -3.5
  CHECK_EQ(run(m, "calc", {Value::of_f64(1.5)}).as_f64(), -3.5);
  CHECK(run(m, "cmp", {Value::of_f64(1.0), Value::of_f64(2.0)}).as_bool());
  CHECK(run(m, "cmp", {Value::of_f64(2.0), Value::of_f64(2.0)}).as_bool());
  CHECK(!run(m, "cmp", {Value::of_f64(3.0), Value::of_f64(2.0)}).as_bool());
  double nan = std::numeric_limits<double>::quiet_NaN();
  CHECK(!run(m, "cmp", {Value::of_f64(nan), Value::of_f64(nan)}).as_bool());
  CHECK(std::isinf(run(m, "div0", {Value::of_f64(1.0)}).as_f64()));
}

TEST(vm_conversions) {
  Module m;
  auto add_conv = [&](std::string name, Type from, Type to, Op op) {
    FunctionBuilder fb(std::move(name), to);
    Reg x = fb.param("x", from);
    Reg r = fb.reg("r", to);
    fb.at(fb.block("entry"));
    fb.unary(op, r, x);
    fb.ret(r);
    m.functions.push_back(fb.finish());
  };
  add_conv("f2i", Type::f64(), Type::i32(), Op::F64ToI32);
  add_conv("f2l", Type::f64(), Type::i64(), Op::F64ToI64);
  add_conv("i2l", Type::i32(), Type::i64(), Op::I32ToI64);
  add_conv("l2i", Type::i64(), Type::i32(), Op::I64ToI32);
  add_conv("i2f", Type::i32(), Type::f64(), Op::I32ToF64);
  add_conv("l2f", Type::i64(), Type::f64(), Op::I64ToF64);
  m = finish(std::move(m));

  auto f2i = [&](double d) { return run(m, "f2i", {Value::of_f64(d)}).as_i32(); };
  CHECK_EQ(f2i(3.9), 3);
  CHECK_EQ(f2i(-3.9), -3);
  CHECK_EQ(f2i(std::numeric_limits<double>::quiet_NaN()), 0);
  CHECK_EQ(f2i(1e20), std::numeric_limits<int32_t>::max());
  CHECK_EQ(f2i(-1e20), std::numeric_limits<int32_t>::min());
  CHECK_EQ(run(m, "f2l", {Value::of_f64(1e30)}).as_i64(), std::numeric_limits<int64_t>::max());
  CHECK_EQ(run(m, "f2l", {Value::of_f64(-12345678901.5)}).as_i64(), -12345678901LL);
  CHECK_EQ(run(m, "i2l", {Value::of_i32(-1)}).as_i64(), -1LL);
  CHECK_EQ(run(m, "l2i", {Value::of_i64(4294967297LL)}).as_i32(), 1);
  CHECK_EQ(run(m, "l2i", {Value::of_i64(-1)}).as_i32(), -1);
  CHECK_EQ(run(m, "i2f", {Value::of_i32(-7)}).as_f64(), -7.0);
  CHECK_EQ(run(m, "l2f", {Value::of_i64(1LL << 53)}).as_f64(), 9007199254740992.0);
}

TEST(vm_integer_semantics) {
  FunctionBuilder fb("ops32", Type::i32());
  Reg a = fb.param("a", Type::i32());
  Reg b = fb.param("b", Type::i32());
  Reg which = fb.param("which", Type::i32());
  Reg r = fb.reg("r", Type::i32());
  Reg c = fb.reg("c", Type::bool_());
  BlockId entry = fb.block("entry");
  BlockId add = fb.block("add"), n1 = fb.block("n1"), div = fb.block("div"), n2 = fb.block("n2");
  BlockId rem = fb.block("rem"), n3 = fb.block("n3"), shr = fb.block("shr"), n4 = fb.block("n4");
  BlockId ushr = fb.block("ushr"), n5 = fb.block("n5");
  auto case_arm = [&](BlockId cur, int32_t k, BlockId yes, BlockId no, Op op) {
    fb.at(cur);
    fb.binary_imm(Op::Eq, c, which, k, TypeKind::I32);
    fb.br(c, yes, no);
    fb.at(yes);
    fb.binary(op, r, a, b, TypeKind::I32);
    fb.ret(r);
  };
  case_arm(entry, 0, add, n1, Op::Add);
  case_arm(n1, 1, div, n2, Op::Div);
  case_arm(n2, 2, rem, n3, Op::Rem);
  case_arm(n3, 3, shr, n4, Op::Shr);
  case_arm(n4, 4, ushr, n5, Op::Ushr);
  fb.at(n5);
  fb.binary(Op::Shl, r, a, b, TypeKind::I32);
  fb.ret(r);
  Module m = finish_one(fb.finish());

  auto op = [&](int32_t av, int32_t bv, int32_t w) {
    return run(m, "ops32", {Value::of_i32(av), Value::of_i32(bv), Value::of_i32(w)}).as_i32();
  };
  constexpr int32_t kMin = std::numeric_limits<int32_t>::min();
  constexpr int32_t kMax = std::numeric_limits<int32_t>::max();
  CHECK_EQ(op(kMax, 1, 0), kMin);   // wrapping add
  CHECK_EQ(op(-7, 2, 1), -3);       // truncating division
  CHECK_EQ(op(-7, 2, 2), -1);       // remainder has the sign of the dividend
  CHECK_EQ(op(kMin, -1, 1), kMin);  // overflow wraps (JVM semantics)
  CHECK_EQ(op(kMin, -1, 2), 0);
  CHECK_EQ(op(-16, 2, 3), -4);      // arithmetic shift
  CHECK_EQ(op(-16, 28, 4), 15);     // logical shift
  CHECK_EQ(op(1, 33, 5), 2);        // shift amount masked to 5 bits

  Vm vm(m);
  auto res = vm.call("ops32", std::vector{Value::of_i32(1), Value::of_i32(0), Value::of_i32(1)});
  REQUIRE(!res.has_value());
  CHECK(res.error().find("division by zero") != std::string::npos);
  CHECK(res.error().find("at ops32 (block 'div')") != std::string::npos);
  // The VM is reusable after an error.
  auto ok = vm.call("ops32", std::vector{Value::of_i32(2), Value::of_i32(3), Value::of_i32(0)});
  REQUIRE(ok.has_value());
  CHECK_EQ(ok->as_i32(), 5);
}

TEST(vm_void_calls_and_bools) {
  Module m;
  {
    FunctionBuilder fb("nothing", Type::void_());
    fb.param("x", Type::i32());
    fb.at(fb.block("entry"));
    fb.ret();
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("main", Type::bool_());
    Reg x = fb.reg("x", Type::i32());
    Reg b = fb.reg("b", Type::bool_());
    Reg t = fb.reg("t", Type::bool_());
    Reg r = fb.reg("r", Type::ref());
    Reg isnull = fb.reg("isnull", Type::bool_());
    fb.at(fb.block("entry"));
    fb.const_i32(x, 3);
    fb.call(kNoReg, "nothing", {x});
    fb.const_bool(b, false);
    fb.unary(Op::Not, t, b);
    fb.binary_imm(Op::Xor, b, t, 1, TypeKind::Bool);
    fb.binary_imm(Op::Eq, b, b, 0, TypeKind::Bool);
    fb.const_null(r);
    fb.binary(Op::Eq, isnull, r, r, TypeKind::Ref);
    fb.binary(Op::And, b, b, isnull, TypeKind::Bool);
    fb.ret(b);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));
  CHECK(run(m, "main").as_bool());
}

TEST(vm_errors) {
  Module m;
  {
    FunctionBuilder fb("forever", Type::i32());
    Reg n = fb.param("n", Type::i32());
    fb.at(fb.block("entry"));
    fb.call(n, "forever", {n});
    fb.ret(n);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("arr", Type::i32());
    Reg n = fb.reg("n", Type::i32());
    Reg a = fb.reg("a", Type::ref_array(Type::i32()));
    fb.at(fb.block("entry"));
    fb.const_i32(n, -4);
    fb.unary(Op::ArrayNew, a, n, TypeKind::I32);
    fb.ret(n);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));

  Vm vm(m);
  vm.max_frames = 1000;
  auto r = vm.call("forever", std::vector{Value::of_i32(1)});
  REQUIRE(!r.has_value());
  CHECK(r.error().find("stack overflow") != std::string::npos);

  auto a = vm.call("arr", {});
  REQUIRE(!a.has_value());
  CHECK(a.error().find("negative array length -4\n  at arr (block 'entry')") != std::string::npos);

  auto bad = vm.call("forever", std::vector{Value::of_f64(1.0)});
  REQUIRE(!bad.has_value());
  CHECK(bad.error().find("argument 1 should be i32, got f64") != std::string::npos);
  CHECK(!vm.call("missing", {}).has_value());
}

TEST(vm_native_nullable_result) {
  Module m;
  m.functions.push_back(FunctionBuilder::make_extern("test.nonNull", {}, Type::ref_string()));
  m.functions.push_back(FunctionBuilder::make_extern("test.nullable", {}, Type::ref_string().or_null()));
  {
    FunctionBuilder fb("bad", Type::bool_());
    Reg s = fb.reg("s", Type::ref_string());
    Reg b = fb.reg("b", Type::bool_());
    fb.at(fb.block("entry"));
    fb.call(s, "test.nonNull", {});
    fb.const_bool(b, true);
    fb.ret(b);
    m.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("good", Type::bool_());
    Reg s = fb.reg("s", Type::ref_string().or_null());
    Reg n = fb.reg("n", Type::ref_string().or_null());
    Reg b = fb.reg("b", Type::bool_());
    fb.at(fb.block("entry"));
    fb.call(s, "test.nullable", {});
    fb.const_null(n);
    fb.binary(Op::Eq, b, s, n, TypeKind::Ref);
    fb.ret(b);
    m.functions.push_back(fb.finish());
  }
  m = finish(std::move(m));

  NativeFn ret_null = [](NativeContext&, std::span<const Value>) -> std::expected<Value, std::string> {
    return Value{Type::ref_string().or_null(), 0};
  };
  Vm vm(m);
  vm.register_native("test.nonNull", NativeEntry{{}, Type::ref_string(), ret_null});
  vm.register_native("test.nullable", NativeEntry{{}, Type::ref_string().or_null(), ret_null});
  auto bad = vm.call("bad", {});
  REQUIRE(!bad.has_value());
  CHECK(bad.error().find("null") != std::string::npos);
  auto good = vm.call("good", {});
  if (!good) std::println(stderr, "  {}", good.error());
  REQUIRE(good.has_value());
  CHECK(good->as_bool());
}

namespace {

Value alloc_bytes(Vm& vm, std::string_view bytes) {
  ArrayObject* arr = vm.heap().alloc_array(vm.types().u8_array_mt(), static_cast<uint32_t>(bytes.size()));
  REQUIRE(arr != nullptr);
  if (!bytes.empty()) std::memcpy(arr->data(), bytes.data(), bytes.size());
  return Value{Type::ref_array(Type::u8()), reinterpret_cast<uint64_t>(arr)};
}

std::string read_bytes(Value v) {
  auto* arr = static_cast<ArrayObject*>(reinterpret_cast<Object*>(v.bits));
  REQUIRE(arr != nullptr);
  return std::string(reinterpret_cast<const char*>(arr->data()), arr->length);
}

std::expected<Value, std::string> call_v(Vm& vm, std::string_view fn, std::vector<Value> args) {
  return vm.call(fn, args);
}

}  // namespace

TEST(vm_rt_file_and_env_natives) {
  Type u8_arr = Type::ref_array(Type::u8());
  Type u8_ro = Type::ref_array(Type::u8(), ArrayKind::ReadOnly);
  Type u8_null = u8_arr.or_null();

  Module m;
  m.functions.push_back(FunctionBuilder::make_extern("kit.rt.selfExePath", {}, u8_arr));
  m.functions.push_back(
      FunctionBuilder::make_extern("kit.rt.fileSize", {{"path", u8_ro}, {"len", Type::i32()}}, Type::i64()));
  m.functions.push_back(FunctionBuilder::make_extern(
      "kit.rt.readFileRange", {{"path", u8_ro}, {"len", Type::i32()}, {"off", Type::i64()}, {"n", Type::i32()}},
      u8_null));
  m.functions.push_back(FunctionBuilder::make_extern(
      "kit.rt.writeFileAtomic",
      {{"path", u8_ro}, {"plen", Type::i32()}, {"data", u8_ro}, {"dlen", Type::i32()}, {"mode", Type::i32()}},
      u8_null));
  m.functions.push_back(
      FunctionBuilder::make_extern("kit.rt.getEnv", {{"name", u8_ro}, {"len", Type::i32()}}, u8_null));
  m = finish(std::move(m));

  std::filesystem::path tmp_path =
      std::filesystem::temp_directory_path() / std::format("kit_vm_rt_test_{}.txt", ::getpid());
  std::filesystem::remove(tmp_path);

  for (bool stress : {false, true}) {
    Vm vm(m, HeapOptions{.stress = stress});
    HandleScope scope(vm.heap());

    auto exe = vm.call("kit.rt.selfExePath", {});
    REQUIRE(exe.has_value());
    std::string exe_str = read_bytes(*exe);
    CHECK(!exe_str.empty());

    Value path_v = alloc_bytes(vm, tmp_path.string());
    Handle<ArrayObject> path_h(vm.heap(), reinterpret_cast<ArrayObject*>(path_v.bits));
    Value data_v = alloc_bytes(vm, "hello world!");
    Handle<ArrayObject> data_h(vm.heap(), reinterpret_cast<ArrayObject*>(data_v.bits));

    auto wr = call_v(vm, "kit.rt.writeFileAtomic",
                     {Value{u8_arr, reinterpret_cast<uint64_t>(path_h.get())},
                      Value::of_i32(static_cast<int32_t>(tmp_path.string().size())),
                      Value{u8_arr, reinterpret_cast<uint64_t>(data_h.get())}, Value::of_i32(12), Value::of_i32(0644)});
    REQUIRE(wr.has_value());
    CHECK_EQ(wr->bits, 0u);

    auto sz = call_v(vm, "kit.rt.fileSize", {Value{u8_arr, reinterpret_cast<uint64_t>(path_h.get())},
                                             Value::of_i32(static_cast<int32_t>(tmp_path.string().size()))});
    REQUIRE(sz.has_value());
    CHECK_EQ(sz->as_i64(), 12);

    auto rd = call_v(vm, "kit.rt.readFileRange",
                     {Value{u8_arr, reinterpret_cast<uint64_t>(path_h.get())},
                      Value::of_i32(static_cast<int32_t>(tmp_path.string().size())), Value::of_i64(6),
                      Value::of_i32(5)});
    REQUIRE(rd.has_value());
    CHECK_EQ(read_bytes(*rd), "world");

    auto rd_eof = call_v(vm, "kit.rt.readFileRange",
                         {Value{u8_arr, reinterpret_cast<uint64_t>(path_h.get())},
                          Value::of_i32(static_cast<int32_t>(tmp_path.string().size())), Value::of_i64(6),
                          Value::of_i32(100)});
    REQUIRE(rd_eof.has_value());
    CHECK_EQ(rd_eof->bits, 0u);

    auto rd_neg = call_v(vm, "kit.rt.readFileRange",
                         {Value{u8_arr, reinterpret_cast<uint64_t>(path_h.get())},
                          Value::of_i32(static_cast<int32_t>(tmp_path.string().size())), Value::of_i64(-1),
                          Value::of_i32(1)});
    REQUIRE(rd_neg.has_value());
    CHECK_EQ(rd_neg->bits, 0u);

    std::string missing = (tmp_path.parent_path() / "kit_nonexistent_dir_phase0" / "file.txt").string();
    Value missing_v = alloc_bytes(vm, missing);
    Handle<ArrayObject> missing_h(vm.heap(), reinterpret_cast<ArrayObject*>(missing_v.bits));

    auto sz_miss = call_v(vm, "kit.rt.fileSize", {Value{u8_arr, reinterpret_cast<uint64_t>(missing_h.get())},
                                                  Value::of_i32(static_cast<int32_t>(missing.size()))});
    REQUIRE(sz_miss.has_value());
    CHECK_EQ(sz_miss->as_i64(), -1);

    auto wr_err = call_v(vm, "kit.rt.writeFileAtomic",
                         {Value{u8_arr, reinterpret_cast<uint64_t>(missing_h.get())},
                          Value::of_i32(static_cast<int32_t>(missing.size())),
                          Value{u8_arr, reinterpret_cast<uint64_t>(data_h.get())}, Value::of_i32(12),
                          Value::of_i32(0644)});
    REQUIRE(wr_err.has_value());
    CHECK(wr_err->bits != 0);
    CHECK(!read_bytes(*wr_err).empty());

    ::unsetenv("KIT_TEST_ENV_VAR_PHASE0");
    Value env_name_v = alloc_bytes(vm, "KIT_TEST_ENV_VAR_PHASE0");
    Handle<ArrayObject> env_name_h(vm.heap(), reinterpret_cast<ArrayObject*>(env_name_v.bits));
    auto env_unset = call_v(vm, "kit.rt.getEnv",
                            {Value{u8_arr, reinterpret_cast<uint64_t>(env_name_h.get())}, Value::of_i32(23)});
    REQUIRE(env_unset.has_value());
    CHECK_EQ(env_unset->bits, 0u);

    ::setenv("KIT_TEST_ENV_VAR_PHASE0", "phase0_val", 1);
    auto env_set = call_v(vm, "kit.rt.getEnv",
                          {Value{u8_arr, reinterpret_cast<uint64_t>(env_name_h.get())}, Value::of_i32(23)});
    REQUIRE(env_set.has_value());
    CHECK_EQ(read_bytes(*env_set), "phase0_val");
    ::unsetenv("KIT_TEST_ENV_VAR_PHASE0");
  }

  std::filesystem::remove(tmp_path);
}

TEST(vm_rt_precompile_run_image_and_run_test) {
  Type u8_arr = Type::ref_array(Type::u8());
  Type u8_ro = Type::ref_array(Type::u8(), ArrayKind::ReadOnly);
  Type u8_null = u8_arr.or_null();
  Type str_arr = Type::ref_array(Type::ref_string());

  Module inner;
  inner.functions.push_back(FunctionBuilder::make_extern("kit.rt.exit", {{"code", Type::i32()}}, Type::void_()));
  inner.functions.push_back(
      FunctionBuilder::make_extern("kit.rt.panic", {{"msg", u8_ro}, {"len", Type::i32()}}, Type::void_()));
  {
    FunctionBuilder fb("main", Type::void_());
    Reg args = fb.param("args", str_arr);
    Reg len = fb.reg("len", Type::i32());
    Reg eq = fb.reg("eq", Type::bool_());
    Reg code = fb.reg("code", Type::i32());
    BlockId entry = fb.block("entry"), two = fb.block("two"), other = fb.block("other");
    fb.at(entry);
    fb.unary(Op::ArrayLen, len, args);
    fb.binary_imm(Op::Eq, eq, len, 2, TypeKind::I32);
    fb.br(eq, two, other);
    fb.at(two);
    fb.const_i32(code, 42);
    fb.call(kNoReg, "kit.rt.exit", {code});
    fb.ret();
    fb.at(other);
    fb.const_i32(code, 1);
    fb.call(kNoReg, "kit.rt.exit", {code});
    fb.ret();
    inner.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("test_pass", Type::void_());
    fb.at(fb.block("entry"));
    fb.ret();
    inner.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("test_fail", Type::void_());
    Reg msg = fb.reg("msg", Type::ref_string());
    Reg bytes = fb.reg("bytes", u8_arr);
    Reg len = fb.reg("len", Type::i32());
    inner.functions.push_back(FunctionBuilder::make_extern("kit.rt.stringBytes", {{"s", Type::ref_string()}}, u8_arr));
    fb.at(fb.block("entry"));
    fb.const_str(msg, "boom");
    fb.call(bytes, "kit.rt.stringBytes", {msg});
    fb.const_i32(len, 4);
    fb.call(kNoReg, "kit.rt.panic", {bytes, len});
    fb.ret();
    inner.functions.push_back(fb.finish());
  }
  {
    FunctionBuilder fb("test_exit", Type::void_());
    Reg code = fb.reg("code", Type::i32());
    fb.at(fb.block("entry"));
    fb.const_i32(code, 7);
    fb.call(kNoReg, "kit.rt.exit", {code});
    fb.ret();
    inner.functions.push_back(fb.finish());
  }
  inner = finish(std::move(inner));
  std::vector<uint8_t> kimg_bytes = image::save(inner);

  Module outer;
  outer.functions.push_back(
      FunctionBuilder::make_extern("kit.rt.precompile", {{"kimg", u8_ro}, {"len", Type::i32()}}, u8_null));
  outer.functions.push_back(FunctionBuilder::make_extern(
      "kit.rt.runImage",
      {{"kimg", u8_ro},
       {"kimgLen", Type::i32()},
       {"entry", u8_ro},
       {"entryLen", Type::i32()},
       {"argsBuf", u8_ro},
       {"argsLen", Type::i32()},
       {"heapInit", Type::i64()},
       {"heapMax", Type::i64()},
       {"flags", Type::i32()},
       {"prog", u8_ro},
       {"progLen", Type::i32()}},
      Type::i32()));
  outer.functions.push_back(FunctionBuilder::make_extern(
      "kit.rt.runTest",
      {{"kimg", u8_ro}, {"kimgLen", Type::i32()}, {"testName", u8_ro}, {"testNameLen", Type::i32()}, {"gcStress", Type::bool_()}},
      u8_null));
  outer = finish(std::move(outer));

  Vm vm(outer, HeapOptions{.stress = true});
  HandleScope scope(vm.heap());

  std::string_view kimg_sv(reinterpret_cast<const char*>(kimg_bytes.data()), kimg_bytes.size());
  Value kimg_v = alloc_bytes(vm, kimg_sv);
  Handle<ArrayObject> kimg_h(vm.heap(), reinterpret_cast<ArrayObject*>(kimg_v.bits));

  auto pre = call_v(vm, "kit.rt.precompile",
                    {Value{u8_arr, reinterpret_cast<uint64_t>(kimg_h.get())},
                     Value::of_i32(static_cast<int32_t>(kimg_sv.size()))});
  REQUIRE(pre.has_value());
  CHECK(pre->bits != 0);
  CHECK(!read_bytes(*pre).empty());

  Value entry_v = alloc_bytes(vm, "main");
  Handle<ArrayObject> entry_h(vm.heap(), reinterpret_cast<ArrayObject*>(entry_v.bits));
  std::string args_str("arg1\0arg2\0", 10);
  Value args_v = alloc_bytes(vm, args_str);
  Handle<ArrayObject> args_h(vm.heap(), reinterpret_cast<ArrayObject*>(args_v.bits));
  Value prog_v = alloc_bytes(vm, "prog");
  Handle<ArrayObject> prog_h(vm.heap(), reinterpret_cast<ArrayObject*>(prog_v.bits));

  auto rc_two = call_v(vm, "kit.rt.runImage",
                       {Value{u8_arr, reinterpret_cast<uint64_t>(kimg_h.get())},
                        Value::of_i32(static_cast<int32_t>(kimg_sv.size())),
                        Value{u8_arr, reinterpret_cast<uint64_t>(entry_h.get())}, Value::of_i32(4),
                        Value{u8_arr, reinterpret_cast<uint64_t>(args_h.get())}, Value::of_i32(10),
                        Value::of_i64(0), Value::of_i64(0), Value::of_i32(1),
                        Value{u8_arr, reinterpret_cast<uint64_t>(prog_h.get())}, Value::of_i32(4)});
  REQUIRE(rc_two.has_value());
  CHECK_EQ(rc_two->as_i32(), 42);

  auto rc_zero = call_v(vm, "kit.rt.runImage",
                        {Value{u8_arr, reinterpret_cast<uint64_t>(kimg_h.get())},
                         Value::of_i32(static_cast<int32_t>(kimg_sv.size())),
                         Value{u8_arr, reinterpret_cast<uint64_t>(entry_h.get())}, Value::of_i32(0),
                         Value{u8_arr, reinterpret_cast<uint64_t>(args_h.get())}, Value::of_i32(0),
                         Value::of_i64(0), Value::of_i64(0), Value::of_i32(0),
                         Value{u8_arr, reinterpret_cast<uint64_t>(prog_h.get())}, Value::of_i32(4)});
  REQUIRE(rc_zero.has_value());
  CHECK_EQ(rc_zero->as_i32(), 1);

  Value pass_v = alloc_bytes(vm, "test_pass");
  Handle<ArrayObject> pass_h(vm.heap(), reinterpret_cast<ArrayObject*>(pass_v.bits));
  auto tp = call_v(vm, "kit.rt.runTest",
                   {Value{u8_arr, reinterpret_cast<uint64_t>(kimg_h.get())},
                    Value::of_i32(static_cast<int32_t>(kimg_sv.size())),
                    Value{u8_arr, reinterpret_cast<uint64_t>(pass_h.get())}, Value::of_i32(9),
                    Value::of_bool(true)});
  REQUIRE(tp.has_value());
  CHECK_EQ(tp->bits, 0u);

  Value fail_v = alloc_bytes(vm, "test_fail");
  Handle<ArrayObject> fail_h(vm.heap(), reinterpret_cast<ArrayObject*>(fail_v.bits));
  auto tf = call_v(vm, "kit.rt.runTest",
                   {Value{u8_arr, reinterpret_cast<uint64_t>(kimg_h.get())},
                    Value::of_i32(static_cast<int32_t>(kimg_sv.size())),
                    Value{u8_arr, reinterpret_cast<uint64_t>(fail_h.get())}, Value::of_i32(9),
                    Value::of_bool(true)});
  REQUIRE(tf.has_value());
  CHECK(tf->bits != 0);
  CHECK(read_bytes(*tf).find("boom") != std::string::npos);

  Value exit_v = alloc_bytes(vm, "test_exit");
  Handle<ArrayObject> exit_h(vm.heap(), reinterpret_cast<ArrayObject*>(exit_v.bits));
  auto te = call_v(vm, "kit.rt.runTest",
                   {Value{u8_arr, reinterpret_cast<uint64_t>(kimg_h.get())},
                    Value::of_i32(static_cast<int32_t>(kimg_sv.size())),
                    Value{u8_arr, reinterpret_cast<uint64_t>(exit_h.get())}, Value::of_i32(9),
                    Value::of_bool(false)});
  REQUIRE(te.has_value());
  CHECK(te->bits != 0);
  CHECK_EQ(read_bytes(*te), "called exitProcess(7)");
}
