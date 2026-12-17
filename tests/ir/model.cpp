#include "ir/ir.h"
#include "ir/string_literal.h"
#include "test.h"

using namespace kit;

TEST(instr_size_and_64bit_consts) {
  CHECK_EQ(sizeof(Instr), std::size_t{16});
  Function fn;
  for (int64_t value : {5000000000000LL, -9000000000000LL, -1LL, 0LL}) {
    const auto index = fn.add_const(value);
    CHECK_EQ(fn.add_const(value), index);
    CHECK_EQ(fn.consts.at(static_cast<std::size_t>(index)), value);
  }
  CHECK_EQ(fn.consts.size(), std::size_t{4});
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
                             "int", "ref<Node?" "?>", "ref<?>", "void?", "byref<i32>?"})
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
  CHECK(!Type::i32().nullable && Type::i32().or_null() != Type::i32());
  CHECK(Type::i32().or_null().is_opt_value() && *parse_type("i32?") == Type::i32().or_null());
  CHECK(to_string(Type::ref_array(Type::i32().or_null())) == "ref<Array<i32?>>");
  CHECK(*parse_type("struct<P>?") == Type::struct_("P").or_null() && *parse_type("struct<P>?") != *parse_type("struct<P>"));
  CHECK(to_string(Type::struct_("P").or_null()) == "struct<P>?");
  CHECK(!is_assignable(Type::i32(), Type::i32().or_null()) && !is_assignable(Type::i16().or_null(), Type::i32()));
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

TEST(utf8_validation) {
  CHECK(is_valid_utf8(""));
  CHECK(is_valid_utf8("plain ascii"));
  CHECK(is_valid_utf8("\xc3\xa9\xe2\x9c\x93\xf0\x9f\x98\x80"));
  CHECK(!is_valid_utf8("\xc3"));              // truncated
  CHECK(!is_valid_utf8("\xc0\xaf"));          // overlong
  CHECK(!is_valid_utf8("\xe0\x80\xaf"));      // overlong
  CHECK(!is_valid_utf8("\xed\xa0\x80"));      // surrogate
  CHECK(!is_valid_utf8("\xf4\x90\x80\x80"));  // > U+10FFFF
  CHECK(!is_valid_utf8("\xff"));
}
