// Round-trip, parse-error and builder tests.

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "ir/builder.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/string_literal.h"
#include "ir/verifier.h"
#include "sink_modules.h"
#include "test.h"

using namespace kit;
using kit::test::kHeapSink;
using kit::test::kKitchenSink;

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

// docs/design/modules.md: `[module]package.Name::member` names; `[m]` and `::` keep
// classes, members and functions of different modules apart.
TEST(roundtrip_module_qualified_names) {
  constexpr std::string_view kSrc = R"(class [metrics-core]metrics.Counter
  field value: i32
  virtual get(): i32 = [metrics-core]metrics.Counter::get
end

class [other]metrics.Counter
  field value: i32
end

fun [metrics-core]metrics.Counter::get(%this: ref<[metrics-core]metrics.Counter>): i32
  regs %v: i32
entry:
  %v = field.load.i32 %this, [metrics-core]metrics.Counter::value
  ret %v
end

fun [metrics-core]metrics.Counter::init(): ref<[metrics-core]metrics.Counter>
  regs %c: ref<[metrics-core]metrics.Counter>
entry:
  %c = new [metrics-core]metrics.Counter !site 0
  ret %c
end

fun main(): i32
  regs %c: ref<[metrics-core]metrics.Counter>, %o: ref<[other]metrics.Counter>, %v: i32
entry:
  %c = call [metrics-core]metrics.Counter::init() !site 0
  %o = new [other]metrics.Counter !site 1
  %v = const.i32 5
  field.store.i32 %o, [other]metrics.Counter::value, %v
  %v = call.virt [metrics-core]metrics.Counter::get(%c) !site 2
  ret %v
end
)";
  check_round_trip(kSrc, "qualified");
  auto m = parse_module(kSrc);
  REQUIRE(m.has_value());
  CHECK(print_module(*m).find("!site") == std::string::npos);
  CHECK(verify(*m).empty());
  CHECK(m->find_class("[metrics-core]metrics.Counter") != nullptr);
  CHECK(m->find_class("[other]metrics.Counter") != nullptr);
  // The old '.' member separator (`P.x`) is no longer accepted: members are `Class::member`.
  auto old = parse_module("class P\n  field x: i32\nend\nfun f(%p: ref<P>): i32\n  regs %v: i32\nentry:\n"
                          "  %v = field.load.i32 %p, P.x\n  ret %v\nend\n");
  CHECK(!old.has_value());
}

TEST(roundtrip_kitchen_sink) {
  check_round_trip(kKitchenSink, "sink");
  auto m = parse_module(kKitchenSink);
  REQUIRE(m.has_value());
  CHECK(verify(*m).empty());
  const Function& f = m->functions[0];
  CHECK_EQ(f.num_params, 2);
  CHECK_EQ(f.regs.size(), std::size_t{8});
  CHECK_EQ(f.blocks.size(), std::size_t{2});
  CHECK_EQ(f.calls.size(), std::size_t{2});
  CHECK_EQ(f.calls[0].callee_index, 1u);
  CHECK_EQ(f.calls[1].callee_index, 2u);
  const Instr& site = f.blocks[0].instrs[15];
  CHECK(site.op == Op::I32ToI64);
  // Branch to a later label and to itself.
  const Instr& br = f.blocks[0].instrs.back();
  CHECK(br.op == Op::Br);
  CHECK_EQ(br.b, 1);
  CHECK_EQ(br.c, 0);
}

// Every text spelling decodes to a base opcode plus modifier, and the
// instruction form prints the same spelling back.
TEST(opcode_spellings) {
  static constexpr std::string_view kNames[] = {
#define OPCODE(name)
#define SPELLING(base, text, family, type, shape, res, a, b, c) text,
#include "ir/ops.def"
#undef OPCODE
#undef SPELLING
  };
  CHECK(kNumOps < std::size_t{128});
  CHECK_EQ(sizeof(Instr), std::size_t{16});
  for (std::string_view name : kNames) {
    auto decoded = op_from_name(name);
    REQUIRE(decoded.has_value());
    Instr in{.op = decoded->op, .mod = static_cast<uint8_t>(decoded->mod)};
    CHECK(op_mod_valid(in.op, decoded->mod));
    CHECK_EQ(op_name(in), name);
  }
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
    double back = std::bit_cast<double>(m->functions[0].const_value(m->functions[0].blocks[0].instrs[0]));
    CHECK_EQ(std::bit_cast<uint64_t>(back), std::bit_cast<uint64_t>(d));
  }
  auto m = parse_module("fun f(): f64\n  regs %x: f64\nentry:\n  %x = const.f64 nan\n  ret %x\nend\n");
  REQUIRE(m.has_value());
  CHECK(std::isnan(std::bit_cast<double>(m->functions[0].const_value(m->functions[0].blocks[0].instrs[0]))));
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
  b.binary(Op::Le, c, i, n, TypeKind::I32);
  b.br(c, body, exit);
  b.at(body);
  b.binary(Op::Add, total, total, i, TypeKind::I32);
  b.binary_imm(Op::Add, i, i, 1, TypeKind::I32);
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

