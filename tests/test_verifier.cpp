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

// --- classes, arrays, strings --------------------------------------------------

namespace {

constexpr std::string_view kClasses = R"(
class A
  field x: i32
  field u: u8
  field l: i64
  field next: ref<A>
  field s: ref<String>
end

class B
  field x: i32
end
)";

// One function `f` with the given registers and body, after kClasses.
std::string heap_fn(std::string_view regs, std::string_view body) {
  return std::format("{}\nfun f()\n  regs {}\nentry:\n{}  ret\nend\n", kClasses, regs, body);
}

}  // namespace

TEST(verify_accepts_heap_program) {
  CHECK_EQ(verify_errors(heap_fn("%a: ref<A>, %b: ref<A>, %i: i32, %n: ref<A>, %any: ref, %anys: ref<ref[]>",
                                 "  %a = new A\n"
                                 "  %n = const.null\n"
                                 "  field.store.ref %a, A.next, %n\n"
                                 "  %b = field.load.ref %a, A.next\n"
                                 "  %i = field.load.u8 %a, A.u\n"
                                 "  field.store.u8 %a, A.u, %i\n"
                                 "  %any = const.null\n"
                                 "  %anys = array.new.ref %i\n"
                                 "  array.store.ref %anys, 0, %any\n")),
           std::string());
}

TEST(verify_rejects_heap_type_mismatches) {
  struct Case {
    std::string regs, body, expect;
  };
  const Case cases[] = {
      // fields
      {"%a: ref<A>, %v: i64", "  %v = field.load.i32 %a, A.x\n", "destination %v has type i64, expected i32"},
      {"%a: ref<A>, %v: i32", "  %v = field.load.i32 %a, A.l\n",
       "field A.l has type i64, but 'field.load.i32' accesses i32"},
      {"%a: ref<A>, %v: i32", "  %v = field.load.i32 %a, A.u\n",
       "field A.u has type u8, but 'field.load.i32' accesses i32"},
      {"%b: ref<B>, %v: i32", "  %v = field.load.i32 %b, A.x\n", "object operand %b has type ref<B>, expected ref<A>"},
      {"%a: ref, %v: i32", "  %v = field.load.i32 %a, A.x\n", "object operand %a has type ref, expected ref<A>"},
      {"%a: ref<A>, %b: ref<B>", "  field.store.ref %a, A.next, %b\n", "value operand %b has type ref<B>, expected ref<A>"},
      {"%a: ref<A>, %s: ref<A>", "  field.store.ref %a, A.s, %s\n", "value operand %s has type ref<A>, expected ref<String>"},
      {"%a: ref<A>, %v: f64", "  field.store.i32 %a, A.x, %v\n", "value operand %v has type f64, expected i32"},
      {"%b: ref<B>", "  %b = new A\n", "destination %b has type ref<B>, expected ref<A>"},
      {"%a: ref", "  %a = new A\n", "destination %a has type ref, expected ref<A>"},
      // arrays
      {"%a: ref<i64[]>, %n: i32", "  %a = array.new.i32 %n\n",
       "array element has type i64, but 'array.new.i32' accesses i32"},
      {"%a: ref<A>, %n: i32", "  %a = array.new.ref %n\n", "destination %a has type ref<A>, expected an array type"},
      {"%a: ref<u8[]>, %n: f64", "  %a = array.new.u8 %n\n", "operand %n has type f64, expected i32"},
      {"%a: ref<A[]>, %b: ref<B>", "  %b = array.load.ref %a, 0\n", "destination %b has type ref<B>, expected ref<A>"},
      {"%a: ref<A[]>, %b: ref<B>", "  array.store.ref %a, 0, %b\n", "value operand %b has type ref<B>, expected ref<A>"},
      {"%a: ref<A[]>, %b: ref", "  array.store.ref %a, 0, %b\n", "value operand %b has type ref, expected ref<A>"},
      {"%a: ref<u8[]>, %v: i32", "  %v = array.load.i32 %a, 0\n",
       "array element has type u8, but 'array.load.i32' accesses i32"},
      {"%a: ref<i32[][]>, %v: i32", "  %v = array.load.i32 %a, 0\n",
       "array element has type ref<i32[]>, but 'array.load.i32' accesses i32"},
      {"%a: ref, %v: i32", "  %v = array.len %a\n", "operand %a has type ref, expected an array type"},
      {"%s: ref<String>, %v: i32", "  %v = array.len %s\n", "operand %s has type ref<String>, expected an array type"},
      {"%a: ref<i32[]>, %v: i32, %f: f64", "  %v = array.load.i32 %a, %f\n", "second operand %f has type f64, expected i32"},
      {"%a: ref<ref[]>, %b: ref<A>", "  %b = array.load.ref %a, 0\n", "destination %b has type ref<A>, expected ref"},
      // strings and print
      {"%a: ref<A>", "  %a = const.str \"x\"\n", "destination %a has type ref<A>, expected ref<String>"},
      {"%a: ref<A>, %v: i32", "  %v = string.len %a\n", "operand %a has type ref<A>, expected ref<String>"},
      {"%a: ref<A>", "  print.str %a\n", "operand %a has type ref<A>, expected ref<String>"},
      {"%v: i64", "  print.i32 %v\n", "operand %v has type i64, expected i32"},
      // ref assignability is exact
      {"%a: ref<A>, %b: ref<B>", "  %a = mov %b\n", "mov between different types (ref<A> <- ref<B>)"},
      {"%a: ref<A>, %r: ref", "  %r = mov %a\n", "mov between different types (ref <- ref<A>)"},
      {"%a: ref<i32[]>, %b: ref<i64[]>", "  %a = mov %b\n", "mov between different types (ref<i32[]> <- ref<i64[]>)"},
  };
  for (const Case& c : cases) expect_rejected(heap_fn(c.regs, c.body), c.expect);
}

