#include "compiler/support.h"

TEST(front_ir_for_without_init_block) {
  auto has_block = [](const Module& m, std::string_view prefix) {
    const Function* f = m.find("f");
    REQUIRE(f != nullptr);
    for (const Block& b : f->blocks)
      if (b.label.starts_with(prefix)) return true;
    return false;
  };
  // A plain `..` loop branches straight into the body.
  CHECK(!has_block(compile_ok("fun f(n: Int) { for (i in 0..n) {} }"), "forinit"));
  CHECK(has_block(compile_ok("fun f(n: Int) { for (i in 0 until n) {} }"), "forinit"));
}

TEST(front_ir_roundtrip_and_shape) {
  const char* src = R"(
    fun sumTo(n: Int): Int {
      var total = 0
      var i = 0
      while (i <= n) {
        total += i
        i++
      }
      return total
    }
  )";
  Module m = compile_ok(src);
  const Function* f = m.find("sumTo");
  REQUIRE(f != nullptr);
  CHECK_EQ(f->num_params, 1u);
  CHECK_EQ(f->regs[0].name, std::string("n"));
  CHECK(f->regs[0].type == Type::i32());
  CHECK(f->ret == Type::i32());
  std::string body;
  for (const Block& b : f->blocks)
    for (const Instr& in : b.instrs) body += print_instr(*f, in) + "\n";
  CHECK(contains(body, "%total = add.i32 %total, %i"));
  CHECK(contains(body, "%i = add.i32 %i, 1"));
  auto reloaded = image::load_verified(image::save(m));
  if (!reloaded) std::println(stderr, "  {}", reloaded.error());
  REQUIRE(reloaded.has_value());
  CHECK(*reloaded == m);
}

TEST(front_ir_short_circuit_is_branches) {
  Module m = compile_ok("fun f(a: Boolean, b: Boolean): Boolean = a && b || !a");
  const Function* f = m.find("f");
  REQUIRE(f != nullptr);
  bool saw_br_a = false;
  for (const Block& b : f->blocks) {
    for (const Instr& in : b.instrs) {
      CHECK(in.op != Op::And);
      CHECK(in.op != Op::Or);
      if (in.op == Op::Br && in.a == 0) saw_br_a = true;
    }
  }
  CHECK(saw_br_a);
}

// A `when` whose subject is a small integer, char or enum and whose
// conditions are constant lowers to one `switch` (a jump-table dispatch)
// instead of a chain of compares; branch bodies with several conditions share
// one target. An exhaustive `when` without `else` traps on its unreachable
// unmatched path.
TEST(front_ir_when_switch) {
  const char* src = R"(
    enum class Op(val prec: Int) { Add(1), Mul(2), Neg(3) }
    fun prec(o: Op): Int = when (o) {
      Op.Add -> 1
      Op.Mul, Op.Neg -> 2
    }
    fun digit(c: Char): Int = when (c) {
      '0' -> 0
      '1', '2' -> 1
      '3' -> 3
      else -> -1
    }
  )";
  Module m = without_std(compile_ok(src));
  std::size_t switches = 0, field_loads = 0, traps = 0, eqs = 0;
  for (const Function& fn : m.functions) {
    for (const Block& b : fn.blocks) {
      for (const Instr& in : b.instrs) {
        if (in.op == Op::Switch) ++switches;
        if (in.op == Op::FieldLoad) ++field_loads;
        if (in.op == Op::Trap && in.imm >= 0 && static_cast<std::size_t>(in.imm) < fn.strings.size() &&
            fn.strings[static_cast<std::size_t>(in.imm)] == "unreachable: 'when' matched no branch")
          ++traps;
        if (in.op == Op::Eq) ++eqs;
      }
    }
  }
  CHECK_EQ(switches, std::size_t{2});
  // The enum switches on the entry's ordinal; the char `when` has an `else`
  // (the switch default), so only the exhaustive enum `when` traps.
  CHECK(field_loads > 0);
  CHECK_EQ(traps, std::size_t{1});
  // No compare chain is left for either subject.
  CHECK_EQ(eqs, std::size_t{0});
}

TEST(front_ir_when_quiet_when_not_constant) {
  auto count_op = [](const Module& m, Op op) {
    std::size_t n = 0;
    for (const Function& fn : m.functions)
      for (const Block& b : fn.blocks)
        for (const Instr& in : b.instrs)
          if (in.op == op) ++n;
    return n;
  };
  // Ranges, `is` tests and string subjects have no constant keys: they keep
  // the compare chain (and a statement `when` without `else` has no trap).
  CHECK_EQ(count_op(without_std(compile_ok(R"(
    fun f(n: Int): Int = when (n) {
      in 0..10 -> 1
      in 11..20 -> 2
      else -> 3
    }
  )")), Op::Switch), std::size_t{0});
  CHECK_EQ(count_op(without_std(compile_ok(R"(
    fun f(n: Int) {
      when (n) {
        1 -> println("one")
        2 -> println("two")
      }
    }
  )")), Op::Trap), std::size_t{0});
  // A `when` used as a value and exhaustive without `else` traps on the path
  // Sema proved dead (Boolean has no `switch` form).
  CHECK(count_op(without_std(compile_ok(
      "fun f(b: Boolean): Int = when (b) {\n  true -> 1\n  false -> 2\n}")), Op::Trap) >= std::size_t{1});
}

TEST(front_examples) {
  struct Case {
    const char* file;
    std::vector<Value> args;
    int64_t want;
  };
  const Case cases[] = {
      {"fib.k", {Value::of_i32(20)}, 6765},
      {"primes.k", {Value::of_i32(10000)}, 1229},
      {"collatz.k", {Value::of_i32(10000)}, 6171},
      {"gcd.k", {}, 6},
      {"fizzbuzz.k", {Value::of_i32(100)}, 2705},
  };
  for (const Case& c : cases) {
    auto r = compile(read_example(c.file), c.file);
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    REQUIRE(r.ok());
    Vm vm(*r.module);
    auto v = vm.call("main", c.args);
    REQUIRE(v.has_value());
    int64_t got = v->type == Type::i64() ? v->as_i64() : v->as_i32();
    if (got != c.want) std::println(stderr, "  {}: got {}, want {}", c.file, got, c.want);
    CHECK(got == c.want);
  }
  auto r = compile(read_example("sqrt.k"), "sqrt.k");
  REQUIRE(r.ok());
  Vm vm(*r.module);
  auto v = vm.call("main", {});
  REQUIRE(v.has_value());
  CHECK(std::fabs(v->as_f64() - std::sqrt(2.0)) < 1e-12);
}
