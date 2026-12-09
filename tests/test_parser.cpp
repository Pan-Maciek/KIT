// Round-trip, parse-error and builder tests.

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "ir/builder.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/verifier.h"
#include "test.h"

using namespace kit;

namespace {

constexpr std::string_view kSumTo = R"(
fun sum_to(%n: i32): i32
  regs %total: i32, %i: i32, %c: bool
entry:
  %total = const.i32 0
  %i = const.i32 0
  jmp loop
loop:
  %c = le.i32 %i, %n
  br %c, body, exit
body:
  %total = add.i32 %total, %i
  %i = add.i32 %i, 1
  jmp loop
exit:
  ret %total
end
)";

// Exercises every operand shape, immediates of each type, sites, comments,
// forward references to labels and functions, and void functions.
constexpr std::string_view kKitchenSink = R"(
; leading comment
fun main(%x: i32, %y: f64): i64   ; trailing comment
  regs %a: i64, %b: bool
  regs %d: f64, %r: ref, %n: i32
entry:
  %a = const.i64 -9223372036854775808
  %a = const.i64 9223372036854775807
  %d = const.f64 0.1
  %d = const.f64 -1e+300
  %d = const.f64 inf
  %d = const.f64 -inf
  %d = add.f64 %d, 2.5
  %d = mul.f64 %d, -0.0
  %b = const.bool true
  %b = xor.bool %b, false
  %r = const.null
  %b = eq.ref %r, %r
  %n = const.i32 -2147483648
  %n = shl.i32 %n, %x
  %d = neg.f64 %y
  %a = i32.to.i64 %x !site 7
  call helper(%x, %b) !site 42
  %a = call helper64()
  br %b, later, entry
later:
  %n = array.len %r
  array.store.i32 %r, -1, %n
  %n = array.load.i32 %r, %n
  ret %a
end

fun helper(%p: i32, %q: bool)
entry:
  ret
end

fun helper64(): i64
  regs %v: i64
entry:
  %v = mov %v
  ret %v
end
)";

std::string read_file(const std::filesystem::path& p) {
  std::ifstream f(p);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void check_round_trip(std::string_view src, std::string_view name) {
  auto m1 = parse_module(src, name);
  if (!m1) std::println(stderr, "  {}", m1.error());
  REQUIRE(m1.has_value());
  std::string text1 = print_module(*m1);
  auto m2 = parse_module(text1, name);
  if (!m2) std::println(stderr, "  {}\n{}", m2.error(), text1);
  REQUIRE(m2.has_value());
  CHECK(*m1 == *m2);
  CHECK_EQ(print_module(*m2), text1);
}

std::string parse_error(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  if (m) return "<parsed successfully>";
  return m.error();
}

}  // namespace

TEST(roundtrip_sum_to) {
  check_round_trip(kSumTo, "sum");
  auto m = parse_module(kSumTo);
  REQUIRE(m.has_value());
  // The canonical text is exactly the input (minus the leading newline).
  CHECK_EQ(print_module(*m), std::string(kSumTo.substr(1)));
}

TEST(roundtrip_kitchen_sink) {
  check_round_trip(kKitchenSink, "sink");
  auto m = parse_module(kKitchenSink);
  REQUIRE(m.has_value());
  CHECK(verify(*m).empty());
  const Function& f = m->functions[0];
  CHECK_EQ(f.num_params, 2);
  CHECK_EQ(f.regs.size(), std::size_t{7});
  CHECK_EQ(f.blocks.size(), std::size_t{2});
  CHECK_EQ(f.calls.size(), std::size_t{2});
  CHECK_EQ(f.calls[0].callee_index, 1u);
  CHECK_EQ(f.calls[1].callee_index, 2u);
  const Instr& site = f.blocks[0].instrs[15];
  CHECK(site.op == Op::I32ToI64);
  CHECK_EQ(site.site, 7u);
  // Branch to a later label and to itself.
  const Instr& br = f.blocks[0].instrs.back();
  CHECK(br.op == Op::Br);
  CHECK_EQ(br.b, 1);
  CHECK_EQ(br.c, 0);
}

TEST(roundtrip_examples) {
  int count = 0;
  for (const auto& e : std::filesystem::directory_iterator(KIT_EXAMPLES_DIR)) {
    if (e.path().extension() != ".kir") continue;
    ++count;
    std::string src = read_file(e.path());
    check_round_trip(src, e.path().filename().string());
    auto m = parse_module(src);
    REQUIRE(m.has_value());
    auto errs = verify(*m);
    for (const auto& err : errs) std::println(stderr, "  {}: {}", e.path().string(), err);
    CHECK(errs.empty());
  }
  CHECK(count >= 5);
}

TEST(f64_literals_round_trip_exactly) {
  for (double d : {0.1, 1.0 / 3.0, 1e-308, 5e-324, 1e300, -0.0, 123456789.0, 2.0}) {
    std::string src = std::format("fun f(): f64\n  regs %x: f64\nentry:\n  %x = const.f64 {}\n  ret %x\nend\n",
                                  format_f64(d));
    auto m = parse_module(src);
    REQUIRE(m.has_value());
    double back = std::bit_cast<double>(m->functions[0].blocks[0].instrs[0].imm);
    CHECK_EQ(std::bit_cast<uint64_t>(back), std::bit_cast<uint64_t>(d));
  }
  auto m = parse_module("fun f(): f64\n  regs %x: f64\nentry:\n  %x = const.f64 nan\n  ret %x\nend\n");
  REQUIRE(m.has_value());
  CHECK(std::isnan(std::bit_cast<double>(m->functions[0].blocks[0].instrs[0].imm)));
  check_round_trip("fun f(): f64\n  regs %x: f64\nentry:\n  %x = const.f64 nan\n  ret %x\nend\n", "nan");
}

