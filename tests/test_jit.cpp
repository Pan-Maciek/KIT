// Baseline JIT tests (docs/jit.md): what compiled code does (results, output,
// errors with their stack traces, exit codes), recorded in tests/expected/vm.

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

#include "generic_modules.h"
#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/verifier.h"
#include "jit/precompiled.h"
#include "jit/ssa.h"
#include "outcome.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;
using namespace kit::test;

namespace {

Module load(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  auto errs = verify(*m);
  for (const auto& e : errs) std::println(stderr, "  verify: {}", e);
  REQUIRE(errs.empty());
  return std::move(*m);
}

// Runs `fn` (`cfg.repeat` calls on one VM) and checks them against the record.
// Returns the first outcome.
Outcome same(const Module& m, std::string_view fn, std::vector<Value> args = {}, Cfg cfg = {}) {
  JitStats stats;
  std::vector<Outcome> all = run_all(m, fn, args, {}, cfg, &stats);
  check_record(record(fn, args, all));
  // (Unless the call failed before running anything, like an invalid instantiation of fn itself.)
  const bool ran = all[0].ok || all[0].error.find("\n  at ") != std::string::npos;
  if (ran && stats.compiled == 0) {
    std::println(stderr, "  {}: nothing was compiled", fn);
    CHECK(false);
  }
  return all[0];
}

constexpr std::string_view kArith = R"(
fun i32_ops(%x: i32, %y: i32)
  regs %u64: u64, %s64: i64
  regs %r: i32, %b: bool
entry:
  %r = add.i32 %x, %y
  print.i32 %r
  %r = sub.i32 %x, %y
  print.i32 %r
  %r = mul.i32 %x, %y
  print.i32 %r
  %r = and.i32 %x, %y
  print.i32 %r
  %r = or.i32 %x, %y
  print.i32 %r
  %r = xor.i32 %x, %y
  print.i32 %r
  %r = shl.i32 %x, %y
  print.i32 %r
  %r = shr.i32 %x, %y
  print.i32 %r
  %r = ushr.i32 %x, %y
  print.i32 %r
  %r = neg.i32 %x
  print.i32 %r
  %r = add.i32 %x, 2147483647
  print.i32 %r
  %r = mul.i32 %x, -3
  print.i32 %r
  %r = shl.i32 %x, 33
  print.i32 %r
  %r = shr.i32 %x, 33
  print.i32 %r
  %r = ushr.i32 %x, -1
  print.i32 %r
  %r = div.i32 %x, -1
  print.i32 %r
  %r = rem.i32 %x, -1
  print.i32 %r
  %r = div.i32 %x, 7
  print.i32 %r
  %r = rem.i32 %x, -7
  print.i32 %r
  %b = lt.i32 %x, %y
  print.bool %b
  %b = le.i32 %x, %y
  print.bool %b
  %b = gt.i32 %x, %y
  print.bool %b
  %b = ge.i32 %x, %y
  print.bool %b
  %b = eq.i32 %x, %y
  print.bool %b
  %b = ne.i32 %x, -2147483648
  print.bool %b
  %u64 = hash.i32 %x
  %s64 = u64.to.i64 %u64
  %r = i64.to.i32 %s64
  print.i32 %r
  ret
end

fun i32_div(%x: i32, %y: i32): i32
  regs %q: i32, %r: i32
entry:
  %q = div.i32 %x, %y
  %r = rem.i32 %x, %y
  print.i32 %r
  ret %q
end

fun i64_ops(%x: i64, %y: i64)
  regs %u64: u64, %s64: i64
  regs %r: i64, %b: bool, %h: i32, %i: i32
entry:
  %r = add.i64 %x, %y
  print.i64 %r
  %r = sub.i64 %x, %y
  print.i64 %r
  %r = mul.i64 %x, %y
  print.i64 %r
  %r = and.i64 %x, %y
  print.i64 %r
  %r = or.i64 %x, %y
  print.i64 %r
  %r = xor.i64 %x, %y
  print.i64 %r
  %r = shl.i64 %x, %y
  print.i64 %r
  %r = shr.i64 %x, %y
  print.i64 %r
  %r = ushr.i64 %x, %y
  print.i64 %r
  %r = neg.i64 %x
  print.i64 %r
  %r = add.i64 %x, 81985529216486895
  print.i64 %r
  %r = xor.i64 %x, -81985529216486895
  print.i64 %r
  %r = mul.i64 %x, 1000003
  print.i64 %r
  %r = shl.i64 %x, 65
  print.i64 %r
  %r = ushr.i64 %x, 127
  print.i64 %r
  %r = div.i64 %x, -1
  print.i64 %r
  %r = rem.i64 %x, -1
  print.i64 %r
  %r = div.i64 %x, 81985529216486895
  print.i64 %r
  %b = lt.i64 %x, %y
  print.bool %b
  %b = ge.i64 %x, 81985529216486895
  print.bool %b
  %b = ne.i64 %x, %y
  print.bool %b
  %u64 = hash.i64 %x
  %s64 = u64.to.i64 %u64
  %h = i64.to.i32 %s64
  print.i32 %h
  %i = i64.to.i32 %x
  print.i32 %i
  %r = i32.to.i64 %i
  print.i64 %r
  ret
end

fun i64_div(%x: i64, %y: i64): i64
  regs %q: i64, %r: i64
entry:
  %q = div.i64 %x, %y
  %r = rem.i64 %x, %y
  print.i64 %r
  ret %q
end

fun f64_ops(%x: f64, %y: f64)
  regs %u64: u64, %s64: i64
  regs %r: f64, %b: bool, %i: i32, %l: i64, %h: i32
entry:
  %r = add.f64 %x, %y
  print.f64 %r
  %r = sub.f64 %x, %y
  print.f64 %r
  %r = mul.f64 %x, %y
  print.f64 %r
  %r = div.f64 %x, %y
  print.f64 %r
  %r = rem.f64 %x, %y
  print.f64 %r
  %r = neg.f64 %x
  print.f64 %r
  %r = add.f64 %x, 1.5
  print.f64 %r
  %r = rem.f64 %x, -2.5
  print.f64 %r
  %b = eq.f64 %x, %y
  print.bool %b
  %b = ne.f64 %x, %y
  print.bool %b
  %b = lt.f64 %x, %y
  print.bool %b
  %b = le.f64 %x, %y
  print.bool %b
  %b = gt.f64 %x, %y
  print.bool %b
  %b = ge.f64 %x, %y
  print.bool %b
  %b = lt.f64 %x, nan
  print.bool %b
  %b = ne.f64 %x, nan
  print.bool %b
  %b = eq.f64 %x, %x
  print.bool %b
  %i = f64.to.i32 %x
  print.i32 %i
  %i = f64.to.i32 %y
  print.i32 %i
  %l = f64.to.i64 %x
  print.i64 %l
  %l = f64.to.i64 %y
  print.i64 %l
  %u64 = hash.f64 %x
  %s64 = u64.to.i64 %u64
  %h = i64.to.i32 %s64
  print.i32 %h
  %r = i32.to.f64 %i
  print.f64 %r
  %r = i64.to.f64 %l
  print.f64 %r
  ret
end

fun bool_ops(%x: bool, %y: bool)
  regs %u64: u64, %s64: i64
  regs %r: bool, %h: i32
entry:
  %r = not %x
  print.bool %r
  %r = and.bool %x, %y
  print.bool %r
  %r = or.bool %x, %y
  print.bool %r
  %r = xor.bool %x, %y
  print.bool %r
  %r = xor.bool %x, true
  print.bool %r
  %r = eq.bool %x, %y
  print.bool %r
  %r = ne.bool %x, %y
  print.bool %r
  %u64 = hash.bool %x
  %s64 = u64.to.i64 %u64
  %h = i64.to.i32 %s64
  print.i32 %h
  br %x, yes, no
yes:
  print.bool %x
  ret
no:
  print.bool %y
  ret
end

global gb: u8
global gz: bool
global gi: i32
global gl: i64
global gf: f64
global gs: ref<String?>

class U
  field b: u8
  field f: bool
  field i: i32
  field l: i64
  field d: f64
  field s: ref<String?>
end

; u8 storage truncates an i32 to its low 8 bits and loads zero-extend.
fun storage(%x: i32): i32
  regs %u: ref<U>, %a: ref<Array<u8>>, %r: i32, %n: i32, %t: bool, %l: i64, %d: f64, %s: ref<String?>, %sum: i32, %fa: ref<Array<f64>>, %la: ref<Array<i64>>, %ba: ref<Array<bool>>, %ia: ref<Array<i32>>, %sa: ref<Array<String?>>
entry:
  %u = new U
  field.store.u8 %u, U::b, %x
  %r = field.load.u8 %u, U::b
  print.i32 %r
  %n = const.i32 4
  %a = array.new.u8 %n
  array.store.u8 %a, 1, %x
  %r = array.load.u8 %a, 1
  print.i32 %r
  %r = array.load.u8 %a, 0
  print.i32 %r
  global.store.u8 gb, %x
  %r = global.load.u8 gb
  print.i32 %r
  %t = gt.i32 %x, 100
  field.store.bool %u, U::f, %t
  %t = field.load.bool %u, U::f
  print.bool %t
  global.store.bool gz, %t
  %t = global.load.bool gz
  print.bool %t
  %ba = array.new.bool %n
  array.store.bool %ba, %n, %t
  ret %r
end

fun storage2(%x: i32): i32
  regs %u: ref<U>, %r: i32, %n: i32, %l: i64, %d: f64, %s: ref<String?>, %fa: ref<Array<f64>>, %la: ref<Array<i64>>, %ia: ref<Array<i32>>, %sa: ref<Array<String?>>, %i: i32
entry:
  %u = new U
  %l = i32.to.i64 %x
  %l = mul.i64 %l, 3000000000
  field.store.i64 %u, U::l, %l
  %l = field.load.i64 %u, U::l
  print.i64 %l
  %d = i64.to.f64 %l
  field.store.f64 %u, U::d, %d
  %d = field.load.f64 %u, U::d
  print.f64 %d
  field.store.i32 %u, U::i, %x
  %r = field.load.i32 %u, U::i
  print.i32 %r
  %s = const.str "héllo"
  field.store.ref %u, U::s, %s
  %s = field.load.ref %u, U::s
  print.str %s
  %r = string.len %s
  print.i32 %r
  global.store.i32 gi, %x
  global.store.i64 gl, %l
  global.store.f64 gf, %d
  global.store.ref gs, %s
  %r = global.load.i32 gi
  print.i32 %r
  %l = global.load.i64 gl
  print.i64 %l
  %d = global.load.f64 gf
  print.f64 %d
  %s = global.load.ref gs
  print.str %s
  %n = const.i32 3
  %fa = array.new.f64 %n
  %la = array.new.i64 %n
  %ia = array.new.i32 %n
  %sa = array.new.ref %n
  %i = const.i32 2
  array.store.f64 %fa, %i, %d
  array.store.i64 %la, %i, %l
  array.store.i32 %ia, %i, %x
  array.store.ref %sa, %i, %s
  %d = array.load.f64 %fa, %i
  print.f64 %d
  %l = array.load.i64 %la, 2
  print.i64 %l
  %r = array.load.i32 %ia, %i
  print.i32 %r
  %s = array.load.ref %sa, %i
  print.str %s
  %s = array.load.ref %sa, 0
  print.str %s
  %r = array.len %sa
  ret %r
end
)";

}  // namespace

TEST(jit_i32) {
  Module m = load(kArith);
  constexpr int32_t kMin = std::numeric_limits<int32_t>::min(), kMax = std::numeric_limits<int32_t>::max();
  for (auto [x, y] : std::vector<std::pair<int32_t, int32_t>>{
           {kMax, 1}, {kMin, -1}, {-7, 2}, {7, -2}, {1, 33}, {-1, 63}, {-1, -1}, {5, 0}, {kMin, kMin}, {12345, 31}}) {
    same(m, "i32_ops", {Value::of_i32(x), Value::of_i32(y)});
    same(m, "i32_div", {Value::of_i32(x), Value::of_i32(y)});
  }
  Outcome o = same(m, "i32_div", {Value::of_i32(kMin), Value::of_i32(-1)});
  CHECK_EQ(o.value.as_i32(), kMin);
  CHECK_EQ(o.out, "0\n");
  o = same(m, "i32_div", {Value::of_i32(1), Value::of_i32(0)});
  CHECK_EQ(o.error, "division by zero\n  at i32_div (block 'entry')");
  o = same(m, "i32_ops", {Value::of_i32(1), Value::of_i32(33)});
  CHECK(o.out.starts_with("34\n-32\n33\n1\n33\n32\n2\n0\n0\n-1\n-2147483648\n-3\n2\n0\n0\n-1\n0\n0\n1\n"));
}

// Division, remainder and multiplication by constants are strength-reduced (shifts, magic numbers, lea).
// Every function is generated, run on edge values and random ones and compared with C++ arithmetic.
TEST(jit_const_arith) {
  const std::vector<int64_t> divs = {2,  3,   4,    5,     6,      7,       8,        9,         10,         11,
                                     12, 16,  25,   100,   125,    641,     1000,     1024,      65535,      65536,
                                     -2, -3,  -4,   -5,    -7,     -8,      -10,      -1024,     -1000000,   1000000007,
                                     (int64_t{1} << 30), -(int64_t{1} << 30), 2147483647, -2147483647, 1,     -1};
  const std::vector<int64_t> divs64 = {(int64_t{1} << 31), (int64_t{1} << 40), -(int64_t{1} << 40), 3000000000, -3000000000,
                                       (int64_t{1} << 62), -(int64_t{1} << 62), 1000000000000, 6700417, 9223372036854775807,
                                       -9223372036854775807, 641, 7};
  const std::vector<int64_t> divsu32 = {2147483648, 2147483649, 3000000000, 4000000000, 4294967295, 4294967294, 641, 7, 3};
  const std::vector<int64_t> muls = {0, 1, 2, 3, 4, 5, 8, 9, 16, 7, 10, -1, -2, -3, 1 << 30, 100000, 2147483647};
  const std::vector<int64_t> mul64 = {int64_t{1} << 40, int64_t{1} << 62, 3, 5, 9, 81985529216486895, -5};
  std::string src;
  struct Case { std::string name; char kind; int64_t c; bool wide; bool uns; };
  std::vector<Case> cases;
  auto add_fn = [&](const std::string& name, const std::string& ty, const std::string& op, int64_t c, bool uns, bool wide) {
    const std::string sty = wide ? "i64" : "i32", to = wide ? (uns ? "i64.to.u64" : "") : (uns ? "i32.to.u32" : ""),
                      from = wide ? (uns ? "u64.to.i64" : "") : (uns ? "u32.to.i32" : "");
    src += std::format("fun {}(%x: {}): {}\n  regs %u: {}, %r: {}, %o: {}\nentry:\n", name, sty, sty, ty, ty, sty);
    if (uns) src += std::format("  %u = {} %x\n", to);
    else src += "  %u = mov %x\n";
    src += std::format("  %r = {}.{} %u, {}\n", op, ty, uns ? (wide ? std::format("{}", static_cast<uint64_t>(c)) : std::format("{}", static_cast<uint32_t>(c))) : std::format("{}", c));
    if (uns) src += std::format("  %o = {} %r\n  ret %o\nend\n", from);
    else src += "  ret %r\nend\n";
  };
  int n = 0;
  auto gen = [&](const std::vector<int64_t>& ds, bool wide, bool uns) {
    for (int64_t c : ds)
      for (const char* op : {"div", "rem"}) {
        std::string name = std::format("f{}", n++);
        add_fn(name, wide ? (uns ? "u64" : "i64") : (uns ? "u32" : "i32"), op, c, uns, wide);
        cases.push_back({name, op[0], c, wide, uns});
      }
  };
  gen(divs, false, false);
  gen(divs, true, false);
  gen(divs64, true, false);
  gen(divs, false, true);  // negative divisors as unsigned: large values (-1 = 0xffffffff)
  gen(divsu32, false, true);
  gen(divs, true, true);
  gen({4611686018427387904, 3, 7, 10, 641, 1000000007, 1, -1, -3, std::numeric_limits<int64_t>::min()}, true, true);
  for (int64_t c : muls) {
    for (bool wide : {false, true}) {
      std::string name = std::format("f{}", n++);
      add_fn(name, wide ? "i64" : "i32", "mul", c, false, wide);
      cases.push_back({name, 'm', c, wide, false});
      name = std::format("f{}", n++);
      add_fn(name, wide ? "i64" : "i32", "add", c, false, wide);
      cases.push_back({name, 'a', c, wide, false});
      name = std::format("f{}", n++);
      add_fn(name, wide ? "i64" : "i32", "sub", c, false, wide);
      cases.push_back({name, 's', c, wide, false});
    }
  }
  for (int64_t c : mul64) {
    std::string name = std::format("f{}", n++);
    add_fn(name, "i64", "mul", c, false, true);
    cases.push_back({name, 'm', c, true, false});
    name = std::format("f{}", n++);
    add_fn(name, "i64", "add", c, false, true);
    cases.push_back({name, 'a', c, true, false});
  }
  Module m = load(src);
  Vm vm(m, {}, JitOptions{});
  std::vector<int64_t> xs = {0, 1, -1, 2, -2, 3, 7, -7, 100, -100, 1000, 65535, 65536, 2147483647, -2147483647,
                             -2147483647 - 1, 2147483648LL, 4294967295LL, 4294967296LL, 1234567890123LL,
                             std::numeric_limits<int64_t>::max(), std::numeric_limits<int64_t>::min(),
                             std::numeric_limits<int64_t>::min() + 1};
  uint64_t seed = 88172645463325252ull;
  for (int i = 0; i < 40; ++i) {
    seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17;
    xs.push_back(static_cast<int64_t>(seed >> (i % 40)));
    xs.push_back(-static_cast<int64_t>(seed >> (i % 50)));
  }
  int bad = 0;
  for (const Case& cs : cases) {
    for (int64_t x : xs) {
      auto r = vm.call(std::string_view(cs.name), std::vector<Value>{cs.wide ? Value::of_i64(x) : Value::of_i32(static_cast<int32_t>(x))});
      REQUIRE(r.has_value());
      const int64_t got = cs.wide ? r->as_i64() : r->as_i32();
      int64_t want;
      if (cs.wide) {
        const uint64_t ux = static_cast<uint64_t>(x), uc = static_cast<uint64_t>(cs.c);
        switch (cs.kind) {
          case 'm': want = static_cast<int64_t>(ux * uc); break;
          case 'a': want = static_cast<int64_t>(ux + uc); break;
          case 's': want = static_cast<int64_t>(ux - uc); break;
          case 'd':
            want = cs.uns ? static_cast<int64_t>(ux / uc)
                          : (cs.c == -1 ? static_cast<int64_t>(0 - ux) : x / cs.c);
            break;
          default:
            want = cs.uns ? static_cast<int64_t>(ux % uc) : (cs.c == -1 ? 0 : x % cs.c);
        }
      } else {
        const auto x32 = static_cast<int32_t>(x);
        const auto ux = static_cast<uint32_t>(x32), uc = static_cast<uint32_t>(cs.c);
        const auto sc = static_cast<int32_t>(uc);
        switch (cs.kind) {
          case 'm': want = static_cast<int32_t>(ux * uc); break;
          case 'a': want = static_cast<int32_t>(ux + uc); break;
          case 's': want = static_cast<int32_t>(ux - uc); break;
          case 'd':
            want = cs.uns ? static_cast<int32_t>(ux / uc) : (sc == -1 ? static_cast<int32_t>(0 - ux) : x32 / sc);
            break;
          default:
            want = cs.uns ? static_cast<int32_t>(ux % uc) : (sc == -1 ? 0 : x32 % sc);
        }
      }
      if (got != want && bad++ < 20)
        std::println(stderr, "  {} {} {} {}{}: x={} got {} want {}", cs.wide ? "i64" : "i32", cs.uns ? "u" : "s", cs.kind,
                     cs.c, "", x, got, want);
    }
  }
  CHECK_EQ(bad, 0);
}

