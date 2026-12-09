// Verifier rejection tests: each program parses but must fail verification
// with a specific message.

#include "ir/builder.h"
#include "ir/parser.h"
#include "ir/verifier.h"
#include "test.h"

using namespace kit;

namespace {

// Parses `src` (must succeed) and returns the joined verifier errors.
std::string verify_errors(std::string_view src) {
  auto m = parse_module(src, "t.kir");
  if (!m) return "<parse error> " + m.error();
  std::string all;
  for (const auto& e : verify(*m)) all += e + "\n";
  return all;
}

void expect_rejected(std::string_view src, std::string_view needle) {
  std::string errs = verify_errors(src);
  if (errs.find(needle) == std::string::npos) {
    std::println(stderr, "  expected verifier error containing: {}\n  got: {}", needle,
                 errs.empty() ? "<no errors>" : errs);
    CHECK(false);
  }
}

}  // namespace

TEST(verify_accepts_valid) {
  CHECK_EQ(verify_errors(R"(
fun f(%a: i64): i64
entry:
  %a = add.i64 %a, 1
  ret %a
end
)"),
           std::string());
}

TEST(verify_rejects_operand_type_mismatch) {
  expect_rejected(R"(
fun f(%a: i64): i64
entry:
  %a = add.i32 %a, 1
  ret %a
end
)",
                  "function 'f', block 'entry', `%a = add.i32 %a, 1`: destination %a has type i64, expected i32");
}

TEST(verify_rejects_comparison_into_non_bool) {
  expect_rejected(R"(
fun f(%a: i32): i32
entry:
  %a = lt.i32 %a, 3
  ret %a
end
)",
                  "destination %a has type i32, expected bool");
}

TEST(verify_rejects_unterminated_block) {
  expect_rejected(R"(
fun f(%a: i32): i32
entry:
  %a = add.i32 %a, 1
end
)",
                  "block does not end in a terminator");
}

TEST(verify_rejects_terminator_mid_block) {
  expect_rejected(R"(
fun f(%a: i32): i32
entry:
  ret %a
  %a = add.i32 %a, 1
  ret %a
end
)",
                  "terminator in the middle of a block");
}

TEST(verify_rejects_empty_block) {
  expect_rejected(R"(
fun f()
entry:
other:
  ret
end
)",
                  "block 'entry': empty block");
}

TEST(verify_rejects_non_bool_branch) {
  expect_rejected(R"(
fun f(%a: i32)
entry:
  br %a, x, x
x:
  ret
end
)",
                  "branch condition %a has type i32, expected bool");
}

TEST(verify_rejects_call_arity) {
  expect_rejected(R"(
fun g(%x: i32, %y: i32): i32
entry:
  ret %x
end
fun f(%a: i32): i32
entry:
  %a = call g(%a)
  ret %a
end
)",
                  "'g' expects 2 argument(s), got 1");
}

TEST(verify_rejects_call_arg_type) {
  expect_rejected(R"(
fun g(%x: f64): i32
  regs %r: i32
entry:
  ret %r
end
fun f(%a: i32): i32
entry:
  %a = call g(%a)
  ret %a
end
)",
                  "argument 1 %a has type i32, expected f64");
}

TEST(verify_rejects_call_result_type) {
  expect_rejected(R"(
fun g(): i64
  regs %r: i64
entry:
  ret %r
end
fun f(%a: i32): i32
entry:
  %a = call g()
  ret %a
end
)",
                  "call result %a has type i32, expected i64");
  expect_rejected(R"(
fun g()
entry:
  ret
end
fun f(%a: i32): i32
entry:
  %a = call g()
  ret %a
end
)",
                  "'g' returns void");
}

TEST(verify_rejects_bad_returns) {
  expect_rejected(R"(
fun f(%a: i32): i64
entry:
  ret %a
end
)",
                  "return value %a has type i32, expected i64");
  expect_rejected(R"(
fun f(%a: i32)
entry:
  ret %a
end
)",
                  "void function cannot return a value");
  expect_rejected(R"(
fun f(%a: i32): i32
entry:
  ret
end
)",
                  "missing return value of type i32");
}

TEST(verify_rejects_mov_between_types) {
  expect_rejected(R"(
fun f(%a: i32, %b: f64)
entry:
  %a = mov %b
  ret
end
)",
                  "mov between different types (i32 <- f64)");
}

TEST(verify_rejects_conversion_operand) {
  expect_rejected(R"(
fun f(%a: i32): i64
  regs %w: i64
entry:
  %w = i64.to.f64 %a
  ret %w
end
)",
                  "destination %w has type i64, expected f64");
}

TEST(verify_rejects_bad_builder_ir) {
  // Things the parser cannot express but a buggy front end could.
  FunctionBuilder b("f", Type::void_());
  Reg x = b.reg("x", Type::i32());
  b.at(b.block("entry"));
  b.binary(Op::AddI32, x, x, 77);  // register out of range
  b.jmp(9);                        // block out of range
  Module m;
  m.functions.push_back(b.finish());
  m.functions.push_back(m.functions[0]);  // duplicate name
  m.functions[1].calls.push_back({"nope", kUnresolved, {}});
  m.functions[1].blocks[0].instrs.insert(m.functions[1].blocks[0].instrs.begin(),
                                         Instr{.op = Op::Call, .imm = 0});
  std::string all;
  for (const auto& e : verify(m)) all += e + "\n";
  CHECK(all.find("second operand register index 77 out of range") != std::string::npos);
  CHECK(all.find("target block index 9 out of range") != std::string::npos);
  CHECK(all.find("duplicate function 'f'") != std::string::npos);
  CHECK(all.find("unresolved call to 'nope'") != std::string::npos);
}