TEST(parse_errors_have_locations) {
  struct Case {
    std::string_view src, expect;
  };
  const Case cases[] = {
      {"fun f(): i32\nentry:\n  %x = const.i32 1\n  ret %x\nend\n", "t.kir:3:3: error: unknown register '%x'"},
      {"fun f()\nentry:\n  frob\nend\n", "t.kir:3:3: error: unknown opcode 'frob'"},
      {"fun f()\nentry:\n  jmp nowhere\nend\n", "t.kir:3:7: error: unknown block label 'nowhere'"},
      {"fun f()\nentry:\n  call g()\n  ret\nend\n", "t.kir:3:8: error: call to unknown function 'g'"},
      {"fun f()\n  regs %a: i32\nentry:\n  %a = const.i32 3000000000\n  ret\nend\n", "4:18: error: integer literal '3000000000' out of range for i32"},
      {"fun f()\n  regs %a: i32, %a: i64\nentry:\n  ret\nend\n", "2:17: error: duplicate register '%a'"},
      {"fun f()\nentry:\n  ret\nentry:\n  ret\nend\n", "4:1: error: duplicate block label 'entry'"},
      {"fun f()\nentry:\n  ret\n", "missing 'end'"},
      {"fun f()\n  regs %a: int\nentry:\n  ret\nend\n", "2:12: error: unknown type 'int'"},
      {"fun f()\n  regs %a: i32\nentry:\n  const.i32 1\n  ret\nend\n", "4:3: error: 'const.i32' needs a destination"},
      {"fun f()\n  regs %a: i32\nentry:\n  %a = jmp entry\nend\n", "4:3: error: 'jmp' does not produce a value"},
      {"fun f()\n  regs %a: i32\nentry:\n  %a = add.i32 %a\n  ret\nend\n", "4:18: error: expected ','"},
      {"fun f()\nentry:\n  ret $\nend\n", "3:7: error: unexpected character"},
      {"fun f()\nentry:\n  ret\nend\nfun f()\nentry:\n  ret\nend\n", "5:5: error: duplicate function 'f'"},
      {"fun f()\n  ret\nend\n", "2:3: error: expected block label"},
      {"fun f()\n  regs %b: bool\nentry:\n  %b = const.bool 1\n  ret\nend\n", "expected 'true' or 'false'"},
  };
  for (const Case& c : cases) {
    std::string err = parse_error(c.src);
    if (err.find(c.expect) == std::string::npos) {
      std::println(stderr, "  expected error containing: {}\n  got: {}", c.expect, err);
      CHECK(false);
    }
  }
}

TEST(builder_matches_parser) {
  FunctionBuilder b("sum_to", Type::i32());
  Reg n = b.param("n", Type::i32());
  Reg total = b.reg("total", Type::i32());
  Reg i = b.reg("i", Type::i32());
  Reg c = b.reg("c", Type::bool_());
  BlockId entry = b.block("entry"), loop = b.block("loop"), body = b.block("body"), exit = b.block("exit");
  b.at(entry);
  b.const_i32(total, 0);
  b.const_i32(i, 0);
  b.jmp(loop);
  b.at(loop);
  b.binary(Op::LeI32, c, i, n);
  b.br(c, body, exit);
  b.at(body);
  b.binary(Op::AddI32, total, total, i);
  b.binary_imm(Op::AddI32, i, i, 1);
  b.jmp(loop);
  b.at(exit);
  b.ret(total);

  Module built;
  built.functions.push_back(b.finish());
  REQUIRE(built.link().has_value());
  CHECK(verify(built).empty());

  auto parsed = parse_module(kSumTo);
  REQUIRE(parsed.has_value());
  CHECK(built == *parsed);
  CHECK_EQ(print_module(built), print_module(*parsed));
}

TEST(builder_calls_and_sites) {
  Module m;
  {
    FunctionBuilder b("id", Type::i64());
    Reg x = b.param("x", Type::i64());
    b.at(b.block("entry"));
    b.ret(x);
    m.functions.push_back(b.finish());
  }
  {
    FunctionBuilder b("main", Type::i64());
    Reg r = b.reg("r", Type::i64());
    b.at(b.block("entry"));
    b.const_i64(r, 5);
    b.call(r, "id", {r});
    b.last().site = 3;
    b.ret(r);
    m.functions.push_back(b.finish());
  }
  REQUIRE(m.link().has_value());
  CHECK(verify(m).empty());
  std::string text = print_module(m);
  CHECK(text.find("%r = call id(%r) !site 3") != std::string::npos);
  check_round_trip(text, "built");

  Module bad = m;
  bad.functions[1].calls[0].callee = "nope";
  CHECK(!bad.link().has_value());
}