TEST(builder_calls) {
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
    b.ret(r);
    m.functions.push_back(b.finish());
  }
  REQUIRE(m.link().has_value());
  CHECK(verify(m).empty());
  std::string text = print_module(m);
  CHECK(text.find("%r = call id(%r)") != std::string::npos);
  check_round_trip(text, "built");

  Module bad = m;
  bad.functions[1].calls[0].callee = "nope";
  CHECK(!bad.link().has_value());
}

TEST(roundtrip_classes_and_heap_ops) {
  check_round_trip(kHeapSink, "heap");
  auto m = parse_module(kHeapSink);
  REQUIRE(m.has_value());
  auto errs = verify(*m);
  for (const auto& e : errs) std::println(stderr, "  {}", e);
  CHECK(errs.empty());
  REQUIRE(m->classes.size() == 2);
  CHECK_EQ(m->classes[0].name, std::string("Node"));
  CHECK_EQ(m->classes[0].fields.size(), std::size_t{7});
  CHECK(m->classes[0].fields[0].type == Type::ref_class("Node").with_nullable(true));
  CHECK(m->classes[0].fields[5].type == Type::u8());
  CHECK(m->classes[1].fields.empty());
  const Function& f = m->functions[0];
  // Literals are deduplicated; members too.
  CHECK_EQ(f.strings.size(), std::size_t{3});
  CHECK_EQ(f.strings[1], std::string("esc \"q\" \\ \t \n \x01 \x7f \xc3\xa9 \xe2\x9c\x93"));
  CHECK_EQ(f.members.size(), std::size_t{8});
  CHECK_EQ(f.members[0].cls, std::string("Node"));
  CHECK(f.members[0].field.empty());
  CHECK_EQ(f.members[0].class_index, 0u);
  CHECK_EQ(f.members[1].field, std::string("next"));
  CHECK_EQ(f.members[1].field_index, 0u);
  // Canonical form: classes first, escapes normalized.
  std::string text = print_module(*m);
  CHECK(text.starts_with("class Node\n  field next: ref<Node?>\n  field value: i32\n"));
  CHECK(text.find("class Empty\nend\n\nfun main(") != std::string::npos);
  CHECK(text.find(R"(%s = const.str "esc \"q\" \\ \t \n \x01 \x7f é ✓")") != std::string::npos);
  CHECK(text.find("regs %node: ref<Node>, %other: ref<Node?>, %s: ref<String>, %ints: ref<Array<i32>>") != std::string::npos);
  CHECK(text.find("%grid: ref<Array<Array<i32>>>, %any: ref?, %anys: ref<Array<ref?>>, %strs: ref<Array<String>>") != std::string::npos);
  CHECK(text.find("%maybe: ref<Node?>, %holes: ref<Array<Node?>?>, %rows: ref<Array<Array<i32>?>>, %ns: ref<String?>") !=
        std::string::npos);
  CHECK(text.find("  %node = new Node\n") != std::string::npos);
  CHECK(text.find("  %holes = array.new.ref %n\n") != std::string::npos);
  CHECK(text.find("  %node = nonnull %maybe\n") != std::string::npos);
}

TEST(types_parse_and_print) {
  for (std::string_view s : {"i32", "i64", "f64", "bool", "u8", "i8", "i16", "u16", "u32", "u64", "char", "ref", "ref?", "void", "ref<Node>", "ref<Node?>",
                             "ref<String>", "ref<String?>", "ref<Array<i32>>", "ref<Array<i32>?>", "ref<Array<u8>>",
                             "ref<Array<Array<Node>>>", "ref<Array<Node?>>", "ref<Array<Node?>?>", "ref<Array<Array<i32>?>>", "ref<Array<ref>>",
                             "ref<Array<ref?>>", "ref<Array<String>>"}) {
    auto t = parse_type(s);
    REQUIRE(t.has_value());
    CHECK_EQ(to_string(*t), std::string(s));
  }
  for (std::string_view s : {"ref<i32>", "ref<ref>", "ref<ref?>", "ref<Array<void>>", "ref<>", "ref<Node", "ref<Array<Node>",
                             "ref<i32[]>", "ref<Node[]>", "ref<Array>", "ref<Array<i32,i32>>",
                             "int", "ref<Array<i32?>>", "ref<Node?" "?>", "ref<?>", "i32?"})
    CHECK(!parse_type(s).has_value());
  // Interned and nominal: equal spellings give equal types.
  CHECK(*parse_type("ref<Array<Node>>") == Type::ref_array(Type::ref_class("Node")));
  CHECK(Type::ref_array(Type::ref_class("Node")).element() == Type::ref_class("Node"));
  CHECK(Type::ref_class("String") == Type::ref_string());
  CHECK(Type::ref_class("A") != Type::ref_class("B"));
  CHECK(Type::ref() != Type::ref_class("A"));
  CHECK(Type::ref_string().is_string() && !Type::ref_string().is_class());
  // Nullability: the C++ constructors and the text both default to non-null.
  CHECK(!Type::ref_class("Node").nullable && to_string(Type::ref_class("Node")) == "ref<Node>");
  CHECK(*parse_type("ref<Node?>") == Type::ref_class("Node").with_nullable(true));
  CHECK(*parse_type("ref?") == Type::ref() && *parse_type("ref") == Type::ref().non_null());
  CHECK(!Type::i32().nullable && Type::i32().or_null() == Type::i32());
  CHECK(*parse_type("ref<Array<Node?>>") != *parse_type("ref<Array<Node>>"));
  CHECK(parse_type("ref<Array<Node?>?>")->element() == Type::ref_class("Node").with_nullable(true));
  CHECK(parse_type("ref<Array<Array<i32>?>>")->element() == Type::ref_array(Type::i32()).with_nullable(true));
  // Exact identity. Only the outermost `?` strips; nested nullability stays.
  CHECK(parse_type("ref<Array<Node?>?>")->non_null() == *parse_type("ref<Array<Node?>>"));
  CHECK(parse_type("ref<Array<Node?>?>")->non_null() != *parse_type("ref<Array<Node>>"));
  CHECK(parse_type("ref<Array<Array<i32>?>?>")->non_null() == *parse_type("ref<Array<Array<i32>?>>"));
  CHECK(Type::ref().non_null() == *parse_type("ref"));
  Type tparam = Type::param("T", 0);
  Type list_tq = Type::ref_class("List", std::vector{tparam.or_null()});
  auto as_string = list_tq.subst(std::vector{Type::ref_string()});
  auto as_string_q = list_tq.subst(std::vector{Type::ref_string().or_null()});
  REQUIRE(as_string.has_value() && as_string_q.has_value());
  CHECK(*as_string == Type::ref_class("List", std::vector{Type::ref_string().or_null()}));
  CHECK(*as_string_q == *as_string);
  CHECK(*as_string != Type::ref_class("List", std::vector{Type::ref_string()}));
  // Assignability: non-null -> nullable only.
  CHECK(is_assignable(*parse_type("ref<Node>"), *parse_type("ref<Node?>")));
  CHECK(!is_assignable(*parse_type("ref<Node?>"), *parse_type("ref<Node>")));
  CHECK(!is_assignable(*parse_type("ref<Array<Node>>"), *parse_type("ref<Array<Node?>>")));  // elements are invariant
  CHECK(is_assignable(Type::i32(), Type::i32()) && !is_assignable(Type::i32(), Type::i64()));
}

TEST(parse_errors_heap) {
  struct Case {
    std::string_view src, expect;
  };
  const Case cases[] = {
      {"fun f()\n  regs %a: ref<Nope>\nentry:\n  ret\nend\n", "2:16: error: unknown class 'Nope'"},
      {"fun f()\n  regs %a: ref<Array<Nope>>\nentry:\n  ret\nend\n", "2:22: error: unknown class 'Nope'"},
      {"fun f()\n  regs %a: ref<i32>\nentry:\n  ret\nend\n", "'ref<i32>' is not a reference type"},
      {"fun f()\n  regs %a: ref<Array<i32>\nentry:\n  ret\nend\n", "expected '>'"},
      {"fun f()\n  regs %a: ref<Array<i32?>>\nentry:\n  ret\nend\n", "2:25: error: 'i32?': only reference types can be nullable"},
      {"fun f()\n  regs %a: ref<A?" "?>\nentry:\n  ret\nend\nclass A\nend\n", "2:18: error: duplicate '?'"},
      {"fun f()\n  regs %a: ref<ref?>\nentry:\n  ret\nend\n", "'ref<ref>' is not a reference type"},
      {"fun f()\n  regs %a: i32?\nentry:\n  ret\nend\n", "error: expected"},
      {"class void\nend\n", "1:7: error: 'void' is a reserved type name"},
      {"class i32\nend\n", "'i32' is a reserved type name"},
      {"class A\n  field x: i32\n  field x: i64\nend\n", "3:9: error: duplicate field 'x' in class 'A'"},
      {"class A\nend\nclass A\nend\n", "3:7: error: duplicate class 'A'"},
      {"class A\n  field x: void\nend\n", "fields cannot have type void"},
      {"class A\n  fun f()\nend\n", "expected 'field', 'virtual', 'override', 'iface', 'implement' or 'end'"},
      {"class A\n  field x: i32\n", "missing 'end' for class 'A'"},
      {"fun f()\n  regs %a: ref<A>\nentry:\n  %a = new B\n  ret\nend\nclass A\nend\n", "4:12: error: unknown class 'B'"},
      {"fun f()\n  regs %a: ref<A>, %i: i32\nentry:\n  %i = field.load.i32 %a, A::y\n  ret\nend\nclass A\n  field x: i32\nend\n",
       "4:27: error: class 'A' has no field 'y'"},
      {"fun f()\n  regs %a: ref<A>, %i: i32\nentry:\n  %i = field.load.i32 %a, x\n  ret\nend\nclass A\nend\n",
       "expected Class::field, found 'x'"},
      {"fun f()\n  regs %s: ref<String>\nentry:\n  %s = const.str \"a\\qb\"\n  ret\nend\n",
       "4:20: error: unknown escape sequence '\\q'"},
      {"fun f()\n  regs %s: ref<String>\nentry:\n  %s = const.str \"\\x4\"\n  ret\nend\n",
       "\\x must be followed by two hex digits"},
      {"fun f()\n  regs %s: ref<String>\nentry:\n  %s = const.str \"\\xff\"\n  ret\nend\n",
       "string literal is not valid UTF-8"},
      {"fun f()\n  regs %s: ref<String>\nentry:\n  %s = const.str \"abc\n  ret\nend\n",
       "4:18: error: unterminated string literal"},
      {"fun f()\n  regs %s: ref<String>\nentry:\n  %s = const.str abc\n  ret\nend\n", "expected string literal"},
      {"fun f()\n  regs %i: i32\nentry:\n  %i = print.i32 %i\n  ret\nend\n", "'print.i32' does not produce a value"},
  };
  for (const Case& c : cases) {
    std::string err = parse_error(c.src);
    if (err.find(c.expect) == std::string::npos) {
      std::println(stderr, "  expected error containing: {}\n  got: {}", c.expect, err);
      CHECK(false);
    }
  }
}

TEST(utf8_validation_and_escapes) {
  CHECK(is_valid_utf8(""));
  CHECK(is_valid_utf8("plain ascii"));
  CHECK(is_valid_utf8("\xc3\xa9\xe2\x9c\x93\xf0\x9f\x98\x80"));
  CHECK(!is_valid_utf8("\xc3"));              // truncated
  CHECK(!is_valid_utf8("\xc0\xaf"));          // overlong
  CHECK(!is_valid_utf8("\xe0\x80\xaf"));      // overlong
  CHECK(!is_valid_utf8("\xed\xa0\x80"));      // surrogate
  CHECK(!is_valid_utf8("\xf4\x90\x80\x80"));  // > U+10FFFF
  CHECK(!is_valid_utf8("\xff"));
  auto d = decode_string_literal(R"(a\x41\x00\n\t\"\\)");
  REQUIRE(d.has_value());
  CHECK_EQ(*d, std::string("aA\0\n\t\"\\", 7));
  CHECK_EQ(encode_string_literal(*d), std::string(R"("aA\x00\n\t\"\\")"));
}

TEST(builder_heap_ops_match_parser) {
  constexpr std::string_view kSrc = R"(class Pair
  field first: ref<Pair?>
  field n: i32
end

fun make(%n: i32): ref<Pair>
  regs %p: ref<Pair>, %a: ref<Array<u8>?>, %s: ref<String?>, %q: ref<Pair?>
entry:
  %p = new Pair
  field.store.i32 %p, Pair::n, %n
  field.store.ref %p, Pair::first, %p
  %n = field.load.i32 %p, Pair::n
  %a = array.new.u8 %n
  array.store.u8 %a, 0, %n
  %n = array.load.u8 %a, 0
  %s = const.str "hi\n"
  %n = string.len %s
  print.str %s
  %q = const.null
  %p = nonnull %q
  ret %p
end
)";
  Module built;
  built.classes.push_back({"Pair", {{"first", Type::ref_class("Pair").with_nullable(true)}, {"n", Type::i32()}}});
  FunctionBuilder b("make", Type::ref_class("Pair"));
  Reg n = b.param("n", Type::i32());
  Reg p = b.reg("p", Type::ref_class("Pair"));
  Reg a = b.reg("a", Type::ref_array(Type::u8()).with_nullable(true));
  Reg s = b.reg("s", Type::ref_string().with_nullable(true));
  Reg q = b.reg("q", Type::ref_class("Pair").with_nullable(true));
  b.at(b.block("entry"));
  b.new_object(p, "Pair");
  b.field_store(Op::FieldStore, p, "Pair", "n", n, TypeKind::I32);
  b.field_store(Op::FieldStore, p, "Pair", "first", p, TypeKind::Ref);
  b.field_load(Op::FieldLoad, n, p, "Pair", "n", TypeKind::I32);
  b.unary(Op::ArrayNew, a, n, TypeKind::U8);
  b.array_store_imm(Op::ArrayStore, a, 0, n, TypeKind::U8);
  b.binary_imm(Op::ArrayLoad, n, a, 0, TypeKind::U8);
  b.const_str(s, "hi\n");
  b.unary(Op::StringLen, n, s);
  b.effect(Op::Print, s, TypeKind::Ref);
  b.const_null(q);
  b.unary(Op::NonNull, p, q);
  b.ret(p);
  built.functions.push_back(b.finish());
  REQUIRE(built.link().has_value());
  CHECK(verify(built).empty());
  auto parsed = parse_module(kSrc);
  REQUIRE(parsed.has_value());
  CHECK(built == *parsed);
  CHECK_EQ(print_module(built), std::string(kSrc));

  Module bad = built;
  bad.functions[0].members[1].field = "nope";
  auto r = bad.link();
  REQUIRE(!r.has_value());
  CHECK(r.error().find("class 'Pair' has no field 'nope'") != std::string::npos);
  bad = built;
  bad.functions[0].members[0].cls = "Nope";
  CHECK(!bad.link().has_value());
}

TEST(parse_rejects_bracket_array_types) {
  CHECK(!parse_module("fun f(%a: ref<i32[]>)\nentry:\n  ret\nend\n", "t.kir").has_value());
}

TEST(trap_parse_print_and_builder) {
  constexpr std::string_view kSrc = R"(fun fail_with(%c: bool): i32
  regs %x: i32, %s: ref<String>
entry:
  br %c, ok, boom
ok:
  %s = const.str "shared"
  %x = const.i32 42
  ret %x
boom:
  trap "esc \"q\" \\ \t \n \x01 \x7f é ✓"
end

fun shared_lit()
  regs %s: ref<String>
entry:
  %s = const.str "shared"
  trap "shared"
end
)";
  auto m = parse_module(kSrc, "t.kir");
  REQUIRE(m.has_value());
  CHECK_EQ(print_module(*m), std::string(kSrc));
  // Trap shares Function::strings deduplication with const.str.
  CHECK_EQ(m->functions[1].strings.size(), std::size_t{1});
  CHECK_EQ(m->functions[1].strings[0], std::string("shared"));

  // Round-trip canonical printed form and compare with FunctionBuilder::trap.
  auto reparsed = parse_module(print_module(*m), "t.kir");
  REQUIRE(reparsed.has_value());
  CHECK(*reparsed == *m);

  FunctionBuilder fb("fail_with", Type::i32());
  Reg c = fb.param("c", Type::bool_());
  Reg x = fb.reg("x", Type::i32());
  Reg s = fb.reg("s", Type::ref_string());
  BlockId entry = fb.block("entry");
  BlockId ok = fb.block("ok");
  BlockId boom = fb.block("boom");
  fb.at(entry);
  fb.br(c, ok, boom);
  fb.at(ok);
  fb.const_str(s, "shared");
  fb.const_i32(x, 42);
  fb.ret(x);
  fb.at(boom);
  fb.trap("esc \"q\" \\ \t \n \x01 \x7f \xc3\xa9 \xe2\x9c\x93");
  Module built;
  built.functions.push_back(fb.finish());
  CHECK(built.functions[0] == m->functions[0]);

  CHECK(parse_error("fun f()\n  regs %x: i32\nentry:\n  %x = trap \"boom\"\nend\n")
            .find("'trap' does not produce a value") != std::string::npos);
  CHECK(parse_error("fun f()\nentry:\n  trap 123\nend\n")
            .find("expected string literal") != std::string::npos);
  CHECK(parse_error("fun f()\nentry:\n  trap \"\\xff\"\nend\n")
            .find("string literal is not valid UTF-8") != std::string::npos);
}