TEST(jit_i64) {
  Module m = load(kArith);
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min(), kMax = std::numeric_limits<int64_t>::max();
  for (auto [x, y] : std::vector<std::pair<int64_t, int64_t>>{{kMax, 1},
                                                              {kMin, -1},
                                                              {-7, 2},
                                                              {1, 65},
                                                              {-1, 127},
                                                              {5, 0},
                                                              {81985529216486895, 81985529216486895},
                                                              {int64_t{1} << 40, -3}}) {
    same(m, "i64_ops", {Value::of_i64(x), Value::of_i64(y)});
    same(m, "i64_div", {Value::of_i64(x), Value::of_i64(y)});
  }
  CHECK_EQ(same(m, "i64_div", {Value::of_i64(kMin), Value::of_i64(-1)}).value.as_i64(), kMin);
}

TEST(jit_f64) {
  Module m = load(kArith);
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN(), kInf = std::numeric_limits<double>::infinity();
  for (auto [x, y] : std::vector<std::pair<double, double>>{{1.5, 2.25},
                                                            {kNan, 1},
                                                            {1, kNan},
                                                            {1e10, -1e10},
                                                            {-0.0, 0.0},
                                                            {2147483647.9, -2147483648.9},
                                                            {2147483648.0, -2147483649.0},
                                                            {kInf, -kInf},
                                                            {9.3e18, -9.3e18},
                                                            {-7.5, 7.5}}) {
    same(m, "f64_ops", {Value::of_f64(x), Value::of_f64(y)});
  }
  Outcome o = same(m, "f64_ops", {Value::of_f64(kNan), Value::of_f64(1e10)});
  // f64.to.i32 / f64.to.i64 of NaN are 0 and saturate.
  CHECK(o.out.find("\n0\n2147483647\n0\n10000000000\n") != std::string::npos);
}

TEST(jit_bool_and_storage) {
  Module m = load(kArith);
  for (bool x : {false, true})
    for (bool y : {false, true}) same(m, "bool_ops", {Value::of_bool(x), Value::of_bool(y)});
  Outcome o = same(m, "storage", {Value::of_i32(300)});
  CHECK_EQ(o.out, "44\n44\n0\n44\ntrue\ntrue\n");
  CHECK_EQ(o.error, "array index 4 out of bounds for length 4\n  at storage (block 'entry')");
  o = same(m, "storage", {Value::of_i32(-1)});
  CHECK(o.out.starts_with("255\n255\n0\n255\nfalse\n"));
  o = same(m, "storage2", {Value::of_i32(-7)});
  CHECK(o.ok);
  CHECK_EQ(o.value.as_i32(), 3);
  CHECK(o.out.starts_with("-21000000000\n-2.1e+10\n-7\nhéllo\n6\n"));
  CHECK(o.out.ends_with("héllo\nnull\n"));
  same(m, "storage2", {Value::of_i32(9)}, Cfg{.heap = HeapOptions{.initial_size = 4096, .stress = true}});
}

// hash.ref: stays with an object across collections, differs between objects,
// 0 for null; Any's hashCode, reached through call.t, is the same value.
TEST(jit_identity_hash) {
  Module m = load(R"(
class Any
  vmethod equals(ref<Any>): bool = Any.equals
  vmethod hashCode(): u64 = Any.hashCode
end

fun Any.equals(%a: ref<Any>, %b: ref<Any>): bool
  regs %r: bool
entry:
  %r = eq.ref %a, %b
  ret %r
end

fun Any.hashCode(%a: ref<Any>): u64
  regs %r: u64
entry:
  %r = hash.ref %a
  ret %r
end

class N extends Any
  field x: i32
  vmethod equals(ref<Any>): bool = Any.equals
  vmethod hashCode(): u64 = Any.hashCode
end

fun hash_of<T>(%v: T): i32
  regs %u64: u64, %s64: i64
  regs %h: i32
entry:
  %u64 = call.t Any::hashCode(%v)
  %s64 = u64.to.i64 %u64
  %h = i64.to.i32 %s64
  ret %h
end

fun identity(%n: i32): i32
  regs %u64: u64, %s64: i64
  regs %a: ref<N>, %b: ref<N>, %t: ref<N>, %z: ref<N?>
  regs %h1: i32, %h2: i32, %hb: i32, %hg: i32, %hz: i32, %i: i32, %r: i32, %c: bool
entry:
  %a = new N
  %b = new N
  %u64 = hash.ref %a
  %s64 = u64.to.i64 %u64
  %h1 = i64.to.i32 %s64
  %i = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = new N
  %i = add.i32 %i, 1
  jmp loop
done:
  %u64 = hash.ref %a
  %s64 = u64.to.i64 %u64
  %h2 = i64.to.i32 %s64
  %u64 = hash.ref %b
  %s64 = u64.to.i64 %u64
  %hb = i64.to.i32 %s64
  %hg = call hash_of<N>(%a)
  %z = const.null
  %u64 = hash.ref %z
  %s64 = u64.to.i64 %u64
  %hz = i64.to.i32 %s64
  %r = const.i32 0
  %c = eq.i32 %h1, %h2
  br %c, stable, distinct
stable:
  %r = add.i32 %r, 1
  jmp distinct
distinct:
  %c = ne.i32 %h1, %hb
  br %c, differs, generic
differs:
  %r = add.i32 %r, 10
  jmp generic
generic:
  %c = eq.i32 %h1, %hg
  br %c, agrees, null_case
agrees:
  %r = add.i32 %r, 100
  jmp null_case
null_case:
  %c = eq.i32 %hz, 0
  br %c, zero, finish
zero:
  %r = add.i32 %r, 1000
  jmp finish
finish:
  ret %r
end
)");
  Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  Outcome o = same(m, "identity", {Value::of_i32(500)}, stress);
  CHECK(o.ok);
  CHECK_EQ(o.value.as_i32(), 1111);
}

// Generic code: one compiled body per instantiation (ir-v2.md D1).
TEST(jit_generics) {
  Module m = load(test::kGenerics);
  CHECK_EQ(same(m, "sum_i32", {Value::of_i32(100)}).value.as_i32(), 4950);
  CHECK_EQ(same(m, "sum_f64", {Value::of_i32(10)}).value.as_f64(), 22.5);
  CHECK_EQ(same(m, "count_bools", {Value::of_i32(11)}).value.as_i32(), 6);
  CHECK_EQ(same(m, "sum_nodes", {Value::of_i32(50)}).value.as_i32(), 1225 + 100);
  CHECK_EQ(same(m, "nested", {Value::of_i32(10)}).value.as_i32(), 45 + 2);
  CHECK_EQ(same(m, "dispatch").value.as_i32(), 10 + 1100 + 1100 + 10000 + 10000 + 1);
  CHECK_EQ(same(m, "reified").value.as_i32(), 1 + 4 + 8 + 32 + 256 + 512 + 3000);
  CHECK_EQ(same(m, "bad_cast").error, "cannot cast Box<i32> to Box<f64>\n  at unbox (block 'entry')\n  at bad_cast (block 'entry')");
  CHECK_EQ(same(m, "defaults").out, "null\nnull\n");
  same(m, "opt_ok");
  CHECK(same(m, "opt_bad").error.starts_with("invalid instantiation Opt<i32>: field 'v'"));
  Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  same(m, "sum_nodes", {Value::of_i32(100)}, stress);
  same(m, "nested", {Value::of_i32(12)}, stress);
  same(m, "dispatch", {}, stress);

  // Several instantiations of one generic function are compiled separately.
  Vm vm(m);
  CHECK_EQ(vm.call("sum_i32", std::vector{Value::of_i32(10)})->as_i32(), 45);
  CHECK_EQ(vm.call("sum_f64", std::vector{Value::of_i32(4)})->as_f64(), 3.0);
  uint64_t before = vm.jit().stats().compiled;
  CHECK_EQ(vm.call("count_bools", std::vector{Value::of_i32(5)})->as_i32(), 3);
  CHECK(vm.jit().stats().compiled > before);  // Vec.push<bool> etc.
}

TEST(jit_eq_hash_t) {
  Module m = load(test::kEqHash);
  CHECK_EQ(same(m, "prims").value.as_i32(), 70001 + 300000 + 2000000 + 1231 + 7 * 10000000);
  CHECK_EQ(same(m, "refs").value.as_i32(), 155 + 8000 + 1);
}

namespace {

constexpr std::string_view kErrors = R"(
extern fun kit.rt.exit(%code: i32)

class Node
  field next: ref<Node?>
  field value: i32
end

class Other
end

fun level3(%n: ref<Node?>, %k: i32): i32
  regs %v: i32, %c: bool, %o: ref<Other?>, %a: ref<Array<i32>>, %x: ref<Node?>
entry:
  %c = eq.i32 %k, 0
  br %c, null_field, k1
k1:
  %c = eq.i32 %k, 1
  br %c, bounds, k2
k2:
  %c = eq.i32 %k, 2
  br %c, cast, k3
k3:
  %c = eq.i32 %k, 3
  br %c, neg, k4
k4:
  %c = eq.i32 %k, 4
  br %c, nonnull, k5
k5:
  %c = eq.i32 %k, 5
  br %c, store, fine
null_field:
  %v = field.load.i32 %n, Node::value
  ret %v
bounds:
  %v = const.i32 3
  %a = array.new.i32 %v
  %v = const.i32 -1
  %v = array.load.i32 %a, %v
  ret %v
cast:
  %o = new Other
  %x = cast %o, ref<Node?>
  ret %k
neg:
  %v = const.i32 -5
  %a = array.new.i32 %v
  ret %k
nonnull:
  %x = nonnull %n
  ret %k
store:
  field.store.ref %n, Node::next, %n
  ret %k
fine:
  ret %k
end

fun level2(%k: i32): i32
  regs %n: ref<Node?>, %v: i32
entry:
  %n = const.null
  %v = call level3(%n, %k)
  ret %v
end

fun level1(%k: i32): i32
  regs %v: i32
entry:
  %v = call level2(%k)
  %v = add.i32 %v, 1
  ret %v
end

fun recurse(%n: i32): i32
  regs %m: i32
entry:
  %m = add.i32 %n, 1
  %m = call recurse(%m)
  ret %m
end

class Big
  field a: ref<Big?>
  field pad1: i64
  field pad2: i64
  field pad3: i64
end

fun hog(%n: i32): i32
  regs %b: ref<Big?>, %p: ref<Big?>, %i: i32, %c: bool
entry:
  %i = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %p = mov %b
  %b = new Big
  field.store.ref %b, Big::a, %p
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %i
end

; Process.exit from deep inside compiled code.
fun deep_exit(%n: i32): i32
  regs %c: bool, %m: i32
entry:
  print.i32 %n
  %c = eq.i32 %n, 0
  br %c, out, down
out:
  %m = const.i32 7
  call kit.rt.exit(%m)
  print.i32 %m
  ret %n
down:
  %m = sub.i32 %n, 1
  %m = call deep_exit(%m)
  print.i32 %m
  ret %m
end
)";

}  // namespace

TEST(jit_errors_and_traces) {
  Module m = load(kErrors);
  const char* trace = "\n  at level3 (block '{}')\n  at level2 (block 'entry')\n  at level1 (block 'entry')";
  auto expect = [&](int k, std::string_view msg, std::string_view block) {
    Outcome o = same(m, "level1", {Value::of_i32(k)});
    CHECK_EQ(o.error, std::string(msg) + std::vformat(trace, std::make_format_args(block)));
  };
  expect(0, "null reference in 'field.load.i32'", "null_field");
  expect(1, "array index -1 out of bounds for length 3", "bounds");
  expect(2, "cannot cast Other to Node", "cast");
  expect(3, "negative array length -5", "neg");
  expect(4, "null reference in 'nonnull'", "nonnull");
  expect(5, "null reference in 'field.store.ref'", "store");
  CHECK_EQ(same(m, "level1", {Value::of_i32(9)}).value.as_i32(), 10);

  Outcome o = same(m, "recurse", {Value::of_i32(0)}, Cfg{.max_frames = 1000, .repeat = 2});
  CHECK(o.error.starts_with("stack overflow (more than 1000 frames)\n  at recurse (block 'entry')\n"));
  CHECK_EQ(std::count(o.error.begin(), o.error.end(), '\n'), 1000);

  // The default depth limit: 100 000 compiled frames on the native stack.
  o = same(m, "recurse", {Value::of_i32(0)}, Cfg{.repeat = 2});
  CHECK(o.error.starts_with("stack overflow (more than 100000 frames)\n  at recurse (block 'entry')\n"));

  o = same(m, "hog", {Value::of_i32(1'000'000)}, Cfg{.heap = HeapOptions{.initial_size = 4096, .max_size = 1 << 16}, .repeat = 2});
  CHECK_EQ(o.error, "out of memory (live data exceeds the heap limit of 65536 bytes)\n  at hog (block 'body')");
}

TEST(jit_process_exit) {
  Module m = load(kErrors);
  Outcome o = same(m, "deep_exit", {Value::of_i32(5)}, Cfg{.repeat = 1});
  CHECK(o.ok);
  CHECK(o.exit == 7);
  CHECK_EQ(o.out, "5\n4\n3\n2\n1\n0\n");
  // The exit code stays set; later calls that do not exit still run normally.
  {
    Vm vm(m);
    std::string out;
    vm.capture_output = &out;
    CHECK(vm.call("deep_exit", std::vector{Value::of_i32(2)}).has_value());
    CHECK(vm.exit_code() == 7);
    for (int i = 0; i < 3; ++i) CHECK_EQ(vm.call("level1", std::vector{Value::of_i32(9)})->as_i32(), 10);
    CHECK_EQ(out, "2\n1\n0\n");
  }
}

namespace {

constexpr std::string_view kDeep = R"(
class Node
  field next: ref<Node?>
  field value: i32
end

; Builds a list of n nodes recursively; every frame holds refs across the
; recursive call (and allocates after it), so every collection must update
; slots in many compiled frames.
fun build(%n: i32): ref<Node?>
  regs %keep: ref<Node>, %rest: ref<Node?>, %node: ref<Node>, %c: bool, %m: i32, %v: i32
entry:
  %c = eq.i32 %n, 0
  br %c, empty, more
empty:
  %rest = const.null
  ret %rest
more:
  %keep = new Node
  field.store.i32 %keep, Node::value, %n
  %m = sub.i32 %n, 1
  %rest = call build(%m)
  %node = new Node
  %v = field.load.i32 %keep, Node::value
  field.store.i32 %node, Node::value, %v
  field.store.ref %node, Node::next, %rest
  ret %node
end

fun sum(%n: i32): i32
  regs %l: ref<Node?>, %s: i32, %v: i32, %c: bool, %z: ref<Node?>
entry:
  %z = const.null
  %l = call build(%n)
  %s = const.i32 0
  jmp loop
loop:
  %c = eq.ref %l, %z
  br %c, done, body
body:
  %v = field.load.i32 %l, Node::value
  %s = add.i32 %s, %v
  %l = field.load.ref %l, Node::next
  jmp loop
done:
  ret %s
end
)";

}  // namespace

