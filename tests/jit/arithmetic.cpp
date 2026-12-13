#include "jit/support.h"

namespace {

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
