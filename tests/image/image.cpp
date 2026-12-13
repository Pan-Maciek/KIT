// Binary module image tests: round trips of every example and test module,
// and robustness against truncated / corrupted / mismatched images.

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <unistd.h>

#include "cli/compile.h"
#include "image/exe.h"
#include "image/image.h"
#include "ir/parser.h"
#include "ir/printer.h"
#include "ir/verifier.h"
#include "sink_modules.h"
#include "test.h"
#include "vm/vm.h"

using namespace kit;
namespace fs = std::filesystem;

namespace {

std::string read_text(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

Module parse_ok(std::string_view src, std::string_view name) {
  auto m = parse_module(src, name);
  if (!m) std::println(stderr, "  {}", m.error());
  REQUIRE(m.has_value());
  auto errors = verify(*m);
  for (const auto& e : errors) std::println(stderr, "  {}: {}", name, e);
  REQUIRE(errors.empty());
  return std::move(*m);
}

// Every example program, compiled (.k) or parsed (.kir).
std::vector<std::pair<std::string, Module>> example_modules() {
  std::vector<std::pair<std::string, Module>> out;
  for (const auto& entry : fs::directory_iterator(KIT_EXAMPLES_DIR)) {
    const fs::path& p = entry.path();
    std::string src = read_text(p);
    if (p.extension() == ".kir") {
      out.emplace_back(p.filename().string(), parse_ok(src, p.string()));
    } else if (p.extension() == ".k") {
      auto r = compile(src, p.string());
      if (!r.ok()) std::println(stderr, "  {}", r.error_text);
      REQUIRE(r.ok());
      out.emplace_back(p.filename().string(), std::move(*r.module));
    }
  }
  std::ranges::sort(out, {}, &std::pair<std::string, Module>::first);
  return out;
}

void check_round_trip(const Module& m, std::string_view name) {
  std::vector<uint8_t> bytes = image::save(m);
  auto loaded = image::load_verified(bytes);
  if (!loaded) std::println(stderr, "  {}: {}", name, loaded.error());
  REQUIRE(loaded.has_value());
  if (!(*loaded == m)) std::println(stderr, "  {}: round trip differs", name);
  CHECK(*loaded == m);
  CHECK_EQ(print_module(*loaded), print_module(m));
  // Deterministic: saving the loaded module gives the same bytes.
  CHECK(image::save(*loaded) == bytes);
}

std::vector<uint8_t> sink_image() { return image::save(parse_ok(test::kHeapSink, "heap_sink")); }

void put_u32(std::vector<uint8_t>& b, std::size_t at, uint32_t v) {
  REQUIRE(at <= b.size() && b.size() - at >= 4);
  for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
}

// Recomputes the header checksum after a deliberate edit.
void fix_checksum(std::vector<uint8_t>& b) {
  REQUIRE(b.size() >= image::kChecksumOffset + 8);
  std::memset(b.data() + image::kChecksumOffset, 0, 8);
  uint64_t h = image::fnv1a64(b);
  for (int i = 0; i < 8; ++i) b[image::kChecksumOffset + static_cast<std::size_t>(i)] = static_cast<uint8_t>(h >> (8 * i));
}

bool contains(std::string_view hay, std::string_view needle) {
  bool ok = hay.find(needle) != std::string_view::npos;
  if (!ok) std::println(stderr, "  '{}' not found in '{}'", needle, hay);
  return ok;
}

}  // namespace

TEST(image_roundtrip_examples) {
  auto modules = example_modules();
  CHECK(modules.size() >= 10);
  for (const auto& [name, m] : modules) check_round_trip(m, name);
}

TEST(image_roundtrip_sinks) {
  check_round_trip(parse_ok(test::kKitchenSink, "kitchen_sink"), "kitchen_sink");
  check_round_trip(parse_ok(test::kHeapSink, "heap_sink"), "heap_sink");
  check_round_trip(Module{}, "empty");
  check_round_trip(parse_ok(R"(
global g_i: i32
global g_u: u8
global g_s: ref<String>
extern fun kit.rt.exit(%code: i32)
fun main(): i32
  regs %x: i32, %s: ref<String>
entry:
  %x = global.load.i32 g_i
  %x = add.i32 %x, 1
  global.store.i32 g_i, %x
  %s = const.str "hi"
  global.store.ref g_s, %s
  call kit.rt.exit(%x)
  ret %x
end
)", "globals_extern"), "globals_extern");
}

// The instruction stream is compact: an `add.i32 %y, %x, %x` costs 5 bytes
// (opcode + modifier + three registers), not a fixed 15-byte record.
TEST(image_compact_instruction_stream) {
  auto module_with = [](int adds) {
    std::string src = "fun f(%x: i32): i32\n  regs %y: i32\nentry:\n";
    for (int i = 0; i < adds; ++i) src += "  %y = add.i32 %x, %x\n";
    src += "  ret %y\nend\n";
    return parse_ok(src, "compact");
  };
  Module small = module_with(100);
  Module large = module_with(1000);
  auto small_bytes = image::save(small);
  auto large_bytes = image::save(large);
  // 900 more instructions cost 900 × 5 bytes, modulo section alignment
  // (the fixed 15-byte record would cost 900 × 15).
  const std::size_t delta = large_bytes.size() - small_bytes.size();
  CHECK(delta >= 900 * 5 - 8);
  CHECK(delta <= 900 * 5 + 8);
  check_round_trip(large, "compact");
}

TEST(image_roundtrip_typed_refs_intern) {
  Module m = parse_ok(test::kHeapSink, "heap_sink");
  auto loaded = image::load_verified(image::save(m));
  REQUIRE(loaded.has_value());
  const Function& fn = loaded->functions[0];
  // Same interned RefType pointers as parse_type() hands out.
  for (const RegInfo& r : fn.regs) CHECK(r.type == *parse_type(to_string(r.type)));
  // Nullability survives (format version 4): the sink has both kinds, nested ones too.
  auto reg = [&](std::string_view name) {
    for (const RegInfo& r : fn.regs)
      if (r.name == name) return r.type;
    return Type::void_();
  };
  CHECK_EQ(to_string(reg("node")), std::string("ref<Node>"));
  CHECK_EQ(to_string(reg("other")), std::string("ref<Node?>"));
  CHECK_EQ(to_string(reg("any")), std::string("ref?"));
  CHECK_EQ(to_string(reg("holes")), std::string("ref<Array<Node?>?>"));
  CHECK_EQ(to_string(reg("rows")), std::string("ref<Array<Array<i32>?>>"));
  CHECK_EQ(to_string(loaded->classes[0].fields[0].type), std::string("ref<Node?>"));
}

TEST(image_loaded_module_runs) {
  auto modules = example_modules();
  for (const auto& [name, m] : modules) {
    if (name != "fib.k") continue;
    auto loaded = image::load_verified(image::save(m));
    REQUIRE(loaded.has_value());
    Vm vm(*loaded);
    Value arg = *parse_value(Type::i32(), "20");
    auto r = vm.call("main", std::span(&arg, 1));
    REQUIRE(r.has_value());
    CHECK_EQ(r->to_string(), std::string("6765"));
  }
}

TEST(image_truncated) {
  std::vector<uint8_t> bytes = sink_image();
  for (bool checksum : {true, false}) {
    for (std::size_t n = 0; n < bytes.size(); ++n) {
      auto r = image::load_verified(std::span(bytes).first(n), {.verify_checksum = checksum});
      CHECK(!r.has_value());
    }
  }
}

TEST(image_bit_flips_detected) {
  std::vector<uint8_t> bytes = sink_image();
  int undetected = 0;
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    for (int bit = 0; bit < 8; ++bit) {
      bytes[i] ^= static_cast<uint8_t>(1 << bit);
      if (image::load_verified(bytes).has_value()) ++undetected;
      bytes[i] ^= static_cast<uint8_t>(1 << bit);
    }
  }
  CHECK_EQ(undetected, 0);
}

// Without the checksum, corrupt data reaches the structural checks and the
// verifier. Nothing may crash (run under ASan); whatever loads must verify.
TEST(image_bit_flips_without_checksum) {
  std::vector<uint8_t> bytes = sink_image();
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    for (int bit = 0; bit < 8; ++bit) {
      bytes[i] ^= static_cast<uint8_t>(1 << bit);
      auto r = image::load_verified(bytes, {.verify_checksum = false});
      if (r) CHECK(verify(*r).empty());
      bytes[i] ^= static_cast<uint8_t>(1 << bit);
    }
  }
}

