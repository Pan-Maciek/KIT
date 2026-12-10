// Closures in IR, Image v7, Interpreter, GC, and Baseline JIT (P3a).

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/verifier.h"
#include "test.h"
#include "vm/interpreter.h"

using namespace kit;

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

std::string verify_errors(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  if (!m) return "<parse error> " + m.error();
  std::string all;
  for (const auto& e : verify(*m)) all += e + "\n";
  return all;
}

void expect_rejected(std::string_view src, std::string_view needle) {
  std::string errs = verify_errors(src);
  if (errs.find(needle) == std::string::npos) {
    std::println(stderr, "  expected verifier error containing: {}\n  got: {}", needle,
                 errs.empty() ? "<no errors>" : errs);
    CHECK(false);
  }
}

void expect_parse_error(std::string_view src, std::string_view needle) {
  auto m = parse_module(src, "t.kir");
  REQUIRE(!m.has_value());
  if (m.error().find(needle) == std::string::npos) {
    std::println(stderr, "  expected parse error containing: {}\n  got: {}", needle, m.error());
    CHECK(false);
  }
}

JitOptions interp_only() {
  JitOptions o;
  o.enabled = false;
  return o;
}

JitOptions jit_opts(uint32_t threshold) {
  JitOptions o;
  o.enabled = true;
  o.threshold = threshold;
  return o;
}

struct Outcome {
  bool ok = false;
  Value value;
  std::string error, out, err;

  bool operator==(const Outcome& o) const {
    if (ok != o.ok || error != o.error || out != o.out || err != o.err) return false;
    if (!ok) return true;
    if (value.type != o.value.type) return false;
    return value.type.is_ref() ? (value.bits == 0) == (o.value.bits == 0) : value.bits == o.value.bits;
  }
  std::string show() const {
    return (ok ? std::format("ok {}", value.to_string()) : std::format("error: {}", error)) +
           std::format("\n    out: {:?}\n    err: {:?}", out, err);
  }
  int32_t as_i32() const {
    if (!ok) std::println(stderr, "  unexpected error: {}", error);
    REQUIRE(ok);
    return value.as_i32();
  }
};

struct Cfg {
  HeapOptions heap{};
  std::size_t max_frames = 100'000;
  int repeat = 4;
};

std::vector<Outcome> run_all(const Module& m, std::string_view fn, const std::vector<Value>& args, JitOptions o,
                             const Cfg& cfg, JitStats* stats = nullptr) {
  Interpreter interp(m, cfg.heap, std::move(o));
  interp.max_frames = cfg.max_frames;
  std::vector<Outcome> all;
  for (int i = 0; i < cfg.repeat; ++i) {
    Outcome oc;
    interp.capture_output = &oc.out;
    interp.capture_stderr = &oc.err;
    auto r = interp.call(fn, args);
    oc.ok = r.has_value();
    if (r) oc.value = *r;
    else oc.error = r.error();
    all.push_back(std::move(oc));
  }
  if (stats && interp.jit()) *stats = interp.jit()->stats();
  return all;
}

// Runs in interpreter, JIT threshold 0, JIT threshold 1, JIT threshold 3, AND
// GC stress (both interpreter and JIT threshold 0); every outcome must match.
Outcome same(const Module& m, std::string_view fn, std::vector<Value> args = {}, Cfg cfg = {}) {
  std::vector<Outcome> base = run_all(m, fn, args, interp_only(), cfg);
  for (uint32_t t : {0u, 1u, 3u}) {
    JitStats stats;
    std::vector<Outcome> got = run_all(m, fn, args, jit_opts(t), cfg, &stats);
    for (std::size_t i = 0; i < base.size(); ++i) {
      if (!(got[i] == base[i])) {
        std::println(stderr, "  {} (threshold {}, call {}):\n  interpreter: {}\n  jit:         {}", fn, t, i,
                     base[i].show(), got[i].show());
        CHECK(false);
      }
    }
    bool ran = base[0].ok || base[0].error.find("\n  at ") != std::string::npos;
    if (t == 0 && ran && stats.compiled == 0) {
      std::println(stderr, "  {}: nothing was compiled", fn);
      CHECK(false);
    }
  }
  if (!cfg.heap.stress && cfg.heap.max_size >= (1u << 20)) {
    Cfg stress_cfg = cfg;
    stress_cfg.heap.stress = true;
    stress_cfg.repeat = 2;
    for (bool use_jit : {false, true}) {
      std::vector<Outcome> got = run_all(m, fn, args, use_jit ? jit_opts(0) : interp_only(), stress_cfg);
      for (std::size_t i = 0; i < got.size(); ++i) {
        if (!(got[i] == base[i])) {
          std::println(stderr, "  {} (gc-stress jit={}, call {}):\n  base: {}\n  got:  {}", fn, use_jit, i,
                       base[i].show(), got[i].show());
          CHECK(false);
        }
      }
    }
  }
  return base[0];
}

