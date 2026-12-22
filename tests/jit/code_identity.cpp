#include "jit/support.h"

// Types come back as the same interned types, each after what it is made of.
TEST(saved_types_round_trip) {
  const Type node = Type::ref_class("Node");
  const std::vector<Type> args{Type::i32().or_null(), node.or_null(), Type::constrained(33, false)};
  const std::vector<Type> all{Type::void_(), Type::i32(), Type::ref(), Type::ref_string(), node, node.or_null(),
                              Type::ref_class("Box", args), Type::struct_("Pair", args).or_null(), Type::param(3).or_null(),
                              Type::ref_array(Type::struct_("P"), ArrayKind::ReadOnly), Type::byref(Type::f64()),
                              Type::ptr(Type::struct_("P")), Type::ref_func(args, node, true), Type::ref_func({}, Type::void_())};
  TypeWriter w;
  std::vector<uint32_t> at;
  for (Type t : all) at.push_back(w.add(t));
  CHECK_EQ(w.add(node), at[4]);
  const std::vector<Type> back = read_types(w.stream, w.names);
  for (std::size_t i = 0; i < all.size(); ++i) CHECK(back.at(at[i]) == all[i]);
}

TEST(code_section_identity) {
  SavedWriter w;
  w.put(SavedPart::Handlers, std::vector<uint32_t>{1, 2, 3});
  w.put(SavedPart::Table, std::vector<uint64_t>{7});
  w.put(SavedPart::Code, std::vector<uint8_t>(16, 0x90));
  const std::vector<uint8_t> bytes = w.finish();
  auto saved = Saved::open(bytes, false);
  REQUIRE(saved.has_value());
  CHECK_EQ((*saved)->part<uint32_t>(SavedPart::Handlers).size(), 3u);
  CHECK_EQ((*saved)->part<uint32_t>(SavedPart::Handlers)[2], 3u);
  CHECK((*saved)->part<uint32_t>(SavedPart::Blocks).empty());
  // The code is where compiled code expects its table: whole pages before it.
  const auto code = (*saved)->part<uint8_t>(SavedPart::Code);
  CHECK_EQ(code.size(), 16u);
  CHECK_EQ(reinterpret_cast<uintptr_t>(code.data()) % kSavedPage, 0u);
  CHECK_EQ(code.data() - reinterpret_cast<uint8_t*>((*saved)->part<uint64_t>(SavedPart::Table).data()),
           static_cast<std::ptrdiff_t>(table_bytes(1)));

  const auto error = [](std::span<const uint8_t> from) {
    auto opened = Saved::open(from, false);
    return opened ? std::string() : opened.error();
  };
  const auto changed = [&](std::size_t at) {
    std::vector<uint8_t> copy = bytes;
    copy[at] ^= 1;
    return error(copy);
  };
  CHECK(error(std::vector<uint8_t>(8, 0)).find("incompatible code section") != std::string::npos);
  CHECK(changed(4).find("incompatible code section") != std::string::npos);  // the version
  CHECK(changed(8).find("another build of the runtime") != std::string::npos);
  CHECK(error(std::span(bytes).first(6)).find("corrupt code section") != std::string::npos);
  CHECK(error(std::span(bytes).first(64)).find("corrupt code section") != std::string::npos);
  CHECK(error(std::span(bytes).first(bytes.size() - 1)).find("corrupt code section") != std::string::npos);
}