TEST(jit_deep_recursion_gc) {
  Module m = load(kDeep);
  // (Not under KIT_GC_STRESS: collecting at each allocation is quadratic in the depth.)
  CHECK_EQ(same(m, "sum", {Value::of_i32(3000)}, Cfg{.heap = HeapOptions{.stress_from_env = false}, .repeat = 2})
               .value.as_i32(),
           3000 * 3001 / 2);
  Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  CHECK_EQ(same(m, "sum", {Value::of_i32(400)}, stress).value.as_i32(), 400 * 401 / 2);
  // Deep: 50 000 compiled frames on the native stack, small heap (many collections).
  Vm vm(m, HeapOptions{.initial_size = 4096, .stress_from_env = false});
  CHECK_EQ(vm.call("sum", std::vector{Value::of_i32(50'000)})->as_i32(), 1250025000);
  CHECK(vm.heap().stats().collections > 10);
}

namespace {

constexpr std::string_view kMutual = R"(
class Node
  field value: i32
end

; a and b call each other; b keeps a ref across the call.
fun a(%n: i32, %fail: bool): i32
  regs %c: bool, %m: i32, %x: ref<Node?>
entry:
  %c = eq.i32 %n, 0
  br %c, bottom, down
bottom:
  br %fail, crash, zero
crash:
  %x = const.null
  %m = field.load.i32 %x, Node::value
  ret %m
zero:
  %m = const.i32 0
  ret %m
down:
  %m = call b(%n, %fail)
  %m = add.i32 %m, %n
  ret %m
end

fun b(%n: i32, %fail: bool): i32
  regs %m: i32, %keep: ref<Node>
entry:
  %keep = new Node
  field.store.i32 %keep, Node::value, %n
  %m = sub.i32 %n, 1
  %m = call a(%m, %fail)
  %n = field.load.i32 %keep, Node::value
  %m = add.i32 %m, %n
  ret %m
end

fun crash_b(%n: i32): i32
  regs %m: i32, %t: bool
entry:
  %t = const.bool true
  %m = call b(%n, %t)
  ret %m
end
)";

}  // namespace

TEST(jit_errors_unwind_frames) {
  Module m = load(kMutual);
  std::vector<Value> deep{Value::of_i32(30), Value::of_bool(false)};
  std::vector<Value> crash{Value::of_i32(30), Value::of_bool(true)};
  Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  for (const Cfg& cfg : {Cfg{}, stress}) {
    CHECK_EQ(same(m, "a", deep, cfg).as_i32(), 930);
    CHECK(same(m, "a", crash, cfg).error.starts_with(
        "null reference in 'field.load.i32'\n  at a (block 'crash')\n  at b (block 'entry')\n  at a (block 'down')\n"));
    CHECK(!same(m, "crash_b", {Value::of_i32(5)}, cfg).ok);
  }
  // The task stacks are empty again after errors at every depth.
  Vm vm(m);
  for (int i = 0; i < 3; ++i) {
    CHECK(!vm.call("a", crash).has_value());
    CHECK_EQ(vm.call("a", deep)->as_i32(), 930);
  }
}

// A native that re-enters the VM (host call() from inside compiled code).
TEST(jit_native_reentry) {
  Module m = load(R"(
extern fun test.callback(%x: i32): i32

fun inner(%x: i32): i32
  regs %r: i32, %c: bool
entry:
  %c = lt.i32 %x, 0
  br %c, bad, good
bad:
  %r = div.i32 %x, 0
  ret %r
good:
  %r = mul.i32 %x, 2
  ret %r
end

fun outer(%x: i32): i32
  regs %r: i32
entry:
  %r = call test.callback(%x)
  %r = add.i32 %r, 1
  ret %r
end
)");
  auto callback = [](NativeContext& ctx, std::span<const Value> args) -> std::expected<Value, std::string> {
    auto r = ctx.vm.call("inner", std::vector{args[0]});
    if (!r) return std::unexpected("callback failed: " + r.error());
    return *r;
  };
  {
    Vm vm(m);
    vm.register_native("test.callback", NativeEntry{{Type::i32()}, Type::i32(), callback});
    CHECK_EQ(vm.call("outer", std::vector{Value::of_i32(20)})->as_i32(), 41);
    auto e = vm.call("outer", std::vector{Value::of_i32(-1)});
    REQUIRE(!e.has_value());
    CHECK_EQ(e.error(), "callback failed: division by zero\n  at inner (block 'bad')\n  at outer (block 'entry')");
    CHECK_EQ(vm.call("outer", std::vector{Value::of_i32(1)})->as_i32(), 3);
  }
}

namespace {

constexpr std::string_view kLoops = R"(
class Any
  vmethod equals(ref<Any>): bool = Any.equals
  vmethod hashCode(): u64 = Any.hashCode
end

fun Any.equals(%a: ref<Any>, %b: ref<Any>): bool
  regs %r: bool
entry:
  %r = eq.ref %a, %b
  ret %r
end

fun Any.hashCode(%a: ref<Any>): u64
  regs %r: u64
entry:
  %r = hash.ref %a
  ret %r
end

extern fun kit.rt.exit(%code: i32)

class Node
  field next: ref<Node?>
  field v: i32
end

fun hot_loop(%n: i32): i32
  regs %i: i32, %s: i32, %c: bool
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %s = add.i32 %s, %i
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %s
end

fun call_hot_loop(%n: i32): i32
  regs %r: i32
entry:
  %r = call hot_loop(%n)
  %r = add.i32 %r, 7
  ret %r
end

fun leaf_warm(%x: i32): i32
  regs %r: i32
entry:
  %r = mul.i32 %x, 3
  ret %r
end

; mode: 0 = normal, 1 = fault in self, 2 = fault in leaf, 3 = exit
fun loop_calls(%n: i32, %mode: i32): i32
  regs %i: i32, %s: i32, %t: i32, %c: bool, %z: ref<Node?>
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = call leaf_warm(%i)
  %s = add.i32 %s, %t
  %i = add.i32 %i, 1
  %c = eq.i32 %i, 60
  br %c, trigger, loop
trigger:
  %c = eq.i32 %mode, 1
  br %c, fault_self, check2
check2:
  %c = eq.i32 %mode, 2
  br %c, fault_div, check3
check3:
  %c = eq.i32 %mode, 3
  br %c, do_exit, loop
fault_self:
  %t = field.load.i32 %z, Node::v
  ret %t
fault_div:
  %t = div.i32 %s, 0
  ret %t
do_exit:
  %t = const.i32 42
  call kit.rt.exit(%t)
  ret %s
done:
  ret %s
end

fun outer_loop(%n: i32, %mode: i32): i32
  regs %c: bool, %r: i32
entry:
  %c = eq.i32 %n, 0
  br %c, fast, go
fast:
  %r = const.i32 0
  ret %r
go:
  %r = call loop_calls(%n, %mode)
  %r = add.i32 %r, 11
  ret %r
end

fun alloc_loop(%n: i32): i32
  regs %head: ref<Node?>, %cur: ref<Node>, %i: i32, %s: i32, %v: i32, %c: bool, %z: ref<Node?>
entry:
  %i = const.i32 0
  jmp build
build:
  %c = lt.i32 %i, %n
  br %c, build_body, sum_init
build_body:
  %cur = new Node
  field.store.i32 %cur, Node::v, %i
  field.store.ref %cur, Node::next, %head
  %head = mov %cur
  %i = add.i32 %i, 1
  jmp build
sum_init:
  %s = const.i32 0
  jmp sum_loop
sum_loop:
  %c = eq.ref %head, %z
  br %c, done, sum_body
sum_body:
  %v = field.load.i32 %head, Node::v
  %s = add.i32 %s, %v
  %head = field.load.ref %head, Node::next
  jmp sum_loop
done:
  ret %s
end

fun gen_loop<T>(%n: i32, %a: T, %b: T): i32
  regs %i: i32, %acc: i32, %c: bool, %eq: bool
entry:
  %i = const.i32 0
  %acc = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %eq = call.t Any::equals(%a, %b)
  br %eq, hit, next
hit:
  %acc = add.i32 %acc, %i
  jmp next
next:
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %acc
end

fun call_gen_loop(%n: i32): i32
  regs %x: i32, %y: i32, %r: i32
entry:
  %x = const.i32 5
  %y = const.i32 5
  %r = call gen_loop<i32>(%n, %x, %y)
  ret %r
end
)";

}  // namespace

TEST(jit_loops) {
  Module m = load(kLoops);
  CHECK_EQ(same(m, "hot_loop", {Value::of_i32(200)}).as_i32(), 19900);
  CHECK_EQ(same(m, "call_hot_loop", {Value::of_i32(200)}).as_i32(), 19907);
  // Normal return, errors and Process.exit out of a loop with calls.
  for (int mode : {0, 1, 2, 3}) same(m, "outer_loop", {Value::of_i32(100), Value::of_i32(mode)});
  CHECK_EQ(same(m, "alloc_loop", {Value::of_i32(600)}, Cfg{.heap = HeapOptions{.initial_size = 4096}}).as_i32(), 179700);
  same(m, "alloc_loop", {Value::of_i32(80)}, Cfg{.heap = HeapOptions{.initial_size = 4096, .stress = true}});
  CHECK_EQ(same(m, "call_gen_loop", {Value::of_i32(100)}).as_i32(), 4950);
}

namespace {

constexpr std::string_view kInlineAlloc = R"(
class C16
end

class C24
  field a: i32
end

class C32
  field a: i64
  field b: i64
end

class C48
  field a: i64
  field b: i64
  field c: i64
  field d: i64
end

class C64
  field a: i64
  field b: i64
  field c: i64
  field d: i64
  field e: i64
  field f: i64
end

class C160
  field f0: i64
  field f1: i64
  field f2: i64
  field f3: i64
  field f4: i64
  field f5: i64
  field f6: i64
  field f7: i64
  field f8: i64
  field f9: i64
  field f10: i64
  field f11: i64
  field f12: i64
  field f13: i64
  field f14: i64
  field f15: i64
  field f16: i64
  field f17: i64
end

fun alloc_all(%n: i32): i64
  regs %i: i32, %c: bool, %tb: bool, %sum: i64, %x16: ref<C16>, %x24: ref<C24>, %x32: ref<C32>, %x48: ref<C48>, %x64: ref<C64>, %x160: ref<C160>, %au8: ref<Array<u8>>, %ab: ref<Array<bool>>, %ai32: ref<Array<i32>>, %ai64: ref<Array<i64>>, %af64: ref<Array<f64>>, %aref: ref<Array<C16?>>, %big: ref<Array<i64>>, %t32: i32, %t64: i64, %len: i32
entry:
  %i = const.i32 0
  %sum = const.i64 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %x16 = new C16
  %x24 = new C24
  %t32 = field.load.i32 %x24, C24::a
  %t64 = i32.to.i64 %t32
  %sum = add.i64 %sum, %t64
  %x32 = new C32
  %t64 = field.load.i64 %x32, C32::b
  %sum = add.i64 %sum, %t64
  %x48 = new C48
  %t64 = field.load.i64 %x48, C48::d
  %sum = add.i64 %sum, %t64
  %x64 = new C64
  %t64 = field.load.i64 %x64, C64::f
  %sum = add.i64 %sum, %t64
  %x160 = new C160
  %t64 = field.load.i64 %x160, C160::f17
  %sum = add.i64 %sum, %t64

  %len = const.i32 0
  %au8 = array.new.u8 %len
  %len = const.i32 5
  %au8 = array.new.u8 %len
  %t32 = array.load.u8 %au8, 4
  %t64 = i32.to.i64 %t32
  %sum = add.i64 %sum, %t64
  %len = const.i32 1
  %ab = array.new.bool %len
  %tb = array.load.bool %ab, 0
  br %tb, bad_zero, zero_ok
bad_zero:
  %sum = add.i64 %sum, 999
  jmp zero_ok
zero_ok:
  %len = const.i32 7
  %ai32 = array.new.i32 %len
  %t32 = array.load.i32 %ai32, 6
  %t64 = i32.to.i64 %t32
  %sum = add.i64 %sum, %t64
  %len = const.i32 64
  %ai64 = array.new.i64 %len
  %t64 = array.load.i64 %ai64, 63
  %sum = add.i64 %sum, %t64
  %af64 = array.new.f64 %len
  %t64 = array.load.i64 %ai64, 0
  %sum = add.i64 %sum, %t64
  %aref = array.new.ref %len
  %len = const.i32 1024
  %big = array.new.i64 %len
  %t64 = array.load.i64 %big, 1023
  %sum = add.i64 %sum, %t64
  %sum = add.i64 %sum, 1
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %sum
end

fun neg_array(%len: i32): i32
  regs %x: i32, %a: ref<Array<i32>>
entry:
  %x = sub.i32 %len, 10
  %a = array.new.i32 %x
  %x = array.len %a
  ret %x
end

fun oom_array(%len: i32): i32
  regs %a: ref<Array<i64>>, %x: i32
entry:
  %a = array.new.i64 %len
  %x = array.len %a
  ret %x
end
)";

}  // namespace

TEST(jit_inline_alloc_and_stats) {
  Module m = load(kInlineAlloc);
  for (bool stress : {false, true}) {
    HeapOptions heap{.initial_size = 4096, .stress = stress};
    Vm vm(m, heap);
    int n = stress ? 4 : 30;
    auto r = vm.call("alloc_all", std::vector{Value::of_i32(n)});
    REQUIRE(r.has_value());
    CHECK_EQ(r->as_i64(), n);
    // Inline allocation counts like the allocator's own: 14 objects a round.
    const HeapStats stats = vm.heap().stats();
    CHECK_EQ(stats.objects_allocated, 14u * static_cast<uint64_t>(n));
    CHECK_EQ(stats.bytes_allocated, 10312u * static_cast<uint64_t>(n));
  }
  CHECK_EQ(same(m, "neg_array", {Value::of_i32(3)}).error,
           "negative array length -7\n  at neg_array (block 'entry')");
  Cfg small_oom{.heap = HeapOptions{.initial_size = 4096, .max_size = 16384}, .repeat = 2};
  Outcome oom = same(m, "oom_array", {Value::of_i32(4096)}, small_oom);
  CHECK(oom.error.starts_with("out of memory"));
}

namespace {

constexpr std::string_view kInlineDispatch = R"(
interface I1
  vmethod m1(): i32
end

interface I2
  vmethod m2(i32): i32
end

interface I3
  vmethod m3(): i32
end

interface I4 extends I1
  vmethod m4(): i32
end

interface IGet<T>
  vmethod get(): T
end

class Other
end

class Base
  vmethod f(): i32 = Base.f
end

class Sub1 extends Base
  vmethod f(): i32 = Sub1.f
end

class Sub2 extends Base
  vmethod f(): i32 = Sub2.f
end

class Sub3 extends Sub2
  vmethod f(): i32 = Sub3.f
end

class Impl
  field v: i32
  iface I1 = [Impl.m1]
  iface I2 = [Impl.m2]
  iface I3 = [Impl.m3]
  iface I4 = [Impl.m4]
  iface IGet<i32> = [Impl.get]
end

fun Base.f(%this: ref<Base>): i32
  regs %r: i32
entry:
  %r = const.i32 1
  ret %r
end

fun Sub1.f(%this: ref<Sub1>): i32
  regs %r: i32
entry:
  %r = const.i32 10
  ret %r
end

fun Sub2.f(%this: ref<Sub2>): i32
  regs %r: i32
entry:
  %r = const.i32 100
  ret %r
end

fun Sub3.f(%this: ref<Sub3>): i32
  regs %r: i32
entry:
  %r = const.i32 1000
  ret %r
end

fun Impl.m1(%this: ref<Impl>): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Impl::v
  ret %r
end

fun Impl.m2(%this: ref<Impl>, %x: i32): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Impl::v
  %r = add.i32 %r, %x
  ret %r
end

fun Impl.m3(%this: ref<Impl>): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Impl::v
  %r = mul.i32 %r, 2
  ret %r
end

fun Impl.m4(%this: ref<Impl>): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Impl::v
  %r = add.i32 %r, 50
  ret %r
end

fun Impl.get(%this: ref<Impl>): i32
  regs %r: i32
entry:
  %r = field.load.i32 %this, Impl::v
  %r = add.i32 %r, 7
  ret %r
end

fun poly_virt(): i32
  regs %arr: ref<Array<Base?>>, %s0: ref<Base>, %s1: ref<Sub1>, %s2: ref<Sub2>, %s3: ref<Sub3>, %cur: ref<Base?>, %n: i32, %i: i32, %sum: i32, %t: i32, %c: bool
entry:
  %n = const.i32 4
  %arr = array.new.ref %n
  %s0 = new Base
  %s1 = new Sub1
  %s2 = new Sub2
  %s3 = new Sub3
  array.store.ref %arr, 0, %s0
  array.store.ref %arr, 1, %s1
  array.store.ref %arr, 2, %s2
  array.store.ref %arr, 3, %s3
  %i = const.i32 0
  %sum = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %cur = array.load.ref %arr, %i
  %cur = nonnull %cur
  %t = call.virt Base::f(%cur)
  %sum = add.i32 %sum, %t
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %sum
end

fun poly_iface(%x: i32): i32
  regs %o: ref<Impl>, %i1: ref<I1>, %i2: ref<I2>, %i3: ref<I3>, %i4: ref<I4>, %ig: ref<IGet<i32>>, %s: i32, %t: i32
entry:
  %o = new Impl
  field.store.i32 %o, Impl::v, %x
  %i1 = mov %o
  %i2 = mov %o
  %i3 = mov %o
  %i4 = mov %o
  %ig = mov %o
  %s = call.iface I1::m1(%i1)
  %t = call.iface I2::m2(%i2, %x)
  %s = add.i32 %s, %t
  %t = call.iface I3::m3(%i3)
  %s = add.i32 %s, %t
  %t = call.iface I1::m1(%i4)
  %s = add.i32 %s, %t
  %t = call.iface I4::m4(%i4)
  %s = add.i32 %s, %t
  %t = call.iface IGet<i32>::get(%ig)
  %s = add.i32 %s, %t
  ret %s
end

fun type_checks(): i32
  regs %b: ref<Base?>, %s1: ref<Sub1?>, %s3: ref<Sub3?>, %im: ref<Impl?>, %ot: ref<Other?>, %z: ref<Base?>, %arr: ref<Array<i32>?>, %arrb: ref<Array<Base?>?>, %c: bool, %res: i32, %n: i32, %s2: ref<Sub2?>
entry:
  %res = const.i32 0
  %b = new Base
  %s1 = new Sub1
  %s3 = new Sub3
  %im = new Impl
  %ot = new Other
  %n = const.i32 2
  %arr = array.new.i32 %n
  %arrb = array.new.ref %n

  ; leaf checks
  %c = is.type %s1, ref<Sub1>
  br %c, ok1, skip1
ok1:
  %res = add.i32 %res, 1
  jmp skip1
skip1:
  %c = is.type %b, ref<Sub1>
  br %c, bad, ok2
ok2:
  %c = is.type %z, ref<Sub1>
  br %c, bad, ok3
ok3:
  ; non-leaf class checks
  %c = is.type %s3, ref<Base>
  br %c, ok4, skip4
ok4:
  %res = add.i32 %res, 2
  jmp skip4
skip4:
  %c = is.type %ot, ref<Base>
  br %c, bad, ok5
ok5:
  ; interface checks
  %c = is.type %im, ref<I4>
  br %c, ok6, skip6
ok6:
  %res = add.i32 %res, 4
  jmp skip6
skip6:
  %c = is.type %im, ref<I1>
  br %c, ok7, skip7
ok7:
  %res = add.i32 %res, 8
  jmp skip7
skip7:
  %c = is.type %ot, ref<I4>
  br %c, bad, ok8
ok8:
  ; array checks + non-fused is.type + casts
  %c = is.type %arr, ref<Array<i32>>
  br %c, ok9, skip9
ok9:
  %res = add.i32 %res, 16
  jmp skip9
skip9:
  %c = is.type %arr, ref<I1>
  br %c, bad, ok10
ok10:
  %c = is.type %arrb, ref<Array<Base?>>
  br %c, ok11, skip11
ok11:
  %res = add.i32 %res, 32
  jmp skip11
skip11:
  %s2 = cast %s3, ref<Sub2?>
  %b = cast %z, ref<Base?>
  %c = is.type %s2, ref<Sub2>
  br %c, ok12, skip12
ok12:
  %res = add.i32 %res, 64
  jmp skip12
skip12:
  ret %res
bad:
  %res = const.i32 -1
  ret %res
end

fun cast_dirty_fail(): ref<Sub1?>
  regs %o: ref<Other?>, %r: ref<Sub1?>
entry:
  %o = new Other
  %r = cast %o, ref<Sub1?>
  ret %r
end
)";

}  // namespace