void put_u32(std::vector<uint8_t>& b, std::size_t off, uint32_t v) { std::memcpy(b.data() + off, &v, 4); }
void put_u64(std::vector<uint8_t>& b, std::size_t off, uint64_t v) { std::memcpy(b.data() + off, &v, 8); }

uint32_t read_u32(const std::vector<uint8_t>& b, std::size_t off) {
  uint32_t v = 0;
  std::memcpy(&v, b.data() + off, 4);
  return v;
}
uint64_t read_u64(const std::vector<uint8_t>& b, std::size_t off) {
  uint64_t v = 0;
  std::memcpy(&v, b.data() + off, 8);
  return v;
}

void fix_checksum(std::vector<uint8_t>& b) {
  put_u64(b, image::kChecksumOffset, 0);
  uint64_t sum = image::fnv1a64(b);
  put_u64(b, image::kChecksumOffset, sum);
}

std::pair<std::size_t, std::size_t> find_section(const std::vector<uint8_t>& b, image::SectionKind kind) {
  uint32_t count = read_u32(b, 16);
  for (uint32_t i = 0; i < count; ++i) {
    std::size_t e = image::kHeaderSize + i * image::kSectionEntrySize;
    if (read_u32(b, e) == static_cast<uint32_t>(kind)) {
      return {static_cast<std::size_t>(read_u64(b, e + 8)), static_cast<std::size_t>(read_u64(b, e + 16))};
    }
  }
  REQUIRE(false);
  return {0, 0};
}

}  // namespace

TEST(closures_roundtrip) {
  constexpr std::string_view kSrc = R"(
class Box<T>
  field val: T
end

fun lam_zero(%env: ref): void
entry:
  ret
end

fun lam_add(%env: ref, %x: i64): bool captures i32, ref<Box<i32>>
  regs %k: i32, %b: ref<Box<i32>>, %v: i32, %sum: i32, %sum64: i64, %res: bool
entry:
  %k = closure.cap %env, 0
  %b = closure.cap %env, 1
  %v = field.load.i32 %b, Box<i32>::val
  %sum = add.i32 %k, %v
  %sum64 = i32.to.i64 %sum
  %res = eq.i64 %sum64, %x
  ret %res
end

fun lam_id<T>(%env: ref, %x: T): T captures ref<Box<T>>
  regs %b: ref<Box<T>>, %v: T
entry:
  %b = closure.cap %env, 0
  %v = field.load.t %b, Box<T>::val
  field.store.t %b, Box<T>::val, %x
  ret %v
end

fun main(%f: ref<fn<(fn<(i32) -> i32>, Box<i32>?) -> String[]>>): ref<fn<() -> void>?>
  regs %z: ref<fn<() -> void>>, %zn: ref<fn<() -> void>?>, %c: i32, %two: i32, %nine: i32
  regs %b: ref<Box<i32>>, %g: ref<fn<(i64) -> bool>>, %r: bool, %c64: i64, %idfn: ref<fn<(i32) -> i32>>, %n: i32
entry:
  %z = closure.new lam_zero() !site 1
  closure.call %z()
  %zn = mov %z
  %c = const.i32 40
  %two = const.i32 2
  %b = new Box<i32>
  field.store.i32 %b, Box<i32>::val, %two
  %g = closure.new lam_add(%c, %b) !site 2
  %c64 = const.i64 42
  %r = closure.call %g(%c64)
  %idfn = closure.new lam_id<i32>(%b) !site 3
  %nine = const.i32 9
  %n = closure.call %idfn(%nine)
  ret %zn
end
)";
  Module m = load(kSrc);
  std::string text = print_module(m);
  Module reparsed = load(text);
  CHECK(m == reparsed);
  CHECK_EQ(print_module(reparsed), text);

  std::vector<uint8_t> bytes = image::save(m);
  auto loaded = image::load(bytes);
  if (!loaded) std::println(stderr, "  image load: {}", loaded.error());
  REQUIRE(loaded.has_value());
  CHECK(m == *loaded);
  CHECK(image::save(*loaded) == bytes);
}

