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
  regs %d: f64, %r: ref, %n: i32, %arr: ref<i32[]>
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
  %n = array.len %arr
  array.store.i32 %arr, -1, %n
  %n = array.load.i32 %arr, %n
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
  CHECK_EQ(f.regs.size(), std::size_t{8});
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

namespace {

// Classes (declared before and after use) and every heap opcode.
constexpr std::string_view kHeapSink = R"(
fun main(%n: i32): i32
  regs %node: ref<Node>, %other: ref<Node>, %s: ref<String>, %ints: ref<i32[]>, %longs: ref<i64[]>
  regs %fs: ref<f64[]>, %bs: ref<bool[]>, %bytes: ref<u8[]>, %nodes: ref<Node[]>, %grid: ref<i32[][]>
  regs %any: ref, %anys: ref<ref[]>, %strs: ref<String[]>, %i: i32, %l: i64, %f: f64, %b: bool
entry:
  %node = new Node
  %other = new Node
  field.store.ref %node, Node.next, %other
  %other = field.load.ref %node, Node.next
  field.store.i32 %node, Node.value, %n
  %i = field.load.i32 %node, Node.value
  field.store.i64 %node, Node.big, %l
  %l = field.load.i64 %node, Node.big
  field.store.f64 %node, Node.ratio, %f
  %f = field.load.f64 %node, Node.ratio
  field.store.bool %node, Node.flag, %b
  %b = field.load.bool %node, Node.flag
  field.store.u8 %node, Node.tag, %i
  %i = field.load.u8 %node, Node.tag
  field.store.ref %node, Node.anything, %any
  %any = field.load.ref %node, Node.anything
  %s = const.str "plain"
  %s = const.str "esc \"q\" \\ \t \n \x01 \x7f é ✓"
  %s = const.str ""
  %s = const.str "plain"
  %i = string.len %s
  %ints = array.new.i32 %n
  %longs = array.new.i64 %n
  %fs = array.new.f64 %n
  %bs = array.new.bool %n
  %bytes = array.new.u8 %n
  %nodes = array.new.ref %n
  %grid = array.new.ref %n
  %anys = array.new.ref %n
  %strs = array.new.ref %n
  %i = array.len %grid
  array.store.i32 %ints, 0, %i
  %i = array.load.i32 %ints, %i
  array.store.i64 %longs, %i, %l
  %l = array.load.i64 %longs, 1
  array.store.f64 %fs, 0, %f
  %f = array.load.f64 %fs, 0
  array.store.bool %bs, 0, %b
  %b = array.load.bool %bs, 0
  array.store.u8 %bytes, 0, %i
  %i = array.load.u8 %bytes, 0
  array.store.ref %nodes, 0, %node
  %node = array.load.ref %nodes, 0
  array.store.ref %grid, 0, %ints
  %ints = array.load.ref %grid, 0
  array.store.ref %anys, 0, %any
  array.store.ref %strs, 0, %s
  print.i32 %i
  print.i64 %l
  print.f64 %f
  print.bool %b
  print.str %s
  ret %i
end

class Node
  field next: ref<Node>
  field value: i32
  field big: i64
  field ratio: f64
  field flag: bool
  field tag: u8
  field anything: ref
end

class Empty
end
)";

}  // namespace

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
  CHECK(m->classes[0].fields[0].type == Type::ref_class("Node"));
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
  CHECK(text.starts_with("class Node\n  field next: ref<Node>\n  field value: i32\n"));
  CHECK(text.find("class Empty\nend\n\nfun main(") != std::string::npos);
  CHECK(text.find(R"(%s = const.str "esc \"q\" \\ \t \n \x01 \x7f é ✓")") != std::string::npos);
  CHECK(text.find("regs %node: ref<Node>, %other: ref<Node>, %s: ref<String>, %ints: ref<i32[]>") != std::string::npos);
  CHECK(text.find("%grid: ref<i32[][]>, %any: ref, %anys: ref<ref[]>, %strs: ref<String[]>") != std::string::npos);
}