TEST(jit_inline_dispatch_and_typeops) {
  Module m = load(kInlineDispatch);
  CHECK_EQ(same(m, "poly_virt").value.as_i32(), 1 + 10 + 100 + 1000);
  CHECK_EQ(same(m, "poly_iface", {Value::of_i32(10)}).value.as_i32(), 10 + 20 + 20 + 10 + 60 + 17);
  CHECK_EQ(same(m, "type_checks").value.as_i32(), 1 + 2 + 4 + 8 + 16 + 32 + 64);
  CHECK_EQ(same(m, "cast_dirty_fail").error, "cannot cast Other to Sub1\n  at cast_dirty_fail (block 'entry')");
}

namespace {

constexpr std::string_view kFusedAndCache = R"(
class Pair
  field a: i32
  field b: ref<Pair?>
end

; Fused cmp+br where condition register is dead vs live-out.
fun cmp_branches(%x: i32, %y: i32, %d1: f64, %d2: f64): i32
  regs %c: bool, %r: i32, %l1: i64, %l2: i64, %p: ref<Pair?>, %q: ref<Pair?>
entry:
  %r = const.i32 0
  %c = lt.i32 %x, %y
  br %c, t_live, f_live
t_live:
  br %c, ok_live1, fail
f_live:
  br %c, fail, ok_live2
ok_live1:
  %r = add.i32 %r, 1
  jmp after1
ok_live2:
  %r = add.i32 %r, 2
  jmp after1
after1:
  %c = not %c
  br %c, inv_t, inv_f
inv_t:
  %r = add.i32 %r, 4
  jmp after2
inv_f:
  %r = add.i32 %r, 8
  jmp after2
after2:
  %l1 = i32.to.i64 %x
  %l2 = i32.to.i64 %y
  %c = ge.i64 %l1, %l2
  br %c, g_t, g_f
g_t:
  %r = add.i32 %r, 16
  jmp after3
g_f:
  %r = add.i32 %r, 32
  jmp after3
after3:
  %c = lt.f64 %d1, %d2
  br %c, f_lt, f_ge
f_lt:
  %r = add.i32 %r, 64
  jmp after4
f_ge:
  %c = ne.f64 %d1, %d2
  br %c, f_ne, f_eq
f_ne:
  %r = add.i32 %r, 128
  jmp after4
f_eq:
  %r = add.i32 %r, 256
  jmp after4
after4:
  %p = new Pair
  %q = mov %p
  %c = eq.ref %p, %q
  br %c, r_eq, fail
r_eq:
  %c = is.type %p, ref<Pair>
  br %c, is_ok, fail
is_ok:
  %r = add.i32 %r, 512
  ret %r
fail:
  %r = const.i32 -999
  ret %r
end

; >10 live variables forcing cache eviction + aliasing + i64->i32 truncation.
fun cache_stress(%x: i32, %y: i32): i32
  regs %v0: i32, %v1: i32, %v2: i32, %v3: i32, %v4: i32, %v5: i32, %v6: i32, %v7: i32, %v8: i32, %v9: i32, %v10: i32, %v11: i32, %l: i64, %b: bool, %p: ref<Pair?>, %q: ref<Pair?>, %arr: ref<Array<Pair?>>, %n: i32
entry:
  %v0 = add.i32 %x, 1
  %v1 = add.i32 %x, 2
  %v2 = add.i32 %x, 3
  %v3 = add.i32 %x, 4
  %v4 = add.i32 %x, 5
  %v5 = add.i32 %x, 6
  %v6 = add.i32 %x, 7
  %v7 = add.i32 %x, 8
  %v8 = add.i32 %x, 9
  %v9 = add.i32 %x, 10
  %v10 = add.i32 %x, 11
  %v11 = add.i32 %x, 12
  ; aliasing: dst == b != a, dst == a == b, shl with dst == b, mov chain
  %v1 = sub.i32 %v0, %v1
  %v2 = add.i32 %v2, %v2
  %v3 = shl.i32 %v4, %v3
  %v11 = mov %v10
  ; i64 -> i32 truncation: high bits must be cleared!
  %l = i32.to.i64 %y
  %l = or.i64 %l, 1099511627776
  %v4 = i64.to.i32 %l
  %b = eq.i32 %v4, %y
  br %b, ok, bad
ok:
  %p = new Pair
  %q = new Pair
  field.store.i32 %p, Pair::a, %v0
  field.store.ref %q, Pair::b, %p
  %q = field.load.ref %q, Pair::b
  %v5 = field.load.i32 %q, Pair::a
  %n = const.i32 2
  %arr = array.new.ref %n
  array.store.ref %arr, 0, %q
  %arr = mov %arr
  %v0 = add.i32 %v0, %v1
  %v0 = add.i32 %v0, %v2
  %v0 = add.i32 %v0, %v3
  %v0 = add.i32 %v0, %v4
  %v0 = add.i32 %v0, %v5
  %v0 = add.i32 %v0, %v6
  %v0 = add.i32 %v0, %v7
  %v0 = add.i32 %v0, %v8
  %v0 = add.i32 %v0, %v9
  %v0 = add.i32 %v0, %v10
  %v0 = add.i32 %v0, %v11
  ret %v0
bad:
  %v0 = const.i32 -1
  ret %v0
end

; Unassigned primitive and nullable ref locals must still start zeroed.
fun unassigned_zero(%flag: bool): i32
  regs %u_i32: i32, %u_i64: i64, %u_f64: f64, %u_b: bool, %u_r: ref<Pair?>, %r: i32, %z: ref<Pair?>, %eq: bool
entry:
  br %flag, init_them, read_them
init_them:
  %u_i32 = const.i32 10
  %u_i64 = const.i64 20
  %u_f64 = const.f64 1.5
  %u_b = const.bool true
  %u_r = new Pair
  jmp read_them
read_them:
  %r = i64.to.i32 %u_i64
  %r = add.i32 %r, %u_i32
  br %u_b, yes_b, no_b
yes_b:
  %r = add.i32 %r, 100
  jmp check_r
no_b:
  jmp check_r
check_r:
  %eq = eq.ref %u_r, %z
  br %eq, is_null, not_null
is_null:
  %r = add.i32 %r, 1000
  ret %r
not_null:
  %r = add.i32 %r, 2000
  ret %r
end

; Dirty cached array/index bounds fault.
fun dirty_bounds(%x: i32): i32
  regs %a: ref<Array<i32>>, %len: i32, %idx: i32, %v: i32
entry:
  %len = const.i32 3
  %a = array.new.i32 %len
  %idx = add.i32 %x, 4
  %v = array.load.i32 %a, %idx
  ret %v
end

; Leaf without safepoints/helpers/loops: tests leaf_no_frame fault & overflow traces.
fun leaf_fault(%p: ref<Pair?>, %k: i32): i32
  regs %c: bool, %v: i32
entry:
  %c = eq.i32 %k, 0
  br %c, do_null, do_div
do_null:
  %v = field.load.i32 %p, Pair::a
  ret %v
do_div:
  %v = div.i32 %k, 0
  ret %v
end

fun leaf_caller(%depth: i32, %k: i32): i32
  regs %c: bool, %n: i32, %r: i32, %p: ref<Pair?>
entry:
  %c = eq.i32 %depth, 0
  br %c, at_bottom, recurse
at_bottom:
  %r = call leaf_fault(%p, %k)
  ret %r
recurse:
  %n = sub.i32 %depth, 1
  %r = call leaf_caller(%n, %k)
  %r = add.i32 %r, 1
  ret %r
end
)";

}  // namespace

TEST(jit_fused_branch_and_regcache) {
  Module m = load(kFusedAndCache);
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
  same(m, "cmp_branches", {Value::of_i32(3), Value::of_i32(5), Value::of_f64(1.0), Value::of_f64(2.0)});
  same(m, "cmp_branches", {Value::of_i32(5), Value::of_i32(3), Value::of_f64(2.0), Value::of_f64(2.0)});
  same(m, "cmp_branches", {Value::of_i32(5), Value::of_i32(5), Value::of_f64(kNan), Value::of_f64(2.0)});
  same(m, "cmp_branches", {Value::of_i32(5), Value::of_i32(5), Value::of_f64(2.0), Value::of_f64(kNan)});

  same(m, "cache_stress", {Value::of_i32(10), Value::of_i32(-7)});
  same(m, "cache_stress", {Value::of_i32(10), Value::of_i32(12345)});

  CHECK_EQ(same(m, "unassigned_zero", {Value::of_bool(false)}).value.as_i32(), 1000);
  CHECK_EQ(same(m, "unassigned_zero", {Value::of_bool(true)}).value.as_i32(), 2130);

  CHECK_EQ(same(m, "dirty_bounds", {Value::of_i32(5)}).error,
           "array index 9 out of bounds for length 3\n  at dirty_bounds (block 'entry')");

  // leaf_no_frame top-level fault and nested fault traces must be exact.
  CHECK_EQ(same(m, "leaf_fault", {Value::null(), Value::of_i32(0)}).error,
           "null reference in 'field.load.i32'\n  at leaf_fault (block 'do_null')");
  CHECK_EQ(same(m, "leaf_fault", {Value::null(), Value::of_i32(7)}).error,
           "division by zero\n  at leaf_fault (block 'do_div')");
  CHECK_EQ(same(m, "leaf_caller", {Value::of_i32(3), Value::of_i32(0)}).error,
           "null reference in 'field.load.i32'\n  at leaf_fault (block 'do_null')\n  at leaf_caller (block 'at_bottom')\n"
           "  at leaf_caller (block 'recurse')\n  at leaf_caller (block 'recurse')\n  at leaf_caller (block 'recurse')");

  // leaf_no_frame stack overflow check at exact max_frames limit (both in leaf_fault itself and caller).
  Outcome ov_leaf = same(m, "leaf_caller", {Value::of_i32(9), Value::of_i32(0)}, Cfg{.max_frames = 10, .repeat = 2});
  CHECK(ov_leaf.error.starts_with("stack overflow (more than 10 frames)\n  at leaf_caller (block 'at_bottom')\n"));
  CHECK_EQ(std::count(ov_leaf.error.begin(), ov_leaf.error.end(), '\n'), 10);
  Outcome ov = same(m, "leaf_caller", {Value::of_i32(20), Value::of_i32(0)}, Cfg{.max_frames = 10, .repeat = 2});
  CHECK(ov.error.starts_with("stack overflow (more than 10 frames)\n"));
  CHECK_EQ(std::count(ov.error.begin(), ov.error.end(), '\n'), 10);
}

// docs/ir.md "Integer types": storage in fields, arrays and globals, the
// conversions, implicit widening, and `.t` / `call.t` per instantiation.
constexpr std::string_view kInts = R"(
class Any
  vmethod equals(ref<Any>): bool = Any.equals
  vmethod hashCode(): u64 = Any.hashCode
end

fun Any.equals(%a: ref<Any>, %b: ref<Any>): bool
  regs %r: bool
entry:
  %r = eq.ref %a, %b
  ret %r
end

fun Any.hashCode(%a: ref<Any>): u64
  regs %r: u64
entry:
  %r = hash.ref %a
  ret %r
end

class All extends Any
  field a: i8
  field b: u8
  field c: i16
  field d: u16
  field e: u32
  field f: u64
  field g: char
  vmethod equals(ref<Any>): bool = Any.equals
  vmethod hashCode(): u64 = Any.hashCode
end

global ga: i8
global gb: u8
global gc: i16
global gd: u16
global ge: u32
global gf: u64
global gg: char

fun last<T>(%v: T, %n: i32): T
  regs %u64: u64, %s64: i64
  regs %a: ref<Array<T>>, %i: i32, %r: T, %h: i32, %eq: bool
entry:
  %a = array.new.t %n
  %i = sub.i32 %n, 1
  array.store.t %a, %i, %v
  %r = array.load.t %a, %i
  %u64 = call.t Any::hashCode(%r)
  %s64 = u64.to.i64 %u64
  %h = i64.to.i32 %s64
  print.i32 %h
  %eq = call.t Any::equals(%r, %v)
  print.bool %eq
  ret %r
end

fun ints(%x: i32)
  regs %o: ref<All>, %a: i8, %b: u8, %c: i16, %d: u16, %e: u32, %f: u64, %g: char, %w: i64
  regs %i: i32, %aa: ref<Array<i8>>, %ab: ref<Array<u8>>, %ac: ref<Array<i16>>, %ad: ref<Array<u16>>, %ag: ref<Array<char>>
  regs %ae: ref<Array<u32>>, %af: ref<Array<u64>>
entry:
  %a = i32.to.i8 %x
  %b = i32.to.u8 %x
  %c = i32.to.i16 %x
  %d = i32.to.u16 %x
  %e = i32.to.u32 %x
  %g = i32.to.char %x
  %w = i32.to.i64 %x
  %f = i64.to.u64 %w
  print.i32 %a
  print.i32 %b
  print.i32 %c
  print.i32 %d
  print.i32 %g
  %o = new All
  field.store.i8 %o, All::a, %x
  field.store.u8 %o, All::b, %x
  field.store.i16 %o, All::c, %x
  field.store.u16 %o, All::d, %x
  field.store.i32 %o, All::e, %e
  field.store.i64 %o, All::f, %f
  field.store.i32 %o, All::g, %g
  %a = field.load.i8 %o, All::a
  %b = field.load.u8 %o, All::b
  %c = field.load.i16 %o, All::c
  %d = field.load.u16 %o, All::d
  %e = field.load.i32 %o, All::e
  %f = field.load.i64 %o, All::f
  %g = field.load.i32 %o, All::g
  print.i32 %a
  print.i32 %b
  print.i32 %c
  print.i32 %d
  %i = u32.to.i32 %e
  print.i32 %i
  %w = u64.to.i64 %f
  print.i64 %w
  print.i32 %g
  global.store.i8 ga, %x
  global.store.u8 gb, %x
  global.store.i16 gc, %x
  global.store.u16 gd, %x
  global.store.i32 ge, %e
  global.store.i64 gf, %f
  global.store.i32 gg, %g
  %a = global.load.i8 ga
  %b = global.load.u8 gb
  %c = global.load.i16 gc
  %d = global.load.u16 gd
  %e = global.load.i32 ge
  %f = global.load.i64 gf
  %g = global.load.i32 gg
  print.i32 %a
  print.i32 %b
  print.i32 %c
  print.i32 %d
  print.i32 %g
  %i = const.i32 3
  %aa = array.new.i8 %i
  %ab = array.new.u8 %i
  %ac = array.new.i16 %i
  %ad = array.new.u16 %i
  %ae = array.new.i32 %i
  %af = array.new.i64 %i
  %ag = array.new.i32 %i
  array.store.i8 %aa, 2, %x
  array.store.u8 %ab, 2, %x
  array.store.i16 %ac, 2, %x
  array.store.u16 %ad, 2, %x
  array.store.i32 %ae, 2, %e
  array.store.i64 %af, 2, %f
  array.store.i32 %ag, 2, %g
  %a = array.load.i8 %aa, 2
  %b = array.load.u8 %ab, 2
  %c = array.load.i16 %ac, 2
  %d = array.load.u16 %ad, 2
  %e = array.load.i32 %ae, 2
  %f = array.load.i64 %af, 2
  %g = array.load.i32 %ag, 2
  %i = add.i32 %a, %b
  %i = add.i32 %i, %c
  %i = add.i32 %i, %d
  print.i32 %i
  %i = const.i32 9
  %a = call last<i8>(%a, %i)
  %b = call last<u8>(%b, %i)
  %c = call last<i16>(%c, %i)
  %d = call last<u16>(%d, %i)
  %e = call last<u32>(%e, %i)
  %f = call last<u64>(%f, %i)
  %g = call last<char>(%g, %i)
  print.i32 %a
  print.i32 %d
  print.i32 %g
  ret
end
)";

TEST(jit_integer_types) {
  Module m = load(kInts);
  // The new types survive the text format and the module image.
  CHECK(load(print_module(m)) == m);
  auto image = image::load_verified(image::save(m));
  REQUIRE(image.has_value());
  CHECK(*image == m);
  for (int32_t x : {0, 65, 200, 40000, -1, 0x12345678, std::numeric_limits<int32_t>::min()})
    CHECK(same(m, "ints", {Value::of_i32(x)}).ok);
  Outcome o = same(m, "ints", {Value::of_i32(-1)});
  CHECK(o.out.starts_with("-1\n255\n-1\n65535\n-1\n-1\n255\n-1\n65535\n-1\n-1\n-1\n-1\n255\n-1\n65535\n-1\n65788\n"));
  same(m, "ints", {Value::of_i32(-7)}, Cfg{.heap = HeapOptions{.initial_size = 4096, .stress = true}});
}

