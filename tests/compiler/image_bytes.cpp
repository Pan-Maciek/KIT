// The Kit byte sink (compiler/image/ByteSink.kit) writes the same LEB128 and
// little-endian bytes as the reference values below (computed independently).
#include "compiler/image_support.h"
#include "compiler/support.h"

TEST(image_bytesink_matches_leb128_and_little_endian) {
  const std::string driver = std::string(image_test::kHexDriver) + R"(
fun main() {
    val s = ByteSink()
    s.uvarint(0u)
    s.uvarint(127u)
    s.uvarint(128u)
    s.uvarint(300u)
    s.uvarint(4294967295u)
    s.svarint(0)
    s.svarint(-1)
    s.svarint(1)
    s.svarint(-2147483648)
    s.u32(305419896u)
    s.u64(1311768467463790320uL)
    println(imageHex(s.toImmutableArray()))

    val text = ByteSink()
    text.raw("Aé")
    text.raw("")
    text.bytes("雪")
    text.bytes("")
    text.string32("é")
    println(imageHex(text.toImmutableArray()))
}
)";
  auto r = compile_files(
      {{"ByteSink.kit", image_test::read_source("compiler/image/ByteSink.kit")}, {"main.kit", driver}});
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  std::string out;
  vm.capture_output = &out;
  auto v = vm.call("main", {});
  if (!v) std::println(stderr, "  runtime error: {}", v.error());
  REQUIRE(v.has_value());
  CHECK_EQ(out, std::string("007f8001ac02ffffffff0f000102ffffffff0f78563412f0debc9a78563412\n"
                            "41c3a903e99baa0002000000c3a9\n"));
}