TEST(closures_image_corruption) {
  constexpr std::string_view kSrc = R"(
fun lam(%env: ref, %x: i32): i32 captures i32
  regs %c: i32, %s: i32
entry:
  %c = closure.cap %env, 0
  %s = add.i32 %c, %x
  ret %s
end

fun main(): i32
  regs %c: i32, %five: i32, %f: ref<fn<(i32) -> i32>>, %r: i32
entry:
  %c = const.i32 10
  %five = const.i32 5
  %f = closure.new lam(%c)
  %r = closure.call %f(%five)
  ret %r
end
)";
  Module m = load(kSrc);
  std::vector<uint8_t> base = image::save(m);
  REQUIRE(image::load(base).has_value());

  auto [types_off, types_size] = find_section(base, image::SectionKind::Types);
  std::size_t func_tag_off = 0;
  for (std::size_t off = types_off + 4; off < types_off + types_size; ++off) {
    if ((base[off] & 0x7Fu) == 20) {
      func_tag_off = off;
      break;
    }
  }
  REQUIRE(func_tag_off != 0);
  // Bad return type index in kTagFunc.
  {
    auto b = base;
    put_u32(b, func_tag_off + 1, 9999);
    fix_checksum(b);
    auto r = image::load(b);
    REQUIRE(!r.has_value());
    CHECK(r.error().find("not an earlier type") != std::string::npos);
  }
  // Bad parameter type index in kTagFunc.
  {
    auto b = base;
    put_u32(b, func_tag_off + 9, 9999);
    fix_checksum(b);
    auto r = image::load(b);
    REQUIRE(!r.has_value());
    CHECK(r.error().find("not an earlier type") != std::string::npos);
  }
  // Invalid u8 parameter inside kTagFunc.
  {
    Module m2 = load(R"(
class Bytes
  field b: ref<u8[]>
end
fun lam(%env: ref, %x: i32): i32
entry:
  ret %x
end
fun main(): i32
  regs %one: i32, %f: ref<fn<(i32) -> i32>>, %r: i32
entry:
  %one = const.i32 1
  %f = closure.new lam()
  %r = closure.call %f(%one)
  ret %r
end
)");
    std::vector<uint8_t> b2 = image::save(m2);
    auto [t2_off, t2_size] = find_section(b2, image::SectionKind::Types);
    (void)t2_size;
    std::size_t ftag = 0;
    uint32_t u8_idx = UINT32_MAX;
    std::size_t p = t2_off + 4;
    uint32_t ntypes = read_u32(b2, t2_off);
    for (uint32_t ti = 0; ti < ntypes; ++ti) {
      uint8_t tag = b2[p] & 0x7Fu;
      if (tag == static_cast<uint8_t>(TypeKind::U8)) u8_idx = ti;
      if (tag == 20) {
        ftag = p;
        break;
      }
      ++p;
      if (tag == 16) {
        p += 4;
        uint32_t argc = read_u32(b2, p);
        p += 4 + argc * 4;
      } else if (tag == 18) {
        p += 4;
      } else if (tag == 19) {
        p += 8;
      }
    }
    REQUIRE(u8_idx != UINT32_MAX);
    REQUIRE(ftag != 0);
    put_u32(b2, ftag + 9, u8_idx);
    fix_checksum(b2);
    auto r = image::load(b2);
    REQUIRE(!r.has_value());
    CHECK(r.error().find("invalid parameter type in function type") != std::string::npos);
  }
}

