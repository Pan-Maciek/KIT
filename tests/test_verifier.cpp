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
  b.binary(Op::Add, x, x, 77, TypeKind::I32);  // register out of range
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
  field next: ref<A?>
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
  CHECK_EQ(verify_errors(heap_fn("%a: ref<A>, %b: ref<A?>, %i: i32, %n: ref<A?>, %any: ref?, %anys: ref<Array<ref?>>",
                                 "  %a = new A\n"
                                 "  %n = const.null\n"
                                 "  field.store.ref %a, A::next, %n\n"
                                 "  %b = field.load.ref %a, A::next\n"
                                 "  %i = field.load.u8 %a, A::u\n"
                                 "  field.store.u8 %a, A::u, %i\n"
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
      {"%a: ref<A>, %v: i64", "  %v = field.load.i32 %a, A::x\n", "destination %v has type i64, expected i32"},
      {"%a: ref<A>, %v: i32", "  %v = field.load.i32 %a, A::l\n",
       "field A.l has type i64, but 'field.load.i32' accesses i32"},
      {"%a: ref<A>, %v: i32", "  %v = field.load.i32 %a, A::u\n",
       "field A.u has type u8, but 'field.load.i32' accesses i32"},
      {"%b: ref<B>, %v: i32", "  %v = field.load.i32 %b, A::x\n", "object operand %b has type ref<B>, expected ref<A?>"},
      {"%a: ref, %v: i32", "  %v = field.load.i32 %a, A::x\n", "object operand %a has type ref, expected ref<A?>"},
      {"%a: ref<A>, %b: ref<B>", "  field.store.ref %a, A::next, %b\n", "value operand %b has type ref<B>, expected ref<A?>"},
      {"%a: ref<A>, %s: ref<A>", "  field.store.ref %a, A::s, %s\n", "value operand %s has type ref<A>, expected ref<String>"},
      {"%a: ref<A>, %v: f64", "  field.store.i32 %a, A::x, %v\n", "value operand %v has type f64, expected i32"},
      {"%b: ref<B>", "  %b = new A\n", "destination %b has type ref<B>, expected ref<A>"},
      {"%a: ref", "  %a = new A\n", "destination %a has type ref, expected ref<A>"},
      // arrays
      {"%a: ref<Array<i64>>, %n: i32", "  %a = array.new.i32 %n\n",
       "array element has type i64, but 'array.new.i32' accesses i32"},
      {"%a: ref<A>, %n: i32", "  %a = array.new.ref %n\n", "destination %a has type ref<A>, expected an array type"},
      {"%a: ref<Array<u8>>, %n: f64", "  %a = array.new.u8 %n\n", "operand %n has type f64, expected i32"},
      {"%a: ref<Array<A>>, %b: ref<B>", "  %b = array.load.ref %a, 0\n", "destination %b has type ref<B>, expected ref<A>"},
      {"%a: ref<Array<A>>, %b: ref<B>", "  array.store.ref %a, 0, %b\n", "value operand %b has type ref<B>, expected ref<A>"},
      {"%a: ref<Array<A>>, %b: ref", "  array.store.ref %a, 0, %b\n", "value operand %b has type ref, expected ref<A>"},
      {"%a: ref<Array<u8>>, %v: i32", "  %v = array.load.i32 %a, 0\n",
       "array element has type u8, but 'array.load.i32' accesses i32"},
      {"%a: ref<Array<Array<i32>>>, %v: i32", "  %v = array.load.i32 %a, 0\n",
       "array element has type ref<Array<i32>>, but 'array.load.i32' accesses i32"},
      {"%a: ref, %v: i32", "  %v = array.len %a\n", "operand %a has type ref, expected an array type"},
      {"%s: ref<String>, %v: i32", "  %v = array.len %s\n", "operand %s has type ref<String>, expected an array type"},
      {"%a: ref<Array<i32>>, %v: i32, %f: f64", "  %v = array.load.i32 %a, %f\n", "second operand %f has type f64, expected i32"},
      {"%a: ref<Array<ref>>, %b: ref<A>", "  %b = array.load.ref %a, 0\n", "destination %b has type ref<A>, expected ref"},
      // strings and print
      {"%a: ref<A>", "  %a = const.str \"x\"\n", "destination %a has type ref<A>, expected ref<String>"},
      {"%a: ref<A>, %v: i32", "  %v = string.len %a\n", "operand %a has type ref<A>, expected ref<String?>"},
      {"%a: ref<A>", "  print.str %a\n", "operand %a has type ref<A>, expected ref<String?>"},
      {"%v: i64", "  print.i32 %v\n", "operand %v has type i64, expected i32"},
      // ref assignability is exact
      {"%a: ref<A>, %b: ref<B>", "  %a = mov %b\n", "mov between different types (ref<A> <- ref<B>)"},
      {"%a: ref<A>, %r: ref", "  %r = mov %a\n", "mov between different types (ref <- ref<A>)"},
      {"%a: ref<Array<i32>>, %b: ref<Array<i64>>", "  %a = mov %b\n", "mov between different types (ref<Array<i32>> <- ref<Array<i64>>)"},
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
  // eq.ref compares any two refs; const.null fits any nullable ref.
  CHECK_EQ(verify_errors(std::string(kClasses) + R"(
fun same(%a: ref<A>, %b: ref<B>, %s: ref<String>, %r: ref): bool
  regs %c: bool, %arr: ref<Array<i32>?>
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
  FunctionBuilder b("f", Type::void_());
  b.reg("r", Type::ref_array(Type::ref_class("Missing")));
  b.reg("u", Type::void_());
  Reg c = b.reg("c", Type::ref_class("C"));
  Reg i = b.reg("i", Type::i32());
  b.at(b.block("entry"));
  b.new_object(c, "C");
  b.field_load(Op::FieldLoad, i, c, "C", "x", TypeKind::I32);
  b.ret();
  m.functions.push_back(b.finish());
  REQUIRE(m.link().has_value());
  m.functions[0].strings.push_back("\xff");
  std::string all;
  for (const auto& e : verify(m)) all += e + "\n";
  for (std::string_view needle :
       {"class 'String' must have fields (ref<ImmutableArray<u8>>, i32)", "duplicate field field C.x", "field C.v has type void",
        "field C.o has type ref<Gone>, which names an unknown class",
        "register %r has type ref<Array<Missing>>, which names an unknown class", "register %u has type void",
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
  b2.field_load(Op::FieldLoad, i2, c2, "C", "x", TypeKind::I32);
  b2.ret();
  m2.functions.push_back(b2.finish());  // not linked
  std::string errs;
  for (const auto& e : verify(m2)) errs += e;
  CHECK(errs.find("unresolved class 'C'") != std::string::npos);
}

// --- nullability (docs/ir.md "Nullability") -------------------------------------

namespace {

constexpr std::string_view kNullClasses = R"(
class P
  field x: i32
  field next: ref<P?>
  field must: ref<P>
  vmethod get(): i32 = P.get
end

class Q extends P
  vmethod get(): i32 = P.get
end

fun P.get(%self: ref<P>): i32
  regs %x: i32
entry:
  %x = field.load.i32 %self, P::x
  ret %x
end

fun take(%p: ref<P>)
entry:
  ret
end

fun take_null(%p: ref<P?>)
entry:
  ret
end

fun make_null(): ref<P?>
  regs %n: ref<P?>
entry:
  %n = const.null
  ret %n
end
)";

// One function `f` after kNullClasses; with `ret`, it returns register %r of that type.
std::string null_fn(std::string_view regs, std::string_view body, std::string_view ret = "") {
  if (ret.empty()) return std::format("{}\nfun f()\n  regs {}\nentry:\n{}  ret\nend\n", kNullClasses, regs, body);
  return std::format("{}\nfun f(): {}\n  regs {}, %r: {}\nentry:\n{}  ret %r\nend\n", kNullClasses, ret, regs, ret,
                     body);
}

}  // namespace

TEST(verify_accepts_nullability) {
  CHECK_EQ(verify_errors(null_fn(
               "%p: ref<P>, %n: ref<P?>, %i: i32, %s: ref<String>, %ns: ref<String?>, %q: ref<Q>, %nq: ref<Q?>, "
               "%b: bool, %arr: ref<Array<P>>, %narr: ref<Array<P?>>, %oarr: ref<Array<P>?>, %any: ref?",
               "  %n = const.null\n"
               "  %p = new P !site 0\n"
               "  %n = mov %p\n"                      // non-null -> nullable
               "  %p = nonnull %n\n"                  // nullable -> non-null, checked
               "  %p = nonnull %p\n"                  // already non-null: allowed
               "  %i = field.load.i32 %n, P::x\n"      // a nullable object operand traps on null
               "  %n = field.load.ref %p, P::next\n"
               "  %p = field.load.ref %n, P::must\n"   // non-null field into a non-null register
               "  field.store.ref %p, P::next, %p\n"
               "  field.store.ref %p, P::must, %p\n"
               "  %s = const.str \"x\"\n"
               "  %ns = const.str \"y\"\n"
               "  %i = string.len %ns\n"
               "  call take(%p) !site 1\n"
               "  call take_null(%p) !site 2\n"
               "  call take_null(%n)\n"
               "  %i = call.virt P::get(%n) !site 3\n"  // a null receiver traps
               "  %nq = cast %n, ref<Q>\n"            // null passes through: result nullable
               "  %q = cast %p, ref<Q>\n"
               "  %nq = cast %p, ref<Q?>\n"
               "  %b = is.type %n, ref<Q>\n"
               "  %b = is.type %n, ref<Q?>\n"
               "  %arr = array.new.ref %i !site 4\n"
               "  %narr = array.new.ref %i\n"
               "  array.store.ref %arr, 0, %p\n"
               "  array.store.ref %narr, 0, %n\n"
               "  %p = array.load.ref %arr, 0\n"
               "  %n = array.load.ref %narr, 0\n"
               "  %oarr = mov %arr\n"                 // the array itself may become nullable
               "  %oarr = const.null\n"
               "  %any = const.null\n"
               "  %b = eq.ref %n, %any\n"
               "  %r = mov %p\n",
               "ref<P?>")),
           std::string());
}

TEST(verify_rejects_nullability_violations) {
  struct Case {
    std::string regs, body, expect;
  };
  const Case cases[] = {
      {"%p: ref<P>", "  %p = const.null\n", "const.null into non-null register %p of type ref<P>"},
      {"%r: ref", "  %r = const.null\n", "const.null into non-null register %r of type ref"},
      {"%s: ref<String>", "  %s = const.null\n", "const.null into non-null register %s of type ref<String>"},
      {"%a: ref<Array<i32>>", "  %a = const.null\n", "const.null into non-null register %a of type ref<Array<i32>>"},
      {"%p: ref<P>, %n: ref<P?>", "  %p = mov %n\n", "mov between different types (ref<P> <- ref<P?>)"},
      {"%n: ref<P?>", "  call take(%n)\n", "argument 1 %n has type ref<P?>, expected ref<P>"},
      {"%p: ref<P>, %n: ref<P?>", "  %p = field.load.ref %n, P::next\n",
       "destination %p has type ref<P>, expected ref<P?>"},
      {"%p: ref<P>, %n: ref<P?>", "  field.store.ref %p, P::must, %n\n",
       "value operand %n has type ref<P?>, expected ref<P>"},
      {"%a: ref<Array<P>>, %n: ref<P?>", "  array.store.ref %a, 0, %n\n",
       "value operand %n has type ref<P?>, expected ref<P>"},
      {"%a: ref<Array<P?>>, %p: ref<P>", "  %p = array.load.ref %a, 0\n",
       "destination %p has type ref<P>, expected ref<P?>"},
      // array element types are invariant, nullability included
      {"%a: ref<Array<P>>, %b: ref<Array<P?>>", "  %b = mov %a\n", "mov between different types (ref<Array<P?>> <- ref<Array<P>>)"},
      {"%a: ref<Array<P?>>, %b: ref<Array<P>>", "  %b = mov %a\n", "mov between different types (ref<Array<P>> <- ref<Array<P?>>)"},
      {"%n: ref<P?>, %q: ref<Q>", "  %q = nonnull %n\n", "destination %q has type ref<Q>, expected ref<P>"},
      {"%n: ref<P?>, %i: i32", "  %i = nonnull %n\n", "destination %i has type i32, expected a ref type"},
      {"%n: ref<P?>, %q: ref<Q>", "  %q = cast %n, ref<Q>\n", "destination %q has type ref<Q>, expected ref<Q?>"},
      {"%p: ref<P>, %q: ref<Q>", "  %q = cast %p, ref<Q?>\n", "destination %q has type ref<Q>, expected ref<Q?>"},
      {"%p: ref<P>", "  %p = call make_null()\n", "call result %p has type ref<P>, expected ref<P?>"},
  };
  for (const Case& c : cases) expect_rejected(null_fn(c.regs, c.body), c.expect);
  expect_rejected(null_fn("%n: ref<P?>", "  %n = const.null\n  %r = mov %n\n", "ref<P>"),
                  "mov between different types (ref<P> <- ref<P?>)");
  expect_rejected(std::string(kNullClasses) + "fun g(%n: ref<P?>): ref<P>\nentry:\n  ret %n\nend\n",
                  "return value %n has type ref<P?>, expected ref<P>");
  // A non-null return type also rules out returning const.null's register.
  expect_rejected(null_fn("%i: i32", "  %r = const.null\n", "ref<P>"),
                  "const.null into non-null register %r of type ref<P>");
}

// --- definite assignment and `default` ----------------------------------------

TEST(verify_definite_assignment) {
  // A non-null register read on some path before its first write.
  expect_rejected(R"(
class P
  field x: i32
end
fun f(%c: bool): ref<P>
  regs %p: ref<P>
entry:
  br %c, make, done
make:
  %p = new P
  jmp done
done:
  ret %p
end
)",
                  "function 'f', block 'done', `ret %p`: register %p may be read before it is written");
  // Written on every path (and through a loop): fine. Parameters count as written.
  CHECK_EQ(verify_errors(R"(
class P
  field x: i32
end
fun f(%c: bool, %q: ref<P>): ref<P>
  regs %p: ref<P>, %i: i32, %b: bool
entry:
  br %c, make, other
make:
  %p = new P
  jmp loop
other:
  %p = mov %q
  jmp loop
loop:
  %b = lt.i32 %i, 10
  br %b, body, done
body:
  %i = add.i32 %i, 1
  field.store.i32 %p, P::x, %i
  jmp loop
done:
  ret %p
end
)"),
           std::string());
  // Primitives and nullable refs start zeroed and may be read unwritten;
  // unreachable blocks are not checked.
  CHECK_EQ(verify_errors(R"(
class P
  field x: i32
end
fun f(): i32
  regs %i: i32, %n: ref<P?>, %p: ref<P>, %b: bool
entry:
  %b = eq.ref %n, %n
  ret %i
dead:
  %i = field.load.i32 %p, P::x
  ret %i
end
)"),
           std::string());
  // A loop-carried read: the back edge does not make it assigned.
  expect_rejected(R"(
class P
  field x: i32
end
fun f(%c: bool)
  regs %p: ref<P>, %v: i32
entry:
  jmp loop
loop:
  br %c, use, init
use:
  %v = field.load.i32 %p, P::x
  jmp loop
init:
  %p = new P
  jmp loop
end
)",
                  "register %p may be read before it is written");
}

TEST(verify_default) {
  CHECK_EQ(verify_errors(R"(
class P
  field x: i32
end
fun f(): ref<P>
  regs %i: i32, %d: f64, %b: bool, %n: ref<P?>, %p: ref<P>, %a: ref<Array<i32>>
entry:
  %i = default
  %d = default
  %b = default
  %n = default
  %a = default
  %p = default
  ret %p
end
)"),
           std::string());
}

// docs/ir.md "Integer types": only widening is implicit.
TEST(verify_integer_types) {
  auto errors = [](std::string_view regs, std::string_view body) {
    std::string src = std::format("fun f()\n  regs {}\nentry:\n{}  ret\nend\n", regs, body);
    auto m = parse_module(src, "t.kir");
    REQUIRE(m.has_value());
    std::string all;
    for (const auto& e : verify(*m)) all += e + "\n";
    return all;
  };
  CHECK_EQ(errors("%c: char, %i: i32, %u: u32, %b: u8, %s: i16",
                  "  %i = mov %c\n  %u = mov %c\n  %s = mov %b\n  %i = add.i32 %c, %b\n"), "");
  CHECK(errors("%c: char, %i: i32", "  %c = mov %i\n").find("mov between different types") != std::string::npos);
  CHECK(errors("%i: i32, %u: u32", "  %i = mov %u\n").find("mov between different types") != std::string::npos);
  CHECK(errors("%c: char", "  %c = const.i32 1\n").find("expected i32") != std::string::npos);
  CHECK(errors("%b: i8, %u: u8", "  %b = mov %u\n").find("mov between different types") != std::string::npos);
  CHECK(errors("%a: ref<Array<char>>, %i: i32", "  %a = array.new.i32 %i\n  array.store.i32 %a, 0, %i\n")
            .find("expected char") != std::string::npos);
  CHECK(errors("%a: ref<Array<i8>>, %b: u8", "  %a = array.new.i8 %b\n  %b = array.load.i8 %a, 0\n")
            .find("expected i8") != std::string::npos);
  CHECK(errors("%a: ref<Array<i8>>, %i: i32", "  %a = array.new.u8 %i\n").find("'array.new.u8' accesses u8") != std::string::npos);
}

TEST(verify_array_kinds) {
  CHECK_EQ(verify_errors(R"(
class Any
end

fun f(%a: ref<Array<i32>>, %b: ref<ImmutableArray<i32>>, %c: ref<ReadOnlyArray<i32>>): i32
  regs %r: ref<ReadOnlyArray<i32>>, %s: ref<ImmutableArray<i32>>, %o: ref<Any>, %x: i32
entry:
  %r = mov %a
  %r = mov %b
  %r = mov %c
  %s = array.freeze %a
  %o = mov %c
  %r = cast %o, ref<ReadOnlyArray<i32>>
  %x = array.len %c
  %x = array.load.i32 %b, 0
  %x = array.load.i32 %c, 0
  ret %x
end
)"),
           std::string());
  auto reject = [](std::string_view line, std::string_view needle) {
    expect_rejected(std::format(R"(
fun f(%a: ref<Array<i32>>, %b: ref<ImmutableArray<i32>>, %c: ref<ReadOnlyArray<i32>>, %l: ref<ReadOnlyArray<i64>>): i32
  regs %x: i32
entry:
  %x = const.i32 0
  {}
  ret %x
end
)",
                                line),
                    needle);
  };
  reject("array.store.i32 %b, 0, %x", "array operand %b has type ref<ImmutableArray<i32>>, expected a mutable array");
  reject("array.store.i32 %c, 0, %x", "array operand %c has type ref<ReadOnlyArray<i32>>, expected a mutable array");
  reject("%b = array.new.i32 %x", "destination %b has type ref<ImmutableArray<i32>>, expected a mutable array");
  reject("%b = array.freeze %c", "operand %c has type ref<ReadOnlyArray<i32>>, expected a mutable array");
  reject("%c = array.freeze %b", "operand %b has type ref<ImmutableArray<i32>>, expected a mutable array");
  reject("%a = array.freeze %a", "destination %a has type ref<Array<i32>>, expected ref<ImmutableArray<i32>>");
  reject("%a = mov %b", "mov between different types (ref<Array<i32>> <- ref<ImmutableArray<i32>>)");
  reject("%b = mov %a", "mov between different types (ref<ImmutableArray<i32>> <- ref<Array<i32>>)");
  reject("%a = mov %c", "mov between different types (ref<Array<i32>> <- ref<ReadOnlyArray<i32>>)");
  reject("%c = mov %l", "mov between different types (ref<ReadOnlyArray<i32>> <- ref<ReadOnlyArray<i64>>)");
}

// --- Readonly fields ---

namespace {

constexpr std::string_view kReadonlyClasses = R"(
class A
  field x: i32 readonly
  field y: i32
end
class B extends A
end

fun A::__init_body(%this: ref<A>, %v: i32)
entry:
  field.store.i32 %this, A::x, %v
  ret
end

fun A::init(%v: i32): ref<A>
  regs %this: ref<A>
entry:
  %this = new A
  call A::__init_body(%this, %v)
  field.store.i32 %this, A::x, %v
  ret %this
end

fun B::__init_body(%this: ref<B>, %v: i32)
  regs %a: ref<A>
entry:
  call A::__init_body(%this, %v)
  ret
end

fun B::init(%v: i32): ref<B>
  regs %this: ref<B>
entry:
  %this = new B
  call A::__init_body(%this, %v)
  ret %this
end
)";

std::string with_readonly_classes(std::string_view extra) { return std::string(kReadonlyClasses) + std::string(extra); }

}  // namespace

TEST(verify_accepts_readonly_stores_in_constructors) {
  CHECK_EQ(verify_errors(with_readonly_classes(R"(
fun f(%a: ref<A>, %v: i32)
entry:
  field.store.i32 %a, A::y, %v
  ret
end
)")),
           std::string());
}

TEST(verify_rejects_readonly_store_outside_constructor) {
  expect_rejected(with_readonly_classes(R"(
fun f(%a: ref<A>, %v: i32)
entry:
  field.store.i32 %a, A::x, %v
  ret
end
)"),
                  "field A.x is readonly");
}

TEST(verify_rejects_readonly_store_to_another_object) {
  // A constructor may only write the object it constructs.
  expect_rejected(R"(
class A
  field x: i32 readonly
end
fun A::init(%other: ref<A>, %v: i32): ref<A>
  regs %this: ref<A>
entry:
  %this = new A
  field.store.i32 %other, A::x, %v
  ret %this
end
)",
                  "field A.x is readonly");
  expect_rejected(R"(
class A
  field x: i32 readonly
end
fun A::init(%other: ref<A>, %v: i32): ref<A>
  regs %this: ref<A>
entry:
  %this = new A
  %this = mov %other
  field.store.i32 %this, A::x, %v
  ret %this
end
)",
                  "field A.x is readonly");
  expect_rejected(R"(
class A
  field x: i32 readonly
end
fun A::__init_body(%this: ref<A>, %other: ref<A>, %v: i32)
entry:
  %this = mov %other
  field.store.i32 %this, A::x, %v
  ret
end
)",
                  "field A.x is readonly");
}

