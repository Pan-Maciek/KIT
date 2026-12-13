// The Kit byte sink (compiler/image/ByteSink.k) writes the same LEB128 and
// little-endian bytes as the reference values below (computed independently).
#include <fstream>
#include <sstream>

#include "compiler/support.h"

namespace {

std::string read_source(const char* rel) {
  std::ifstream in(std::string(KIT_SOURCE_DIR) + "/" + rel);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

}  // namespace

TEST(image_bytesink_matches_leb128_and_little_endian) {
  const std::string driver = R"(
fun hexOf(b: ImmutableArray<UByte>): String {
    val digits = "0123456789abcdef"
    val sb = StringBuilder()
    for (i in 0 until b.size) {
        val v = b[i].toInt()
        sb.append(digits.substring(v shr 4, (v shr 4) + 1))
        sb.append(digits.substring(v and 15, (v and 15) + 1))
    }
    return sb.toString()
}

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
    println(hexOf(s.toImmutableArray()))
}
)";
  auto r = compile_files({{"ByteSink.k", read_source("compiler/image/ByteSink.k")}, {"main.k", driver}});
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  REQUIRE(r.ok());
  Vm vm(*r.module);
  std::string out;
  vm.capture_output = &out;
  auto v = vm.call("main", {});
  if (!v) std::println(stderr, "  runtime error: {}", v.error());
  REQUIRE(v.has_value());
  CHECK_EQ(out, std::string("007f8001ac02ffffffff0f000102ffffffff0f78563412f0debc9a78563412\n"));
}
