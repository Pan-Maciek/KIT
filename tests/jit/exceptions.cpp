#include <cstdlib>
#include <initializer_list>

#include "jit/support.h"
#include "exceptions_module.h"

namespace {

bool gc_stress_env() {
  const char* e = std::getenv("KIT_GC_STRESS");
  return e && std::string_view(e) == "1";
}

const Module& exceptions_module() {
  static const Module m = load(kExceptions);
  return m;
}

const std::vector<uint8_t>& precompiled_exceptions_code() {
  static const std::vector<uint8_t> code = [] {
    Vm builder(exceptions_module());
    return builder.jit().precompile();
  }();
  return code;
}

struct Thresholds {
  uint32_t calls, loops, t1_calls, t1_loops, bet_samples;
};

struct TierStats {
  uint64_t inlined = 0, ssa_views = 0, osr = 0, deopts = 0, t2 = 0, shared = 0;
  void add(const JitStats& s) {
    inlined += s.inlined;
    ssa_views += s.ssa_views;
    osr += s.osr_entries;
    deopts += s.deopts;
    t2 += s.t2_compiled;
    shared += s.shared;
  }
};

struct Expected {
  std::string fn;
  std::vector<Value> args;
  int64_t value = 0;
  std::string error = {};  // non-empty: the call fails with it
};

std::vector<Expected> expected_cases() {
  auto i32 = [](int32_t v) { return Value::of_i32(v); };
  return {
      {"direct", {i32(0)}, 1},
      {"direct", {i32(3)}, 3111},
      {"locals", {i32(1)}, 108},
      {"locals", {i32(3)}, 3400459},
      {"locals", {i32(60)}, 35767420},
      {"catch_deep", {i32(3000)}, 3042},
      {"deep", {i32(40)}, 2460},
      {"kinds", {i32(200), i32(1000)}, 340599},
      {"kinds", {i32(200), i32(90)}, 296049},
      {"match", {i32(0), i32(5)}, 7},
      {"match", {i32(1), i32(5)}, 1008},
      {"match", {i32(1), i32(7)}, 100017},
      {"match", {i32(2), i32(7)}, 100017},
      {"match", {i32(3), i32(9)}, 200009},
      {"retry", {i32(50)}, 500},
      {"spin", {i32(100)}, 4150},
      {"structs", {Value::of_i64(4)}, 47},
      {"generics", {i32(90)}, 8295},
      {"uncaught", {i32(3)}, 0, "uncaught exception Boom: kaboom\n  at via (block 'try')\n  at uncaught (block 'entry')"},
      {"uncaught_bare", {i32(2)}, 0, "uncaught exception Other\n  at raise (block 'some')\n  at uncaught_bare (block 'entry')"},
      {"throw_null", {}, 0, "null reference in 'throw'\n  at throw_null (block 'entry')"},
  };
}

void check_outcome(const Expected& c, const Outcome& oc, std::string_view what) {
  const bool ok = c.error.empty()
                      ? oc.ok && static_cast<int64_t>(oc.value.type == Type::i64() ? oc.value.bits
                                                                                   : static_cast<uint64_t>(int64_t{oc.value.as_i32()})) == c.value
                      : !oc.ok && oc.error == c.error;
  if (!ok) std::println(stderr, "  {} ({}): {}", c.fn, what, oc.show());
  CHECK(ok);
}

void run_tier_combo(const Module& m, const Expected& c, const Cfg& cfg, Thresholds th, int mode, TierStats& totals) {
  JitOptions o;
  o.ssa = mode == 2;
  o.inlining = mode != 1;
  o.tier_calls = th.calls;
  o.tier_loops = th.loops;
  o.t1_calls = th.t1_calls;
  o.t1_loops = th.t1_loops;
  o.bet_samples = th.bet_samples;
  JitStats stats;
  const std::string what = std::format("tier {}/{}/{}/{}, bets {}, mode {}, stress {}", th.calls, th.loops, th.t1_calls,
                                       th.t1_loops, th.bet_samples, mode, cfg.heap.stress);
  for (const Outcome& oc : run_all(m, c.fn, c.args, o, cfg, &stats)) check_outcome(c, oc, what);
  totals.add(stats);
}

void run_tier_suite(std::initializer_list<Thresholds> thresholds, const Cfg& cfg, TierStats& totals) {
  const Module& m = exceptions_module();
  for (const Expected& c : expected_cases()) {
    for (Thresholds th : thresholds) {
      for (int mode = 0; mode < 3; ++mode) {  // inlining, neither, inlining and SSA
        run_tier_combo(m, c, cfg, th, mode, totals);
      }
    }
  }
}

}  // namespace