TEST(closures_verifier_rejections) {
  expect_rejected("class fn\nend\n", "reserved");
  expect_parse_error("fun f<fn>(%x: fn): fn\nentry:\n  ret %x\nend\n", "is a reserved type name");

  expect_rejected("fun f(%x: ref<fn<(u8) -> i32>>): void\nentry:\n  ret\nend\n", "not a register type");
  expect_rejected("fun f(%x: ref<fn<(i32) -> u8>>): void\nentry:\n  ret\nend\n", "not a register type");
  expect_rejected("fun f(%x: ref<fn<() -> i32>>): void captures u8\nentry:\n  ret\nend\n", "capture 0 has type u8");
  expect_parse_error("fun f(%x: ref<fn<(void) -> i32>>): void\nentry:\n  ret\nend\n", "'void' is not an element type");

  expect_rejected(R"(
fun lam(%env: ref): i32 captures i32
  regs %x: i32
entry:
  %x = closure.cap %env, 0
  ret %x
end
fun main(%r: ref): i32
  regs %y: i32
entry:
  %y = call lam(%r)
  ret %y
end
)",
                  "cannot directly call capturing closure");

  expect_rejected("extern fun ext(%env: ref): i32 captures i32\n", "extern function cannot have captures");
  expect_rejected(R"(
extern fun ext(%env: ref): i32
fun main(): ref<fn<() -> i32>>
  regs %f: ref<fn<() -> i32>>
entry:
  %f = closure.new ext()
  ret %f
end
)",
                  "extern function 'ext' cannot be wrapped in a closure");

  expect_rejected(R"(
fun bad(): i32
  regs %k: i32
entry:
  %k = const.i32 1
  ret %k
end
fun main(): ref<fn<() -> i32>>
  regs %f: ref<fn<() -> i32>>
entry:
  %f = closure.new bad()
  ret %f
end
)",
                  "must take 'ref' as its first parameter");

  expect_rejected(R"(
class Box<T>
  field v: T
end
fun m<this T>(%this: ref<Box<T>>): T
  regs %v: T
entry:
  %v = field.load.t %this, Box<T>::v
  ret %v
end
fun main(): ref<fn<() -> i32>>
  regs %f: ref<fn<() -> i32>>
entry:
  %f = closure.new m<i32>()
  ret %f
end
)",
                  "cannot have 'this' type parameters");

  expect_rejected(R"(
fun lam(%env: ref): i32 captures i32
  regs %x: i32
entry:
  %x = closure.cap %env, 0
  ret %x
end
fun main(): ref<fn<() -> i32>>
  regs %f: ref<fn<() -> i32>>
entry:
  %f = closure.new lam()
  ret %f
end
)",
                  "expects 1 capture(s), got 0");

  expect_rejected(R"(
fun lam(%env: ref): i32 captures i32
  regs %x: i32
entry:
  %x = closure.cap %env, 0
  ret %x
end
fun main(): ref<fn<() -> i32>>
  regs %b: bool, %f: ref<fn<() -> i32>>
entry:
  %b = const.bool true
  %f = closure.new lam(%b)
  ret %f
end
)",
                  "has type bool, expected i32");

  expect_rejected(R"(
fun lam(%env: ref, %x: i32): i32
entry:
  ret %x
end
fun main(): ref<fn<(i64) -> i32>>
  regs %f: ref<fn<(i64) -> i32>>
entry:
  %f = closure.new lam()
  ret %f
end
)",
                  "expected ref<fn<(i32) -> i32>>");

  expect_rejected(R"(
fun f(%env: ref): i32
  regs %x: i32
entry:
  %x = closure.cap %env, 0
  ret %x
end
)",
                  "'closure.cap' used in non-capturing function");

  expect_rejected(R"(
fun f(%env: ref, %other: ref): i32 captures i32
  regs %x: i32
entry:
  %x = closure.cap %other, 0
  ret %x
end
)",
                  "'closure.cap' must read from parameter 0");

  expect_rejected(R"(
fun f(%env: ref): i32 captures i32
  regs %x: i32
entry:
  %x = closure.cap %env, 1
  ret %x
end
)",
                  "closure capture index 1 out of range");

  expect_rejected(R"(
fun f(%env: ref): i64 captures i32
  regs %x: i64
entry:
  %x = closure.cap %env, 0
  ret %x
end
)",
                  "has type i64, expected i32");

  expect_rejected(R"(
fun main(%r: ref): void
entry:
  closure.call %r()
  ret
end
)",
                  "expected a function type");

  expect_rejected(R"(
fun main(%f: ref<fn<(i32) -> i32>>): i32
  regs %r: i32
entry:
  %r = closure.call %f()
  ret %r
end
)",
                  "expects 1 argument(s), got 0");

  expect_rejected(R"(
fun main(%f: ref<fn<() -> void>>): i32
  regs %r: i32
entry:
  %r = closure.call %f()
  ret %r
end
)",
                  "closure returns void; cannot assign its result");

  expect_rejected(R"(
fun main(): void
  regs %f: ref<fn<() -> void>>
entry:
  closure.call %f()
  ret
end
)",
                  "register %f may be read before it is written");
}

TEST(closures_zero_capture_singleton) {
  Module m = load(R"(
fun zero(%env: ref, %x: i32): i32
  regs %y: i32
entry:
  %y = add.i32 %x, 7
  ret %y
end

fun get_zero(): ref<fn<(i32) -> i32>>
  regs %f: ref<fn<(i32) -> i32>>
entry:
  %f = closure.new zero()
  ret %f
end

fun call_many(): i32
  regs %i: i32, %sum: i32, %f: ref<fn<(i32) -> i32>>, %v: i32, %cmp: bool, %same: bool, %f2: ref<fn<(i32) -> i32>>
entry:
  %i = const.i32 0
  %sum = const.i32 0
  jmp loop
loop:
  %cmp = lt.i32 %i, 100
  br %cmp, body, done
body:
  %f = closure.new zero()
  %f2 = closure.new zero()
  %same = eq.ref %f, %f2
  br %same, ok, bad
ok:
  %v = closure.call %f(%i)
  %sum = add.i32 %sum, %v
  %i = add.i32 %i, 1
  jmp loop
bad:
  %sum = const.i32 -1
  ret %sum
done:
  ret %sum
end
)");

  CHECK_EQ(same(m, "call_many").as_i32(), 5650);

  for (bool use_jit : {false, true}) {
    Interpreter interp(m, {}, use_jit ? jit_opts(0) : interp_only());
    auto f1 = interp.call("get_zero", {});
    auto f2 = interp.call("get_zero", {});
    REQUIRE(f1.has_value() && f2.has_value());
    CHECK_EQ(f1->bits, f2->bits);
    CHECK(interp.heap().in_image(reinterpret_cast<void*>(f1->bits)));
    CHECK(!interp.heap().in_heap(reinterpret_cast<void*>(f1->bits)));

    uint64_t before = interp.heap().stats().objects_allocated;
    auto res = interp.call("call_many", {});
    REQUIRE(res.has_value());
    CHECK_EQ(res->as_i32(), 5650);
    CHECK_EQ(interp.heap().stats().objects_allocated, before);
  }
}

