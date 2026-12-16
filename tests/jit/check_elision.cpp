#include "jit/support.h"

// Null and bounds checks proven redundant in SSA views (elide_checks): the loops that are provably in range lose
// their checks, every other access keeps its check and raises as before.
TEST(jit_elide_checks) {
  Module m = load(R"(
fun for_sum(%a: ref<Array<i32>>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 0
  %n = array.len %a
  %c = lt.i32 %i, %n
  br %c, init, done
init:
  %n = sub.i32 %n, 1
  jmp body
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  jmp cont
cont:
  %c = eq.i32 %i, %n
  br %c, done, inc
inc:
  %i = add.i32 %i, 1
  jmp body
done:
  ret %s
end

fun previous_zero(%a: ref<Array<i32>>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 0
  %n = array.len %a
  %c = lt.i32 %i, %n
  br %c, init, done
init:
  %n = sub.i32 %n, 1
  jmp body
body:
  %v = sub.i32 %i, 1
  %v = array.load.i32 %a, %v
  %s = add.i32 %s, %v
  jmp cont
cont:
  %c = eq.i32 %i, %n
  br %c, done, inc
inc:
  %i = add.i32 %i, 1
  jmp body
done:
  ret %s
end

fun previous(%a: ref<Array<i32>>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 1
  %n = array.len %a
  %c = lt.i32 %i, %n
  br %c, init, done
init:
  %n = sub.i32 %n, 1
  jmp body
body:
  %v = sub.i32 %i, 1
  %v = array.load.i32 %a, %v
  %s = add.i32 %s, %v
  jmp cont
cont:
  %c = eq.i32 %i, %n
  br %c, done, inc
inc:
  %i = add.i32 %i, 1
  jmp body
done:
  ret %s
end

fun offsets(%a: ref<Array<i32>>): i32
  regs %x: i32
entry:
  %x = array.load.i32 %a, 3
  %x = array.load.i32 %a, 1
  %x = array.load.i32 %a, 4
  %x = array.load.i32 %a, -1
  ret %x
end

fun while_sum(%a: ref<Array<i32>>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 0
  %n = array.len %a
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun scale(%a: ref<Array<i32>>, %k: i32): i32
  regs %i: i32, %n: i32, %c: bool, %v: i32, %w: i32
entry:
  %i = const.i32 0
  %n = array.len %a
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %w = mul.i32 %v, %k
  array.store.i32 %a, %i, %w
  %v = array.load.i32 %a, %i
  %i = add.i32 %i, 1
  jmp head
done:
  %w = array.load.i32 %a, 0
  ret %w
end

; one past the end: the check must stay
fun le_sum(%a: ref<Array<i32>>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 0
  %n = array.len %a
  jmp head
head:
  %c = le.i32 %i, %n
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; starts below zero
fun neg_start(%a: ref<Array<i32>>, %from: i32): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = mov %from
  %n = array.len %a
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; a different array length
fun other_len(%a: ref<Array<i32>>, %b: ref<Array<i32>>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 0
  %n = array.len %b
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; counts down, guarded by i >= 0, but may start past the end
fun down(%a: ref<Array<i32>>, %start: i32): i32
  regs %s: i32, %i: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = mov %start
  jmp head
head:
  %c = ge.i32 %i, 0
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = sub.i32 %i, 1
  jmp head
done:
  ret %s
end

fun nul_len(%a: ref<Array<i32>?>): i32
  regs %n: i32
entry:
  %n = array.len %a
  ret %n
end

fun first_twice(%a: ref<Array<i32>>, %i: i32): i32
  regs %x: i32, %y: i32, %r: i32
entry:
  %x = array.load.i32 %a, %i
  %y = array.load.i32 %a, %i
  %r = add.i32 %x, %y
  ret %r
end

fun make(%n: i32): ref<Array<i32>>
  regs %a: ref<Array<i32>>, %i: i32, %c: bool
entry:
  %a = array.new.i32 %n
  %i = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  array.store.i32 %a, %i, %i
  %i = add.i32 %i, 1
  jmp head
done:
  ret %a
end

fun run(%which: i32, %n: i32, %x: i32): i32
  regs %a: ref<Array<i32>>, %b: ref<Array<i32>>, %r: i32, %c: bool, %null: ref<Array<i32>?>, %three: i32
entry:
  %three = const.i32 3
  %a = call make(%n)
  %b = call make(%three)
  %null = const.null
  %c = eq.i32 %which, 0
  br %c, c0, t1
c0:
  %r = call for_sum(%a)
  ret %r
t1:
  %c = eq.i32 %which, 1
  br %c, c1, t2
c1:
  %r = call while_sum(%a)
  ret %r
t2:
  %c = eq.i32 %which, 2
  br %c, c2, t3
c2:
  %r = call scale(%a, %x)
  ret %r
t3:
  %c = eq.i32 %which, 3
  br %c, c3, t4
c3:
  %r = call le_sum(%a)
  ret %r
t4:
  %c = eq.i32 %which, 4
  br %c, c4, t5
c4:
  %r = call neg_start(%a, %x)
  ret %r
t5:
  %c = eq.i32 %which, 5
  br %c, c5, t6
c5:
  %r = call other_len(%a, %b)
  ret %r
t6:
  %c = eq.i32 %which, 6
  br %c, c6, t7
c6:
  %r = call down(%a, %x)
  ret %r
t7:
  %c = eq.i32 %which, 7
  br %c, c7, t8
c7:
  %r = call first_twice(%a, %x)
  ret %r
t8:
  %r = call nul_len(%null)
  ret %r
end
)");
  uint64_t elided = 0;
  for (int which = 0; which <= 8; ++which) {
    for (int n : {0, 1, 5, 40}) {
      for (int x : {-1, 0, 2, 4, 5, 39, 40, 41}) {
        std::vector<Value> args{Value::of_i32(which), Value::of_i32(n), Value::of_i32(x)};
        const std::vector<Outcome> base = run_all(m, "run", args, {}, {});
        struct Thresholds {
          uint32_t calls, loops, t1_calls, t1_loops;
        };
        for (auto [calls, loops, t1_calls, t1_loops] :
             {Thresholds{0, 0, 0, 0}, {1, 2, 1, 2}, {0, 3, 4000, 4000}, {3, 5, 6, 9}}) {
          for (bool inlining : {true, false}) {
            JitOptions o;
            o.tier_calls = calls;
            o.tier_loops = loops;
            o.t1_calls = t1_calls;
            o.t1_loops = t1_loops;
            o.ssa = true;
            o.inlining = inlining;
            JitStats stats;
            const std::vector<Outcome> got = run_all(m, "run", args, o, {}, &stats);
            elided += stats.checks_elided;
            for (std::size_t i = 0; i < base.size(); ++i) {
              if (got[i].show() != base[i].show()) {
                std::println(stderr, "  run({}, {}, {}) tier {}/{}/{}/{} inlining {}:\n  base: {}\n  got:  {}", which, n, x,
                             calls, loops, t1_calls, t1_loops, inlining, base[i].show(), got[i].show());
                CHECK(false);
              }
            }
          }
        }
      }
    }
  }
  CHECK(elided > 0);

  // Which functions lose which checks, straight from the SSA form.
  auto count = [&](std::string_view name) {
    const Function& fn = *m.find(name);
    std::vector<std::span<const Instr>> code;
    for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    optimize_ssa(*ssa);
    const uint32_t n = elide_checks(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    return n;
  };
  CHECK_EQ(count("for_sum"), 2u);   // null and bounds
  CHECK_EQ(count("previous"), 2u);
  CHECK_EQ(count("previous_zero"), 1u);  // i - 1 can be negative
  CHECK_EQ(count("offsets"), 4u);  // three null checks, only index 1 in bounds
  CHECK_EQ(count("while_sum"), 2u);
  CHECK_EQ(count("scale"), 7u);     // 3 null and 3 bounds checks in the loop, the null check after it; index 0 stays
  CHECK_EQ(count("le_sum"), 1u);    // only the null check: index n is out of range
  CHECK_EQ(count("neg_start"), 1u);
  CHECK_EQ(count("other_len"), 0u);  // i < len(b) says nothing about a
  CHECK_EQ(count("down"), 0u);       // i >= 0 but nothing bounds it above
  CHECK_EQ(count("first_twice"), 0u);  // CSE removed the entire second load
}