TEST(jit_unsigned) {
  std::string src;
  for (std::string w : {"32", "64"}) {
    src += std::format("fun ops{}(%x: u{}, %y: u{})\n  regs %r: u{}, %b: bool, %d: f64\nentry:\n", w, w, w, w);
    for (std::string_view op : {"add", "sub", "mul", "and", "or", "xor", "shl", "shr", "div", "rem"})
      src += std::format("  %r = {}.u{} %x, %y\n  print.u{} %r\n", op, w, w);
    for (std::string_view op : {"eq", "ne", "lt", "le", "gt", "ge"}) {
      src += std::format("  %b = {}.u{} %x, %y\n  print.bool %b\n", op, w);
      // Fused with the branch.
      src += std::format("  %b = {}.u{} %x, 7\n  br %b, t_{}, f_{}\nt_{}:\n  print.bool %b\n  jmp f_{}\nf_{}:\n", op, w,
                         op, op, op, op, op);
    }
    src += std::format("  %d = u{}.to.f64 %x\n  print.f64 %d\n  %r = f64.to.u{} %d\n  print.u{} %r\n  ret\nend\n", w, w, w);
  }
  src += R"(
fun conv(%x: u32, %d: f64)
  regs %w: u64, %s: i64, %n: u32
entry:
  %w = u32.to.u64 %x
  print.u64 %w
  %s = u32.to.i64 %x
  print.i64 %s
  %w = mul.u64 %w, 18446744073709551615
  print.u64 %w
  %n = u64.to.u32 %w
  print.u32 %n
  %n = f64.to.u32 %d
  print.u32 %n
  %w = f64.to.u64 %d
  print.u64 %w
  ret
end
)";
  Module m = load(src);
  CHECK(load(print_module(m)) == m);
  for (uint32_t x : {0u, 7u, 100u, 0x80000000u, 0xFFFFFFFFu})
    for (uint32_t y : {1u, 7u, 33u, 0xFFFFFFFFu})
      same(m, "ops32", {Value{Type::u32(), x}, Value{Type::u32(), y}});
  for (uint64_t x : {uint64_t{0}, uint64_t{7}, uint64_t{1} << 63, (uint64_t{1} << 63) + 1025, ~uint64_t{0}})
    for (uint64_t y : {uint64_t{1}, uint64_t{7}, uint64_t{65}, ~uint64_t{0}})
      same(m, "ops64", {Value{Type::u64(), x}, Value{Type::u64(), y}});
  CHECK(same(m, "ops32", {Value{Type::u32(), 1}, Value{Type::u32(), 0}}).error.starts_with("division by zero"));
  for (double d : {-1.5, 0.0, 3.9, 4294967296.0, 1.8446744073709552e19, 1e300,
                   std::numeric_limits<double>::quiet_NaN()})
    same(m, "conv", {Value{Type::u32(), 0xFFFFFFFFu}, Value::of_f64(d)});
  Outcome o = same(m, "conv", {Value{Type::u32(), 0xFFFFFFFFu}, Value::of_f64(-3.0)});
  CHECK_EQ(o.out, "4294967295\n4294967295\n18446744069414584321\n1\n0\n0\n");
}

TEST(jit_array_freeze_and_views) {
  Module m = load(R"(
class Any
end

fun show(%o: ref<Any>)
  regs %b: bool
entry:
  %b = is.type %o, ref<Array<i32>>
  print.bool %b
  %b = is.type %o, ref<ImmutableArray<i32>>
  print.bool %b
  %b = is.type %o, ref<ReadOnlyArray<i32>>
  print.bool %b
  %b = is.type %o, ref<ReadOnlyArray<i64>>
  print.bool %b
  ret
end

fun main(): i32
  regs %a: ref<Array<i32>>, %s: ref<ImmutableArray<i32>>, %o: ref<Any>, %r: ref<ReadOnlyArray<i32>>, %x: i32, %v: i32, %n: i32
entry:
  %n = const.i32 3
  %a = array.new.i32 %n
  %v = const.i32 7
  array.store.i32 %a, 1, %v
  %o = mov %a
  call show(%o)
  %s = array.freeze %a
  %o = mov %s
  call show(%o)
  %r = cast %o, ref<ReadOnlyArray<i32>>
  %x = array.load.i32 %r, 1
  ret %x
end

fun launder(): i32
  regs %a: ref<Array<i32>>, %s: ref<ImmutableArray<i32>>, %o: ref<Any>, %x: i32, %n: i32
entry:
  %n = const.i32 1
  %a = array.new.i32 %n
  %s = array.freeze %a
  %o = mov %s
  %a = cast %o, ref<Array<i32>>
  %x = array.len %a
  ret %x
end
)");
  Outcome o = same(m, "main");
  CHECK(o.ok);
  CHECK_EQ(o.value.as_i32(), 7);
  CHECK_EQ(o.out, std::string("true\nfalse\ntrue\nfalse\nfalse\ntrue\ntrue\nfalse\n"));
  CHECK(!same(m, "launder").ok);
}

// The initializer of a lazy global runs inside whatever block first touches it:
// the values that block holds in registers must survive the call and the
// collections in it.
constexpr std::string_view kLazyInit = R"(
global value: i32 init init_value
global unused: i32 init init_unused
global early: i32 init init_cycle

class Box
  field v: i32
end

fun init_value()
  regs %b: ref<Box>, %i: i32, %c: bool, %x: i32
entry:
  %i = const.i32 0
  jmp loop
loop:
  %b = new Box
  %i = add.i32 %i, 1
  %c = lt.i32 %i, 200
  br %c, loop, done
done:
  %x = const.i32 5
  global.store.i32 value, %x
  ret
end

fun init_unused()
  regs %x: i32
entry:
  %x = const.i32 1
  print.i32 %x
  global.store.i32 unused, %x
  ret
end

fun init_cycle()
  regs %x: i32
entry:
  %x = global.load.i32 early
  global.store.i32 early, %x
  ret
end

fun live_across(%n: i32): i32
  regs %b: ref<Box>, %k: i32, %v: i32, %r: i32
entry:
  %b = new Box
  field.store.i32 %b, Box::v, %n
  %k = add.i32 %n, 100
  %v = global.load.i32 value
  %r = field.load.i32 %b, Box::v
  %r = add.i32 %r, %k
  %r = add.i32 %r, %v
  ret %r
end

fun unused_load(): i32
  regs %x: i32, %r: i32
entry:
  %x = global.load.i32 unused
  %r = const.i32 2
  ret %r
end

fun cycle(): i32
  regs %x: i32
entry:
  %x = global.load.i32 early
  ret %x
end
)";

TEST(jit_lazy_global_init) {
  Module m = load(kLazyInit);
  Cfg once{.repeat = 1};
  CHECK_EQ(same(m, "live_across", {Value::of_i32(7)}, once).value.as_i32(), 7 + 107 + 5);
  Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  CHECK_EQ(same(m, "live_across", {Value::of_i32(7)}, stress).value.as_i32(), 7 + 107 + 5);
  CHECK_EQ(same(m, "unused_load", {}, once).out, "1\n");
  CHECK_EQ(same(m, "cycle", {}, once).error,
           "cyclic initialization: 'early' is used before its initializer 'init_cycle' has set it"
           "\n  at init_cycle (block 'entry')\n  at cycle (block 'entry')");

  // Every function is compiled, including those touching uninitialized globals.
  Vm vm(m);
  REQUIRE(vm.call("live_across", std::vector{Value::of_i32(1)}).has_value());
  CHECK_EQ(vm.jit().stats().compiled - vm.jit().stats().tiered, 2u);  // live_across and init_value
}

// Code precompiled by one VM runs in another (whose bodies, MethodTables and
// literals live at other addresses) and nothing is compiled again.
TEST(jit_precompiled) {
  auto check = [](std::string_view source, std::string_view entry, std::vector<Value> args) {
    Module m = load(source);
    m.entry = std::string(entry);
    Cfg cfg{.repeat = 2};
    std::vector<Outcome> base = run_all(m, entry, args, {}, cfg);
    std::vector<uint8_t> code;
    {
      Vm builder(m);
      code = builder.jit().precompile();
    }
    const std::vector<uint8_t> image = image::save(m, image::SaveOptions{.code = code});
    auto loaded = image::load_verified(image);
    REQUIRE(loaded.has_value());
    JitOptions o;
    o.precompiled = image::code_section(image);
    CHECK_EQ(o.precompiled.size(), code.size());
    JitStats stats;
    std::vector<Outcome> got = run_all(*loaded, entry, args, o, cfg, &stats);
    for (std::size_t i = 0; i < base.size(); ++i) {
      if (got[i].show() != base[i].show()) {
        std::println(stderr, "  {}:\n  compiled:    {}\n  precompiled: {}", entry, base[i].show(), got[i].show());
        CHECK(false);
      }
    }
    check_record(record(entry, args, base));
    if (Vm(m).heap().stress()) {
      CHECK_EQ(stats.precompiled, 0u);  // it allocates inline, which stress must not
    } else {
      CHECK(stats.precompiled > 0);
      CHECK_EQ(stats.compiled, 0u);
    }
  };
  // Generics, virtual and interface calls, type tests, casts and errors.
  for (std::string_view entry : {"dispatch", "reified", "bad_cast", "defaults", "nested", "opt_ok", "opt_bad"})
    check(test::kGenerics, entry, std::string_view(entry) == "nested" ? std::vector{Value::of_i32(10)} : std::vector<Value>{});
  check(test::kEqHash, "refs", {});
  check(kLazyInit, "live_across", {Value::of_i32(7)});
  check(kLazyInit, "cycle", {});
}

// Tier-up (docs/jit.md): counting code recompiles its body without counters at a
// threshold, and activations still running the old code move to the new at their
// next loop header (on-stack replacement). Whatever the thresholds, a call must
// do exactly what it does without any tier-up: results, output, errors with their
// traces, exit codes.
TEST(jit_tier_up) {
  struct Case {
    std::string_view source;
    std::string fn;
    std::vector<Value> args;
    Cfg cfg = {};
  };
  const Cfg small_heap{.heap = HeapOptions{.initial_size = 4096}};
  const Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  const Cfg no_env_stress{.heap = HeapOptions{.stress_from_env = false}, .repeat = 2};
  const Cfg overflow{.max_frames = 1000, .repeat = 2};
  std::vector<Case> cases;
  auto add = [&](std::string_view src, std::string fn, std::vector<Value> args = {}, Cfg cfg = {}) {
    cases.push_back({src, std::move(fn), std::move(args), cfg});
  };
  add(kLoops, "hot_loop", {Value::of_i32(200)});
  add(kLoops, "call_hot_loop", {Value::of_i32(200)});
  for (int mode : {0, 1, 2, 3}) add(kLoops, "outer_loop", {Value::of_i32(100), Value::of_i32(mode)});
  add(kLoops, "alloc_loop", {Value::of_i32(600)}, small_heap);
  add(kLoops, "alloc_loop", {Value::of_i32(80)}, stress);
  add(kLoops, "call_gen_loop", {Value::of_i32(100)});
  for (int k : {0, 1, 2, 3, 4, 5, 9}) add(kErrors, "level1", {Value::of_i32(k)});
  add(kErrors, "recurse", {Value::of_i32(0)}, overflow);
  add(kErrors, "deep_exit", {Value::of_i32(5)}, Cfg{.repeat = 1});
  add(kDeep, "sum", {Value::of_i32(3000)}, no_env_stress);
  add(kDeep, "sum", {Value::of_i32(400)}, stress);
  add(kMutual, "a", {Value::of_i32(30), Value::of_bool(false)}, stress);
  add(kMutual, "a", {Value::of_i32(30), Value::of_bool(true)});
  add(kMutual, "crash_b", {Value::of_i32(5)});
  add(kFusedAndCache, "cache_stress", {Value::of_i32(10), Value::of_i32(-7)});
  add(kFusedAndCache, "cmp_branches", {Value::of_i32(3), Value::of_i32(5), Value::of_f64(1.0), Value::of_f64(2.0)});
  add(kFusedAndCache, "leaf_caller", {Value::of_i32(3), Value::of_i32(0)});
  add(kInlineDispatch, "poly_virt");
  add(kInlineDispatch, "poly_iface", {Value::of_i32(10)});
  add(kInlineDispatch, "type_checks");
  add(kInts, "ints", {Value::of_i32(-1)});
  add(test::kGenerics, "dispatch");
  add(test::kGenerics, "nested", {Value::of_i32(10)});
  add(test::kGenerics, "sum_i32", {Value::of_i32(100)});

  uint64_t tiered = 0, osr = 0;
  for (const Case& c : cases) {
    Module m = load(c.source);
    const std::vector<Outcome> base = run_all(m, c.fn, c.args, {}, c.cfg);
    // (T0 -> T1 calls and loops, T1 -> tier 2/3 calls and loops, samples tier 3 needs to bet.)
    struct Thresholds {
      uint32_t calls, loops, t1_calls, t1_loops, bet_samples;
    };
    for (auto [calls, loops, t1_calls, t1_loops, bets] :
         {Thresholds{0, 0, 0, 0, 1}, {1, 2, 1, 2, 1}, {3, 7, 5, 11, 2}, {0, 3, 4000, 4000, 1}, {50, 100, 3, 4, 3},
          {1000000, 1000000, 1, 1, 1}, {0, 0, 0, 0, 500}, {2, 5, 2, 6, 1}}) {
      JitOptions o;
      o.tier_calls = calls;
      o.tier_loops = loops;
      o.t1_calls = t1_calls;
      o.t1_loops = t1_loops;
      o.bet_samples = bets;
      JitStats stats;
      const std::vector<Outcome> got = run_all(m, c.fn, c.args, o, c.cfg, &stats);
      tiered += stats.tiered;
      osr += stats.osr_entries;
      for (std::size_t i = 0; i < base.size(); ++i) {
        if (got[i].show() != base[i].show()) {
          std::println(stderr, "  {} (tier {}/{}/{}/{}, bets {}, call {}):\n  base: {}\n  got:  {}", c.fn, calls, loops,
                       t1_calls, t1_loops, bets, i,
                       base[i].show(), got[i].show());
          CHECK(false);
        }
      }
    }
  }
  CHECK(tiered > 0);
  CHECK(osr > 0);

  // A single call of a loop moves into the new code in the middle of the loop.
  Module m = load(kLoops);
  JitOptions o;
  o.tier_calls = 1'000'000;
  o.tier_loops = 5;
  o.t1_loops = 1'000'000;
  Vm vm(m, {}, o);
  CHECK_EQ(vm.call("hot_loop", std::vector{Value::of_i32(200)})->as_i32(), 19900);
  CHECK_EQ(vm.jit().stats().tiered, 1u);
  CHECK_EQ(vm.jit().stats().osr_entries, 1u);
  // Tier 1 code is far from its thresholds: no more tier-ups.
  CHECK_EQ(vm.call("hot_loop", std::vector{Value::of_i32(200)})->as_i32(), 19900);
  CHECK_EQ(vm.jit().stats().osr_entries, 1u);

  // Calls alone tier a body up, and later calls run the new code.
  o = {};
  o.tier_calls = 3;
  Module calls = load(R"(
fun triple(%x: i32): i32
  regs %r: i32
entry:
  %r = mul.i32 %x, 3
  ret %r
end

fun call_triple(%x: i32): i32
  regs %r: i32
entry:
  %r = call triple(%x)
  ret %r
end
)");
  Vm vm2(calls, {}, o);
  for (int i = 0; i < 10; ++i) CHECK_EQ(vm2.call("call_triple", std::vector{Value::of_i32(i)})->as_i32(), i * 3);
  CHECK_EQ(vm2.jit().stats().tiered, 1u);  // call_triple; triple has no frame to count in
}

// Tier 3 code bets on what the profile showed and gives the bet up, without
// changing what the program does, when it is wrong (docs/jit.md, "Deoptimization").
TEST(jit_deopt) {
  Module m = load(R"(
class A
  vmethod f(): i32 = A.f
end
class B extends A
  vmethod f(): i32 = B.f
end

fun A.f(%this: ref<A>): i32
  regs %r: i32
entry:
  %r = const.i32 1
  ret %r
end

fun B.f(%this: ref<A>): i32
  regs %r: i32
entry:
  %r = const.i32 20
  ret %r
end

fun call_f(%a: ref<A>): i32
  regs %t: i32
entry:
  %t = call.virt A::f(%a)
  ret %t
end

fun make(%k: i32): ref<A>
  regs %a: ref<A>, %c: bool
entry:
  %c = eq.i32 %k, 0
  br %c, isa, isb
isa:
  %a = new A
  ret %a
isb:
  %a = new B
  ret %a
end

fun run(%k: i32): i32
  regs %a: ref<A>, %t: i32
entry:
  %a = call make(%k)
  %t = call call_f(%a)
  ret %t
end
)");
  JitOptions o;
  o.tier_calls = 0;
  o.t1_calls = 3;
  o.bet_samples = 2;
  o.inlining = false;  // `run` would inline both callees, which then have no bets of their own
  Vm vm(m, {}, o);
  auto run = [&](int k) { return vm.call("run", std::vector{Value::of_i32(k)})->as_i32(); };
  for (int i = 0; i < 20; ++i) CHECK_EQ(run(0), 1);
  // `call_f` saw only A and `make` only k == 0: tier 3 bets on both.
  CHECK_EQ(vm.jit().stats().t2_compiled, 2u);
  CHECK_EQ(vm.jit().stats().deopts, 0u);
  // Both bets fail on the first B; the call still gives B's answer.
  CHECK_EQ(run(1), 20);
  CHECK_EQ(vm.jit().stats().deopts, 2u);
  CHECK_EQ(vm.jit().stats().invalidated, 2u);
  // Mixed from then on: tier 1 sees both, the bets are not made again.
  for (int i = 0; i < 200; ++i) CHECK_EQ(run(i % 2), i % 2 ? 20 : 1);
  CHECK_EQ(vm.jit().stats().deopts, 2u);
  CHECK(vm.jit().stats().t2_compiled >= 2u);
}

// Tier 2/3 code inlines small direct callees (docs/jit.md, "Inlining"): results, output,
// errors and their traces (the inlined callee is still a frame of its own) stay as they
// are, in a loop that is entered in the middle (OSR), with bets, under GC stress.
constexpr std::string_view kInline = R"(
class Node
  field v: i32
end

fun inc(%x: i32): i32
  regs %r: i32
entry:
  %r = add.i32 %x, 1
  ret %r
end

fun pick(%a: i32, %b: i32): i32
  regs %c: bool, %r: i32
entry:
  %c = lt.i32 %a, %b
  br %c, lo, hi
lo:
  %r = mul.i32 %a, 2
  ret %r
hi:
  %r = sub.i32 %a, %b
  ret %r
end

fun box(%v: i32): ref<Node>
  regs %n: ref<Node>
entry:
  %n = new Node
  field.store.i32 %n, Node::v, %v
  ret %n
end

fun bump(%n: ref<Node>)
  regs %t: i32
entry:
  %t = field.load.i32 %n, Node::v
  %t = add.i32 %t, 3
  field.store.i32 %n, Node::v, %t
  ret
end

fun div_by(%a: i32, %d: i32): i32
  regs %r: i32
entry:
  %r = div.i32 %a, %d
  ret %r
end

; Reads %acc before writing it: a new activation starts it at zero, so an inlined copy must too.
fun fresh(%x: i32): i32
  regs %acc: i32
