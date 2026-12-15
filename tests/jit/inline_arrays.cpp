#include "jit/support.h"

// Classes with a trailing inline array (`new.inline`, `field.array.*`): every tier computes the same results and
// raises the same traps, and the loops that stay in range lose their bounds checks.
namespace {

constexpr std::string_view kModule = R"(
class Buf
  field tag: i64
  field data: ref<Array<i32>> inline
end

class Bytes
  field data: ref<ImmutableArray<u8>> readonly inline
end

class Doubles
  field n: i32
  field data: ref<Array<f64>> inline
end

fun make(%n: i32): ref<Buf>
  regs %b: ref<Buf>, %i: i32, %c: bool, %t: i64
entry:
  %b = new.inline %n
  %t = const.i64 7
  field.store.i64 %b, Buf::tag, %t
  %i = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  field.array.store.i32 %b, %i, %i
  %i = add.i32 %i, 1
  jmp head
done:
  ret %b
end

fun for_sum(%b: ref<Buf>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 0
  %n = field.array.len %b
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, done
body:
  %v = field.array.load.i32 %b, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun le_sum(%b: ref<Buf>): i32
  regs %s: i32, %i: i32, %n: i32, %c: bool, %v: i32
entry:
  %s = const.i32 0
  %i = const.i32 0
  %n = field.array.len %b
  jmp head
head:
  %c = le.i32 %i, %n
  br %c, body, done
body:
  %v = field.array.load.i32 %b, %i
  %s = add.i32 %s, %v
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun at(%b: ref<Buf>, %i: i32): i32
  regs %v: i32
entry:
  %v = field.array.load.i32 %b, %i
  ret %v
end

fun bytes(%n: i32): i32
  regs %b: ref<Bytes>, %i: i32, %c: bool, %v: u8, %w: i32, %s: i32, %len: i32
entry:
  %b = new.inline %n
  %i = const.i32 0
  jmp head
head:
  %c = lt.i32 %i, %n
  br %c, body, sum
body:
  %v = i32.to.u8 %i
  field.array.store.u8 %b, %i, %v
  %i = add.i32 %i, 1
  jmp head
sum:
  %s = const.i32 0
  %i = const.i32 0
  %len = field.array.len %b
  jmp head2
head2:
  %c = lt.i32 %i, %len
  br %c, body2, done
body2:
  %w = field.array.load.u8 %b, %i
  %s = add.i32 %s, %w
  %i = add.i32 %i, 1
  jmp head2
done:
  %s = add.i32 %s, %len
  ret %s
end

fun doubles(%n: i32): f64
  regs %d: ref<Doubles>, %i: i32, %c: bool, %x: f64, %s: f64, %len: i32
entry:
  %d = new.inline %n
  field.store.i32 %d, Doubles::n, %n
  %i = const.i32 0
  %s = const.f64 0.0
  jmp head
head:
  %len = field.array.len %d
  %c = lt.i32 %i, %len
  br %c, body, done
body:
  %x = i32.to.f64 %i
  field.array.store.f64 %d, %i, %x
  %x = field.array.load.f64 %d, %i
  %s = add.f64 %s, %x
  %i = add.i32 %i, 1
  jmp head
done:
  ret %s
end

fun churn(%rounds: i32, %n: i32): i32
  regs %i: i32, %c: bool, %b: ref<Buf>, %r: i32, %acc: i32, %last: ref<Buf>
entry:
  %i = const.i32 0
  %acc = const.i32 0
  %last = call make(%n)
  jmp head
head:
  %c = lt.i32 %i, %rounds
  br %c, body, done
body:
  %b = call make(%n)
  %r = call for_sum(%b)
  %acc = add.i32 %acc, %r
  %i = add.i32 %i, 1
  jmp head
done:
  %r = call for_sum(%last)
  %acc = add.i32 %acc, %r
  ret %acc
end

fun run(%which: i32, %n: i32, %x: i32): i32
  regs %b: ref<Buf>, %r: i32, %c: bool, %f: f64
entry:
  %b = call make(%n)
  %c = eq.i32 %which, 0
  br %c, c0, t1
c0:
  %r = call for_sum(%b)
  ret %r
t1:
  %c = eq.i32 %which, 1
  br %c, c1, t2
c1:
  %r = call le_sum(%b)
  ret %r
t2:
  %c = eq.i32 %which, 2
  br %c, c2, t3
c2:
  %r = call at(%b, %x)
  ret %r
t3:
  %c = eq.i32 %which, 3
  br %c, c3, t4
c3:
  %r = call bytes(%n)
  ret %r
t4:
  %c = eq.i32 %which, 4
  br %c, c4, t5
c4:
  %f = call doubles(%n)
  %r = f64.to.i32 %f
  ret %r
t5:
  %r = call churn(%x, %n)
  ret %r
end
)";

}  // namespace

TEST(jit_inline_arrays) {
  Module m = load(kModule);
  for (int which = 0; which <= 5; ++which) {
    for (int n : {0, 1, 5, 40}) {
      for (int x : {-1, 0, 2, 4, 5, 39, 40, 200}) {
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
            const std::vector<Outcome> got = run_all(m, "run", args, o, {}, nullptr);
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

  // Known answers (the first tier-0 outcome is the reference above; these pin it down).
  auto run1 = [&](int which, int n, int x) {
    auto all = run_all(m, "run", {Value::of_i32(which), Value::of_i32(n), Value::of_i32(x)}, {}, {});
    return all[0];
  };
  CHECK_EQ(run1(0, 5, 0).show(), run1(0, 5, 1).show());  // the sum of 0..4 whatever x is
  CHECK(run1(0, 5, 0).ok);
  CHECK(!run1(1, 5, 0).ok);     // index n is out of bounds
  CHECK(!run1(2, 5, 5).ok);
  CHECK(!run1(2, 5, -1).ok);
  CHECK(run1(2, 5, 4).ok);
  CHECK(run1(5, 40, 200).ok);  // 200 objects of 40 ints: scavenges between the allocations

  // The loop over the length loses its checks; the one that runs one past the end keeps its bounds check.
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
  CHECK_EQ(count("for_sum"), 2u);  // null and bounds
  CHECK_EQ(count("le_sum"), 1u);   // only the null check
  CHECK_EQ(count("at"), 0u);
}