TEST(types_parse_and_print) {
  for (std::string_view s : {"i32", "i64", "f64", "bool", "u8", "ref", "void", "ref<Node>", "ref<String>",
                             "ref<i32[]>", "ref<u8[]>", "ref<Node[][]>", "ref<ref[]>", "ref<String[]>"}) {
    auto t = parse_type(s);
    REQUIRE(t.has_value());
    CHECK_EQ(to_string(*t), std::string(s));
  }
  for (std::string_view s : {"ref<i32>", "ref<ref>", "ref<void[]>", "ref<>", "ref<Node", "ref<Node[>", "int"})
    CHECK(!parse_type(s).has_value());
  // Interned and nominal: equal spellings give equal types.
  CHECK(*parse_type("ref<Node[]>") == Type::ref_array(Type::ref_class("Node")));
  CHECK(Type::ref_array(Type::ref_class("Node")).element() == Type::ref_class("Node"));
  CHECK(Type::ref_class("String") == Type::ref_string());
  CHECK(Type::ref_class("A") != Type::ref_class("B"));
  CHECK(Type::ref() != Type::ref_class("A"));
  CHECK(Type::ref_string().is_string() && !Type::ref_string().is_class());
}

TEST(parse_errors_heap) {
  struct Case {
    std::string_view src, expect;
  };
  const Case cases[] = {
      {"fun f()\n  regs %a: ref<Nope>\nentry:\n  ret\nend\n", "2:16: error: unknown class 'Nope'"},
      {"fun f()\n  regs %a: ref<Nope[]>\nentry:\n  ret\nend\n", "2:16: error: unknown class 'Nope'"},
      {"fun f()\n  regs %a: ref<i32>\nentry:\n  ret\nend\n", "'ref<i32>' is not a reference type"},
      {"fun f()\n  regs %a: ref<i32[]\nentry:\n  ret\nend\n", "expected '>'"},
      {"fun f()\n  regs %a: u8\nentry:\n  ret\nend\n", "registers cannot have type u8"},
      {"class String\nend\n", "1:7: error: 'String' is a reserved type name"},
      {"class i32\nend\n", "'i32' is a reserved type name"},
      {"class A\n  field x: i32\n  field x: i64\nend\n", "3:9: error: duplicate field 'x' in class 'A'"},
      {"class A\nend\nclass A\nend\n", "3:7: error: duplicate class 'A'"},
      {"class A\n  field x: void\nend\n", "fields cannot have type void"},
      {"class A\n  fun f()\nend\n", "expected 'field' or 'end'"},
      {"class A\n  field x: i32\n", "missing 'end' for class 'A'"},
      {"fun f()\n  regs %a: ref<A>\nentry:\n  %a = new B\n  ret\nend\nclass A\nend\n", "4:12: error: unknown class 'B'"},
      {"fun f()\n  regs %a: ref<A>, %i: i32\nentry:\n  %i = field.load.i32 %a, A.y\n  ret\nend\nclass A\n  field x: i32\nend\n",
       "4:27: error: class 'A' has no field 'y'"},
      {"fun f()\n  regs %a: ref<A>, %i: i32\nentry:\n  %i = field.load.i32 %a, x\n  ret\nend\nclass A\nend\n",
       "expected Class.field, found 'x'"},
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
  field first: ref<Pair>
  field n: i32
end

fun make(%n: i32): ref<Pair>
  regs %p: ref<Pair>, %a: ref<u8[]>, %s: ref<String>
entry:
  %p = new Pair
  field.store.i32 %p, Pair.n, %n
  field.store.ref %p, Pair.first, %p
  %n = field.load.i32 %p, Pair.n
  %a = array.new.u8 %n
  array.store.u8 %a, 0, %n
  %n = array.load.u8 %a, 0
  %s = const.str "hi\n"
  %n = string.len %s
  print.str %s
  ret %p
end
)";
  Module built;
  built.classes.push_back({"Pair", {{"first", Type::ref_class("Pair")}, {"n", Type::i32()}}});
  FunctionBuilder b("make", Type::ref_class("Pair"));
  Reg n = b.param("n", Type::i32());
  Reg p = b.reg("p", Type::ref_class("Pair"));
  Reg a = b.reg("a", Type::ref_array(Type::u8()));
  Reg s = b.reg("s", Type::ref_string());
  b.at(b.block("entry"));
  b.new_object(p, "Pair");
  b.field_store(Op::FieldStoreI32, p, "Pair", "n", n);
  b.field_store(Op::FieldStoreRef, p, "Pair", "first", p);
  b.field_load(Op::FieldLoadI32, n, p, "Pair", "n");
  b.unary(Op::ArrayNewU8, a, n);
  b.array_store_imm(Op::ArrayStoreU8, a, 0, n);
  b.binary_imm(Op::ArrayLoadU8, n, a, 0);
  b.const_str(s, "hi\n");
  b.unary(Op::StringLen, n, s);
  b.effect(Op::PrintStr, s);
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
