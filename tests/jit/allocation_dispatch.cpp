#include "jit/support.h"
#include "inline_dispatch_module.h"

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
  field c: i64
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
  %t64 = field.load.i64 %x32, C32::c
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
    CHECK_EQ(stats.bytes_allocated, 10208u * static_cast<uint64_t>(n));
  }
  CHECK_EQ(same(m, "neg_array", {Value::of_i32(3)}).error,
           "negative array length -7\n  at neg_array (block 'entry')");
  Cfg small_oom{.heap = HeapOptions{.initial_size = 4096, .max_size = 16384}, .repeat = 2};
  Outcome oom = same(m, "oom_array", {Value::of_i32(4096)}, small_oom);
  CHECK(oom.error.starts_with("out of memory"));
}



TEST(jit_inline_dispatch_and_typeops) {
  Module m = load(kInlineDispatch);
  CHECK_EQ(same(m, "poly_virt").value.as_i32(), 1 + 10 + 100 + 1000);
  CHECK_EQ(same(m, "poly_iface", {Value::of_i32(10)}).value.as_i32(), 10 + 20 + 20 + 10 + 60 + 17);
  CHECK_EQ(same(m, "type_checks").value.as_i32(), 1 + 2 + 4 + 8 + 16 + 32 + 64);
  CHECK_EQ(same(m, "cast_dirty_fail").error, "cannot cast Other to Sub1\n  at cast_dirty_fail (block 'entry')");
}
