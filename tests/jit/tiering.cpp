#include "jit/support.h"
#include "errors_module.h"
#include "deep_module.h"
#include "mutual_module.h"
#include "loops_module.h"
#include "inline_dispatch_module.h"
#include "fused_and_cache_module.h"
#include "ints_module.h"
#include "lazy_init_module.h"

// Precompiled code holds nothing of the process that made it: two VMs, whose bodies, types and literals
// have different addresses, make the same section.
TEST(jit_precompiled_is_position_independent) {
  for (std::string_view entry : {"dispatch", "reified", "nested"}) {
    Module m = test::kGenerics();
    m.entry = std::string(entry);
    Vm one(m), other(m);
    const std::vector<uint8_t> code = one.jit().precompile();
    CHECK(!Saved::open(code, false).value()->part<uint64_t>(SavedPart::Table).empty());
    CHECK(code == other.jit().precompile());
  }
}

// Code of another build of the runtime, or of another module, is not used: the program is compiled as it runs.
TEST(jit_precompiled_elsewhere) {
  Module m = test::kGenerics();
  m.entry = "dispatch";
  std::vector<uint8_t> code = Vm(m).jit().precompile();
  auto stats_of = [](const Module& module, std::span<const uint8_t> precompiled) {
    JitOptions o;
    o.precompiled = precompiled;
    Vm vm(module, {.stress_from_env = false}, o);
    CHECK(vm.call(module.entry, {}).has_value());
    return vm.jit().stats();
  };
  const JitStats used = stats_of(m, code);
  CHECK(used.precompiled > 0);
  CHECK_EQ(used.compiled, 0u);
  Module other = m;
  other.functions.push_back(other.functions.back());
  other.functions.back().name = "another";
  const JitStats foreign = stats_of(other, code);
  CHECK_EQ(foreign.precompiled, 0u);
  CHECK(foreign.compiled > 0);
  code[8] ^= 1;  // the runtime's identity
  const JitStats stale = stats_of(m, code);
  CHECK_EQ(stale.precompiled, 0u);
  CHECK(stale.compiled > 0);
}

// Code precompiled by one VM runs in another (whose bodies, MethodTables and
// literals live at other addresses) and nothing is compiled again.
TEST(jit_precompiled) {
  auto check = [](Module (*source)(), std::string_view entry, std::vector<Value> args) {
    Module m = source();
    m.entry = std::string(entry);
    Cfg cfg{.repeat = 2};
    std::vector<Outcome> base = run_all(m, entry, args, {}, cfg);
    std::vector<uint8_t> code;
    {
      Vm builder(m);
      code = builder.jit().precompile();
    }
    JitOptions o;
    o.precompiled = code;
    JitStats stats;
    std::vector<Outcome> got = run_all(m, entry, args, o, cfg, &stats);
    for (std::size_t i = 0; i < base.size(); ++i) {
      if (got[i].show() != base[i].show()) {
        std::println(stderr, "  {}:\n  compiled:    {}\n  precompiled: {}", entry, base[i].show(), got[i].show());
        CHECK(false);
      }
    }
    check_record(record(entry, args, base));
    if (Vm(m).heap().stress()) {
      CHECK_EQ(stats.precompiled, 0u);  // it allocates inline, which stress must not
    } else {
      CHECK(stats.precompiled > 0);
      CHECK_EQ(stats.compiled, 0u);
    }
  };
  // Generics, virtual and interface calls, type tests, casts and errors.
  for (std::string_view entry : {"dispatch", "reified", "bad_cast", "defaults", "nested", "opt_ok", "opt_prim"})
    check(test::kGenerics, entry,
          std::string_view(entry) == "nested" ? std::vector{Value::of_i32(10)} : std::vector<Value>{});
  check(test::kEqHash, "refs", {});
  check(kLazyInit, "live_across", {Value::of_i32(7)});
  check(kLazyInit, "cycle", {});
}