entry:
  %acc = add.i32 %acc, %x
  ret %acc
end

; Faults in `div_by` (inlined) when %i reaches %k.
fun work(%n: i32, %k: i32): i32
  regs %i: i32, %s: i32, %t: i32, %c: bool, %b: ref<Node>, %d: i32
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp loop
loop:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = call inc(%i)
  %s = add.i32 %s, %t
  %t = call fresh(%i)
  %s = add.i32 %s, %t
  %t = call pick(%i, %k)
  %s = add.i32 %s, %t
  %b = call box(%s)
  call bump(%b)
  %t = field.load.i32 %b, Node::v
  %s = add.i32 %s, %t
  %d = sub.i32 %k, %i
  %t = call div_by(%s, %d)
  %s = add.i32 %s, %t
  %i = add.i32 %i, 1
  jmp loop
done:
  ret %s
end

fun twice(%n: i32, %k: i32): i32
  regs %a: i32, %b: i32
entry:
  %a = call work(%n, %k)
  %b = call work(%n, %k)
  %a = add.i32 %a, %b
  ret %a
end
)";

TEST(jit_inline) {
  Module m = load(kInline);
  const Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  struct Case {
    std::string fn;
    std::vector<Value> args;
    Cfg cfg;
  };
  std::vector<Case> cases;
  for (int k : {1000, 37, 0}) {
    cases.push_back({"work", {Value::of_i32(100), Value::of_i32(k)}, {}});
    cases.push_back({"twice", {Value::of_i32(40), Value::of_i32(k)}, {}});
    cases.push_back({"work", {Value::of_i32(30), Value::of_i32(k)}, stress});
  }
  uint64_t inlined = 0, ssa_views = 0, ssa_in = 0, ssa_out = 0, ssa_osr = 0;
  for (const Case& c : cases) {
    const std::vector<Outcome> base = run_all(m, c.fn, c.args, {}, c.cfg);
    struct Thresholds {
      uint32_t calls, loops, t1_calls, t1_loops, bet_samples;
    };
    for (auto [calls, loops, t1_calls, t1_loops, bets] :
         {Thresholds{0, 0, 0, 0, 1}, {1, 2, 1, 2, 1}, {3, 7, 5, 11, 2}, {0, 3, 4000, 4000, 1}, {2, 5, 2, 6, 500}}) {
      for (int mode = 0; mode < 3; ++mode) {  // inlining, none, inlining and SSA
        const bool on = mode != 1;
        JitOptions o;
        o.ssa = mode == 2;  // (SSA is the default; modes 0 and 1 turn it off)
        o.tier_calls = calls;
        o.tier_loops = loops;
        o.t1_calls = t1_calls;
        o.t1_loops = t1_loops;
        o.bet_samples = bets;
        o.inlining = on;
        JitStats stats;
        const std::vector<Outcome> got = run_all(m, c.fn, c.args, o, c.cfg, &stats);
        if (!on) CHECK_EQ(stats.inlined, 0u);
        if (mode != 2) CHECK_EQ(stats.ssa_views, 0u);
        inlined += stats.inlined;
        ssa_views += stats.ssa_views;
        if (mode == 2) ssa_osr += stats.osr_entries;
        ssa_in += stats.ssa_regs_in;
        ssa_out += stats.ssa_regs_out;
        for (std::size_t i = 0; i < base.size(); ++i) {
          if (got[i].show() != base[i].show()) {
            std::println(stderr, "  {} (tier {}/{}/{}/{}, bets {}, inlining {}, call {}):\n  base: {}\n  got:  {}", c.fn,
                         calls, loops, t1_calls, t1_loops, bets, on, i, base[i].show(), got[i].show());
            CHECK(false);
          }
        }
      }
    }
  }
  CHECK(inlined > 0);
  CHECK(ssa_views > 0);
  CHECK(ssa_osr > 0);  // activations enter SSA views at their loop headers
  CHECK(ssa_out <= ssa_in);  // values that are never live together share a register

  // The error comes from `div_by`, which was inlined into `work`: both are in the trace.
  JitOptions o;
  o.tier_calls = 0;
  o.t1_calls = 2;
  o.bet_samples = 1;
  Vm vm(m, {}, o);
  std::string error;
  for (int i = 0; i < 10; ++i) {
    auto r = vm.call("work", std::vector{Value::of_i32(100), Value::of_i32(37)});
    REQUIRE(!r.has_value());
    error = r.error();
  }
  CHECK(vm.jit().stats().inlined > 0);
  CHECK(error.find("division by zero\n  at div_by (block 'entry')\n  at work (block 'body')") != std::string::npos);
}

// Tier 2/3 code keeps the hottest integer registers of a loop in machine registers (docs/jit.md,
// "Loop registers"): results, errors inside the loop and the values after it do not change.
constexpr std::string_view kPinned = R"(
class Acc
  field n: i32
  field w: i64
end

fun make(%n: i32): ref<Array<i32>>
  regs %a: ref<Array<i32>>, %i: i32, %c: bool, %t: i32
entry:
  %a = array.new.i32 %n
  %i = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = mul.i32 %i, 7
  array.store.i32 %a, %i, %t
  %i = add.i32 %i, 1
  jmp head
done:
  ret %a
end

; Reads up to %k: past the end of the array it is an error inside the loop.
fun sum(%a: ref<Array<i32>>, %k: i32): i32
  regs %i: i32, %s: i32, %c: bool, %v: i32
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %k
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; Two paths through the body, carried values %s and %odd, and a use after the loop.
fun branchy(%n: i32): i64
  regs %i: i32, %s: i64, %odd: i32, %c: bool, %b: i32, %w: i64, %r: i64
entry:
  %i = const.i32 0
  %s = const.i64 0
  %odd = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %b = and.i32 %i, 1
  %c = eq.i32 %b, 0
  br %c, even, oddb
even:
  %w = const.i64 3
  %s = add.i64 %s, %w
  jmp next
oddb:
  %odd = add.i32 %odd, 1
  %w = const.i64 -1
  %s = add.i64 %s, %w
  jmp next
next:
  %i = add.i32 %i, 1
  jmp head
done:
  %r = const.i64 1000
  %s = mul.i64 %s, %r
  %w = const.i64 0
  %s = add.i64 %s, %w
  ret %s
end

fun fields(%o: ref<Acc>, %n: i32): i32
  regs %i: i32, %c: bool, %t: i32
entry:
  %i = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = field.load.i32 %o, Acc::n
  %t = add.i32 %t, %i
  field.store.i32 %o, Acc::n, %t
  %i = add.i32 %i, 1
  jmp head
done:
  %t = field.load.i32 %o, Acc::n
  ret %t
end

; The inner loop is the one that gets registers; the outer one has a loop inside.
fun nested(%n: i32): i32
  regs %i: i32, %j: i32, %s: i32, %c: bool, %d: bool
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp outer
outer:
  %c = lt.i32 %i, %n
  br %c, inner_init, done
inner_init:
  %j = const.i32 0
  jmp inner
inner:
  %d = lt.i32 %j, %i
  br %d, inner_body, outer_next
inner_body:
  %s = add.i32 %s, %j
  %j = add.i32 %j, 1
  jmp inner
outer_next:
  %i = add.i32 %i, 1
  jmp outer
done:
  ret %s
end

; Divides by %i - %k, which is zero inside the loop when %k is below %n (an error with a trace).
fun divides(%n: i32, %k: i32): i32
  regs %i: i32, %s: i32, %c: bool, %d: i32, %q: i32, %r: i32, %big: i32
entry:
  %i = const.i32 0
  %s = const.i32 0
  %big = const.i32 1000
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %d = sub.i32 %i, %k
  %q = div.i32 %big, %d
  %r = rem.i32 %s, 7
  %s = add.i32 %s, %q
  %s = add.i32 %s, %r
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun run(%n: i32, %k: i32): i64
  regs %a: ref<Array<i32>>, %o: ref<Acc>, %x: i32, %y: i64, %z: i32, %r: i64, %w: i64
entry:
  %a = call make(%n)
  %o = new Acc
  %x = call sum(%a, %k)
  %y = call branchy(%n)
  %z = call fields(%o, %n)
  %w = const.i64 0
  %r = add.i64 %y, %w
  %z = call nested(%n)
  ret %r
end
)";

TEST(jit_pinned_loops) {
  Module m = load(kPinned);
  struct Case {
    std::string fn;
    std::vector<Value> args;
  };
  std::vector<Case> cases;
  for (int n : {0, 1, 5, 60})
    for (int k : {0, 3, 60, 1000}) cases.push_back({"run", {Value::of_i32(n), Value::of_i32(k)}});
  for (int n : {0, 7, 100}) {
    cases.push_back({"branchy", {Value::of_i32(n)}});
    cases.push_back({"nested", {Value::of_i32(n)}});
    for (int k : {-1, 3, 1000}) cases.push_back({"divides", {Value::of_i32(n), Value::of_i32(k)}});
  }
  uint64_t tiered = 0, pinned = 0;
  for (const Case& c : cases) {
    const std::vector<Outcome> base = run_all(m, c.fn, c.args, {}, {});
    struct Thresholds {
      uint32_t calls, loops, t1_calls, t1_loops, bet_samples;
    };
    for (auto [calls, loops, t1_calls, t1_loops, bets] :
         {Thresholds{0, 0, 0, 0, 1}, {1, 2, 1, 2, 1}, {3, 7, 5, 11, 2}, {0, 3, 4000, 4000, 1}, {2, 5, 2, 6, 500}}) {
      for (int mode = 0; mode < 4; ++mode) {  // pinning and SSA on and off
        JitOptions o;
        o.tier_calls = calls;
        o.tier_loops = loops;
        o.t1_calls = t1_calls;
        o.t1_loops = t1_loops;
        o.bet_samples = bets;
        o.pin_loops = (mode & 1) != 0;
        o.ssa = (mode & 2) != 0;
        JitStats stats;
        const std::vector<Outcome> got = run_all(m, c.fn, c.args, o, {}, &stats);
        tiered += stats.t2_compiled;
        if ((mode & 1) == 0) CHECK_EQ(stats.pinned_loops, 0u);
        pinned += stats.pinned_loops;
        for (std::size_t i = 0; i < base.size(); ++i) {
          if (got[i].show() != base[i].show()) {
            std::println(stderr, "  {}(tier {}/{}/{}/{}, bets {}, pin {}, ssa {}, call {}):\n  base: {}\n  got:  {}", c.fn,
                         calls, loops, t1_calls, t1_loops, bets, (mode & 1) != 0, (mode & 2) != 0, i, base[i].show(),
                         got[i].show());
            CHECK(false);
          }
        }
      }
    }
  }
  CHECK(tiered > 0);
  CHECK(pinned > 0);
}

// SSA construction (jit/ssa.h): phis where values meet, only for registers that are live there.
TEST(ssa_construction) {
  Module m = load(R"(
fun loop(%n: i32): i32
  regs %i: i32, %s: i32, %c: bool, %t: i32
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = mul.i32 %i, 2
  %s = add.i32 %s, %t
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun diamond(%x: i32): i32
  regs %r: i32, %c: bool
entry:
  %c = lt.i32 %x, 0
  br %c, neg, pos
neg:
  %r = sub.i32 %x, 1
  jmp join
pos:
  %r = add.i32 %x, 1
  jmp join
join:
  ret %r
end

fun reads_zero(%x: i32): i32
  regs %u: i32, %r: i32
entry:
  %r = add.i32 %x, %u
  ret %r
end
)");
  auto build = [&](std::string_view name) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    CHECK_EQ(verify_ssa(*ssa), std::string());
    return std::move(*ssa);
  };
  auto phis_in = [&](const Ssa& ssa, std::string_view label) {
    for (std::size_t bi = 0; bi < ssa.blocks.size(); ++bi)
      if (ssa.fn->blocks[bi].label == label) return ssa.blocks[bi].phis.size();
    return std::size_t{999};
  };
  // %i and %s are live around the loop, %c and %t are not: two phis, at the head only.
  Ssa loop = build("loop");
  CHECK_EQ(phis_in(loop, "head"), 2u);
  CHECK_EQ(phis_in(loop, "body"), 0u);
  CHECK_EQ(phis_in(loop, "done"), 0u);
  // %r is defined on both sides of the diamond: one phi at the join with two arguments.
  Ssa diamond = build("diamond");
  CHECK_EQ(phis_in(diamond, "join"), 1u);
  for (const SsaBlock& b : diamond.blocks)
    for (const SsaPhi& p : b.phis) CHECK_EQ(p.args.size(), 2u);
  // Copies and merged phis are gone after optimize_ssa; the loop keeps its two phis.
  {
    Module mm = load(R"(
fun copies(%x: i32, %y: i32): i32
  regs %a: i32, %b: i32, %r: i32, %dead: i32
entry:
  %a = mov %x
  %b = mov %a
  %dead = add.i32 %b, %y
  %r = add.i32 %b, %y
  ret %r
end
)");
    const Function& fn = *mm.find("copies");
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    std::size_t live = 0;
    for (const SsaInstr& si : ssa->blocks[0].instrs) live += !si.dead;
    CHECK_EQ(live, 2u);  // the add of %r and the ret
  }
  Ssa opt_loop = build("loop");
  optimize_ssa(opt_loop);
  CHECK_EQ(verify_ssa(opt_loop), std::string());
  CHECK_EQ(phis_in(opt_loop, "head"), 2u);
  // A register read before it is written is the zero of the entry.
  Ssa zero = build("reads_zero");
  std::size_t zeros = 0;
  for (const SsaValue& v : zero.values) zeros += v.def == SsaValue::Def::Zero;
  CHECK_EQ(zeros, 1u);
}

// Constant folding in optimize_ssa: operations on constants disappear, a constant operand becomes an immediate.
TEST(jit_ssa_fold) {
  Module m = load(R"(
fun folded(%x: i32): i32
  regs %a: i32, %b: i32, %c: i32, %d: i32, %r: i32
entry:
  %a = const.i32 6
  %b = const.i32 7
  %c = mul.i32 %a, %b
  %d = add.i32 %x, 0
  %r = div.i32 %d, %c
  ret %r
end

fun traps(%x: i32): i32
  regs %z: i32, %r: i32
entry:
  %z = const.i32 0
  %r = div.i32 %x, %z
  ret %r
end

fun stepper(%n: i32): i32
  regs %total: i32, %d: i32, %step: i32, %last: i32, %c: bool, %k: i32, %i: i32, %t: bool, %q: i32
entry:
  %total = const.i32 0
  %d = const.i32 4
  %step = const.i32 2
  %last = mov %n
  %c = gt.i32 %step, 0
  br %c, head, bad
bad:
  %q = div.i32 %step, 0
  jmp head
head:
  %c = le.i32 %d, %last
  br %c, body, done
body:
  %k = shl.i32 %d, %step
  %i = const.i32 0
  jmp inner
inner:
  %total = add.i32 %total, %k
  %i = add.i32 %i, 1
  %t = lt.i32 %i, %k
  br %t, inner, next
next:
  %d = add.i32 %d, %step
  jmp head
done:
  ret %total
end
)");
  auto optimized = [&](std::string_view name) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    return std::move(*ssa);
  };
  {
    Ssa ssa = optimized("folded");
    std::vector<const SsaInstr*> live;
    for (const SsaInstr& si : ssa.blocks[0].instrs)
      if (!si.dead) live.push_back(&si);
    REQUIRE(live.size() == 2u);  // div x, 42 and the ret: the constants and the copy are gone
    CHECK(live[0]->in.op == Op::Div);
    CHECK(live[0]->in.mod == static_cast<uint8_t>(TypeKind::I32));
    CHECK(live[0]->in.imm_b());
    CHECK_EQ(live[0]->in.imm, 42);
  }
  {
    Ssa ssa = optimized("traps");  // a division by a constant zero is not folded: it must still raise
    bool div = false;
    for (const SsaInstr& si : ssa.blocks[0].instrs) div |= !si.dead && si.in.op == Op::Div && si.in.mod == static_cast<uint8_t>(TypeKind::I32);
    CHECK(div);
  }
  {
    // `br %c` on a constant true: the `bad` block is unreachable and `head` loses a predecessor.
    Ssa ssa = optimized("stepper");
    std::size_t reachable = 0;
    for (const SsaBlock& blk : ssa.blocks) reachable += blk.reachable;
    CHECK_EQ(reachable, ssa.blocks.size() - 1);
    CHECK(!ssa.blocks[1].reachable);
    CHECK(ssa.blocks[0].instrs.back().in.op == Op::Jmp);
  }
  uint64_t osr = 0;
  for (int n : {0, 3, 4, 5, 12, 25}) {
    for (const char* fn : {"folded", "traps", "stepper"}) {
      const std::vector<Outcome> base = run_all(m, fn, {Value::of_i32(n * 100 + 7)}, {}, {});
      struct Thresholds {
        uint32_t calls, loops, t1_calls, t1_loops;
      };
      for (auto [calls, loops, t1_calls, t1_loops] : {Thresholds{0, 0, 0, 0}, {1, 2, 1, 2}, {3, 7, 5, 11}, {0, 3, 4000, 4000}}) {
        JitOptions o;
        o.tier_calls = calls;
        o.tier_loops = loops;
        o.t1_calls = t1_calls;
        o.t1_loops = t1_loops;
        o.ssa = true;
        JitStats stats;
        const std::vector<Outcome> got = run_all(m, fn, {Value::of_i32(n * 100 + 7)}, o, {}, &stats);
        osr += stats.osr_entries;
        for (std::size_t i = 0; i < base.size(); ++i) CHECK_EQ(got[i].show(), base[i].show());
      }
    }
  }
  CHECK(osr > 0);
}

