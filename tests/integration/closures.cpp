// Closures in IR, Image v7, the VM, GC, and baseline JIT (P3a).

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "image/image.h"
#include "support/fixture.h"
#include "outcome.h"
#include "support/compile_helper.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;
using namespace kit::test;

namespace {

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
        std::println(stderr, "  {} (gc-stress, call {}):\n  base: {}\n  got:  {}", fn, i, base[i].show(),
                     got[i].show());
        CHECK(false);
      }
    }
  }
  return base[0];
}

void put_u32(std::vector<uint8_t>& b, std::size_t off, uint32_t v) {
  std::memcpy(b.data() + off, &v, 4);
}
void put_u64(std::vector<uint8_t>& b, std::size_t off, uint64_t v) {
  std::memcpy(b.data() + off, &v, 8);
}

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

TEST(closures_image_corruption) {
  auto kimg = compile_kimg(std::array{SourceFile{"t.kit",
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

TEST(closures_errors_and_parity) {
  Module m = kit::test::fixture([](Module& m) {
    m.classes.push_back(
        {.name = "SelfBox",
         .fields = {{"self_fn", Type::ref_func(std::vector<Type>{Type::i32()}, Type::i32()).or_null()}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "div_lam";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.captures = {Type::i32()};
      fn.regs = {{"env", Type::ref()}, {"d", Type::i32()}, {"k", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ClosureCap, .dst = 2, .a = 0},
                     {.op = Op::Div, .mod = kit::test::mod(TypeKind::I32), .dst = 3, .a = 2, .b = 1},
                     {.op = Op::Ret, .a = 3}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "call_null";
      fn.ret = Type::i32();
      fn.regs = {{"three", Type::i32()},
                 {"f", Type::ref_func(std::vector<Type>{Type::i32()}, Type::i32()).or_null()},
                 {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 0, .imm = 3},
                     {.op = Op::ConstNull, .dst = 1},
                     {.op = Op::ClosureCall, .dst = 2, .a = 1},
                     {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "", .args = {0}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "rec_lam";
      fn.ret = Type::i32();
      fn.num_params = 2;
      fn.captures = {Type::ref_class("SelfBox")};
      fn.regs = {{"env", Type::ref()},
                 {"n", Type::i32()},
                 {"sb", Type::ref_class("SelfBox")},
                 {"f", Type::ref_func(std::vector<Type>{Type::i32()}, Type::i32()).or_null()},
                 {"nf", Type::ref_func(std::vector<Type>{Type::i32()}, Type::i32())},
                 {"c", Type::bool_()},
                 {"m", Type::i32()},
                 {"r", Type::i32()},
                 {"zero", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Le, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 5, .a = 1},
                     {.op = Op::Br, .a = 5, .b = 2, .c = 1}}},
                   {"step",
                    {{.op = Op::ClosureCap, .dst = 2, .a = 0},
                     {.op = Op::FieldLoad, .mod = kit::test::mod(TypeKind::Ref), .dst = 3, .a = 2},
                     {.op = Op::NonNull, .dst = 4, .a = 3},
                     {.op = Op::Sub, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 6, .a = 1, .imm = 1},
                     {.op = Op::ClosureCall, .dst = 7, .a = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 7, .a = 7, .imm = 1},
                     {.op = Op::Ret, .a = 7}}},
                   {"done", {{.op = Op::ConstI32, .dst = 8}, {.op = Op::Ret, .a = 8}}}};
      fn.calls = {{.callee = "", .args = {6}}};
      fn.members = {{.cls = "SelfBox", .field = "self_fn"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "test_rec";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"n", Type::i32()},
                 {"sb", Type::ref_class("SelfBox")},
                 {"f", Type::ref_func(std::vector<Type>{Type::i32()}, Type::i32())},
                 {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::New, .dst = 1},
                     {.op = Op::ClosureNew, .dst = 2},
                     {.op = Op::FieldStore, .mod = kit::test::mod(TypeKind::Ref), .a = 1, .c = 2, .imm = 1},
                     {.op = Op::ClosureCall, .dst = 3, .a = 2, .imm = 1},
                     {.op = Op::Ret, .a = 3}}}};
      fn.calls = {{.callee = "rec_lam", .args = {1}}, {.callee = "", .args = {0}}};
      fn.members = {{.cls = "SelfBox", .field = ""}, {.cls = "SelfBox", .field = "self_fn"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "test_oom_loop";
      fn.ret = Type::i32();
      fn.regs = {{"arr", Type::ref_array(Type::ref_func(std::vector<Type>{Type::i32()}, Type::i32()).or_null())},
                 {"i", Type::i32()},
                 {"n256", Type::i32()},
                 {"cmp", Type::bool_()},
                 {"f", Type::ref_func(std::vector<Type>{Type::i32()}, Type::i32())},
                 {"k", Type::i32()},
                 {"zero", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::ConstI32, .dst = 2, .imm = 256},
                     {.op = Op::ArrayNew, .mod = kit::test::mod(TypeKind::Ref), .dst = 0, .a = 2},
                     {.op = Op::ConstI32, .dst = 1},
                     {.op = Op::ConstI32, .dst = 5, .imm = 9},
                     {.op = Op::Jmp, .b = 1}}},
                   {"loop",
                    {{.op = Op::Lt, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 3, .a = 1, .imm = 256},
                     {.op = Op::Br, .a = 3, .b = 2, .c = 3}}},
                   {"body",
                    {{.op = Op::ClosureNew, .dst = 4},
                     {.op = Op::ArrayStore, .mod = kit::test::mod(TypeKind::Ref), .a = 0, .b = 1, .c = 4},
                     {.op = Op::Add, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 1, .imm = 1},
                     {.op = Op::Jmp, .b = 1}}},
                   {"done", {{.op = Op::ConstI32, .dst = 6}, {.op = Op::Ret, .a = 6}}}};
      fn.calls = {{.callee = "div_lam", .args = {5}}};
    }
  });

  Outcome null_err = same(m, "call_null");
  CHECK(!null_err.ok);
  CHECK(null_err.error.find("null reference in 'closure.call'") != std::string::npos);

  Outcome ovf = same(m, "test_rec", {Value::of_i32(20)}, Cfg{.heap = {}, .max_frames = 8, .repeat = 2});
  CHECK(!ovf.ok);
  CHECK(ovf.error.find("stack overflow") != std::string::npos);

  Outcome oom =
      same(m, "test_oom_loop", {}, Cfg{.heap = HeapOptions{.initial_size = 4096, .max_size = 4096}, .repeat = 1});
  CHECK(!oom.ok);
  CHECK(oom.error.find("out of memory") != std::string::npos);

  Vm vm(m);
  std::vector<Value> dargs{Value{Type::ref(), 0}, Value::of_i32(1)};
  auto direct = vm.call("div_lam", dargs);
  REQUIRE(!direct.has_value());
  CHECK(direct.error().find("cannot directly call capturing closure") != std::string::npos);
}
