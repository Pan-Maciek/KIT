#include "jit/support.h"
#include "ints_module.h"

// docs/internals/ir.md "Integer types": storage in fields, arrays and globals, the
// conversions, implicit widening, and `.t` / `call.t` per instantiation.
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