// Exceptions (docs/internals/jit.md, "Exceptions") give the same results in every tier, with
// inlining and SSA of the functions around the handlers, through failed bets, after OSR, in
// precompiled code and under GC stress.
TEST(jit_exceptions_core) {
  const Module& m = exceptions_module();
  JitOptions precompiled;
  precompiled.precompiled = precompiled_exceptions_code();
  const Cfg cfg{};
  for (const Expected& c : expected_cases()) {
    for (const Outcome& oc : run_all(m, c.fn, c.args, {}, cfg)) check_outcome(c, oc, "default");
    for (const Outcome& oc : run_all(m, c.fn, c.args, precompiled, cfg)) check_outcome(c, oc, "precompiled");
  }
}

TEST(jit_exceptions_tiers_eager) {
  TierStats totals;
  run_tier_suite({Thresholds{0, 0, 0, 0, 1}, Thresholds{1, 2, 1, 2, 1}}, Cfg{}, totals);
  CHECK(totals.inlined > 0);
  CHECK(totals.ssa_views > 0);
  CHECK(totals.t2 > 0);
  CHECK(totals.shared > 0);
}

TEST(jit_exceptions_tiers_osr_and_bets) {
  TierStats totals;
  run_tier_suite({Thresholds{3, 7, 5, 11, 2}, Thresholds{0, 3, 4000, 4000, 1}, Thresholds{2, 5, 2, 6, 500}}, Cfg{}, totals);
  CHECK(totals.inlined > 0);
  CHECK(totals.ssa_views > 0);
  CHECK(totals.osr > 0);
  CHECK(totals.deopts > 0);
  CHECK(totals.t2 > 0);
  CHECK(totals.shared > 0);
}

TEST(jit_exceptions_stress) {
  if (gc_stress_env()) return;  // KIT_GC_STRESS=1 already exercises all cases and tiers under GC stress.
  const Module& m = exceptions_module();
  const Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  JitOptions precompiled;
  precompiled.precompiled = precompiled_exceptions_code();
  TierStats totals;
  for (const Expected& c : expected_cases()) {
    for (const Outcome& oc : run_all(m, c.fn, c.args, {}, stress)) check_outcome(c, oc, "default stress");
    for (const Outcome& oc : run_all(m, c.fn, c.args, precompiled, stress)) check_outcome(c, oc, "precompiled stress");
    run_tier_combo(m, c, stress, Thresholds{0, 0, 0, 0, 1}, 0, totals);
    run_tier_combo(m, c, stress, Thresholds{0, 0, 0, 0, 1}, 2, totals);
    run_tier_combo(m, c, stress, Thresholds{3, 7, 5, 11, 2}, 1, totals);
    run_tier_combo(m, c, stress, Thresholds{3, 7, 5, 11, 2}, 2, totals);
    run_tier_combo(m, c, stress, Thresholds{0, 3, 4000, 4000, 1}, 2, totals);
    run_tier_combo(m, c, stress, Thresholds{2, 5, 2, 6, 500}, 0, totals);
  }
  CHECK(totals.inlined > 0);
  CHECK(totals.ssa_views > 0);
  CHECK(totals.osr > 0);
  CHECK(totals.deopts > 0);
  CHECK(totals.t2 > 0);
  CHECK(totals.shared > 0);
}

// An exception out of a global's initializer, caught by the code that read the global.
TEST(jit_exceptions_initializer) {
  Module m = load(kExceptions);
  const Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 1};
  for (const Cfg& cfg : {Cfg{.repeat = 1}, stress}) CHECK_EQ(same(m, "from_init", {}, cfg).as_i32(), 5);
}

// The handler table has a text form that reads back as it was written.
TEST(jit_exceptions_text) {
  const std::string text = print_module(load(kExceptions));
  CHECK(text.find("  catch BoomKind [try, yes] -> handler(%ex)\n") != std::string::npos);
  CHECK(text.find("  catch BoomKind [inner, inner] -> on_boom(%b)\n  catch BoomKind [outer, done_boom] -> on_again(%any)\nend") !=
        std::string::npos);
  CHECK(text.find("throw %e") != std::string::npos);
  CHECK_EQ(print_module(load(text)), text);
}

