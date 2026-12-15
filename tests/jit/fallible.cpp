#include "jit/support.h"
#include "fallible_module.h"

// Fallible calls and `ret.err` (docs/internals/jit.md, "Error values") give the same results in every
// tier, with inlining and SSA, through failed receiver bets, after OSR and under GC stress.
TEST(jit_fallible) {
  Module m = load(kFallible);
  const Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  struct Case {
    std::string fn;
    std::vector<Value> args;
  };
  const std::vector<Case> cases = {
      {"scalar", {Value::of_i32(10), Value::of_i32(2)}},
      {"scalar", {Value::of_i32(10), Value::of_i32(0)}},
      {"loop", {Value::of_i32(50)}},
      {"refs", {Value::of_i32(50)}},
      {"same_register", {}},
      {"voids", {Value::of_i32(40)}},
      {"structs", {Value::of_i64(40)}},
      {"virt", {Value::of_i32(60), Value::of_i32(100)}},
      {"virt", {Value::of_i32(60), Value::of_i32(30)}},
      {"ifaces", {Value::of_i32(60), Value::of_i32(100)}},
      {"ifaces", {Value::of_i32(60), Value::of_i32(30)}},
      {"closures", {Value::of_i32(40), Value::of_i32(17)}},
      {"deep", {Value::of_i32(200)}},
      {"trap_through", {Value::of_i32(30)}},  // ends in a division by zero
  };
  std::vector<uint8_t> code;
  {
    Vm builder(m);
    code = builder.jit().precompile();
  }
  uint64_t inlined = 0, ssa_views = 0, osr = 0, deopts = 0, t2 = 0;
  for (const Case& c : cases) {
    same(m, c.fn, c.args);
    JitOptions precompiled;
    precompiled.precompiled = code;
    for (const Cfg& cfg : {Cfg{}, stress}) {
      const std::vector<Outcome> base = run_all(m, c.fn, c.args, {}, cfg);
      for (const Outcome& oc : base) CHECK_EQ(oc.ok, c.fn != "trap_through");
      const std::vector<Outcome> pre = run_all(m, c.fn, c.args, precompiled, cfg);
      for (std::size_t i = 0; i < base.size(); ++i) CHECK_EQ(pre[i].show(), base[i].show());
      struct Thresholds {
        uint32_t calls, loops, t1_calls, t1_loops, bet_samples;
      };
      for (auto [calls, loops, t1_calls, t1_loops, bets] :
           {Thresholds{0, 0, 0, 0, 1}, {1, 2, 1, 2, 1}, {3, 7, 5, 11, 2}, {0, 3, 4000, 4000, 1}, {2, 5, 2, 6, 500}}) {
        for (int mode = 0; mode < 3; ++mode) {  // inlining, neither, inlining and SSA
          JitOptions o;
          o.ssa = mode == 2;
          o.inlining = mode != 1;
          o.tier_calls = calls;
          o.tier_loops = loops;
          o.t1_calls = t1_calls;
          o.t1_loops = t1_loops;
          o.bet_samples = bets;
          JitStats stats;
          const std::vector<Outcome> got = run_all(m, c.fn, c.args, o, cfg, &stats);
          inlined += stats.inlined;
          ssa_views += stats.ssa_views;
          osr += stats.osr_entries;
          deopts += stats.deopts;
          t2 += stats.t2_compiled;
          for (std::size_t i = 0; i < base.size(); ++i) {
            if (got[i].show() == base[i].show()) continue;
            std::println(stderr, "  {} (tier {}/{}/{}/{}, bets {}, mode {}, stress {}, call {}):\n  base: {}\n  got:  {}",
                         c.fn, calls, loops, t1_calls, t1_loops, bets, mode, cfg.heap.stress, i, base[i].show(),
                         got[i].show());
            CHECK(false);
          }
        }
      }
    }
  }
  CHECK(inlined > 0);
  CHECK(ssa_views > 0);
  CHECK(osr > 0);
  CHECK(deopts > 0);
  CHECK(t2 > 0);
}

// The host has nowhere to receive an error, so it cannot call a fallible function.
TEST(jit_fallible_host_call) {
  Module m = load(kFallible);
  Vm vm(m);
  auto r = vm.call("div", std::vector{Value::of_i32(1), Value::of_i32(0)});
  REQUIRE(!r.has_value());
  CHECK_EQ(r.error(), "cannot call fallible function 'div' from the host");
}

// The text form names both edges of a fallible call, and reads back as it was written.
TEST(jit_fallible_text) {
  const std::string text = print_module(load(kFallible));
  CHECK(text.find("%q = call.try div(%a, %b) -> ok, err(%e) -> bad") != std::string::npos);
  CHECK(text.find("ret.err %e") != std::string::npos);
  CHECK(text.find("virtual op(i32): !i32") != std::string::npos);
  CHECK(text.find("fn<(i32) -> !i32>") != std::string::npos);
  CHECK_EQ(print_module(load(text)), text);
}