TEST(closures_captures_cell_large_and_gc) {
  Module m = load(R"(
class Cell
  field n: i32
end

fun step_lam(%env: ref): i32 captures ref<Cell>, i32
  regs %cell: ref<Cell>, %delta: i32, %cur: i32, %next: i32
entry:
  %cell = closure.cap %env, 0
  %delta = closure.cap %env, 1
  %cur = field.load.i32 %cell, Cell::n
  %next = add.i32 %cur, %delta
  field.store.i32 %cell, Cell::n, %next
  ret %next
end

fun read_lam(%env: ref): i32 captures ref<Cell>
  regs %cell: ref<Cell>, %cur: i32
entry:
  %cell = closure.cap %env, 0
  %cur = field.load.i32 %cell, Cell::n
  ret %cur
end

fun mixed_lam(%env: ref, %x: i32): i32 captures i32, ref<String>, f64, ref<Cell>, bool, ref<fn<(i32) -> i32>>
  regs %c0: i32, %s: ref<String>, %d: f64, %cell: ref<Cell>, %b: bool, %fn_cap: ref<fn<(i32) -> i32>>
  regs %slen: i32, %di: i32, %cn: i32, %fr: i32, %acc: i32
entry:
  %c0 = closure.cap %env, 0
  %s = closure.cap %env, 1
  %d = closure.cap %env, 2
  %cell = closure.cap %env, 3
  %b = closure.cap %env, 4
  %fn_cap = closure.cap %env, 5
  %slen = string.len %s
  %di = f64.to.i32 %d
  %cn = field.load.i32 %cell, Cell::n
  %fr = closure.call %fn_cap(%x)
  %acc = add.i32 %c0, %slen
  %acc = add.i32 %acc, %di
  %acc = add.i32 %acc, %cn
  %acc = add.i32 %acc, %fr
  br %b, add_one, done
add_one:
  %acc = add.i32 %acc, 1
  jmp done
done:
  ret %acc
end

fun add1(%env: ref, %x: i32): i32
  regs %y: i32
entry:
  %y = add.i32 %x, 1
  ret %y
end

fun test_escaping_cell(): i32
  regs %cell: ref<Cell>, %ten: i32, %five: i32, %inc: ref<fn<() -> i32>>, %rd: ref<fn<() -> i32>>
  regs %a: i32, %b: i32, %c: i32, %sum: i32
entry:
  %ten = const.i32 10
  %five = const.i32 5
  %cell = new Cell
  field.store.i32 %cell, Cell::n, %ten
  %inc = closure.new step_lam(%cell, %five)
  %rd = closure.new read_lam(%cell)
  %a = closure.call %inc()
  %b = closure.call %inc()
  %c = closure.call %rd()
  %sum = add.i32 %a, %b
  %sum = add.i32 %sum, %c
  ret %sum
end

fun test_mixed_and_last_use(): i32
  regs %c0: i32, %one: i32, %three: i32, %ten: i32, %s: ref<String>, %d: f64, %cell: ref<Cell>, %b: bool
  regs %fn_cap: ref<fn<(i32) -> i32>>, %m: ref<fn<(i32) -> i32>?>, %r1: i32, %r2: i32, %sum: i32
entry:
  %one = const.i32 1
  %three = const.i32 3
  %ten = const.i32 10
  %cell = new Cell
  field.store.i32 %cell, Cell::n, %three
  %s = const.str "hello"
  %d = const.f64 4.0
  %b = const.bool true
  %fn_cap = closure.new add1()
  %c0 = add.i32 %one, 1
  %m = closure.new mixed_lam(%c0, %s, %d, %cell, %b, %fn_cap)
  %r1 = closure.call %m(%ten)
  %r2 = closure.call %m(%ten)
  %sum = add.i32 %r1, %r2
  ret %sum
end

fun big_lam(%env: ref): i32 captures i32, ref<Cell>, i32, ref<Cell>, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32
  regs %s: i32, %v0: i32, %c1: ref<Cell>, %v2: i32, %c3: ref<Cell>, %v: i32
entry:
  %v0 = closure.cap %env, 0
  %c1 = closure.cap %env, 1
  %v2 = closure.cap %env, 2
  %c3 = closure.cap %env, 3
  %s = add.i32 %v0, %v2
  %v = field.load.i32 %c1, Cell::n
  %s = add.i32 %s, %v
  %v = field.load.i32 %c3, Cell::n
  %s = add.i32 %s, %v
  %v = closure.cap %env, 14
  %s = add.i32 %s, %v
  %v = closure.cap %env, 15
  %s = add.i32 %s, %v
  ret %s
end

fun test_large_closure(): i32
  regs %c1: ref<Cell>, %c3: ref<Cell>, %k100: i32, %k200: i32, %v: i32, %k14: i32, %k15: i32, %f: ref<fn<() -> i32>>, %r: i32
entry:
  %k100 = const.i32 100
  %k200 = const.i32 200
  %c1 = new Cell
  field.store.i32 %c1, Cell::n, %k100
  %c3 = new Cell
  field.store.i32 %c3, Cell::n, %k200
  %v = const.i32 7
  %k14 = const.i32 30
  %k15 = const.i32 40
  %f = closure.new big_lam(%v, %c1, %v, %c3, %v, %v, %v, %v, %v, %v, %v, %v, %v, %v, %k14, %k15)
  %r = closure.call %f()
  ret %r
end
)");

  CHECK_EQ(same(m, "test_escaping_cell").as_i32(), 55);
  CHECK_EQ(same(m, "test_mixed_and_last_use").as_i32(), 52);
  CHECK_EQ(same(m, "test_large_closure").as_i32(), 384);
}

