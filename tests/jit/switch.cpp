#include "jit/support.h"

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
