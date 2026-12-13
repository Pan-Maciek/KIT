#include "jit/support.h"

TEST(code_section_identity) {
  CompiledBody body{7, {}, {}, {}};
  body.args = {"String", "String?"};
  std::vector<uint8_t> bytes = write_code(std::span<const CompiledBody>(&body, 1));
  auto back = read_code(bytes);
  REQUIRE(back.has_value());
  REQUIRE(back->size() == 1);
  CHECK_EQ((*back)[0].fn_index, 7u);
  CHECK((*back)[0].args == std::vector<std::string>({"String", "String?"}));

  std::vector<uint8_t> zeros(8, 0);
  auto old = read_code(zeros);
  REQUIRE(!old.has_value());
  CHECK(old.error().find("incompatible code section") != std::string::npos);
  std::vector<uint8_t> ones(8, 1);
  auto older = read_code(ones);
  REQUIRE(!older.has_value());
  CHECK(older.error().find("incompatible code section") != std::string::npos);

  bytes[4] = 2;  // version, little endian
  auto ver = read_code(bytes);
  REQUIRE(!ver.has_value());
  CHECK(ver.error().find("incompatible code section") != std::string::npos);
}