TEST(image_random_corruption) {
  std::vector<uint8_t> orig = sink_image();
  std::mt19937 rng(12345);
  for (int iter = 0; iter < 3000; ++iter) {
    std::vector<uint8_t> b = orig;
    int edits = 1 + static_cast<int>(rng() % 8);
    for (int e = 0; e < edits; ++e) {
      std::size_t at = rng() % b.size();
      switch (rng() % 4) {
        case 0: b[at] = static_cast<uint8_t>(rng()); break;
        case 1: b[at] = 0xFF; break;
        case 2:  // a run of continuation bytes: a corrupt LEB128 varint
          for (std::size_t k = 0; k < 6 && at + k < b.size(); ++k) b[at + k] = 0xFF;
          break;
        default:  // a large little-endian u32, as counts and indices are
          if (at + 4 <= b.size()) put_u32(b, at, static_cast<uint32_t>(rng()));
          break;
      }
    }
    if (rng() % 4 == 0) b.resize(rng() % b.size());
    auto r = image::load_verified(b, {.verify_checksum = false});
    if (r) CHECK(verify(*r).empty());
  }
}

TEST(image_errors) {
  std::vector<uint8_t> bytes = sink_image();
  REQUIRE(bytes.size() >= image::kHeaderSize);
  {
    auto r = image::load_verified(std::vector<uint8_t>{});
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), "truncated"));
  }
  {
    auto b = bytes;
    b[0] = 'X';
    auto r = image::load_verified(b);
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), "not a kit image"));
  }
  {
    auto b = bytes;
    put_u32(b, 8, image::kFormatVersion + 1);
    fix_checksum(b);
    auto r = image::load_verified(b);
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), std::format("unsupported image format version {}", image::kFormatVersion + 1)));
  }
  {
    auto b = bytes;
    b[b.size() - 1] ^= 1;
    auto r = image::load_verified(b);
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), "checksum mismatch"));
  }
}

