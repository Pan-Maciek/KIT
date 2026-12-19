#include "jit/support.h"
#include "immortal_module.h"

// Immortal classes (docs/internals/ir.md, Immortal classes; docs/design/objects.md): storage, lazy initialization, `const.obj` / `const.entries`, type
// tests and calls on them, in every tier and from precompiled code.

namespace {

struct Run {
  std::string fn;
  std::vector<Value> args;
  std::string expected;  // of the first of two calls on one VM
  std::string again;     // of the second
};

std::string shown(const Outcome& o) { return o.ok ? std::to_string(o.value.as_i32()) : o.error.substr(0, o.error.find('\n')); }

int32_t stateless_of(int32_t k) {
  int32_t r = 0;
  for (int32_t i = 0; i < k; ++i) r = static_cast<int32_t>(static_cast<uint32_t>(r) * 10u + 7 + 7 + 9);
  return r;
}

std::vector<Run> runs() {
  auto n = [](int64_t v) { return std::to_string(v); };
  auto i = [](int32_t v) { return Value::of_i32(v); };
  // entries(k): per round, sum of ordinals (3) + areas (303) + area of entry 1 again (101) + the boxes (3).
  const int entries = 3 + 303 + 101 + 3;
  // churn(k): per round i + (i + 1000) + (i + 2000).
  auto churn = [](int k) { return 3 * (k * (k - 1) / 2) + 3000 * k; };
  const int generic = 7 + 3 + 3 + 1000;
  return {
      {"stateless", {i(5)}, n(stateless_of(5)), n(stateless_of(5))},
      {"stateless", {i(60)}, n(stateless_of(60)), n(stateless_of(60))},
      {"bad_cast", {}, "cannot cast Box to Zero", "cannot cast Box to Zero"},
      {"null_cast", {}, "1", "1"},
      {"plain", {i(5)}, "5", "10"},
      {"unused", {}, "1", "1"},
      // lazy(k): per round retries (3) twice + the last box (49); then the number of initializations.
      {"lazy", {i(1)}, "56", "56"},
      {"lazy", {i(60)}, n(60 * 55 + 1), n(60 * 55 + 1)},
      {"entries", {i(1)}, n(entries), n(entries)},
      {"entries", {i(60)}, n(60 * entries), n(60 * entries)},
      {"churn", {i(40)}, n(churn(40)), n(churn(40))},
      {"cycle", {}, "cyclic initialization of 'A'", "cyclic initialization of 'A'"},
      {"self_cycle", {}, "cyclic initialization of 'Chain'", "cyclic initialization of 'Chain'"},
      {"failing", {}, "not yet", "not yet"},
      {"thrown", {}, "uncaught exception Ex", "uncaught exception Ex"},
      {"retry", {}, "123", "3"},
      {"caught", {}, "41", "41"},
      {"generics", {i(1)}, n(2 * generic), n(2 * generic)},
      {"generics", {i(60)}, n(120 * generic), n(120 * generic)},
  };
}

void check(const Run& run, const std::vector<Outcome>& got, const std::string& how) {
  for (std::size_t k = 0; k < got.size(); ++k) {
    const std::string& want = k == 0 ? run.expected : run.again;
    if (shown(got[k]) == want) continue;
    std::println(stderr, "  {} ({}, call {}): expected {}, got {}", run.fn, how, k, want, shown(got[k]));
    CHECK(false);
  }
}

}  // namespace

TEST(jit_immortal) {
  Module m = kImmortal();
  std::vector<uint8_t> code;
  {
    Vm builder(m);
    code = builder.jit().precompile();
  }
  JitOptions precompiled;
  precompiled.precompiled = code;
  const Cfg plain{.repeat = 2};
  const Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  struct Thresholds {
    uint32_t calls, loops, t1_calls, t1_loops, bet_samples;
  };
  uint64_t loaded = 0, ssa_views = 0, osr = 0, devirtualized = 0, inlined = 0, shared = 0;
  for (const Run& run : runs()) {
    for (const Cfg& cfg : {plain, stress}) {
      const std::string gc = cfg.heap.stress ? "stress" : "normal";
      check(run, run_all(m, run.fn, run.args, {}, cfg), gc);
      JitStats stats;
      check(run, run_all(m, run.fn, run.args, precompiled, cfg, &stats), "precompiled, " + gc);
      loaded += stats.precompiled;
      for (auto [calls, loops, t1_calls, t1_loops, bets] :
           {Thresholds{0, 0, 0, 0, 1}, {1, 2, 1, 2, 1}, {3, 7, 5, 11, 2}, {0, 3, 4000, 4000, 1}, {2, 5, 2, 6, 500}}) {
        for (int mode = 0; mode < 3; ++mode) {  // inlining, neither, inlining and SSA
          for (const bool with_code : {false, true}) {
            JitOptions o;
            if (with_code) o.precompiled = code;
            o.ssa = mode == 2;
            o.inlining = mode != 1;
            o.tier_calls = calls;
            o.tier_loops = loops;
            o.t1_calls = t1_calls;
            o.t1_loops = t1_loops;
            o.bet_samples = bets;
            check(run, run_all(m, run.fn, run.args, o, cfg, &stats),
                  std::format("tier {}/{}/{}/{}, bets {}, mode {}, precompiled {}, {}", calls, loops, t1_calls, t1_loops,
                              bets, mode, with_code, gc));
            ssa_views += stats.ssa_views;
            osr += stats.osr_entries;
            devirtualized += stats.devirtualized;
            inlined += stats.inlined;
            shared += stats.shared;
          }
        }
      }
    }
  }
  // Precompiled code is not loaded under KIT_GC_STRESS.
  if (!std::getenv("KIT_GC_STRESS")) CHECK(loaded > 0);
  CHECK(ssa_views > 0);
  CHECK(osr > 0);
  CHECK(devirtualized > 0);
  CHECK(inlined > 0);
  CHECK(shared > 0);
}

