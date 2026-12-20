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

  // A block two bodies run cannot need patching for either of them.
  CodeSection shared;
  shared.blocks.push_back(CodeBlock{std::vector<uint8_t>(16, 0x90), {Reloc{0, RelocKind::Body, 0, 0}}});
  shared.bodies = {CompiledBody{1, {"i32"}, 0, {}}, CompiledBody{1, {"i64"}, 0, {}}};
  auto bad = read_code(write_code(shared));
  REQUIRE(!bad.has_value());
  CHECK(bad.error().find("corrupt code section") != std::string::npos);
  shared.blocks[0].relocs = {Reloc{0, RelocKind::Helper, 0, 0}};
  shared.bodies[0].slots = {PoolSlot{RelocKind::CalleeId, 3, 0}};
  shared.bodies[1].slots = {PoolSlot{RelocKind::CalleeId, 3, 0}};
  auto ok = read_code(write_code(shared));
  REQUIRE(ok.has_value());
  CHECK_EQ(ok->bodies[1].slots.size(), 1u);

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