TEST(instr_size_and_64bit_consts) {
  CHECK_EQ(sizeof(Instr), std::size_t{16});

  constexpr std::string_view kSrc = R"(fun f(%x: i64, %u: u64, %y: f64, %u32: u32): f64
  regs %a: i64, %b: u64, %c: f64, %d: bool, %e: u32
entry:
  %a = const.i64 5000000000000
  %a = add.i64 %a, 5000000000000
  %a = sub.i64 %a, -9000000000000
  %b = add.u64 %u, 18446744073709551615
  %d = eq.u64 %b, 18446744073709551615
  %c = const.f64 3.5
  %c = mul.f64 %y, 3.5
  %d = lt.f64 %c, 1e+100
  %e = add.u32 %u32, 3000000000
  ret %c
end
)";
  check_round_trip(kSrc, "consts64");
  auto parsed = parse_module(kSrc);
  REQUIRE(parsed.has_value());
  CHECK_EQ(print_module(*parsed), std::string(kSrc));
  CHECK(verify(*parsed).empty());
  // 5000000000000, -9000000000000, 18446744073709551615, 3.5, 1e100 are deduplicated into 5 slots.
  CHECK_EQ(parsed->functions[0].consts.size(), std::size_t{5});

  FunctionBuilder b("f", Type::f64());
  Reg x = b.param("x", Type::i64());
  (void)x;
  Reg u = b.param("u", Type::u64());
  Reg y = b.param("y", Type::f64());
  Reg u32 = b.param("u32", Type::u32());
  Reg a = b.reg("a", Type::i64());
  Reg bu = b.reg("b", Type::u64());
  Reg c = b.reg("c", Type::f64());
  Reg d = b.reg("d", Type::bool_());
  Reg e = b.reg("e", Type::u32());
  b.at(b.block("entry"));
  b.const_i64(a, 5000000000000LL);
  b.binary_imm(Op::Add, a, a, 5000000000000LL, TypeKind::I64);
  b.binary_imm(Op::Sub, a, a, -9000000000000LL, TypeKind::I64);
  b.binary_imm(Op::Add, bu, u, static_cast<int64_t>(UINT64_MAX), TypeKind::U64);
  b.binary_imm(Op::Eq, d, bu, static_cast<int64_t>(UINT64_MAX), TypeKind::U64);
  b.const_f64(c, 3.5);
  b.binary_imm_f64(Op::Mul, c, y, 3.5, TypeKind::F64);
  b.binary_imm_f64(Op::Lt, d, c, 1e100, TypeKind::F64);
  b.binary_imm(Op::Add, e, u32, 3000000000LL, TypeKind::U32);
  b.ret(c);
  Module built;
  built.functions.push_back(b.finish());
  REQUIRE(built.link().has_value());
  CHECK(verify(built).empty());
  CHECK(built == *parsed);
  CHECK_EQ(print_module(built), std::string(kSrc));

  // Legacy `!site N` is parsed and ignored; malformed `!site` is still rejected.
  auto legacy = parse_module("fun g(): i32\n  regs %r: i32\nentry:\n  %r = const.i32 7 !site 42\n  ret %r !site 99\nend\n");
  REQUIRE(legacy.has_value());
  CHECK_EQ(print_module(*legacy),
           std::string("fun g(): i32\n  regs %r: i32\nentry:\n  %r = const.i32 7\n  ret %r\nend\n"));
  CHECK(!parse_module("fun g()\nentry:\n  ret !site 4294967295\nend\n").has_value());
  CHECK(!parse_module("fun g()\nentry:\n  ret !site nope\nend\n").has_value());
}