// Tier-up (docs/internals/jit.md): counting code recompiles its body without counters at a
// threshold, and activations still running the old code move to the new at their
// next loop header (on-stack replacement). Whatever the thresholds, a call must
// do exactly what it does without any tier-up: results, output, errors with their
// traces, exit codes.
TEST(jit_tier_up) {
  struct Case {
    Module (*source)();
    std::string fn;
    std::vector<Value> args;
    Cfg cfg = {};
  };
  const Cfg small_heap{.heap = HeapOptions{.initial_size = 4096}};
  const Cfg stress{.heap = HeapOptions{.initial_size = 4096, .stress = true}, .repeat = 2};
  const Cfg no_env_stress{.heap = HeapOptions{.stress_from_env = false}, .repeat = 2};
  const Cfg overflow{.max_frames = 1000, .repeat = 2};
  std::vector<Case> cases;
  auto add = [&](Module (*src)(), std::string fn, std::vector<Value> args = {}, Cfg cfg = {}) {
    cases.push_back({src, std::move(fn), std::move(args), cfg});
  };
  add(kLoops, "hot_loop", {Value::of_i32(200)});
  add(kLoops, "call_hot_loop", {Value::of_i32(200)});
  for (int mode : {0, 1, 2, 3}) add(kLoops, "outer_loop", {Value::of_i32(100), Value::of_i32(mode)});
  add(kLoops, "alloc_loop", {Value::of_i32(600)}, small_heap);
  add(kLoops, "alloc_loop", {Value::of_i32(80)}, stress);
  add(kLoops, "call_gen_loop", {Value::of_i32(100)});
  for (int k : {0, 1, 2, 3, 4, 5, 9}) add(kErrors, "level1", {Value::of_i32(k)});
  add(kErrors, "recurse", {Value::of_i32(0)}, overflow);
  add(kErrors, "deep_exit", {Value::of_i32(5)}, Cfg{.repeat = 1});
  add(kDeep, "sum", {Value::of_i32(3000)}, no_env_stress);
  add(kDeep, "sum", {Value::of_i32(400)}, stress);
  add(kMutual, "a", {Value::of_i32(30), Value::of_bool(false)}, stress);
  add(kMutual, "a", {Value::of_i32(30), Value::of_bool(true)});
  add(kMutual, "crash_b", {Value::of_i32(5)});
  add(kFusedAndCache, "cache_stress", {Value::of_i32(10), Value::of_i32(-7)});
  add(kFusedAndCache, "cmp_branches", {Value::of_i32(3), Value::of_i32(5), Value::of_f64(1.0), Value::of_f64(2.0)});
  add(kFusedAndCache, "leaf_caller", {Value::of_i32(3), Value::of_i32(0)});
  add(kInlineDispatch, "poly_virt");
  add(kInlineDispatch, "poly_iface", {Value::of_i32(10)});
  add(kInlineDispatch, "type_checks");
  add(kInts, "ints", {Value::of_i32(-1)});
  add(test::kGenerics, "dispatch");
  add(test::kGenerics, "nested", {Value::of_i32(10)});
  add(test::kGenerics, "sum_i32", {Value::of_i32(100)});

  uint64_t tiered = 0, osr = 0;
  for (const Case& c : cases) {
    Module m = c.source();
    const std::vector<Outcome> base = run_all(m, c.fn, c.args, {}, c.cfg);
    // (T0 -> T1 calls and loops, T1 -> tier 2/3 calls and loops, samples tier 3 needs to bet.)
    struct Thresholds {
      uint32_t calls, loops, t1_calls, t1_loops, bet_samples;
    };
    for (auto [calls, loops, t1_calls, t1_loops, bets] : {Thresholds{0, 0, 0, 0, 1},
                                                          {1, 2, 1, 2, 1},
                                                          {3, 7, 5, 11, 2},
                                                          {0, 3, 4000, 4000, 1},
                                                          {50, 100, 3, 4, 3},
                                                          {1000000, 1000000, 1, 1, 1},
                                                          {0, 0, 0, 0, 500},
                                                          {2, 5, 2, 6, 1}}) {
      JitOptions o;
      o.tier_calls = calls;
      o.tier_loops = loops;
      o.t1_calls = t1_calls;
      o.t1_loops = t1_loops;
      o.bet_samples = bets;
      JitStats stats;
      const std::vector<Outcome> got = run_all(m, c.fn, c.args, o, c.cfg, &stats);
      tiered += stats.tiered;
      osr += stats.osr_entries;
      for (std::size_t i = 0; i < base.size(); ++i) {
        if (got[i].show() != base[i].show()) {
          std::println(stderr, "  {} (tier {}/{}/{}/{}, bets {}, call {}):\n  base: {}\n  got:  {}", c.fn, calls, loops,
                       t1_calls, t1_loops, bets, i, base[i].show(), got[i].show());
          CHECK(false);
        }
      }
    }
  }
  CHECK(tiered > 0);
  CHECK(osr > 0);

  // A single call of a loop moves into the new code in the middle of the loop.
  Module m = kLoops();
  JitOptions o;
  o.tier_calls = 1'000'000;
  o.tier_loops = 5;
  o.t1_loops = 1'000'000;
  Vm vm(m, {}, o);
  CHECK_EQ(vm.call("hot_loop", std::vector{Value::of_i32(200)})->as_i32(), 19900);
  CHECK_EQ(vm.jit().stats().tiered, 1u);
  CHECK_EQ(vm.jit().stats().osr_entries, 1u);
  // Tier 1 code is far from its thresholds: no more tier-ups.
  CHECK_EQ(vm.call("hot_loop", std::vector{Value::of_i32(200)})->as_i32(), 19900);
  CHECK_EQ(vm.jit().stats().osr_entries, 1u);

  // Calls alone tier a body up, and later calls run the new code.
  o = {};
  o.tier_calls = 3;
  Module calls = kit::test::fixture([](Module& m) {
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "triple";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry",
                    {{.op = Op::Mul, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 1, .a = 0, .imm = 3},
                     {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "call_triple";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"x", Type::i32()}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::Call, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "triple", .args = {0}}};
    }
  });
  Vm vm2(calls, {}, o);
  for (int i = 0; i < 10; ++i) CHECK_EQ(vm2.call("call_triple", std::vector{Value::of_i32(i)})->as_i32(), i * 3);
  CHECK_EQ(vm2.jit().stats().tiered, 1u);  // call_triple; triple has no frame to count in
}