// A structurally fine image whose module does not verify is rejected.
TEST(image_verifier_failure) {
  Module m = parse_ok("fun main(): i32\n  regs %x: i32\nentry:\n  ret %x\nend\n", "t");
  m.functions[0].blocks[0].instrs[0].a = 7;  // out-of-range register
  auto r = image::load_verified(image::save(m));
  REQUIRE(!r.has_value());
  CHECK(contains(r.error(), "corrupt image: verifier:"));
}

// The loader rejects an instruction modifier that is not a spelling of its base
// opcode (before the verifier runs).
TEST(image_invalid_modifier) {
  Module m = parse_ok("fun main(): i32\n  regs %x: i32\nentry:\n  %x = const.i32 1\n  ret %x\nend\n", "t");
  m.functions[0].blocks[0].instrs[0].mod = 0x7F;
  auto r = image::load(image::save(m));
  REQUIRE(!r.has_value());
  CHECK(contains(r.error(), "invalid opcode modifier"));
}

// Unknown section kinds are skipped (forward compatibility).
TEST(image_unknown_section_kind_skipped) {
  std::vector<uint8_t> b = sink_image();
  REQUIRE(b.size() >= image::kHeaderSize);
  // Add a fifth section of kind 99 pointing at the header's own bytes:
  // rebuild the section table with one more entry.
  uint32_t count = b[16] | (b[17] << 8);
  std::size_t table_end = image::kHeaderSize + count * image::kSectionEntrySize;
  std::vector<uint8_t> entry(image::kSectionEntrySize, 0);
  put_u32(entry, 0, 99);
  b.insert(b.begin() + static_cast<std::ptrdiff_t>(table_end), entry.begin(), entry.end());
  put_u32(b, 16, count + 1);
  // Existing sections moved by one entry.
  for (uint32_t i = 0; i < count; ++i) {
    std::size_t at = image::kHeaderSize + i * image::kSectionEntrySize + 8;
    uint64_t off = 0;
    for (int k = 0; k < 8; ++k) off |= uint64_t{b[at + static_cast<std::size_t>(k)]} << (8 * k);
    off += image::kSectionEntrySize;
    for (int k = 0; k < 8; ++k) b[at + static_cast<std::size_t>(k)] = static_cast<uint8_t>(off >> (8 * k));
  }
  fix_checksum(b);
  auto r = image::load_verified(b);
  if (!r) std::println(stderr, "  {}", r.error());
  REQUIRE(r.has_value());
  CHECK(*r == parse_ok(test::kHeapSink, "heap_sink"));
}

TEST(image_exe_footer) {
  fs::path dir = fs::temp_directory_path() / std::format("kit_image_test_{}", ::getpid());
  fs::create_directories(dir);
  std::vector<uint8_t> runtime = {0x7f, 'E', 'L', 'F', 1, 2, 3};
  std::vector<uint8_t> img = sink_image();
  std::string out = (dir / "app").string();
  REQUIRE(image::write_executable(runtime, img, out).has_value());
  CHECK((fs::status(out).permissions() & fs::perms::owner_exec) != fs::perms::none);
  auto embedded = image::read_embedded_image(out);
  REQUIRE(embedded.has_value());
  REQUIRE(embedded->has_value());
  CHECK(**embedded == img);

  // The runtime prefix is padded so the image starts page-aligned.
  auto all = image::read_file_bytes(out);
  REQUIRE(all.has_value());
  CHECK_EQ(all->size(), image::kImageAlign + img.size() + image::kFooterSize);

  // A damaged image is caught by the footer checksum.
  (*all)[image::kImageAlign + 40] ^= 0x10;
  REQUIRE(image::write_file_atomic(out, *all, 0755).has_value());
  auto bad = image::read_embedded_image(out);
  REQUIRE(!bad.has_value());
  CHECK(contains(bad.error(), "checksum mismatch"));

  // No footer: a plain binary.
  REQUIRE(image::write_file_atomic(out, runtime, 0755).has_value());
  auto none = image::read_embedded_image(out);
  REQUIRE(none.has_value());
  CHECK(!none->has_value());
  fs::remove_all(dir);
}

