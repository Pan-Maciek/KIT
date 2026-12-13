#include "jit/support.h"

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