TEST(verify_rejects_init_body_call_after_construction) {
  expect_rejected(with_readonly_classes(R"(
fun f(%a: ref<A>, %v: i32)
entry:
  call A::__init_body(%a, %v)
  ret
end
)"),
                  "'A::__init_body' initializes readonly fields");
  // B declares no readonly field, but its initializer runs A's.
  expect_rejected(with_readonly_classes(R"(
fun f(%b: ref<B>, %v: i32)
entry:
  call B::__init_body(%b, %v)
  ret
end
)"),
                  "'B::__init_body' initializes readonly fields");
}

TEST(verify_trap) {
  // Valid trap terminator, including in a non-void function and with definite assignment.
  CHECK_EQ(verify_errors(R"(
fun f(%c: bool): ref<String>
  regs %s: ref<String>
entry:
  br %c, ok, fail
ok:
  %s = const.str "good"
  jmp done
fail:
  trap "bad path"
done:
  ret %s
end
)"),
           std::string());

  // Trap in the middle of a block is rejected.
  expect_rejected(R"(
fun f()
entry:
  trap "boom"
  ret
end
)",
                  "terminator in the middle of a block");

  // Trap with a destination register (constructed via IR structs) is rejected.
  {
    FunctionBuilder b("f", Type::void_());
    Reg x = b.reg("x", Type::i32());
    b.at(b.block("entry"));
    b.trap("boom");
    Module m;
    m.functions.push_back(b.finish());
    m.functions[0].blocks[0].instrs[0].dst = x;
    std::string all;
    for (const auto& e : verify(m)) all += e + "\n";
    CHECK(all.find("trap has no destination") != std::string::npos);
  }

  // Trap with an out-of-range string index is rejected.
  {
    FunctionBuilder b("f", Type::void_());
    b.at(b.block("entry"));
    b.trap("boom");
    Module m;
    m.functions.push_back(b.finish());
    m.functions[0].blocks[0].instrs[0].imm = 99;
    std::string all;
    for (const auto& e : verify(m)) all += e + "\n";
    CHECK(all.find("string literal index out of range") != std::string::npos);
  }

  // Trap with invalid UTF-8 string bytes is rejected.
  {
    FunctionBuilder b("f", Type::void_());
    b.at(b.block("entry"));
    b.trap("\xff");
    Module m;
    m.functions.push_back(b.finish());
    std::string all;
    for (const auto& e : verify(m)) all += e + "\n";
    CHECK(all.find("string literal is not valid UTF-8") != std::string::npos);
  }
}

