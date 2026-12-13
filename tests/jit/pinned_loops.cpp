#include "jit/support.h"

// Tier 2/3 code keeps the hottest integer registers of a loop in machine registers (docs/internals/jit.md,
// "Loop registers"): results, errors inside the loop and the values after it do not change.
constexpr std::string_view kPinned = R"(
class Acc
  field n: i32
  field w: i64
end

fun make(%n: i32): ref<Array<i32>>
  regs %a: ref<Array<i32>>, %i: i32, %c: bool, %t: i32
entry:
  %a = array.new.i32 %n
  %i = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = mul.i32 %i, 7
  array.store.i32 %a, %i, %t
  %i = add.i32 %i, 1
  jmp head
done:
  ret %a
end

; Reads up to %k: past the end of the array it is an error inside the loop.
fun sum(%a: ref<Array<i32>>, %k: i32): i32
  regs %i: i32, %s: i32, %c: bool, %v: i32
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %k
  br %c, body, done
body:
  %v = array.load.i32 %a, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

; Two paths through the body, carried values %s and %odd, and a use after the loop.
fun branchy(%n: i32): i64
  regs %i: i32, %s: i64, %odd: i32, %c: bool, %b: i32, %w: i64, %r: i64
entry:
  %i = const.i32 0
  %s = const.i64 0
  %odd = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %b = and.i32 %i, 1
  %c = eq.i32 %b, 0
  br %c, even, oddb
even:
  %w = const.i64 3
  %s = add.i64 %s, %w
  jmp next
oddb:
  %odd = add.i32 %odd, 1
  %w = const.i64 -1
  %s = add.i64 %s, %w
  jmp next
next:
  %i = add.i32 %i, 1
  jmp head
done:
  %r = const.i64 1000
  %s = mul.i64 %s, %r
  %w = const.i64 0
  %s = add.i64 %s, %w
  ret %s
end

fun fields(%o: ref<Acc>, %n: i32): i32
  regs %i: i32, %c: bool, %t: i32
entry:
  %i = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %t = field.load.i32 %o, Acc::n
  %t = add.i32 %t, %i
  field.store.i32 %o, Acc::n, %t
  %i = add.i32 %i, 1
  jmp head
done:
  %t = field.load.i32 %o, Acc::n
  ret %t
end

; The inner loop is the one that gets registers; the outer one has a loop inside.
fun nested(%n: i32): i32
  regs %i: i32, %j: i32, %s: i32, %c: bool, %d: bool
entry:
  %i = const.i32 0
  %s = const.i32 0
  jmp outer
outer:
  %c = lt.i32 %i, %n
  br %c, inner_init, done
inner_init:
  %j = const.i32 0
  jmp inner
inner:
  %d = lt.i32 %j, %i
  br %d, inner_body, outer_next
inner_body:
  %s = add.i32 %s, %j
  %j = add.i32 %j, 1
  jmp inner
outer_next:
  %i = add.i32 %i, 1
  jmp outer
done:
  ret %s
end

; Divides by %i - %k, which is zero inside the loop when %k is below %n (an error with a trace).
fun divides(%n: i32, %k: i32): i32
  regs %i: i32, %s: i32, %c: bool, %d: i32, %q: i32, %r: i32, %big: i32
entry:
  %i = const.i32 0
  %s = const.i32 0
  %big = const.i32 1000
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %d = sub.i32 %i, %k
  %q = div.i32 %big, %d
  %r = rem.i32 %s, 7
  %s = add.i32 %s, %q
  %s = add.i32 %s, %r
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun run(%n: i32, %k: i32): i64
  regs %a: ref<Array<i32>>, %o: ref<Acc>, %x: i32, %y: i64, %z: i32, %r: i64, %w: i64
entry:
  %a = call make(%n)
  %o = new Acc
  %x = call sum(%a, %k)
  %y = call branchy(%n)
  %z = call fields(%o, %n)
  %w = const.i64 0
  %r = add.i64 %y, %w
  %z = call nested(%n)
  ret %r
end
)";

TEST(jit_pinned_loops) {
  Module m = load(kPinned);
  struct Case {
    std::string fn;
    std::vector<Value> args;
  };
  std::vector<Case> cases;
  for (int n : {0, 1, 5, 60})
    for (int k : {0, 3, 60, 1000}) cases.push_back({"run", {Value::of_i32(n), Value::of_i32(k)}});
  for (int n : {0, 7, 100}) {
    cases.push_back({"branchy", {Value::of_i32(n)}});
    cases.push_back({"nested", {Value::of_i32(n)}});
    for (int k : {-1, 3, 1000}) cases.push_back({"divides", {Value::of_i32(n), Value::of_i32(k)}});
  }
  uint64_t tiered = 0, pinned = 0;
  for (const Case& c : cases) {
    const std::vector<Outcome> base = run_all(m, c.fn, c.args, {}, {});
    struct Thresholds {
      uint32_t calls, loops, t1_calls, t1_loops, bet_samples;
    };
    for (auto [calls, loops, t1_calls, t1_loops, bets] :
         {Thresholds{0, 0, 0, 0, 1}, {1, 2, 1, 2, 1}, {3, 7, 5, 11, 2}, {0, 3, 4000, 4000, 1}, {2, 5, 2, 6, 500}}) {
      for (int mode = 0; mode < 4; ++mode) {  // pinning and SSA on and off
        JitOptions o;
        o.tier_calls = calls;
        o.tier_loops = loops;
        o.t1_calls = t1_calls;
        o.t1_loops = t1_loops;
        o.bet_samples = bets;
        o.pin_loops = (mode & 1) != 0;
        o.ssa = (mode & 2) != 0;
        JitStats stats;
        const std::vector<Outcome> got = run_all(m, c.fn, c.args, o, {}, &stats);
        tiered += stats.t2_compiled;
        if ((mode & 1) == 0) CHECK_EQ(stats.pinned_loops, 0u);
        pinned += stats.pinned_loops;
        for (std::size_t i = 0; i < base.size(); ++i) {
          if (got[i].show() != base[i].show()) {
            std::println(stderr, "  {}(tier {}/{}/{}/{}, bets {}, pin {}, ssa {}, call {}):\n  base: {}\n  got:  {}", c.fn,
                         calls, loops, t1_calls, t1_loops, bets, (mode & 1) != 0, (mode & 2) != 0, i, base[i].show(),
                         got[i].show());
            CHECK(false);
          }
        }
      }
    }
  }
  CHECK(tiered > 0);
  CHECK(pinned > 0);
}
