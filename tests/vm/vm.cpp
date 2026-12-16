// VM tests: parse IR + run.

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <unistd.h>

#include "ir/parser.h"
#include "support/compile_helper.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;

namespace {

Module load_ir(std::string_view src) {
  auto m = parse_module(src, "vm.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  return std::move(*m);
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
  Module m = load_ir(R"(
fun fib(%n: i32): i32
  regs %c: bool, %a: i32, %b: i32, %t: i32
entry:
  %c = lt.i32 %n, 2
  br %c, base, rec
base:
  ret %n
rec:
  %t = sub.i32 %n, 1
  %a = call fib(%t)
  %t = sub.i32 %n, 2
  %b = call fib(%t)
  %a = add.i32 %a, %b
  ret %a
end
)");

  CHECK_EQ(run(m, "fib", {Value::of_i32(0)}).as_i32(), 0);
  CHECK_EQ(run(m, "fib", {Value::of_i32(1)}).as_i32(), 1);
  CHECK_EQ(run(m, "fib", {Value::of_i32(10)}).as_i32(), 55);
  CHECK_EQ(run(m, "fib", {Value::of_i32(20)}).as_i32(), 6765);
  Value v = run(m, "fib", {Value::of_i32(25)});
  CHECK(v.type == Type::i32());
  CHECK_EQ(v.as_i32(), 75025);
}

TEST(vm_sum_to) {
  Module m = load_ir(R"(
fun sum_to(%n: i32): i32
  regs %total: i32, %i: i32, %c: bool
entry:
  %total = const.i32 0
  %i = const.i32 0
  jmp loop
loop:
  %c = le.i32 %i, %n
  br %c, body, exit
body:
  %total = add.i32 %total, %i
  %i = add.i32 %i, 1
  jmp loop
exit:
  ret %total
end
)");

  CHECK_EQ(run(m, "sum_to", {Value::of_i32(100)}).as_i32(), 5050);
  CHECK_EQ(run(m, "sum_to", {Value::of_i32(0)}).as_i32(), 0);
  CHECK_EQ(run(m, "sum_to", {Value::of_i32(-5)}).as_i32(), 0);
}

TEST(vm_i64_loop) {
  Module m = load_ir(R"(
fun fact(%n: i64): i64
  regs %acc: i64, %c: bool
entry:
  %acc = const.i64 1
  jmp loop
loop:
  %c = le.i64 %n, 1
  br %c, done, body
body:
  %acc = mul.i64 %acc, %n
  %n = sub.i64 %n, 1
  jmp loop
done:
  ret %acc
end

fun big(%n: i64): i64
  regs %i: i64, %s: i64, %sq: i64, %c: bool
entry:
  jmp loop
loop:
  %c = lt.i64 %i, %n
  br %c, body, done
body:
  %sq = mul.i64 %i, %i
  %s = add.i64 %s, %sq
  %i = add.i64 %i, 1
  jmp loop
done:
  ret %s
end
)");
  CHECK_EQ(run(m, "fact", {Value::of_i64(20)}).as_i64(), 2432902008176640000LL);
  // registers start zeroed: %i and %s are never explicitly initialized
  CHECK_EQ(run(m, "big", {Value::of_i64(100000)}).as_i64(), 333328333350000LL);
}

TEST(vm_f64_arithmetic) {
  Module m = load_ir(R"(
fun calc(%x: f64): f64
  regs %a: f64, %b: f64
entry:
  %a = mul.f64 %x, 4.0
  %a = sub.f64 %a, 0.5
  %a = div.f64 %a, 2.0
  %b = rem.f64 %a, 1.0
  %a = add.f64 %a, %b
  %a = neg.f64 %a
  ret %a
end

fun cmp(%x: f64, %y: f64): bool
  regs %lt: bool, %eq: bool, %r: bool
entry:
  %lt = lt.f64 %x, %y
  %eq = eq.f64 %x, %y
  %r = or.bool %lt, %eq
  ret %r
end

fun div0(%x: f64): f64
entry:
  %x = div.f64 %x, 0.0
  ret %x
end
)");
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
  Module m = load_ir(R"(
fun f2i(%x: f64): i32
  regs %r: i32
entry:
  %r = f64.to.i32 %x
  ret %r
end
fun f2l(%x: f64): i64
  regs %r: i64
entry:
  %r = f64.to.i64 %x
  ret %r
end
fun i2l(%x: i32): i64
  regs %r: i64
entry:
  %r = i32.to.i64 %x
  ret %r
end
fun l2i(%x: i64): i32
  regs %r: i32
entry:
  %r = i64.to.i32 %x
  ret %r
end
fun i2f(%x: i32): f64
  regs %r: f64
entry:
  %r = i32.to.f64 %x
  ret %r
end
fun l2f(%x: i64): f64
  regs %r: f64
entry:
  %r = i64.to.f64 %x
  ret %r
end
)");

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
  Module m = load_ir(R"(
fun ops32(%a: i32, %b: i32, %which: i32): i32
  regs %r: i32, %c: bool
entry:
  %c = eq.i32 %which, 0
  br %c, add, n1
add:
  %r = add.i32 %a, %b
  ret %r
n1:
  %c = eq.i32 %which, 1
  br %c, div, n2
div:
  %r = div.i32 %a, %b
  ret %r
n2:
  %c = eq.i32 %which, 2
  br %c, rem, n3
rem:
  %r = rem.i32 %a, %b
  ret %r
n3:
  %c = eq.i32 %which, 3
  br %c, shr, n4
shr:
  %r = shr.i32 %a, %b
  ret %r
n4:
  %c = eq.i32 %which, 4
  br %c, ushr, n5
ushr:
  %r = ushr.i32 %a, %b
  ret %r
n5:
  %r = shl.i32 %a, %b
  ret %r
end
)");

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
  Module m = load_ir(R"(
fun nothing(%x: i32)
entry:
  ret
end
fun main(): bool
  regs %x: i32, %b: bool, %t: bool, %r: ref, %isnull: bool
entry:
  %x = const.i32 3
  call nothing(%x)
  %b = const.bool false
  %t = not %b
  %b = xor.bool %t, true
  %b = eq.bool %b, false
  %r = const.null
  %isnull = eq.ref %r, %r
  %b = and.bool %b, %isnull
  ret %b
end
)");
  CHECK(run(m, "main").as_bool());
}

TEST(vm_errors) {
  Module m = load_ir(R"(
fun forever(%n: i32): i32
entry:
  %n = call forever(%n)
  ret %n
end
fun arr(): i32
  regs %n: i32, %a: ref<Array<i32>>
entry:
  %n = const.i32 -4
  %a = array.new.i32 %n
  ret %n
end
)");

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
  Module m = load_ir(R"(
extern fun test.nonNull(): ref<String>
extern fun test.nullable(): ref<String?>
fun bad(): bool
  regs %s: ref<String>, %b: bool
entry:
  %s = call test.nonNull()
  %b = const.bool true
  ret %b
end
fun good(): bool
  regs %s: ref<String?>, %n: ref<String?>, %b: bool
entry:
  %s = call test.nullable()
  %n = const.null
  %b = eq.ref %s, %n
  ret %b
end
)");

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

  Module m = load_ir(R"(
extern fun kit.rt.selfExePath(): ref<Array<u8>>
extern fun kit.rt.fileSize(%path: ref<ReadOnlyArray<u8>>, %len: i32): i64
extern fun kit.rt.readFileRange(%path: ref<ReadOnlyArray<u8>>, %len: i32, %off: i64, %n: i32): ref<Array<u8>?>
extern fun kit.rt.writeFileAtomic(%path: ref<ReadOnlyArray<u8>>, %plen: i32, %data: ref<ReadOnlyArray<u8>>, %dlen: i32, %mode: i32): ref<Array<u8>?>
extern fun kit.rt.getEnv(%name: ref<ReadOnlyArray<u8>>, %len: i32): ref<Array<u8>?>
)");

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

  auto kimg_res = compile_kimg(std::array{SourceFile{"inner.k", R"(import kit.core.*; import kit.io.*;
fun main(args: Array<String>) {
  if (args.size == 2) exitProcess(42)
  exitProcess(1)
}
fun test_pass() {}
fun test_fail() { panic("boom") }
fun test_exit() { exitProcess(7) }
)"}});
  REQUIRE(kimg_res.has_value());
  std::vector<uint8_t> kimg_bytes = std::move(*kimg_res);

  Module outer = load_ir(R"(
extern fun kit.rt.precompile(%kimg: ref<ReadOnlyArray<u8>>, %len: i32): ref<Array<u8>?>
extern fun kit.rt.runImage(%kimg: ref<ReadOnlyArray<u8>>, %kimgLen: i32, %entry: ref<ReadOnlyArray<u8>>, %entryLen: i32, %argsBuf: ref<ReadOnlyArray<u8>>, %argsLen: i32, %heapInit: i64, %heapMax: i64, %flags: i32, %prog: ref<ReadOnlyArray<u8>>, %progLen: i32): i32
extern fun kit.rt.runTest(%kimg: ref<ReadOnlyArray<u8>>, %kimgLen: i32, %testName: ref<ReadOnlyArray<u8>>, %testNameLen: i32, %gcStress: bool): ref<Array<u8>?>
)");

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