TEST(verify_rejects_invalid_modifier) {
  auto make_bad = [](Instr bad_instr) {
    Module m;
    Function fn;
    fn.name = "f";
    fn.ret = Type::void_();
    fn.regs = {{"i", Type::i32()}};
    fn.blocks = {{"entry", {bad_instr, Instr{.op = Op::Ret}}}};
    m.functions.push_back(std::move(fn));
    std::string all;
    for (const auto& e : verify(m)) all += e + "\n";
    return all;
  };
  // A parameterized opcode needs one of its spellings as the modifier.
  CHECK(make_bad(Instr{.op = Op::Add, .dst = 0, .a = 0, .b = 0}).find("invalid opcode modifier") !=
        std::string::npos);
  // A one-off opcode does not take a modifier.
  CHECK(make_bad(Instr{.op = Op::ConstI32, .mod = static_cast<uint8_t>(TypeKind::I32), .dst = 0, .imm = 1})
            .find("invalid opcode modifier") != std::string::npos);
}

TEST(verify_rejects_corrupt_const_pool_index) {
  auto make_bad = [](Instr bad_instr, std::vector<int64_t> consts = {}) {
    Module m;
    Function fn;
    fn.name = "f";
    fn.ret = Type::void_();
    fn.regs = {{"i", Type::i64()}, {"u", Type::u64()}, {"d", Type::f64()}, {"b", Type::bool_()}};
    fn.consts = std::move(consts);
    Instr ret{.op = Op::Ret};
    fn.blocks = {{"entry", {bad_instr, ret}}};
    m.functions.push_back(std::move(fn));
    auto errs = verify(m);
    CHECK(!errs.empty());
    std::string all;
    for (const auto& e : errs) all += e + "\n";
    CHECK(all.find("constant pool index out of range") != std::string::npos);
  };
  make_bad(Instr{.op = Op::ConstI64, .dst = 0, .imm = 0});
  make_bad(Instr{.op = Op::ConstF64, .dst = 2, .imm = -1}, {0});
  make_bad(Instr{.op = Op::Add, .mod = static_cast<uint8_t>(TypeKind::I64), .flags = kImmB, .dst = 0, .a = 0, .imm = 1}, {42});
  make_bad(Instr{.op = Op::Add, .mod = static_cast<uint8_t>(TypeKind::U64), .flags = kImmB, .dst = 1, .a = 1, .imm = 0});
  make_bad(Instr{.op = Op::Lt, .mod = static_cast<uint8_t>(TypeKind::F64), .flags = kImmB, .dst = 3, .a = 2, .imm = 2}, {0});
}