// Null and bounds checks proven redundant in SSA views (elide_checks): the loops that are provably in range lose
// their checks, every other access keeps its check and raises as before.
TEST(jit_elide_checks) {
  Module m = load(R"(
fun for_sum(%a: ref<Array<i32>>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 0
  %n = array.len %a
  %c = lt.i32 %i, %n
  br %c, init, done
init:
  %n = sub.i32 %n, 1
  jmp body
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  jmp cont
cont:
  %c = eq.i32 %i, %n
  br %c, done, inc
inc:
  %i = add.i32 %i, 1
  jmp body
done:
  ret %s
end

fun while_sum(%a: ref<Array<i32>>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 0
  %n = array.len %a
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun scale(%a: ref<Array<i32>>, %k: i32): i32
  regs %i: i32, %n: i32, %c: bool, %v: i32, %w: i32
entry:
  %i = const.i32 0
  %n = array.len %a
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %w = mul.i32 %v, %k
  array.store.i32 %a, %i, %w
  %v = array.load.i32 %a, %i
  %i = add.i32 %i, 1
  jmp head
done:
  %w = array.load.i32 %a, 0
  ret %w
end

; one past the end: the check must stay
fun le_sum(%a: ref<Array<i32>>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 0
  %n = array.len %a
  jmp head
head:
  %c = le.i32 %i, %n
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; starts below zero
fun neg_start(%a: ref<Array<i32>>, %from: i32): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = mov %from
  %n = array.len %a
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; a different array length
fun other_len(%a: ref<Array<i32>>, %b: ref<Array<i32>>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 0
  %n = array.len %b
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; counts down, guarded by i >= 0, but may start past the end
fun down(%a: ref<Array<i32>>, %start: i32): i32
  regs %s: i32, %i: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = mov %start
  jmp head
head:
  %c = ge.i32 %i, 0
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = sub.i32 %i, 1
  jmp head
done:
  ret %s
end

fun nul_len(%a: ref<Array<i32>?>): i32
  regs %n: i32
entry:
  %n = array.len %a
  ret %n
end

fun first_twice(%a: ref<Array<i32>>, %i: i32): i32
  regs %x: i32, %y: i32, %r: i32
entry:
  %x = array.load.i32 %a, %i
  %y = array.load.i32 %a, %i
  %r = add.i32 %x, %y
  ret %r
end

fun make(%n: i32): ref<Array<i32>>
  regs %a: ref<Array<i32>>, %i: i32, %c: bool
entry:
  %a = array.new.i32 %n
  %i = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  array.store.i32 %a, %i, %i
  %i = add.i32 %i, 1
  jmp head
done:
  ret %a
end

fun run(%which: i32, %n: i32, %x: i32): i32
  regs %a: ref<Array<i32>>, %b: ref<Array<i32>>, %r: i32, %c: bool, %null: ref<Array<i32>?>, %three: i32
entry:
  %three = const.i32 3
  %a = call make(%n)
  %b = call make(%three)
  %null = const.null
  %c = eq.i32 %which, 0
  br %c, c0, t1
c0:
  %r = call for_sum(%a)
  ret %r
t1:
  %c = eq.i32 %which, 1
  br %c, c1, t2
c1:
  %r = call while_sum(%a)
  ret %r
t2:
  %c = eq.i32 %which, 2
  br %c, c2, t3
c2:
  %r = call scale(%a, %x)
  ret %r
t3:
  %c = eq.i32 %which, 3
  br %c, c3, t4
c3:
  %r = call le_sum(%a)
  ret %r
t4:
  %c = eq.i32 %which, 4
  br %c, c4, t5
c4:
  %r = call neg_start(%a, %x)
  ret %r
t5:
  %c = eq.i32 %which, 5
  br %c, c5, t6
c5:
  %r = call other_len(%a, %b)
  ret %r
t6:
  %c = eq.i32 %which, 6
  br %c, c6, t7
c6:
  %r = call down(%a, %x)
  ret %r
t7:
  %c = eq.i32 %which, 7
  br %c, c7, t8
c7:
  %r = call first_twice(%a, %x)
  ret %r
t8:
  %r = call nul_len(%null)
  ret %r
end
)");
  uint64_t elided = 0;
  for (int which = 0; which <= 8; ++which) {
    for (int n : {0, 1, 5, 40}) {
      for (int x : {-1, 0, 2, 4, 5, 39, 40, 41}) {
        std::vector<Value> args{Value::of_i32(which), Value::of_i32(n), Value::of_i32(x)};
        const std::vector<Outcome> base = run_all(m, "run", args, {}, {});
        struct Thresholds {
          uint32_t calls, loops, t1_calls, t1_loops;
        };
        for (auto [calls, loops, t1_calls, t1_loops] :
             {Thresholds{0, 0, 0, 0}, {1, 2, 1, 2}, {0, 3, 4000, 4000}, {3, 5, 6, 9}}) {
          for (bool inlining : {true, false}) {
            JitOptions o;
            o.tier_calls = calls;
            o.tier_loops = loops;
            o.t1_calls = t1_calls;
            o.t1_loops = t1_loops;
            o.ssa = true;
            o.inlining = inlining;
            JitStats stats;
            const std::vector<Outcome> got = run_all(m, "run", args, o, {}, &stats);
            elided += stats.checks_elided;
            for (std::size_t i = 0; i < base.size(); ++i) {
              if (got[i].show() != base[i].show()) {
                std::println(stderr, "  run({}, {}, {}) tier {}/{}/{}/{} inlining {}:\n  base: {}\n  got:  {}", which, n, x,
                             calls, loops, t1_calls, t1_loops, inlining, base[i].show(), got[i].show());
                CHECK(false);
              }
            }
          }
        }
      }
    }
  }
  CHECK(elided > 0);

  // Which functions lose which checks, straight from the SSA form.
  auto count = [&](std::string_view name) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    const uint32_t n = elide_checks(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    return n;
  };
  CHECK_EQ(count("for_sum"), 2u);   // null and bounds
  CHECK_EQ(count("while_sum"), 2u);
  CHECK_EQ(count("scale"), 7u);     // 3 null and 3 bounds checks in the loop, the null check after it; index 0 stays
  CHECK_EQ(count("le_sum"), 1u);    // only the null check: index n is out of range
  CHECK_EQ(count("neg_start"), 1u);
  CHECK_EQ(count("other_len"), 0u);  // i < len(b) says nothing about a
  CHECK_EQ(count("down"), 0u);       // i >= 0 but nothing bounds it above
  CHECK_EQ(count("first_twice"), 2u);  // the second load: null and bounds
}

// T1 code records receivers and branches (docs/jit.md, "T1: profiling").
TEST(jit_profile) {
  Module m = load(kInlineDispatch);
  JitOptions o;
  o.tier_calls = 0;  // tier 1 from the second call on
  Vm vm(m, {}, o);
  CHECK(vm.profile_of("poly_virt") == nullptr);
  for (int i = 0; i < 3; ++i) CHECK_EQ(vm.call("poly_virt", {})->as_i32(), 1 + 10 + 100 + 1000);
  const Profile* p = vm.profile_of("poly_virt");
  REQUIRE(p != nullptr);
  // The array holds one object of each of four classes; two calls ran tier 1.
  const Function& fn = *vm.module().find("poly_virt");
  std::size_t site = fn.calls.size();
  for (std::size_t i = 0; i < fn.calls.size(); ++i)
    if (p->receivers[i].total() != 0) site = i;
  REQUIRE(site < fn.calls.size());
  const ReceiverProfile& r = p->receivers[site];
  CHECK_EQ(r.other, 0u);
  std::vector<std::string> classes;
  for (const auto& e : r.entries) {
    CHECK_EQ(e.count, 2u);
    classes.push_back(e.mt ? e.mt->name : "?");
  }
  std::sort(classes.begin(), classes.end());
  CHECK(classes == (std::vector<std::string>{"Base", "Sub1", "Sub2", "Sub3"}));
  // The loop's branch: taken for every element, not taken at the end.
  std::size_t loop = fn.blocks.size();
  for (std::size_t i = 0; i < fn.blocks.size(); ++i)
    if (fn.blocks[i].label == "loop") loop = i;
  REQUIRE(loop < fn.blocks.size());
  CHECK_EQ(p->branches[loop].total, 10u);
  CHECK_EQ(p->branches[loop].taken, 8u);

  // More classes than a site has entries: the rest is counted as `other`.
  Module many = load(R"(
class A
  vmethod f(): i32 = A.f
end
class B extends A
  vmethod f(): i32 = A.f
end
class C extends A
  vmethod f(): i32 = A.f
end
class D extends A
  vmethod f(): i32 = A.f
end
class E extends A
  vmethod f(): i32 = A.f
end
class F extends A
  vmethod f(): i32 = A.f
end

fun A.f(%this: ref<A>): i32
  regs %r: i32
entry:
  %r = const.i32 1
  ret %r
end

fun call_f(%a: ref<A>): i32
  regs %t: i32
entry:
  %t = call.virt A::f(%a)
  ret %t
end

fun each(): i32
  regs %a: ref<A>, %s: i32, %t: i32
entry:
  %s = const.i32 0
  %a = new A
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  %a = new B
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  %a = new C
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  %a = new D
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  %a = new E
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  %a = new F
  %t = call call_f(%a)
  %s = add.i32 %s, %t
  ret %s
end
)");
  Vm vm2(many, {}, o);
  CHECK_EQ(vm2.call("each", {})->as_i32(), 6);
  const Profile* q = vm2.profile_of("call_f");
  REQUIRE(q != nullptr);
  // One site, six classes: the first call ran tier 0, then B..F; four fit.
  uint64_t total = 0, other = 0;
  for (const ReceiverProfile& rp : q->receivers) {
    total += rp.total();
    other += rp.other;
  }
  CHECK_EQ(total, 5u);
  CHECK_EQ(other, 1u);
}

TEST(jit_trap) {
  constexpr std::string_view kTrapSrc = R"(
fun direct_trap(%x: i32): i32
  regs %y: i32
entry:
  print.i32 %x
  jmp boom
boom:
  trap "direct boom"
end

fun leaf_trap(%fail: bool): i32
  regs %r: i32
entry:
  br %fail, boom, ok
boom:
  trap "leaf boom"
ok:
  %r = const.i32 42
  ret %r
end

fun call_leaf(%fail: bool): i32
  regs %r: i32
entry:
  %r = call leaf_trap(%fail)
  ret %r
end

fun callee_trap(%fail: bool): i32
  regs %r: i32
entry:
  br %fail, boom, ok
boom:
  trap "callee boom"
ok:
  %r = const.i32 7
  ret %r
end

fun caller_inlined(%fail: bool): i32
  regs %s: ref<String>, %r: i32
entry:
  %s = const.str "caller msg"
  %r = call callee_trap(%fail)
  %r = add.i32 %r, 1
  ret %r
end

fun callee_always_traps(): i32
entry:
  trap "always boom"
end

fun caller_always_traps(): i32
  regs %r: i32
entry:
  %r = call callee_always_traps()
  ret %r
end

fun const_br_trap(): i32
  regs %c: bool, %r: i32
entry:
  %r = const.i32 0
  print.i32 %r
  %c = const.bool false
  br %c, ok, boom
ok:
  %r = const.i32 1
  ret %r
boom:
  trap "const br boom"
end

fun main(%which: i32, %fail: bool): i32
  regs %c: bool, %r: i32
entry:
  %c = eq.i32 %which, 0
  br %c, b0, t1
b0:
  %r = call direct_trap(%which)
  ret %r
t1:
  %c = eq.i32 %which, 1
  br %c, b1, t2
b1:
  %r = call leaf_trap(%fail)
  ret %r
t2:
  %c = eq.i32 %which, 2
  br %c, b2, t3
b2:
  %r = call call_leaf(%fail)
  ret %r
t3:
  %c = eq.i32 %which, 3
  br %c, b3, t4
b3:
  %r = call caller_inlined(%fail)
  ret %r
t4:
  %c = eq.i32 %which, 4
  br %c, b4, b5
b4:
  %r = call caller_always_traps()
  ret %r
b5:
  %r = call const_br_trap()
  ret %r
end
)";
  Module m = load(kTrapSrc);
  m.entry = "main";

  // 1 & 2: Direct trap and leaf_no_frame trap (plus caller -> leaf_no_frame).
  {
    Vm vm(m);
    std::string out;
    vm.capture_output = &out;
    auto r0 = vm.call("direct_trap", std::vector{Value::of_i32(12)});
    REQUIRE(!r0.has_value());
    CHECK_EQ(out, "12\n");
    CHECK_EQ(r0.error(), "direct boom\n  at direct_trap (block 'boom')");

    auto ok = vm.call("leaf_trap", std::vector{Value::of_bool(false)});
    REQUIRE(ok.has_value());
    CHECK_EQ(ok->as_i32(), 42);

    auto r1 = vm.call("leaf_trap", std::vector{Value::of_bool(true)});
    REQUIRE(!r1.has_value());
    CHECK_EQ(r1.error(), "leaf boom\n  at leaf_trap (block 'boom')");

    auto r2 = vm.call("call_leaf", std::vector{Value::of_bool(true)});
    REQUIRE(!r2.has_value());
    CHECK_EQ(r2.error(), "leaf boom\n  at leaf_trap (block 'boom')\n  at call_leaf (block 'entry')");
  }

  // 3: Inlined callee with string-table remapping, and Trap-only callee (both ssa=false and ssa=true).
  for (bool use_ssa : {false, true}) {
    JitOptions o;
    o.tier_calls = 0;
    o.t1_calls = 1;
    o.inlining = true;
    o.ssa = use_ssa;
    Vm vm(m, {}, o);
    // Warm up caller_inlined through tier 0 -> tier 1 -> tier 2 (inlined).
    for (int i = 0; i < 2; ++i) {
      auto r = vm.call("caller_inlined", std::vector{Value::of_bool(false)});
      REQUIRE(r.has_value());
      CHECK_EQ(r->as_i32(), 8);
    }
    CHECK(vm.jit().stats().inlined > 0);
    if (use_ssa) CHECK(vm.jit().stats().ssa_views > 0);
    auto r = vm.call("caller_inlined", std::vector{Value::of_bool(true)});
    REQUIRE(!r.has_value());
    CHECK_EQ(r.error(), "callee boom\n  at callee_trap (block 'boom')\n  at caller_inlined (block 'entry')");

    // Also promote caller_always_traps (callee has no `ret`, only `trap`).
    for (int i = 0; i < 3; ++i) {
      auto rt = vm.call("caller_always_traps", {});
      REQUIRE(!rt.has_value());
      CHECK_EQ(rt.error(), "always boom\n  at callee_always_traps (block 'entry')\n  at caller_always_traps (block 'entry')");
    }
  }

  // 4: SSA unit verification (Trap is never dead-code-eliminated) and SSA-view JIT execution.
  for (std::string_view name : {"leaf_trap", "direct_trap", "const_br_trap"}) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    bool found_live_trap = false;
    for (const SsaBlock& blk : ssa->blocks) {
      if (!blk.reachable) continue;
      for (const SsaInstr& si : blk.instrs) {
        if (!si.dead && si.in.op == Op::Trap) found_live_trap = true;
      }
    }
    CHECK(found_live_trap);
  }
  {
    JitOptions o;
    o.tier_calls = 0;
    o.t1_calls = 1;
    o.inlining = false;
    o.ssa = true;
    Vm vm(m, {}, o);
    std::string out;
    vm.capture_output = &out;
    for (int i = 0; i < 3; ++i) {
      auto r = vm.call("const_br_trap", {});
      REQUIRE(!r.has_value());
      CHECK_EQ(r.error(), "const br boom\n  at const_br_trap (block 'boom')");
    }
    CHECK_EQ(out, "0\n0\n0\n");
    CHECK(vm.jit().stats().ssa_views > 0);
  }

  // 5: Precompiled code in a fresh VM (relocated Pc / Body / Helper).
  {
    std::vector<uint8_t> code;
    {
      Vm builder(m);
      code = builder.jit().precompile();
    }
    const std::vector<uint8_t> image = image::save(m, image::SaveOptions{.code = code});
    auto loaded = image::load_verified(image);
    REQUIRE(loaded.has_value());
    JitOptions o;
    o.precompiled = image::code_section(image);
    CHECK_EQ(o.precompiled.size(), code.size());
    Vm vm(*loaded, {}, o);

    std::string out;
    vm.capture_output = &out;
    auto r0 = vm.call("direct_trap", std::vector{Value::of_i32(99)});
    REQUIRE(!r0.has_value());
    CHECK_EQ(out, "99\n");
    CHECK_EQ(r0.error(), "direct boom\n  at direct_trap (block 'boom')");

    auto r1 = vm.call("leaf_trap", std::vector{Value::of_bool(true)});
    REQUIRE(!r1.has_value());
    CHECK_EQ(r1.error(), "leaf boom\n  at leaf_trap (block 'boom')");

    auto r2 = vm.call("call_leaf", std::vector{Value::of_bool(true)});
    REQUIRE(!r2.has_value());
    CHECK_EQ(r2.error(), "leaf boom\n  at leaf_trap (block 'boom')\n  at call_leaf (block 'entry')");

    auto r3 = vm.call("caller_inlined", std::vector{Value::of_bool(true)});
    REQUIRE(!r3.has_value());
    CHECK_EQ(r3.error(), "callee boom\n  at callee_trap (block 'boom')\n  at caller_inlined (block 'entry')");

    auto r4 = vm.call("caller_always_traps", {});
    REQUIRE(!r4.has_value());
    CHECK_EQ(r4.error(), "always boom\n  at callee_always_traps (block 'entry')\n  at caller_always_traps (block 'entry')");

    if (Vm(m).heap().stress()) {
      CHECK_EQ(vm.jit().stats().precompiled, 0u);
    } else {
      CHECK(vm.jit().stats().precompiled > 0);
      CHECK_EQ(vm.jit().stats().compiled, 0u);
    }
  }
}

TEST(jit_64bit_consts_ssa_and_inlining) {
  Module m = load(R"(
fun callee(%x: i64, %y: f64): i64
  regs %a: i64, %u: u64, %f: f64, %ok: bool, %r: i64
entry:
  %a = const.i64 7000000000000
  %a = add.i64 %a, %x
  %a = sub.i64 %a, -3000000000000
  %u = i64.to.u64 %a
  %u = xor.u64 %u, 9223372036854775808
  %f = const.f64 1.5
  %f = add.f64 %f, %y
  %ok = gt.f64 %f, 3.0
  br %ok, t, f
t:
  %r = u64.to.i64 %u
  ret %r
f:
  ret %a
end

fun caller(%n: i64, %x: i64, %y: f64): i64
  regs %acc: i64, %i: i64, %c: bool, %v: i64
entry:
  %acc = const.i64 1000000000000
  %i = const.i64 0
  jmp loop
loop:
  %c = lt.i64 %i, %n
  br %c, body, done
body:
  %v = call callee(%x, %y)
  %acc = add.i64 %acc, %v
  %acc = add.i64 %acc, 5000000000000
  %i = add.i64 %i, 1
  jmp loop
done:
  ret %acc
end

fun fold64(%x: i64): i64
  regs %a: i64, %b: i64, %c: i64, %r: i64
entry:
  %a = const.i64 3000000000000
  %b = const.i64 4000000000000
  %c = add.i64 %a, %b
  %r = add.i64 %x, %c
  ret %r
end
)");

  // SSA constant folding folds 64-bit constants into the SSA const pool.
  {
    const Function& fn = *m.find("fold64");
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    std::vector<const SsaInstr*> live;
    for (const SsaInstr& si : ssa->blocks[0].instrs)
      if (!si.dead) live.push_back(&si);
    REQUIRE(live.size() == 2u);
    CHECK(live[0]->in.op == Op::Add);
    CHECK(live[0]->in.mod == static_cast<uint8_t>(TypeKind::I64));
    CHECK(live[0]->in.imm_b());
    CHECK_EQ(ssa->const_value(live[0]->in), 7000000000000LL);
  }

  // Run caller and fold64 across baseline, tiered JIT + inlining + SSA.
  const Cfg cfg{.repeat = 3};
  const std::vector<Outcome> base_caller =
      run_all(m, "caller", {Value::of_i64(10), Value::of_i64(2000000000000LL), Value::of_f64(2.25)}, {}, cfg);
  const std::vector<Outcome> base_fold = run_all(m, "fold64", {Value::of_i64(1234567890123LL)}, {}, cfg);
  JitOptions o;
  o.tier_calls = 0;
  o.tier_loops = 0;
  o.t1_calls = 0;
  o.t1_loops = 0;
  o.inlining = true;
  o.ssa = true;
  JitStats stats;
  const std::vector<Outcome> opt_caller =
      run_all(m, "caller", {Value::of_i64(10), Value::of_i64(2000000000000LL), Value::of_f64(2.25)}, o, cfg, &stats);
  const std::vector<Outcome> opt_fold = run_all(m, "fold64", {Value::of_i64(1234567890123LL)}, o, cfg);
  CHECK(stats.inlined > 0);
  CHECK(stats.ssa_views > 0);
  for (std::size_t i = 0; i < base_caller.size(); ++i) CHECK_EQ(opt_caller[i].show(), base_caller[i].show());
  for (std::size_t i = 0; i < base_fold.size(); ++i) CHECK_EQ(opt_fold[i].show(), base_fold[i].show());
}

TEST(jit_switch) {
  constexpr std::string_view kSwitchSrc = R"(
fun dense(%x: i32): i32
  regs %r: i32
entry:
  switch %x, def, [-2 -> m2, -1 -> m1, 0 -> z, 1 -> p1, 2 -> p2, 4 -> p4]
m2:
  %r = const.i32 100
  ret %r
m1:
  %r = const.i32 200
  ret %r
z:
  %r = const.i32 300
  ret %r
p1:
  %r = const.i32 400
  ret %r
p2:
  %r = const.i32 500
  ret %r
p4:
  %r = const.i32 600
  ret %r
def:
  %r = const.i32 -99
  ret %r
end

fun sparse(%x: i32): i32
  regs %r: i32
entry:
  switch %x, def, [-2147483648 -> min, -100000 -> neg, 0 -> zero, 42 -> mid, 100000 -> pos, 2147483647 -> max]
min:
  %r = const.i32 1
  ret %r
neg:
  %r = const.i32 2
  ret %r
zero:
  %r = const.i32 3
  ret %r
mid:
  %r = const.i32 4
  ret %r
pos:
  %r = const.i32 5
  ret %r
max:
  %r = const.i32 6
  ret %r
def:
  %r = const.i32 -1
  ret %r
end

fun empty_sw(%x: i32): i32
  regs %r: i32
entry:
  switch %x, def, []
def:
  %r = add.i32 %x, 7
  ret %r
end

fun narrow(%a: i8, %b: u8, %c: char, %d: u32): i32
  regs %r1: i32, %r2: i32, %r3: i32, %r4: i32
entry:
  switch %a, d1, [-1 -> a_neg, 10 -> a_pos]
a_neg:
  %r1 = const.i32 1
  jmp s2
a_pos:
  %r1 = const.i32 2
  jmp s2
d1:
  %r1 = const.i32 3
  jmp s2
s2:
  switch %b, d2, [255 -> b_max, 0 -> b_zero]
b_max:
  %r2 = const.i32 10
  jmp s3
b_zero:
  %r2 = const.i32 20
  jmp s3
d2:
  %r2 = const.i32 30
  jmp s3
s3:
  switch %c, d3, [65 -> c_a, 97 -> c_la]
c_a:
  %r3 = const.i32 100
  jmp s4
c_la:
  %r3 = const.i32 200
  jmp s4
d3:
  %r3 = const.i32 300
  jmp s4
s4:
  switch %d, d4, [-1 -> u_max, 0 -> u_zero]
u_max:
  %r4 = const.i32 1000
  jmp done
u_zero:
  %r4 = const.i32 2000
  jmp done
d4:
  %r4 = const.i32 3000
  jmp done
done:
  %r1 = add.i32 %r1, %r2
  %r1 = add.i32 %r1, %r3
  %r1 = add.i32 %r1, %r4
  ret %r1
end

; Critical edges: multiple switch cases targeting the same join block that has SSA phis.
fun shared_phis(%x: i32, %y: i32): i32
  regs %v: i32, %w: i32
entry:
  %v = add.i32 %y, 5
  %w = const.i32 2
  switch %x, def, [0 -> join_a, 1 -> arm1, 2 -> join_a, 3 -> arm3, 4 -> join_b, 5 -> join_b]
arm1:
  %v = add.i32 %y, 10
  %w = const.i32 1
  jmp join_b
arm3:
  %v = add.i32 %y, 30
  %w = const.i32 3
  jmp join_a
def:
  %v = add.i32 %y, 99
  %w = const.i32 9
  jmp join_b
join_a:
  %v = add.i32 %v, %w
  jmp exit
join_b:
  %v = mul.i32 %v, %w
  jmp exit
exit:
  ret %v
end

fun id_i32(%v: i32): i32
entry:
  ret %v
end

; Critical edge where entry sets %v before switch and multiple arms + direct edges join with phis.
fun shared_phis_live(%x: i32, %y: i32): i32
  regs %a: i32, %b: i32
entry:
  %a = call id_i32(%y)
  %a = add.i32 %a, 1
  %b = mul.i32 %y, 2
  switch %x, join, [0 -> join, 1 -> arm1, 2 -> arm2, 3 -> join]
arm1:
  %a = add.i32 %a, 100
  %b = add.i32 %b, 10
  jmp join
arm2:
  %a = add.i32 %a, 200
  jmp join
join:
  %a = add.i32 %a, %b
  ret %a
end

fun fold_const_switch(%y: i32): i32
  regs %c1: i32, %k: i32, %r: i32
entry:
  %c1 = const.i32 1
  %k = add.i32 %c1, 2
  switch %k, def, [0 -> b0, 3 -> b3, 5 -> b5]
b0:
  %r = div.i32 %y, 0
  jmp join
b3:
  %r = add.i32 %y, 42
  jmp join
b5:
  %r = sub.i32 %y, 1
  jmp join
def:
  %r = const.i32 0
  jmp join
join:
  ret %r
end

fun fold_const_default(%y: i32): i32
  regs %k: i32, %r: i32
entry:
  %k = const.i32 99
  switch %k, def, [0 -> b0, 1 -> b1]
b0:
  %r = const.i32 10
  jmp join
b1:
  %r = const.i32 20
  jmp join
def:
  %r = add.i32 %y, 7
  jmp join
join:
  ret %r
end

fun callee_sw(%x: i32): i32
  regs %r: i32
entry:
  switch %x, def, [10 -> a, 20 -> b, 30 -> c, 40 -> d]
a:
  %r = const.i32 1
  ret %r
b:
  %r = const.i32 2
  ret %r
c:
  %r = const.i32 3
  ret %r
d:
  %r = const.i32 4
  ret %r
def:
  %r = const.i32 -1
  ret %r
end

fun caller_sw(%x: i32): i32
  regs %r: i32
entry:
  %r = call callee_sw(%x)
  %r = add.i32 %r, 100
  ret %r
end

fun loop_sw(%n: i32): i32
  regs %i: i32, %acc: i32, %m: i32, %c: bool
entry:
  %i = const.i32 0
  %acc = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %m = rem.i32 %i, 5
  switch %m, c_def, [0 -> c0, 1 -> c1, 2 -> c2, 3 -> c3]
c0:
  %acc = add.i32 %acc, 1
  jmp step
c1:
  %acc = add.i32 %acc, 2
  jmp step
c2:
  %acc = add.i32 %acc, 3
  jmp step
c3:
  %acc = add.i32 %acc, 4
  jmp step
c_def:
  %acc = add.i32 %acc, 5
  jmp step
step:
  %i = add.i32 %i, 1
  jmp head
done:
  ret %acc
end

fun main(%x: i32): i32
  regs %a: i32, %b: i32
entry:
  %a = call dense(%x)
  %b = call sparse(%x)
  %a = add.i32 %a, %b
  ret %a
end
)";

  Module m = load(kSwitchSrc);

  // Run at baseline, SSA+inlining+pinning (T2/T3), and tier-up.
  auto check_vm = [&](const JitOptions& opts) {
    Vm vm(m, {}, opts);
    auto call1 = [&](std::string_view name, Value a) { return vm.call(name, std::vector{a}); };
    auto call2 = [&](std::string_view name, Value a, Value b) { return vm.call(name, std::vector{a, b}); };
    // Dense switch.
    CHECK_EQ(call1("dense", Value::of_i32(-3))->as_i32(), -99);
    CHECK_EQ(call1("dense", Value::of_i32(-2))->as_i32(), 100);
    CHECK_EQ(call1("dense", Value::of_i32(-1))->as_i32(), 200);
    CHECK_EQ(call1("dense", Value::of_i32(0))->as_i32(), 300);
    CHECK_EQ(call1("dense", Value::of_i32(1))->as_i32(), 400);
    CHECK_EQ(call1("dense", Value::of_i32(2))->as_i32(), 500);
    CHECK_EQ(call1("dense", Value::of_i32(3))->as_i32(), -99);
    CHECK_EQ(call1("dense", Value::of_i32(4))->as_i32(), 600);
    CHECK_EQ(call1("dense", Value::of_i32(5))->as_i32(), -99);
    CHECK_EQ(call1("dense", Value::of_i32(std::numeric_limits<int32_t>::min()))->as_i32(), -99);
    CHECK_EQ(call1("dense", Value::of_i32(std::numeric_limits<int32_t>::max()))->as_i32(), -99);

    // Sparse switch with INT32_MIN / INT32_MAX.
    CHECK_EQ(call1("sparse", Value::of_i32(std::numeric_limits<int32_t>::min()))->as_i32(), 1);
    CHECK_EQ(call1("sparse", Value::of_i32(-100000))->as_i32(), 2);
    CHECK_EQ(call1("sparse", Value::of_i32(0))->as_i32(), 3);
    CHECK_EQ(call1("sparse", Value::of_i32(42))->as_i32(), 4);
    CHECK_EQ(call1("sparse", Value::of_i32(100000))->as_i32(), 5);
    CHECK_EQ(call1("sparse", Value::of_i32(std::numeric_limits<int32_t>::max()))->as_i32(), 6);
    CHECK_EQ(call1("sparse", Value::of_i32(-1))->as_i32(), -1);
    CHECK_EQ(call1("sparse", Value::of_i32(41))->as_i32(), -1);

    // Empty switch.
    CHECK_EQ(call1("empty_sw", Value::of_i32(35))->as_i32(), 42);

    // Narrow / unsigned / char scrutinees.
    CHECK_EQ(vm.call("narrow", std::vector<Value>{Value{Type::i8(), static_cast<uint64_t>(static_cast<int32_t>(-1))},
                                                  Value{Type::u8(), 255}, Value{Type::char_(), 65},
                                                  Value{Type::u32(), 0xFFFFFFFFu}})
                 ->as_i32(),
             1 + 10 + 100 + 1000);
    CHECK_EQ(vm.call("narrow", std::vector<Value>{Value{Type::i8(), 10}, Value{Type::u8(), 0}, Value{Type::char_(), 97},
                                                  Value{Type::u32(), 0}})
                 ->as_i32(),
             2 + 20 + 200 + 2000);
    CHECK_EQ(vm.call("narrow", std::vector<Value>{Value{Type::i8(), 5}, Value{Type::u8(), 1}, Value{Type::char_(), 66},
                                                  Value{Type::u32(), 7}})
                 ->as_i32(),
             3 + 30 + 300 + 3000);

    // Shared target phis / critical edges.
    CHECK_EQ(call2("shared_phis", Value::of_i32(0), Value::of_i32(5))->as_i32(), 12);
    CHECK_EQ(call2("shared_phis", Value::of_i32(1), Value::of_i32(5))->as_i32(), 15);
    CHECK_EQ(call2("shared_phis", Value::of_i32(2), Value::of_i32(5))->as_i32(), 12);
    CHECK_EQ(call2("shared_phis", Value::of_i32(3), Value::of_i32(5))->as_i32(), 38);
    CHECK_EQ(call2("shared_phis", Value::of_i32(4), Value::of_i32(5))->as_i32(), 20);
    CHECK_EQ(call2("shared_phis", Value::of_i32(99), Value::of_i32(5))->as_i32(), 936);

    CHECK_EQ(call2("shared_phis_live", Value::of_i32(0), Value::of_i32(10))->as_i32(), 11 + 20);
    CHECK_EQ(call2("shared_phis_live", Value::of_i32(1), Value::of_i32(10))->as_i32(), 111 + 30);
    CHECK_EQ(call2("shared_phis_live", Value::of_i32(2), Value::of_i32(10))->as_i32(), 211 + 20);
    CHECK_EQ(call2("shared_phis_live", Value::of_i32(3), Value::of_i32(10))->as_i32(), 11 + 20);
    CHECK_EQ(call2("shared_phis_live", Value::of_i32(9), Value::of_i32(10))->as_i32(), 11 + 20);

    // Constant-folded switches.
    CHECK_EQ(call1("fold_const_switch", Value::of_i32(8))->as_i32(), 50);
    CHECK_EQ(call1("fold_const_default", Value::of_i32(8))->as_i32(), 15);

    // Inlining a callee with switch.
    CHECK_EQ(call1("caller_sw", Value::of_i32(20))->as_i32(), 102);
    CHECK_EQ(call1("caller_sw", Value::of_i32(99))->as_i32(), 99);

    // Loop + switch (tier-up & OSR).
    for (int r = 0; r < 4; ++r) CHECK_EQ(call1("loop_sw", Value::of_i32(100))->as_i32(), 20 * (1 + 2 + 3 + 4 + 5));
  };

  check_vm({});  // default tiering
  {
    JitOptions tier_fast;
    tier_fast.tier_calls = 1;
    tier_fast.tier_loops = 5;
    tier_fast.t1_calls = 2;
    tier_fast.t1_loops = 10;
    tier_fast.inlining = true;
    tier_fast.ssa = true;
    tier_fast.pin_loops = true;
    check_vm(tier_fast);
  }

  // Verify SSA constant folding directly folds switch to jmp and prunes unreachable blocks.
  for (std::string_view name : {"fold_const_switch", "fold_const_default"}) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    CHECK_EQ(ssa->blocks[0].instrs.back().in.op, Op::Jmp);
    std::size_t reachable = 0;
    for (const SsaBlock& b : ssa->blocks) reachable += b.reachable;
    CHECK_EQ(reachable, 3u);  // entry, taken arm, join
  }

  // Verify ssa_view runs on shared_phis_live (critical edge splitting).
  {
    // Trigger ssa_view on shared_phis_live via tier-up (inlining=false so shared_phis_live keeps its call & frame).
    JitOptions o;
    o.tier_calls = 0;
    o.t1_calls = 1;
    o.inlining = false;
    o.ssa = true;
    Vm vm2(m, {}, o);
    for (int i = 0; i < 4; ++i)
      CHECK_EQ(vm2.call("shared_phis_live", std::vector{Value::of_i32(i % 4), Value::of_i32(7)})->as_i32(),
               i % 4 == 1 ? 8 + 100 + 14 + 10 : i % 4 == 2 ? 8 + 200 + 14 : 8 + 14);
    CHECK(vm2.jit().stats().ssa_views > 0);
  }

  // Precompiled code test (position-independent jump tables & binary search).
  {
    std::vector<uint8_t> code;
    {
      Vm builder(m);
      code = builder.jit().precompile();
    }
    const std::vector<uint8_t> img = image::save(m, image::SaveOptions{.code = code});
    auto loaded = image::load_verified(img);
    REQUIRE(loaded.has_value());
    JitOptions o;
    o.precompiled = image::code_section(img);
    CHECK_EQ(o.precompiled.size(), code.size());
    Vm vm(*loaded, {}, o);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(-2)})->as_i32(), 100 - 1);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(0)})->as_i32(), 300 + 3);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(4)})->as_i32(), 600 - 1);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(42)})->as_i32(), -99 + 4);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(std::numeric_limits<int32_t>::min())})->as_i32(), -99 + 1);
    CHECK_EQ(vm.call("main", std::vector{Value::of_i32(std::numeric_limits<int32_t>::max())})->as_i32(), -99 + 6);
    if (!vm.heap().stress()) CHECK_EQ(vm.jit().stats().compiled, 0u);
  }
}

TEST(code_section_identity) {
  CompiledBody body{7, {}, {}, {}};
  body.args = {"String", "String?"};
  std::vector<uint8_t> bytes = write_code(std::span<const CompiledBody>(&body, 1));
  auto back = read_code(bytes);
  REQUIRE(back.has_value());
  REQUIRE(back->size() == 1);
  CHECK_EQ((*back)[0].fn_index, 7u);
  CHECK((*back)[0].args == std::vector<std::string>({"String", "String?"}));

  std::vector<uint8_t> zeros(8, 0);
  auto old = read_code(zeros);
  REQUIRE(!old.has_value());
  CHECK(old.error().find("incompatible code section") != std::string::npos);
  std::vector<uint8_t> ones(8, 1);
  auto older = read_code(ones);
  REQUIRE(!older.has_value());
  CHECK(older.error().find("incompatible code section") != std::string::npos);

  bytes[4] = 2;  // version, little endian
  auto ver = read_code(bytes);
  REQUIRE(!ver.has_value());
  CHECK(ver.error().find("incompatible code section") != std::string::npos);
}
