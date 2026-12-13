#include "jit/support.h"
#include "deep_module.h"
#include "mutual_module.h"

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