TEST(closures_higher_order_generics_and_type_ops) {
  Module m = load(R"(
class Box<T>
  field val: T
end

fun swap_lam<T>(%env: ref, %next: T): T captures ref<Box<T>>
  regs %b: ref<Box<T>>, %old: T
entry:
  %b = closure.cap %env, 0
  %old = field.load.t %b, Box<T>::val
  field.store.t %b, Box<T>::val, %next
  ret %old
end

fun make_swapper<U>(%init: U): ref<fn<(U) -> U>>
  regs %b: ref<Box<U>>, %f: ref<fn<(U) -> U>>
entry:
  %b = new Box<U>
  field.store.t %b, Box<U>::val, %init
  %f = closure.new swap_lam<U>(%b)
  ret %f
end

fun test_generic_closures(): i32
  regs %k10: i32, %k25: i32, %k99: i32, %fi: ref<fn<(i32) -> i32>>, %fs: ref<fn<(String) -> String>>
  regs %a: i32, %b: i32, %s: ref<String>, %r1: ref<String>, %r2: ref<String>, %len: i32, %sum: i32
entry:
  %k10 = const.i32 10
  %k25 = const.i32 25
  %k99 = const.i32 99
  %fi = call make_swapper<i32>(%k10)
  %a = closure.call %fi(%k25)
  %b = closure.call %fi(%k99)
  %s = const.str "kit"
  %fs = call make_swapper<String>(%s)
  %s = const.str "closure"
  %r1 = closure.call %fs(%s)
  %s = const.str "done"
  %r2 = closure.call %fs(%s)
  %len = string.len %r2
  %sum = add.i32 %a, %b
  %sum = add.i32 %sum, %len
  ret %sum
end

fun mul_lam(%env: ref, %x: i32): i32 captures i32
  regs %k: i32, %r: i32
entry:
  %k = closure.cap %env, 0
  %r = mul.i32 %k, %x
  ret %r
end

fun make_mul(%k: i32): ref<fn<(i32) -> i32>>
  regs %f: ref<fn<(i32) -> i32>>
entry:
  %f = closure.new mul_lam(%k)
  ret %f
end

fun apply_twice(%f: ref<fn<(i32) -> i32>>, %x: i32): i32
  regs %y: i32, %z: i32
entry:
  %y = closure.call %f(%x)
  %z = closure.call %f(%y)
  ret %z
end

fun test_higher_order_array(): i32
  regs %arr: ref<fn<(i32) -> i32>?[]>, %k2: i32, %k3: i32, %k5: i32
  regs %f0: ref<fn<(i32) -> i32>>, %f1: ref<fn<(i32) -> i32>>
  regs %g0: ref<fn<(i32) -> i32>?>, %g1: ref<fn<(i32) -> i32>?>
  regs %n0: ref<fn<(i32) -> i32>>, %n1: ref<fn<(i32) -> i32>>
  regs %a: i32, %b: i32, %sum: i32
entry:
  %k2 = const.i32 2
  %k3 = const.i32 3
  %k5 = const.i32 5
  %arr = array.new.ref %k2
  %f0 = call make_mul(%k2)
  %f1 = call make_mul(%k3)
  array.store.ref %arr, 0, %f0
  array.store.ref %arr, 1, %f1
  %g0 = array.load.ref %arr, 0
  %g1 = array.load.ref %arr, 1
  %n0 = nonnull %g0
  %n1 = nonnull %g1
  %a = call apply_twice(%n0, %k5)
  %b = call apply_twice(%n1, %k5)
  %sum = add.i32 %a, %b
  ret %sum
end

fun void_lam(%env: ref, %d: i32) captures ref<Box<i32>>
  regs %b: ref<Box<i32>>, %v: i32
entry:
  %b = closure.cap %env, 0
  %v = field.load.i32 %b, Box<i32>::val
  %v = add.i32 %v, %d
  field.store.i32 %b, Box<i32>::val, %v
  ret
end

fun test_void_closure(): i32
  regs %k100: i32, %k23: i32, %b: ref<Box<i32>>, %f: ref<fn<(i32) -> void>>, %r: i32
entry:
  %k100 = const.i32 100
  %k23 = const.i32 23
  %b = new Box<i32>
  field.store.i32 %b, Box<i32>::val, %k100
  %f = closure.new void_lam(%b)
  closure.call %f(%k23)
  %r = field.load.i32 %b, Box<i32>::val
  ret %r
end

fun box_fn_lam(%env: ref, %x: ref<Box<i32>?>): ref<Box<i32>>
  regs %k77: i32, %b: ref<Box<i32>>
entry:
  %k77 = const.i32 77
  %b = new Box<i32>
  field.store.i32 %b, Box<i32>::val, %k77
  ret %b
end

fun test_type_ops(%do_cast_fail: bool): i32
  regs %f: ref<fn<(Box<i32>?) -> Box<i32>>>, %ok1: bool, %ok2: bool, %bad: bool
  regs %casted: ref<fn<(Box<i32>) -> Box<i32>?>>, %null_r: ref?
  regs %null_cast: ref<fn<(i32) -> i32>?>, %bad_cast: ref<fn<(i32) -> i32>>
  regs %ans: i32, %one: i32, %failv: i32, %b: ref<Box<i32>>, %bn: ref<Box<i32>?>, %arg: ref<Box<i32>>
entry:
  %f = closure.new box_fn_lam()
  %ok1 = is.type %f, ref<fn<(Box<i32>) -> Box<i32>?>>
  br %ok1, check_neg, fail_branch
check_neg:
  %bad = is.type %f, ref<Box<i32>>
  br %bad, fail_branch, check_wrong_fn
check_wrong_fn:
  %bad = is.type %f, ref<fn<(i64) -> i32>>
  br %bad, fail_branch, do_cast
do_cast:
  %casted = cast %f, ref<fn<(Box<i32>) -> Box<i32>?>>
  %one = const.i32 1
  %arg = new Box<i32>
  field.store.i32 %arg, Box<i32>::val, %one
  %bn = closure.call %casted(%arg)
  %b = nonnull %bn
  %ans = field.load.i32 %b, Box<i32>::val
  %null_r = const.null
  %ok2 = is.type %null_r, ref<fn<(i32) -> i32>>
  br %ok2, fail_branch, check_null_cast
check_null_cast:
  %null_cast = cast %null_r, ref<fn<(i32) -> i32>>
  br %do_cast_fail, bad_cast_lbl, done_lbl
bad_cast_lbl:
  %bad_cast = cast %f, ref<fn<(i32) -> i32>>
  jmp done_lbl
done_lbl:
  ret %ans
fail_branch:
  %failv = const.i32 -1
  ret %failv
end

fun bad_inner<T>(%env: ref, %x: T): T
  regs %tmp: T?
entry:
  ret %x
end

fun call_deferred<T>(%run_bad: bool, %x: T): i32
  regs %f: ref<fn<(T) -> T>>, %y: T, %k42: i32
entry:
  br %run_bad, bad, ok
bad:
  %f = closure.new bad_inner<T>()
  %y = closure.call %f(%x)
  jmp ok
ok:
  %k42 = const.i32 42
  ret %k42
end

fun test_deferred(%run_bad: bool): i32
  regs %one: i32, %r: i32
entry:
  %one = const.i32 1
  %r = call call_deferred<i32>(%run_bad, %one)
  ret %r
end
)");

  // test_generic_closures: a=10, b=25, strlen("closure")=7 => 42.
  CHECK_EQ(same(m, "test_generic_closures").as_i32(), 42);
  // test_higher_order_array: (5*2*2) + (5*3*3) = 65.
  CHECK_EQ(same(m, "test_higher_order_array").as_i32(), 65);
  CHECK_EQ(same(m, "test_void_closure").as_i32(), 123);
  CHECK_EQ(same(m, "test_type_ops", {Value::of_bool(false)}).as_i32(), 77);
  Outcome bad_cast = same(m, "test_type_ops", {Value::of_bool(true)});
  CHECK(!bad_cast.ok);
  CHECK(bad_cast.error.find("cannot cast fn<(Box<i32>) -> Box<i32>> to fn<(i32) -> i32>") != std::string::npos);

  CHECK_EQ(same(m, "test_deferred", {Value::of_bool(false)}).as_i32(), 42);
  Outcome bad_inst = same(m, "test_deferred", {Value::of_bool(true)});
  CHECK(!bad_inst.ok);
  CHECK(bad_inst.error.find("register %tmp has type T?") != std::string::npos);
}

