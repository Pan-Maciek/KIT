// Zip archives used by .klib bundles (src/zip.h): round trips, determinism,
// and that corrupt or unsupported input is an error, never a crash.

#include <string>
#include <vector>

#include "test.h"
#include "zip.h"

using namespace kit;

namespace {

std::vector<uint8_t> bytes(std::string_view s) { return {s.begin(), s.end()}; }

std::vector<zip::Entry> sample() {
  return {{"META/module.toml", bytes("[module]\nname = \"x\"\n")},
          {"module.kir", bytes("fun f() -> void {\nentry:\n  ret\n}\n")},
          {"empty", {}},
          {"src/a/b.k", bytes("package a\n")}};
}

}  // namespace

TEST(zip_crc32_known_values) {
  CHECK_EQ(zip::crc32(bytes("")), 0u);
  CHECK_EQ(zip::crc32(bytes("123456789")), 0xcbf43926u);
}

TEST(zip_round_trip_and_determinism) {
  auto archive = zip::write(sample());
  CHECK(archive == zip::write(sample()));
  auto r = zip::read(archive);
  REQUIRE(r.has_value());
  const auto expected = sample();
  REQUIRE(r->size() == expected.size());
  for (std::size_t i = 0; i < r->size(); ++i) {
    CHECK_EQ((*r)[i].name, expected[i].name);
    CHECK((*r)[i].data == expected[i].data);
  }
  auto empty = zip::read(zip::write({}));
  REQUIRE(empty.has_value());
  CHECK(empty->empty());
}

TEST(zip_entry_names) {
  CHECK(zip::valid_entry_name("src/a.k"));
  for (const char* bad : {"", "/abs", "a/", "a//b", "../x", "a/../b", "./a", "a\\b", "c:x"})
    CHECK(!zip::valid_entry_name(bad));
  auto r = zip::read(zip::write(std::vector<zip::Entry>{{"../evil", bytes("x")}}));
  REQUIRE(!r.has_value());
  CHECK(r.error().find("unsafe entry name") != std::string::npos);
  auto d = zip::read(zip::write(std::vector<zip::Entry>{{"a", bytes("1")}, {"a", bytes("2")}}));
  REQUIRE(!d.has_value());
  CHECK(d.error().find("duplicate entry 'a'") != std::string::npos);
}

TEST(zip_rejects_corruption) {
  auto archive = zip::write(sample());
  // Every truncation fails cleanly.
  for (std::size_t n = 0; n < archive.size(); ++n) {
    auto r = zip::read(std::span(archive.data(), n));
    CHECK(!r.has_value());
  }
  // Flipping any byte either fails or (in ignored fields such as times and
  // attributes) still yields the original contents.
  for (std::size_t i = 0; i < archive.size(); ++i) {
    auto copy = archive;
    copy[i] ^= 0x5a;
    auto r = zip::read(copy);
    if (!r.has_value()) continue;
    REQUIRE(r->size() == sample().size());
    for (std::size_t k = 0; k < r->size(); ++k) CHECK((*r)[k].data == sample()[k].data);
  }
  // Compressed entries are not supported (method 8 = deflate).
  auto deflated = archive;
  deflated[8] = 8;
  auto r = zip::read(deflated);
  REQUIRE(!r.has_value());
}