namespace {

constexpr std::string_view kBoundary = R"(
extern fun test.callback(%x: i32): i32
extern fun test.noop(%x: i32): i32

class Exception
  field code: i32
end

class Node
  field v: i32
end

; Throws an exception whose code is %x, if that is negative.
fun inner(%x: i32): i32
  regs %r: i32, %c: bool, %e: ref<Exception>
entry:
  %c = lt.i32 %x, 0
  br %c, bad, good
bad:
  %e = new Exception
  field.store.i32 %e, Exception::code, %x
  throw %e
good:
  %r = mul.i32 %x, 2
  ret %r
end

fun garbage(%n: i32): i32
  regs %i: i32, %more: bool, %node: ref<Node>
entry:
  %i = const.i32 0
  jmp head
head:
  %more = lt.i32 %i, %n
  br %more, body, done
body:
  %node = new Node
  %i = add.i32 %i, 1
  jmp head
done:
  ret %i
end

; Kit code a native runs while an exception is on its way, calling a native of its own.
fun cleanup(%x: i32): i32
  regs %r: i32
entry:
  %r = call test.noop(%x)
  ret %r
end

; Through %x natives that each re-enter, down to a throw.
fun level(%x: i32): i32
  regs %r: i32, %c: bool, %y: i32
entry:
  %c = gt.i32 %x, 0
  br %c, more, bottom
more:
  %y = sub.i32 %x, 1
  %r = call test.callback(%y)
  ret %r
bottom:
  %y = const.i32 -1
  %r = call inner(%y)
  ret %r
end

fun guarded(%x: i32): i32
  regs %r: i32, %c: i32, %ex: ref<Exception>
entry:
  %r = const.i32 100
  jmp try
try:
  %r = call test.callback(%x)
  ret %r
handler:
  %c = field.load.i32 %ex, Exception::code
  %r = add.i32 %r, %c
  ret %r
  catch Exception [try, try] -> handler(%ex)
end

fun unguarded(%x: i32): i32
  regs %r: i32
entry:
  %r = call test.callback(%x)
  ret %r
end
)";

enum class Native { PassOn, AddContext, Swallow, SwallowThenFail };
Native native_mode = Native::PassOn;
std::string native_target;

std::expected<Value, std::string> callback(NativeContext& ctx, std::span<const Value> args) {
  auto r = ctx.vm.call(native_target, std::vector{args[0]});
  if (r) return *r;
  // Allocations while the exception is on its way: it has to survive (and may move).
  auto g = ctx.vm.call("garbage", std::vector{Value::of_i32(200)});
  if (!g) return g;
  if (auto c = ctx.vm.call("cleanup", std::vector{args[0]}); !c) return c;
  switch (native_mode) {
    case Native::PassOn: return std::unexpected(r.error());
    case Native::AddContext: return std::unexpected("callback failed: " + r.error());
    case Native::Swallow: return Value::of_i32(7);
    case Native::SwallowThenFail: return std::unexpected("something else");
  }
  return std::unexpected("unreachable");
}

}  // namespace

// An exception thrown in an entry a native made goes on unwinding in the caller's entry when the
// native passes the error on; no C++ frame is jumped over.
TEST(jit_exceptions_native_boundary) {
  Module m = load(kBoundary);
  auto run = [&](HeapOptions heap, JitOptions options) {
    Vm vm(m, heap, std::move(options));
    vm.register_native("test.callback", NativeEntry{{Type::i32()}, Type::i32(), callback});
    vm.register_native("test.noop", NativeEntry{{Type::i32()}, Type::i32(),
                                                [](NativeContext&, std::span<const Value> args)
                                                    -> std::expected<Value, std::string> { return args[0]; }});
    auto call = [&](std::string_view fn, int32_t x) { return vm.call(fn, std::vector{Value::of_i32(x)}); };
    auto value = [&](std::string_view fn, int32_t x) {
      auto r = call(fn, x);
      if (!r) std::println(stderr, "  {}", r.error());
      REQUIRE(r.has_value());
      return r->as_i32();
    };
    auto error = [&](std::string_view fn, int32_t x) {
      auto r = call(fn, x);
      REQUIRE(!r.has_value());
      return r.error();
    };
    for (int round = 0; round < 3; ++round) {
      native_target = "inner";
      native_mode = Native::PassOn;
      CHECK_EQ(value("guarded", 4), 8);
      CHECK_EQ(value("guarded", -5), 95);
      CHECK_EQ(error("unguarded", -5),
               "uncaught exception Exception\n  at inner (block 'bad')\n  at unguarded (block 'entry')");
      native_mode = Native::AddContext;
      CHECK_EQ(value("guarded", -6), 94);
      CHECK_EQ(error("unguarded", -6),
               "callback failed: uncaught exception Exception\n  at inner (block 'bad')\n  at unguarded (block 'entry')");
      native_mode = Native::Swallow;
      CHECK_EQ(value("guarded", -5), 7);
      native_mode = Native::SwallowThenFail;
      CHECK_EQ(error("guarded", -5), "something else\n  at guarded (block 'try')");
      // Across several natives, each in an entry of its own.
      native_target = "level";
      native_mode = Native::PassOn;
      CHECK_EQ(value("guarded", 5), 99);
      CHECK_EQ(error("unguarded", 1),
               "uncaught exception Exception\n  at inner (block 'bad')\n  at level (block 'bottom')\n"
               "  at level (block 'more')\n  at unguarded (block 'entry')");
    }
  };
  const std::vector<bool> stress_modes = gc_stress_env() ? std::vector<bool>{true} : std::vector<bool>{false, true};
  for (bool stress : stress_modes) {
    HeapOptions heap;
    heap.initial_size = 4096;
    heap.stress = stress;
    run(heap, {});
    JitOptions eager;
    eager.tier_calls = eager.tier_loops = eager.t1_calls = eager.t1_loops = 0;
    eager.bet_samples = 1;
    run(heap, eager);
  }
}