TEST(image_roundtrip_array_kinds) {
  check_round_trip(parse_ok(R"(
fun f(%a: ref<Array<i32>>, %r: ref<ReadOnlyArray<i32>?>): ref<ImmutableArray<i32>>
  regs %s: ref<ImmutableArray<i32>>, %n: ref<ReadOnlyArray<ImmutableArray<i32>?>?>
entry:
  %s = array.freeze %a
  ret %s
end
)", "array_kinds"), "array_kinds");
}

TEST(image_roundtrip_trap) {
  check_round_trip(parse_ok(R"(
fun fail_check(%c: bool): i32
  regs %x: i32
entry:
  br %c, ok, bad
ok:
  %x = const.i32 7
  ret %x
bad:
  trap "boom \"here\"\n\t✓"
end
)", "trap_roundtrip"), "trap_roundtrip");
}

TEST(image_64bit_const_pool_and_rejection) {
  Module m = parse_ok(R"(
fun main(%x: i64): i64
  regs %u: u64, %f: f64, %b: bool, %r: i64
entry:
  %r = const.i64 5000000000000
  %r = add.i64 %r, %x
  %r = sub.i64 %r, -9000000000000
  %u = i64.to.u64 %r
  %u = add.u64 %u, 18446744073709551615
  %f = const.f64 3.25
  %f = mul.f64 %f, 2.5
  %b = gt.f64 %f, 8.0
  br %b, ok, bad
ok:
  %r = u64.to.i64 %u
  ret %r
bad:
  %r = const.i64 -1
  ret %r
end
)", "consts64_img");
  check_round_trip(m, "consts64_img");

  auto loaded = image::load_verified(image::save(m));
  REQUIRE(loaded.has_value());
  Vm vm(*loaded);
  Value arg = Value::of_i64(1000000000000LL);
  auto res = vm.call("main", std::span(&arg, 1));
  REQUIRE(res.has_value());
  CHECK_EQ(res->as_i64(), 15000000000000LL - 1LL);

  // Corrupt constant pool index in a saved image is rejected by load_verified.
  Module bad_idx = m;
  bad_idx.functions[0].blocks[0].instrs[0].imm = 99;
  auto rej = image::load_verified(image::save(bad_idx));
  REQUIRE(!rej.has_value());
  CHECK(contains(rej.error(), "constant pool index out of range"));
}

TEST(image_roundtrip_switch_and_corrupt) {
  Module m = parse_ok(R"(
fun dispatch(%x: i32): i32
  regs %r: i32
entry:
  switch %x, def, [-2147483648 -> lo, -1 -> neg, 0 -> zero, 1 -> one, 2147483647 -> hi]
lo:
  %r = const.i32 10
  ret %r
neg:
  %r = const.i32 20
  ret %r
zero:
  %r = const.i32 30
  ret %r
one:
  %r = const.i32 40
  ret %r
hi:
  %r = const.i32 50
  ret %r
def:
  switch %x, last, []
last:
  %r = const.i32 0
  ret %r
end
)", "switch_mod");
  check_round_trip(m, "switch_mod");

  // Truncation inside the Functions section (where switches live) fails cleanly.
  std::vector<uint8_t> img = image::save(m);
  REQUIRE(img.size() > image::kHeaderSize + 10);
  // Find Functions section entry in the section table and shrink its size so it truncates inside switches.
  uint32_t count = img[16] | (img[17] << 8);
  std::size_t fn_entry = 0;
  uint64_t fn_size = 0;
  for (uint32_t i = 0; i < count; ++i) {
    std::size_t at = image::kHeaderSize + i * image::kSectionEntrySize;
    uint32_t kind = img[at] | (img[at + 1] << 8) | (img[at + 2] << 16) | (img[at + 3] << 24);
    if (kind == static_cast<uint32_t>(image::SectionKind::Functions)) {
      fn_entry = at;
      for (int k = 0; k < 8; ++k) fn_size |= uint64_t{img[at + 16 + static_cast<std::size_t>(k)]} << (8 * k);
      break;
    }
  }
  REQUIRE(fn_entry != 0);
  REQUIRE(fn_size > 20);
  // Cut the Functions section short right before the end of switches / blocks.
  for (uint64_t shrink : {uint64_t{1}, uint64_t{8}, fn_size / 2}) {
    auto b = img;
    uint64_t new_size = fn_size - shrink;
    for (int k = 0; k < 8; ++k) b[fn_entry + 16 + static_cast<std::size_t>(k)] = static_cast<uint8_t>(new_size >> (8 * k));
    fix_checksum(b);
    auto r = image::load(b);
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), "corrupt image:"));
  }
}