TEST(closures_errors_and_parity) {
  Module m = load(R"(
fun div_lam(%env: ref, %d: i32): i32 captures i32
  regs %k: i32, %r: i32
entry:
  %k = closure.cap %env, 0
  %r = div.i32 %k, %d
  ret %r
end

fun call_null(): i32
  regs %three: i32, %f: ref<fn<(i32) -> i32>?>, %r: i32
entry:
  %three = const.i32 3
  %f = const.null
  %r = closure.call %f(%three)
  ret %r
end

fun call_div(%d: i32): i32
  regs %k: i32, %f: ref<fn<(i32) -> i32>>, %r: i32
entry:
  %k = const.i32 100
  %f = closure.new div_lam(%k)
  %r = closure.call %f(%d)
  ret %r
end

class SelfBox
  field self_fn: ref<fn<(i32) -> i32>?>
end

fun rec_lam(%env: ref, %n: i32): i32 captures ref<SelfBox>
  regs %sb: ref<SelfBox>, %f: ref<fn<(i32) -> i32>?>, %nf: ref<fn<(i32) -> i32>>
  regs %c: bool, %m: i32, %r: i32, %zero: i32
entry:
  %c = le.i32 %n, 0
  br %c, done, step
step:
  %sb = closure.cap %env, 0
  %f = field.load.ref %sb, SelfBox::self_fn
  %nf = nonnull %f
  %m = sub.i32 %n, 1
  %r = closure.call %nf(%m)
  %r = add.i32 %r, 1
  ret %r
done:
  %zero = const.i32 0
  ret %zero
end

fun test_rec(%n: i32): i32
  regs %sb: ref<SelfBox>, %f: ref<fn<(i32) -> i32>>, %r: i32
entry:
  %sb = new SelfBox
  %f = closure.new rec_lam(%sb)
  field.store.ref %sb, SelfBox::self_fn, %f
  %r = closure.call %f(%n)
  ret %r
end

fun test_oom_loop(): i32
  regs %arr: ref<fn<(i32) -> i32>?[]>, %i: i32, %n256: i32, %cmp: bool, %f: ref<fn<(i32) -> i32>>, %k: i32, %zero: i32
entry:
  %n256 = const.i32 256
  %arr = array.new.ref %n256
  %i = const.i32 0
  %k = const.i32 9
  jmp loop
loop:
  %cmp = lt.i32 %i, 256
  br %cmp, body, done
body:
  %f = closure.new div_lam(%k)
  array.store.ref %arr, %i, %f
  %i = add.i32 %i, 1
  jmp loop
done:
  %zero = const.i32 0
  ret %zero
end
)");

  Outcome null_err = same(m, "call_null");
  CHECK(!null_err.ok);
  CHECK(null_err.error.find("null reference in 'closure.call'") != std::string::npos);

  Outcome div_err = same(m, "call_div", {Value::of_i32(0)});
  CHECK(!div_err.ok);
  CHECK(div_err.error.find("division by zero") != std::string::npos);
  CHECK(div_err.error.find("div_lam") != std::string::npos);
  CHECK(div_err.error.find("call_div") != std::string::npos);

  CHECK_EQ(same(m, "test_rec", {Value::of_i32(10)}).as_i32(), 10);
  Outcome ovf = same(m, "test_rec", {Value::of_i32(20)}, Cfg{.heap = {}, .max_frames = 8, .repeat = 2});
  CHECK(!ovf.ok);
  CHECK(ovf.error.find("stack overflow") != std::string::npos);

  Outcome oom = same(m, "test_oom_loop", {}, Cfg{.heap = HeapOptions{.initial_size = 4096, .max_size = 4096}, .repeat = 1});
  CHECK(!oom.ok);
  CHECK(oom.error.find("out of memory") != std::string::npos);

  Interpreter interp(m);
  std::vector<Value> dargs{Value{Type::ref(), 0}, Value::of_i32(1)};
  auto direct = interp.call("div_lam", dargs);
  REQUIRE(!direct.has_value());
  CHECK(direct.error().find("cannot directly call capturing closure") != std::string::npos);
}