// Tier 3 code bets on what the profile showed and gives the bet up, without
// changing what the program does, when it is wrong (docs/internals/jit.md, "Deoptimization").
TEST(jit_deopt) {
  Module m = kit::test::fixture([](Module& m) {
    m.classes.push_back({.name = "F",
                         .fields = {},
                         .is_interface = true,
                         .vdecls = {{.name = "f", .params = {}, .ret = Type::i32(), .impl = ""}}});
    m.classes.push_back({.name = "A",
                         .fields = {},
                         .iface_impls = {{.iface = "F", .entries = {{.name = "f", .sig = "[]", .impl = "A.f"}}}}});
    m.classes.push_back({.name = "B",
                         .fields = {},
                         .iface_impls = {{.iface = "F", .entries = {{.name = "f", .sig = "[]", .impl = "B.f"}}}}});
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "A.f";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("A")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 1}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "B.f";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"this", Type::ref_class("B")}, {"r", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::ConstI32, .dst = 1, .imm = 20}, {.op = Op::Ret, .a = 1}}}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "call_f";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"a", Type::ref_class("F")}, {"t", Type::i32()}};
      fn.blocks = {{"entry", {{.op = Op::CallIface, .dst = 1}, {.op = Op::Ret, .a = 1}}}};
      fn.calls = {{.callee = "F", .args = {0}, .method = "f"}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "make";
      fn.ret = Type::ref_class("F");
      fn.num_params = 1;
      fn.regs = {{"k", Type::i32()},
                 {"a", Type::ref_class("F")},
                 {"c", Type::bool_()},
                 {"x", Type::ref_class("A")},
                 {"y", Type::ref_class("B")}};
      fn.blocks = {
          {"entry",
           {{.op = Op::Eq, .mod = kit::test::mod(TypeKind::I32), .flags = kImmB, .dst = 2, .a = 0},
            {.op = Op::Br, .a = 2, .b = 1, .c = 2}}},
          {"isa", {{.op = Op::New, .dst = 3}, {.op = Op::Mov, .dst = 1, .a = 3}, {.op = Op::Ret, .a = 1}}},
          {"isb", {{.op = Op::New, .dst = 4, .imm = 1}, {.op = Op::Mov, .dst = 1, .a = 4}, {.op = Op::Ret, .a = 1}}}};
      fn.members = {{.cls = "A", .field = ""}, {.cls = "B", .field = ""}};
    }
    {
      auto& fn = m.functions.emplace_back();
      fn.name = "run";
      fn.ret = Type::i32();
      fn.num_params = 1;
      fn.regs = {{"k", Type::i32()}, {"a", Type::ref_class("F")}, {"t", Type::i32()}};
      fn.blocks = {
          {"entry", {{.op = Op::Call, .dst = 1}, {.op = Op::Call, .dst = 2, .imm = 1}, {.op = Op::Ret, .a = 2}}}};
      fn.calls = {{.callee = "make", .args = {0}}, {.callee = "call_f", .args = {1}}};
    }
  });
  JitOptions o;
  o.tier_calls = 0;
  o.t1_calls = 3;
  o.bet_samples = 2;
  o.inlining = false;  // `run` would inline both callees, which then have no bets of their own
  Vm vm(m, {}, o);
  auto run = [&](int k) { return vm.call("run", std::vector{Value::of_i32(k)})->as_i32(); };
  for (int i = 0; i < 20; ++i) CHECK_EQ(run(0), 1);
  // `call_f` saw only A and `make` only k == 0: tier 3 bets on both.
  CHECK_EQ(vm.jit().stats().t2_compiled, 2u);
  CHECK_EQ(vm.jit().stats().deopts, 0u);
  // Both bets fail on the first B; the call still gives B's answer.
  CHECK_EQ(run(1), 20);
  CHECK_EQ(vm.jit().stats().deopts, 2u);
  CHECK_EQ(vm.jit().stats().invalidated, 2u);
  // Mixed from then on: tier 1 sees both, the bets are not made again.
  for (int i = 0; i < 200; ++i) CHECK_EQ(run(i % 2), i % 2 ? 20 : 1);
  CHECK_EQ(vm.jit().stats().deopts, 2u);
  CHECK(vm.jit().stats().t2_compiled >= 2u);
}

