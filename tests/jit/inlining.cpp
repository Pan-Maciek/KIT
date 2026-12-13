#include "jit/support.h"
#include "inline_module.h"

// Tier 2/3 code inlines small direct callees (docs/internals/jit.md, "Inlining"): results, output,
// errors and their traces (the inlined callee is still a frame of its own) stay as they
// are, in a loop that is entered in the middle (OSR), with bets, under GC stress.
TEST(jit_inline) {
  Module m = load(kInline);
  const Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  struct Case {
    std::string fn;
    std::vector<Value> args;
    Cfg cfg;
  };
  std::vector<Case> cases;
  for (int k : {1000, 37, 0}) {
    cases.push_back({"work", {Value::of_i32(100), Value::of_i32(k)}, {}});
    cases.push_back({"twice", {Value::of_i32(40), Value::of_i32(k)}, {}});
    cases.push_back({"work", {Value::of_i32(30), Value::of_i32(k)}, stress});
  }
  uint64_t inlined = 0, ssa_views = 0, ssa_in = 0, ssa_out = 0, ssa_osr = 0;
  for (const Case& c : cases) {
    const std::vector<Outcome> base = run_all(m, c.fn, c.args, {}, c.cfg);
    struct Thresholds {
      uint32_t calls, loops, t1_calls, t1_loops, bet_samples;
    };
    for (auto [calls, loops, t1_calls, t1_loops, bets] :
         {Thresholds{0, 0, 0, 0, 1}, {1, 2, 1, 2, 1}, {3, 7, 5, 11, 2}, {0, 3, 4000, 4000, 1}, {2, 5, 2, 6, 500}}) {
      for (int mode = 0; mode < 3; ++mode) {  // inlining, none, inlining and SSA
        const bool on = mode != 1;
        JitOptions o;
        o.ssa = mode == 2;  // (SSA is the default; modes 0 and 1 turn it off)
        o.tier_calls = calls;
        o.tier_loops = loops;
        o.t1_calls = t1_calls;
        o.t1_loops = t1_loops;
        o.bet_samples = bets;
        o.inlining = on;
        JitStats stats;
        const std::vector<Outcome> got = run_all(m, c.fn, c.args, o, c.cfg, &stats);
        if (!on) CHECK_EQ(stats.inlined, 0u);
        if (mode != 2) CHECK_EQ(stats.ssa_views, 0u);
        inlined += stats.inlined;
        ssa_views += stats.ssa_views;
        if (mode == 2) ssa_osr += stats.osr_entries;
        ssa_in += stats.ssa_regs_in;
        ssa_out += stats.ssa_regs_out;
        for (std::size_t i = 0; i < base.size(); ++i) {
          if (got[i].show() != base[i].show()) {
            std::println(stderr, "  {} (tier {}/{}/{}/{}, bets {}, inlining {}, call {}):\n  base: {}\n  got:  {}", c.fn,
                         calls, loops, t1_calls, t1_loops, bets, on, i, base[i].show(), got[i].show());
            CHECK(false);
          }
        }
      }
    }
  }
  CHECK(inlined > 0);
  CHECK(ssa_views > 0);
  CHECK(ssa_osr > 0);  // activations enter SSA views at their loop headers
  CHECK(ssa_out <= ssa_in);  // values that are never live together share a register

  // The error comes from `div_by`, which was inlined into `work`: both are in the trace.
  JitOptions o;
  o.tier_calls = 0;
  o.t1_calls = 2;
  o.bet_samples = 1;
  Vm vm(m, {}, o);
  std::string error;
  for (int i = 0; i < 10; ++i) {
    auto r = vm.call("work", std::vector{Value::of_i32(100), Value::of_i32(37)});
    REQUIRE(!r.has_value());
    error = r.error();
  }
  CHECK(vm.jit().stats().inlined > 0);
  CHECK(error.find("division by zero\n  at div_by (block 'entry')\n  at work (block 'body')") != std::string::npos);
}
