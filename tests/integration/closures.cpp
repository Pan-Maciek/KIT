// Closures in IR, Image v7, the VM, GC, and baseline JIT (P3a).

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "outcome.h"
#include "support/compile_helper.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;
using namespace kit::test;

namespace {

Module load(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  return std::move(*m);
}

void expect_parse_error(std::string_view src, std::string_view needle) {
  auto m = parse_module(src, "t.kir");
  REQUIRE(!m.has_value());
  if (m.error().find(needle) == std::string::npos) {
    std::println(stderr, "  expected parse error containing: {}\n  got: {}", needle, m.error());
    CHECK(false);
  }
}

// Runs `fn` and checks it against the record, then once more with a collection
// at every allocation, which must behave the same. Returns the first outcome.
Outcome same(const Module& m, std::string_view fn, std::vector<Value> args = {}, Cfg cfg = {}) {
  std::vector<Outcome> base = run_all(m, fn, args, {}, cfg);
  check_record(record(fn, args, base));
  if (!cfg.heap.stress && cfg.heap.max_size >= (1u << 20)) {
    Cfg stress_cfg = cfg;
    stress_cfg.heap.stress = true;
    stress_cfg.repeat = 2;
    std::vector<Outcome> got = run_all(m, fn, args, {}, stress_cfg);
    for (std::size_t i = 0; i < got.size(); ++i) {
      if (got[i].show() != base[i].show()) {
        std::println(stderr, "  {} (gc-stress, call {}):\n  base: {}\n  got:  {}", fn, i, base[i].show(), got[i].show());
        CHECK(false);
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
class Box<#T>
  field val: #T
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

fun lam_id<#T>(%env: ref, %x: #T): #T captures ref<Box<#T>>
  regs %b: ref<Box<#T>>, %v: #T
entry:
  %b = closure.cap %env, 0
  %v = field.load.t %b, Box<#T>::val
  field.store.t %b, Box<#T>::val, %x
  ret %v
end

fun main(%f: ref<fn<(fn<(i32) -> i32>, Box<i32>?) -> Array<String>>>): ref<fn<() -> void>?>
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
}

TEST(closures_image_corruption) {
  auto kimg = compile_kimg(std::array{SourceFile{"t.k",
                                                 "fun apply(f: (Int) -> Int): Int = f(5)\n"
                                                 "fun visit(f: (Int) -> Unit) = f(1)\n"
                                                 "fun main(): Int {\n"
                                                 "  visit({ x -> })\n"
                                                 "  return apply({ x -> x + 10 })\n"
                                                 "}\n"}});
  REQUIRE(kimg.has_value());
  const std::vector<uint8_t>& base = *kimg;
  REQUIRE(image::load(base).has_value());

  auto [types_off, types_size] = find_section(base, image::SectionKind::Types);
  std::size_t func_tag_off = 0;
  uint32_t void_idx = UINT32_MAX;
  {
    std::size_t p = types_off + 4;
    uint32_t ntypes = read_u32(base, types_off);
    for (uint32_t ti = 0; ti < ntypes; ++ti) {
      uint8_t tag = base[p] & 0x7Fu;
      if (tag == static_cast<uint8_t>(TypeKind::Void)) void_idx = ti;
      if (tag == 20 && void_idx != UINT32_MAX && read_u32(base, p + 5) >= 1) func_tag_off = p;
      ++p;
      if (tag == 16) {
        p += 4;
        uint32_t argc = read_u32(base, p);
        p += 4 + argc * 4;
      } else if (tag == 18 || (tag >= 21 && tag <= 24)) {  // array kinds, struct, byref
        p += 4;
      } else if (tag == 19) {
        p += 8;
      } else if (tag == 20) {
        p += 4;
        uint32_t pc = read_u32(base, p);
        p += 4 + pc * 4;
      }
    }
  }
  REQUIRE(func_tag_off != 0);
  REQUIRE(void_idx != UINT32_MAX);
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
  // Invalid void parameter inside kTagFunc.
  {
    auto b2 = base;
    put_u32(b2, func_tag_off + 9, void_idx);
    fix_checksum(b2);
    auto r = image::load(b2);
    REQUIRE(!r.has_value());
    CHECK(r.error().find("invalid parameter type in function type") != std::string::npos);
  }
}

TEST(closures_parser_rejections) {
  expect_parse_error("fun f<#fn>(%x: #fn): #fn\nentry:\n  ret %x\nend\n", "is a reserved type name");
  expect_parse_error("fun f(%x: ref<fn<(void) -> i32>>): void\nentry:\n  ret\nend\n", "'void' is not an element type");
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
  regs %arr: ref<Array<fn<(i32) -> i32>?>>, %i: i32, %n256: i32, %cmp: bool, %f: ref<fn<(i32) -> i32>>, %k: i32, %zero: i32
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

  Outcome ovf = same(m, "test_rec", {Value::of_i32(20)}, Cfg{.heap = {}, .max_frames = 8, .repeat = 2});
  CHECK(!ovf.ok);
  CHECK(ovf.error.find("stack overflow") != std::string::npos);

  Outcome oom = same(m, "test_oom_loop", {}, Cfg{.heap = HeapOptions{.initial_size = 4096, .max_size = 4096}, .repeat = 1});
  CHECK(!oom.ok);
  CHECK(oom.error.find("out of memory") != std::string::npos);

  Vm vm(m);
  std::vector<Value> dargs{Value{Type::ref(), 0}, Value::of_i32(1)};
  auto direct = vm.call("div_lam", dargs);
  REQUIRE(!direct.has_value());
  CHECK(direct.error().find("cannot directly call capturing closure") != std::string::npos);
}
