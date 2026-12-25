// Shared generic code (docs/internals/jit.md, "Shared generic code"): instantiations whose
// baseline code is the same run one copy, and still behave as themselves.

#include "compiler/support.h"
#include "runtime/saved.h"
#include "outcome.h"

using namespace kit::test;

namespace sharing_tests {

struct Run {
  Outcome outcome;
  JitStats stats;
};

Run run(const Module& m, JitOptions o = {}, Cfg cfg = {.repeat = 3}) {
  Run r;
  std::vector<Outcome> all = run_all(m, "main", {}, std::move(o), cfg, &r.stats);
  for (const Outcome& each : all) CHECK_EQ(each.show(), all[0].show());
  r.outcome = all[0];
  return r;
}

// Sharing changes what code there is, never what it does: compiled on first call, with every
// body tiering up at once, under GC stress, and precompiled.
Run check(const Module& m) {
  JitOptions off;
  off.sharing = false;
  const Run base = run(m, off);
  CHECK_EQ(base.stats.shared, 0u);
  const Run shared = run(m);
  CHECK_EQ(shared.outcome.show(), base.outcome.show());

  JitOptions eager;
  eager.tier_calls = eager.tier_loops = eager.t1_calls = eager.t1_loops = 2;
  eager.bet_samples = 1;
  CHECK_EQ(run(m, eager).outcome.show(), base.outcome.show());
  const Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  CHECK_EQ(run(m, {}, stress).outcome.show(), base.outcome.show());

  std::vector<uint8_t> code;
  {
    Vm builder(m);
    code = builder.jit().precompile();
  }
  JitOptions loaded;
  loaded.precompiled = code;
  const Run pre = run(m, loaded);
  CHECK_EQ(pre.outcome.show(), base.outcome.show());
  if (!Vm(m).heap().stress()) {
    CHECK_EQ(pre.stats.compiled, pre.stats.tiered);  // only hot bodies compile again
    CHECK(pre.stats.shared > 0);
  }
  return shared;
}

}  // namespace sharing_tests

using namespace sharing_tests;

TEST(sharing_reference_instantiations) {
  Module m = compile_ok(R"kit(
    class A(val n: Int)
    class B(val n: Int)
    fun <T> at(xs: Array<T>, i: Int): T = xs[i]
    fun main(): Int {
      val a = at(Array<A>(2) { A(it + 1) }, 1)
      val b = at(Array<B>(2) { B(it + 10) }, 1)
      val s = at(Array<String>(2) { "xyz" }, 0)
      return a.n * 10000 + b.n * 100 + s.length
    }
  )kit");
  const Run r = check(m);
  CHECK_EQ(r.outcome.as_i32(), 2 * 10000 + 11 * 100 + 3);
  CHECK_EQ(r.stats.shared, 2u);  // at<A>, at<B> and at<String> are one piece of code
}

// Everything that differs between instantiations comes from the running body: type tests,
// callees, allocations, closures and dispatch targets.
TEST(sharing_keeps_the_context) {
  Module m = compile_ok(R"kit(import kit.core.*;
    trait Named { fun name(): String }
    class A : Named { override fun name(): String = "A" }
    class B : Named { override fun name(): String = "B" }
    class Box<T>(val item: T) {
      fun get(): T = item
      fun isA(x: Any): Boolean = x is Box<A>
      fun same(x: Any): Boolean = x is Box<T>
      fun again(): Box<T> = Box(item)
      fun later(): () -> T {
        val x = item
        return { x }
      }
      fun none(): () -> Boolean = { -> true }
      fun all(n: Int): Array<T> = Array<T>(n) { get() }
    }
    fun <T : Named> describe(b: Box<T>): String {
      val c = b.again()
      var s = c.get().name() + b.later()().name() + b.all(3)[2].name()
      if (b.same(c)) s = s + "+"
      if (b.isA(b)) s = s + "a"
      if (b.none()()) s = s + "."
      return s
    }
    fun main() {
      for (i in 0..<3) {
        val a = Box(A())
        val b = Box(B())
        println(describe(a))
        println(describe(b))
        println(a.same(b))
        println(b.same(a))
      }
    }
  )kit");
  const Run r = check(m);
  CHECK_EQ(r.outcome.out, std::string("AAA+a.\nBBB+.\nfalse\nfalse\nAAA+a.\nBBB+.\nfalse\nfalse\n"
                                      "AAA+a.\nBBB+.\nfalse\nfalse\n"));
  CHECK(r.stats.shared > 0);
}

// A fault in shared code is reported as the instantiation that made it, from a function
// without a frame of its own as well.
TEST(sharing_errors_and_traces) {
  Module m = compile_ok(R"kit(import kit.core.*;
    class A
    class B
    class Box<T>(val item: T)
    fun <T> first(xs: Array<T>): T = xs[0]
    fun <T> unbox(x: Any): Box<T> = x as Box<T>
    fun main() {
      first(Array<A>(1) { A() })
      unbox<A>(Box(A()))
      unbox<B>(Box(B()))
      first(Array<B>(0) { B() })
    }
  )kit");
  const Run r = check(m);
  CHECK(contains(r.outcome.error, "array index 0 out of bounds for length 0"));
  CHECK(contains(r.outcome.error, "at first"));

  Module bad = compile_ok(R"kit(import kit.core.*;
    class A
    class B
    class Box<T>(val item: T)
    fun <T> unbox(x: Any): Box<T> = x as Box<T>
    fun main() {
      unbox<A>(Box(A()))
      unbox<B>(Box(A()))
    }
  )kit");
  CHECK(contains(check(bad).outcome.error, "cannot cast Box<A> to Box<B>"));
}

