#include "jit/support.h"
#include "lazy_init_module.h"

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