// Inlining the last call can turn a profiled caller into a frameless
// leaf. Its cold branch still calls the runtime to abandon a failed bet.
TEST(jit_deopt_inlined_leaf) {
  Module m = kit::test::fixture([](Module& m) {
    auto& id = m.functions.emplace_back();
    id.name = "identity";
    id.ret = Type::i32();
    id.num_params = 1;
    id.regs = {{"x", Type::i32()}};
    id.blocks = {{"entry", {{.op = Op::Ret, .a = 0}}}};

    auto& fn = m.functions.emplace_back();
    fn.name = "choose";
    fn.ret = Type::i32();
    fn.num_params = 2;
    fn.regs = {{"take", Type::bool_()}, {"x", Type::i32()}, {"r", Type::i32()}};
    fn.calls = {{.callee = "identity", .args = {1}}};
    fn.blocks = {{"entry", {{.op = Op::Br, .a = 0, .b = 1, .c = 2}}},
                 {"hot", {{.op = Op::Call, .dst = 2}, {.op = Op::Ret, .a = 2}}},
                 {"cold", {{.op = Op::ConstI32, .dst = 2, .imm = 42}, {.op = Op::Ret, .a = 2}}}};
  });
  JitOptions options;
  options.tier_calls = 0;
  options.t1_calls = 3;
  options.bet_samples = 2;
  options.sharing = false;
  Vm vm(m, {}, options);
  auto choose = [&](bool take) {
    return vm.call("choose", std::vector{Value::of_bool(take), Value::of_i32(7)})->as_i32();
  };
  for (int i = 0; i < 10; ++i) CHECK_EQ(choose(true), 7);
  CHECK(vm.jit().stats().inlined > 0);
  CHECK_EQ(choose(false), 42);
  CHECK_EQ(vm.jit().stats().deopts, 1u);
  CHECK_EQ(choose(true), 7);
}
