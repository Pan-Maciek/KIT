#include "compiler/support.h"

TEST(front_ir_for_without_init_block) {
  // A plain `..` loop branches straight into the body.
  std::string ir = print_module(without_std(compile_ok("fun f(n: Int) { for (i in 0..n) {} }")));
  CHECK(ir.find("forinit") == std::string::npos);
  CHECK(contains(print_module(without_std(compile_ok("fun f(n: Int) { for (i in 0 until n) {} }"))), "forinit"));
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
  std::string text = print_module(m);
  CHECK(contains(text, "fun sumTo(%n: i32): i32"));
  CHECK(contains(text, "%total = add.i32 %total, %i"));
  CHECK(contains(text, "%i = add.i32 %i, 1"));
  // The printed IR parses back to the same module.
  auto reparsed = parse_module(text, "x.kir");
  if (!reparsed) std::println(stderr, "  {}\n{}", reparsed.error(), text);
  REQUIRE(reparsed.has_value());
  CHECK(*reparsed == m);
}

TEST(front_ir_short_circuit_is_branches) {
  Module m = compile_ok("fun f(a: Boolean, b: Boolean): Boolean = a && b || !a");
  std::string text = print_module(m);
  CHECK(text.find("and.bool") == std::string::npos);
  CHECK(text.find("or.bool") == std::string::npos);
  CHECK(contains(text, "br %a"));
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
  std::string ir = print_module(without_std(compile_ok(src)));
  CHECK_EQ(count_of(ir, "switch %"), std::size_t{2});
  // The enum switches on the entry's ordinal; the char `when` has an `else`
  // (the switch default), so only the exhaustive enum `when` traps.
  CHECK(contains(ir, "field.load.i32"));
  CHECK_EQ(count_of(ir, "trap \"unreachable: 'when' matched no branch\""), std::size_t{1});
  // No compare chain is left for either subject.
  CHECK_EQ(count_of(ir, "eq.i32"), std::size_t{0});
  CHECK_EQ(count_of(ir, "eq.ref"), std::size_t{0});
}

TEST(front_ir_when_quiet_when_not_constant) {
  // Ranges, `is` tests and string subjects have no constant keys: they keep
  // the compare chain (and a statement `when` without `else` has no trap).
  std::string ranges = print_module(without_std(compile_ok(R"(
    fun f(n: Int): Int = when (n) {
      in 0..10 -> 1
      in 11..20 -> 2
      else -> 3
    }
  )")));
  CHECK(ranges.find("switch ") == std::string::npos);
  std::string statements = print_module(without_std(compile_ok(R"(
    fun f(n: Int) {
      when (n) {
        1 -> println("one")
        2 -> println("two")
      }
    }
  )")));
  CHECK(statements.find("trap ") == std::string::npos);
  // A `when` used as a value and exhaustive without `else` traps on the path
  // Sema proved dead (Boolean has no `switch` form).
  std::string exhaustive = print_module(without_std(compile_ok(
      "fun f(b: Boolean): Int = when (b) {\n  true -> 1\n  false -> 2\n}")));
  CHECK(contains(exhaustive, "trap \"unreachable: 'when' matched no branch\""));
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