TEST(verify_rejects_ref_mismatch_in_calls_and_returns) {
  expect_rejected(std::string(kClasses) + R"(
fun take(%a: ref<A>)
entry:
  ret
end

fun give(): ref<A>
  regs %b: ref<B>
entry:
  call take(%b)
  ret %b
end
)",
                  "argument 1 %b has type ref<B>, expected ref<A>");
  expect_rejected(std::string(kClasses) + R"(
fun give(): ref<A>
  regs %b: ref<B>
entry:
  ret %b
end
)",
                  "return value %b has type ref<B>, expected ref<A>");
  // eq.ref compares any two refs; const.null fits any ref.
  CHECK_EQ(verify_errors(std::string(kClasses) + R"(
fun same(%a: ref<A>, %b: ref<B>, %s: ref<String>, %r: ref): bool
  regs %c: bool, %arr: ref<i32[]>
entry:
  %arr = const.null
  %c = eq.ref %a, %b
  %c = ne.ref %s, %r
  %c = eq.ref %arr, %a
  ret %c
end
)"),
           std::string());
}

TEST(verify_rejects_bad_metadata_from_builder) {
  // Things the parser would refuse, built directly.
  Module m;
  m.classes.push_back({"String", {}});
  m.classes.push_back({"C", {{"x", Type::i32()}, {"x", Type::i32()}, {"v", Type::void_()}, {"o", Type::ref_class("Gone")}}});
  FunctionBuilder b("f", Type::u8());
  b.reg("r", Type::ref_array(Type::ref_class("Missing")));
  b.reg("u", Type::u8());
  Reg c = b.reg("c", Type::ref_class("C"));
  Reg i = b.reg("i", Type::i32());
  b.at(b.block("entry"));
  b.new_object(c, "C");
  b.field_load(Op::FieldLoadI32, i, c, "C", "x");
  b.ret();
  m.functions.push_back(b.finish());
  REQUIRE(m.link().has_value());
  m.functions[0].strings.push_back("\xff");
  std::string all;
  for (const auto& e : verify(m)) all += e + "\n";
  for (std::string_view needle :
       {"class 'String' must have fields (ref<u8[]>, i32)", "duplicate field field C.x", "field C.v has type void",
        "field C.o has type ref<Gone>, which names an unknown class", "return type cannot be u8",
        "register %r has type ref<Missing[]>, which names an unknown class", "register %u has type u8",
        "string literal is not valid UTF-8"}) {
    if (all.find(needle) == std::string::npos) {
      std::println(stderr, "  missing: {}\n  in: {}", needle, all);
      CHECK(false);
    }
  }
  // Unresolved member indices.
  Module m2;
  m2.classes.push_back({"C", {{"x", Type::i32()}}});
  FunctionBuilder b2("g", Type::void_());
  Reg c2 = b2.reg("c", Type::ref_class("C"));
  Reg i2 = b2.reg("i", Type::i32());
  b2.at(b2.block("entry"));
  b2.field_load(Op::FieldLoadI32, i2, c2, "C", "x");
  b2.ret();
  m2.functions.push_back(b2.finish());  // not linked
  std::string errs;
  for (const auto& e : verify(m2)) errs += e;
  CHECK(errs.find("unresolved class 'C'") != std::string::npos);
}