TEST(roundtrip_switch_and_builder) {
  constexpr std::string_view kSrc = R"(fun sw_dense(%x: i32): i32
  regs %r: i32
entry:
  switch %x, def, [-1 -> neg, 0 -> b0, 1 -> b1, 2 -> b2, 3 -> b3]
neg:
  %r = const.i32 10
  ret %r
b0:
  %r = const.i32 20
  ret %r
b1:
  %r = const.i32 30
  ret %r
b2:
  %r = const.i32 40
  ret %r
b3:
  %r = const.i32 50
  ret %r
def:
  %r = const.i32 -1
  ret %r
end

fun sw_sparse(%x: i32): i32
  regs %r: i32
entry:
  switch %x, def, [-2147483648 -> lo, 1000 -> mid, 2147483647 -> hi]
lo:
  %r = const.i32 1
  ret %r
mid:
  %r = const.i32 2
  ret %r
hi:
  %r = const.i32 3
  ret %r
def:
  %r = const.i32 0
  ret %r
end

fun sw_empty(%x: i32): i32
  regs %r: i32
entry:
  switch %x, def, []
def:
  %r = const.i32 99
  ret %r
end
)";
  check_round_trip(kSrc, "switch");
  auto parsed = parse_module(kSrc);
  REQUIRE(parsed.has_value());
  CHECK_EQ(print_module(*parsed), std::string(kSrc));

  Module built;
  {
    FunctionBuilder b("sw_dense", Type::i32());
    Reg x = b.param("x", Type::i32());
    Reg r = b.reg("r", Type::i32());
    BlockId entry = b.block("entry");
    BlockId neg = b.block("neg");
    BlockId b0 = b.block("b0");
    BlockId b1 = b.block("b1");
    BlockId b2 = b.block("b2");
    BlockId b3 = b.block("b3");
    BlockId def = b.block("def");
    b.at(entry);
    b.switch_(x, def, {{-1, neg}, {0, b0}, {1, b1}, {2, b2}, {3, b3}});
    b.at(neg); b.const_i32(r, 10); b.ret(r);
    b.at(b0); b.const_i32(r, 20); b.ret(r);
    b.at(b1); b.const_i32(r, 30); b.ret(r);
    b.at(b2); b.const_i32(r, 40); b.ret(r);
    b.at(b3); b.const_i32(r, 50); b.ret(r);
    b.at(def); b.const_i32(r, -1); b.ret(r);
    built.functions.push_back(b.finish());
  }
  CHECK(built.functions[0] == parsed->functions[0]);

  // Parse errors.
  CHECK(parse_error("fun f(%x: i32)\n  regs %r: i32\nentry:\n  %r = switch %x, entry, []\nend\n")
            .find("does not produce a value") != std::string::npos);
  CHECK(parse_error("fun f(%x: i32)\nentry:\n  switch %x, missing, []\nend\n")
            .find("unknown block label 'missing'") != std::string::npos);
  CHECK(parse_error("fun f(%x: i32)\nentry:\n  switch %x, entry, [1 -> missing]\nend\n")
            .find("unknown block label 'missing'") != std::string::npos);
  CHECK(parse_error("fun f(%x: i32)\nentry:\n  switch %x, entry, [2147483648 -> entry]\nend\n")
            .find("out of range for i32") != std::string::npos);
}