// Hot loops over shared code: counters, profiles and OSR belong to the instantiation.
TEST(sharing_hot_loops) {
  Module m = compile_ok(R"kit(
    trait Weighted { fun weight(): Int }
    class One : Weighted { override fun weight(): Int = 1 }
    class Ten : Weighted { override fun weight(): Int = 10 }
    fun <T : Weighted> total(xs: Array<T>, rounds: Int): Int {
      var sum = 0
      for (r in 0..<rounds) {
        for (i in 0..<xs.size) sum += xs[i].weight()
      }
      return sum
    }
    fun main(): Int =
      total(Array<One>(10) { One() }, 3000) + total(Array<Ten>(10) { Ten() }, 3000)
  )kit");
  const Run r = check(m);
  CHECK_EQ(r.outcome.as_i32(), 30000 + 300000);
  CHECK(r.stats.shared > 0);
  JitOptions o;
  o.tier_loops = 5;
  o.t1_loops = 1000000;
  const Run reused = run(m, o);
  CHECK_EQ(reused.outcome.show(), r.outcome.show());
  CHECK(reused.stats.reused_tier1 > 0);
  CHECK(reused.stats.osr_entries >= 2);
  o.check_facts = true;
  const Run verified = run(m, o);
  CHECK_EQ(verified.outcome.show(), r.outcome.show());
  CHECK_EQ(verified.stats.reused_tier1, 0u);
  o.check_facts = false;
  o.sharing = false;
  CHECK_EQ(run(m, o).stats.reused_tier1, 0u);
}

// A nullable reference load has no uninitialized-value check. It cannot inherit
// the checked load, even though its element takes up exactly the same space.
TEST(sharing_tier_one_distinguishes_storage) {
  Module m = compile_ok(R"kit(
    class A(val n: Int)
    class B(val n: Int)
    fun <T> last(xs: Array<T>, n: Int): T {
      var result = xs[0]
      var i = 0
      while (i < n) {
        result = xs[i and 1]
        i++
      }
      return result
    }
    fun main(): Int {
      val a = last(Array<A>(2) { A(it + 1) }, 100)
      val b = last(Array<B>(2) { B(it + 5) }, 100)
      val x = last(Array<Int>(2) { it + 99 }, 100)
      val missing = last(Array<A?>(2) { null }, 100)
      if (missing !== null) return -1
      return a.n + b.n + x
    }
  )kit");
  JitOptions o;
  o.tier_loops = 5;
  o.t1_loops = 1000000;
  const Run reused = run(m, o);
  CHECK_EQ(reused.outcome.as_i32(), 108);
  CHECK_EQ(reused.stats.reused_tier1, 1u);
  o.check_facts = true;
  CHECK_EQ(run(m, o).outcome.show(), reused.outcome.show());
}

// Hot code is shared too (tier 2 and tier 3): each activation has its own callees, receiver
// classes and bets, and a failed bet resumes in the shared baseline with its own values.
TEST(sharing_hot_code) {
  Module m = compile_ok(R"kit(
    trait Weighted { fun weight(): Int }
    class One : Weighted { override fun weight(): Int = 1 }
    class Ten : Weighted { override fun weight(): Int = 10 }
    class A
    class B
    fun <T> pick(xs: Array<T>, i: Int): T = xs[i]
    fun <T> choose(a: T, b: T, first: Boolean): T {
      if (first) return a
      return b
    }
    fun <T> spin(x: T, w: Weighted, n: Int): Int {
      var sum = 0
      for (i in 0..<n) sum += w.weight()
      return sum
    }
    fun <T> drive(x: T, y: T, w: Weighted, n: Int): Int {
      val xs = Array<T>(2) { x }
      var sum = 0
      for (i in 0..<n) {
        val c = choose(pick(xs, i % 2), y, true)
        sum += spin(c, w, 1)
      }
      return sum
    }
    fun main(): Int {
      var sum = drive(A(), A(), One(), 6000) + drive(B(), B(), Ten(), 6000)
      // Every bet on a receiver and on `first` now fails, in both instantiations.
      sum += spin(A(), Ten(), 5000) + spin(B(), One(), 5000)
      if (choose(A(), A(), false) is A) sum += 1
      if (choose(B(), B(), false) is B) sum += 1
      return sum
    }
  )kit");
  const Run r = check(m);
  CHECK_EQ(r.outcome.as_i32(), 6000 + 60000 + 50000 + 5000 + 2);

  // One run on one VM: check() repeats, which would hide a first-call difference.
  JitOptions o;
  o.tier_calls = o.tier_loops = o.t1_calls = o.t1_loops = 50;
  o.bet_samples = 10;
  const Run hot = run(m, o, Cfg{.repeat = 1});
  CHECK_EQ(hot.outcome.as_i32(), r.outcome.as_i32());
  CHECK(hot.stats.shared_hot > 0);
  CHECK(hot.stats.t2_compiled > 0);
  CHECK(hot.stats.deopts > 0);
}

// Same size is not same code: signed and unsigned comparisons stay apart, and so does a
// reference from an integer (the frame's GC map).
TEST(sharing_primitives) {
  Module m = compile_ok(R"kit(
    fun <T> at(xs: Array<T>, i: Int): T = xs[i]
    fun main(): Int {
      val i = at(Array<Int>(1) { -1 }, 0)
      val u = at(Array<UInt>(1) { 0u - 1u }, 0)
      val l = at(Array<Long>(1) { 7L }, 0)
      val d = at(Array<Double>(1) { 2.5 }, 0)
      var bits = 0
      if (i < 0) bits += 1
      if (u > 0u) bits += 2
      if (l == 7L) bits += 4
      if (d == 2.5) bits += 8
      return bits
    }
  )kit");
  CHECK_EQ(run(m).outcome.as_i32(), 15);
}