// SSA folds comparisons of known objects, and drops an unused `const.obj` only if it cannot run an initializer.
TEST(jit_immortal_ssa) {
  Module m = kImmortal();
  const Function& fn = *m.find("folds");
  std::vector<std::span<const Instr>> code;
  for (const Block& b : fn.blocks) code.emplace_back(b.instrs);
  auto optimized = [&](const std::vector<uint8_t>* ready) {
    auto ssa = build_ssa(fn, code);
    REQUIRE(ssa.has_value());
    ssa->immortal_ready = ready ? ready->data() : nullptr;
    optimize_ssa(*ssa);
    CHECK_EQ(verify_ssa(*ssa), std::string());
    return print_ssa(*ssa);
  };
  auto count = [](const std::string& s, std::string_view what) {
    std::size_t n = 0;
    for (std::size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) ++n;
    return n;
  };
  // Nothing known to be ready: the comparisons are decided, every access stays.
  const std::string unready = optimized(nullptr);
  CHECK_EQ(count(unready, "eq.ref"), 0u);
  CHECK_EQ(count(unready, "ne.ref"), 0u);
  CHECK_EQ(count(unready, "const.obj"), 5u);
  CHECK_EQ(count(unready, "const.entries"), 2u);
  // All ready but Config (which has an initializer).
  std::vector<uint8_t> ready(m.classes.size(), 1);
  ready[m.class_index("Config")] = 0;
  const std::string some = optimized(&ready);
  CHECK_EQ(count(some, "const.obj"), 1u);
  CHECK_EQ(count(some, "const.entries"), 0u);
  Vm vm(m);
  auto r = vm.call("folds", {});
  REQUIRE(r.has_value());
  CHECK_EQ(r->bits, 1u);
}

// Each VM has its own instances and initializes them itself.
TEST(jit_immortal_multi_vm) {
  Module m = kImmortal();
  Vm a(m), b(m);
  auto call = [](Vm& vm, const char* fn, int32_t k) {
    auto r = vm.call(fn, std::vector{Value::of_i32(k)});
    REQUIRE(r.has_value());
    return r->as_i32();
  };
  CHECK_EQ(call(a, "plain", 5), 5);
  CHECK_EQ(call(a, "plain", 5), 10);
  CHECK_EQ(call(b, "plain", 1), 1);
  CHECK_EQ(call(a, "lazy", 1), 56);
  CHECK_EQ(call(b, "lazy", 1), 56);
  CHECK_EQ(call(a, "churn", 10), 30135);
  CHECK_EQ(call(b, "churn", 3), 9009);
  a.heap().collect();
  b.heap().collect();
  CHECK_EQ(call(a, "plain", 0), 10);
  // churn left the last young Box in Op 2 (its own is 2): each VM its own.
  CHECK_EQ(call(b, "entries", 2), 2 * (410 - 2 + 2002));
}

// A failed initializer leaves the class uninitialized, however the failure left it: the next access runs it again.
TEST(jit_immortal_retry) {
  Module m = kImmortal();
  for (const char* fn : {"failing", "thrown"}) {
    Vm vm(m);
    for (int i = 0; i < 2; ++i) CHECK(!vm.call(fn, {}).has_value());
    auto r = vm.call(fn, {});
    REQUIRE(r.has_value());
    CHECK_EQ(r->as_i32(), 3);
    CHECK_EQ(vm.call(fn, {})->as_i32(), 3);
  }
}

// The ref-bearing instances' slots are roots; the young objects they alone keep alive move under collections.
TEST(jit_immortal_roots) {
  Module m = kImmortal();
  Vm vm(m, HeapOptions{.initial_size = 4096});
  auto r = vm.call("churn", std::vector{Value::of_i32(2000)});
  REQUIRE(r.has_value());
  CHECK_EQ(r->as_i32(), 3 * (2000 * 1999 / 2) + 3000 * 2000);
  vm.heap().collect();
  CHECK(vm.heap().stats().collections > 0);
  CHECK_EQ(vm.call("entries", std::vector{Value::of_i32(3)})->as_i32(), 3 * (410 - 2 + 3999));
}