TEST(verify_switch) {
  // Valid scrutinee types: i32, u32, char, i8, u8, i16, u16; empty cases; shared targets.
  for (std::string_view ty : {"i32", "u32", "char", "i8", "u8", "i16", "u16"}) {
    CHECK_EQ(verify_errors(std::format(R"(
fun f(%x: {}): i32
  regs %r: i32
entry:
  switch %x, def, [0 -> a, 1 -> a, -1 -> b]
a:
  %r = const.i32 1
  ret %r
b:
  %r = const.i32 2
  ret %r
def:
  %r = const.i32 3
  ret %r
end
)",
                                       ty)),
             std::string());
  }
  CHECK_EQ(verify_errors(R"(
fun f(%x: i32)
entry:
  switch %x, done, []
done:
  ret
end
)"),
           std::string());

  // Duplicate case keys rejected.
  expect_rejected(R"(
fun f(%x: i32)
entry:
  switch %x, done, [5 -> done, 5 -> done]
done:
  ret
end
)",
                  "duplicate switch case key 5");

  // Invalid scrutinee types rejected.
  expect_rejected(R"(
fun f(%x: f64)
entry:
  switch %x, done, [0 -> done]
done:
  ret
end
)",
                  "switch scrutinee %x has type f64");
  expect_rejected(R"(
class Any
end
fun f(%x: ref<Any>)
entry:
  switch %x, done, [0 -> done]
done:
  ret
end
)",
                  "switch scrutinee %x has type ref<Any>");
  expect_rejected(R"(
fun f(%x: bool)
entry:
  switch %x, done, [0 -> done]
done:
  ret
end
)",
                  "switch scrutinee %x has type bool");
  expect_rejected(R"(
fun f<T>(%x: T)
entry:
  switch %x, done, [0 -> done]
done:
  ret
end
)",
                  "switch scrutinee %x has type T");

  // Definite assignment through switch targets.
  expect_rejected(R"(
class Any
end
fun f(%x: i32, %obj: ref<Any>): ref<Any>
  regs %r: ref<Any>
entry:
  switch %x, def, [0 -> b0]
b0:
  %r = mov %obj
  jmp join
def:
  jmp join
join:
  ret %r
end
)",
                  "may be read before it is written");

  // Structural checks on raw Module: dst != kNoReg, out-of-range switch index, out-of-range block.
  {
    FunctionBuilder b("f", Type::void_());
    Reg x = b.param("x", Type::i32());
    BlockId entry = b.block("entry");
    b.at(entry);
    b.switch_(x, entry, {{0, entry}});
    Module m;
    m.functions.push_back(b.finish());
    CHECK(verify(m).empty());

    Module bad_dst = m;
    bad_dst.functions[0].blocks[0].instrs[0].dst = x;
    CHECK(!verify(bad_dst).empty());

    Module bad_def = m;
    bad_def.functions[0].switches[0].default_block = 99;
    CHECK(!verify(bad_def).empty());

    Module bad_case = m;
    bad_case.functions[0].switches[0].cases[0].target = 99;
    CHECK(!verify(bad_case).empty());

    Module bad_idx = m;
    bad_idx.functions[0].blocks[0].instrs[0].imm = 99;
    CHECK(!verify(bad_idx).empty());
  }
}
