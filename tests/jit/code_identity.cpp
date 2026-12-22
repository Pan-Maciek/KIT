#include "jit/support.h"

TEST(code_section_identity) {
  CodeSection section;
  section.bodies.push_back(CompiledBody{7, {"String", "String?"}, kNoCode, {}});
  std::vector<uint8_t> bytes = write_code(section);
  auto back = read_code(bytes);
  REQUIRE(back.has_value());
  REQUIRE(back->bodies.size() == 1);
  CHECK_EQ(back->bodies[0].fn_index, 7u);
  CHECK(back->bodies[0].args == std::vector<std::string>({"String", "String?"}));

  // A block two bodies run, and a table word of one of them.
  CodeSection shared;
  shared.code.assign(16, 0x90);
  shared.blocks.push_back(PlacedBlock{0, 16, {4}});
  shared.table.push_back(TableWord{1, ValueKind::String, 2, 0});
  const PoolSlot slot{ValueKind::CalleeId, 3, 0};
  shared.bodies = {CompiledBody{1, {"i32"}, 0, {slot}}, CompiledBody{1, {"i64"}, 0, {slot}}};
  auto ok = read_code(write_code(shared));
  REQUIRE(ok.has_value());
  CHECK_EQ(ok->bodies[1].slots.size(), 1u);
  CHECK_EQ(ok->table.at(0).a, 2u);
  CHECK_EQ(ok->blocks.at(0).handlers.at(0), 4u);
  CHECK_EQ(ok->code.size(), 16u);
  auto corrupt = [&](auto change) {
    CodeSection broken = shared;
    change(broken);
    auto bad = read_code(write_code(broken));
    return !bad && bad.error().find("corrupt code section") != std::string::npos;
  };
  CHECK(corrupt([](CodeSection& s) { s.table[0].body = 2; }));
  CHECK(corrupt([](CodeSection& s) { s.blocks[0].size = 17; }));
  CHECK(corrupt([](CodeSection& s) { s.blocks[0] = {0, 0}; }));
  CHECK(corrupt([](CodeSection& s) { s.blocks[0].start = 1; }));
  CHECK(corrupt([](CodeSection& s) { s.blocks[0].handlers[0] = 16; }));
  CHECK(corrupt([](CodeSection& s) { s.blocks.push_back({0, 16}); }));  // no body runs it
  CHECK(corrupt([](CodeSection& s) { s.bodies[1].slots.clear(); }));

  std::vector<uint8_t> zeros(8, 0);
  auto old = read_code(zeros);
  REQUIRE(!old.has_value());
  CHECK(old.error().find("incompatible code section") != std::string::npos);
  std::vector<uint8_t> ones(8, 1);
  auto older = read_code(ones);
  REQUIRE(!older.has_value());
  CHECK(older.error().find("incompatible code section") != std::string::npos);

  bytes[4] = 1;  // version, little endian
  auto ver = read_code(bytes);
  REQUIRE(!ver.has_value());
  CHECK(ver.error().find("incompatible code section") != std::string::npos);
}
