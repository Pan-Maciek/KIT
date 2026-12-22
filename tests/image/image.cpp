// Binary module image tests: loading compiled examples, robustness against
// truncated / corrupted / mismatched images, and exe footer reading.

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "image/exe.h"
#include "image/image.h"
#include "support/compile_helper.h"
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

std::vector<uint8_t> compile_k_bytes(std::string_view source, std::string_view filename = "t.kit") {
  auto kimg = compile_kimg(std::array{SourceFile{std::string(filename), std::string(source)}});
  if (!kimg) std::println(stderr, "  {}: {}", filename, kimg.error());
  REQUIRE(kimg.has_value());
  return std::move(*kimg);
}

bool gc_stress_env() {
  const char* e = std::getenv("KIT_GC_STRESS");
  return e && std::string_view(e) == "1";
}

// A compact representative module part (~2 KB) exercising every non-Code section kind
// (Strings, Types, Classes, Functions, Globals, Structs, Modules, Refs) so exhaustive
// byte-truncation and bit-flip tests don't have to re-parse all of `std` ~1M times.
const std::vector<uint8_t>& compact_image() {
  static const std::vector<uint8_t> bytes = [] {
    const std::array<SourceFile, 1> files{{
        {"mini.kit", R"(
struct Pair(val a: Int, val b: Int)
trait Calc { fun eval(): Int }
class Node(var next: Node?, var x: Int) : Calc {
  override fun eval(): Int = x
}
var globalAcc: Int = 1
fun sum(n: Node?, p: Pair): Int {
  var cur = n
  var acc = globalAcc + p.a + p.b
  while (cur != null) {
    acc = acc + cur!!.eval()
    cur = cur!!.next
  }
  return acc
}
fun entry(): Int {
  val a = Node(null, 10)
  val b = Node(a, 32)
  return sum(b, Pair(1, 2))
}
)", "mini"},
    }};
    const std::array<ModuleSpec, 1> mods{{{"mini", {}}}};
    auto part = compile_module(files, mods, "mini");
    if (!part) std::println(stderr, "  compact_image: {}", part.error());
    REQUIRE(part.has_value());
    auto loaded = image::load(*part, {.link = false});
    REQUIRE(loaded.has_value());
    REQUIRE(!loaded->modules.empty());
    REQUIRE(!loaded->structs.empty());
    REQUIRE(!loaded->globals.empty());
    REQUIRE(!loaded->classes.empty());
    REQUIRE(!loaded->functions.empty());
    REQUIRE(part->size() >= image::kHeaderSize);
    uint32_t count = (*part)[16] | (uint32_t{(*part)[17]} << 8);
    std::array<uint64_t, image::kLastSection + 1> sizes{};
    for (uint32_t i = 0; i < count; ++i) {
      std::size_t at = image::kHeaderSize + i * image::kSectionEntrySize;
      uint32_t kind = (*part)[at] | (uint32_t{(*part)[at + 1]} << 8) | (uint32_t{(*part)[at + 2]} << 16) |
                      (uint32_t{(*part)[at + 3]} << 24);
      uint64_t sz = 0;
      for (int k = 0; k < 8; ++k) sz |= uint64_t{(*part)[at + 16 + static_cast<std::size_t>(k)]} << (8 * k);
      if (kind <= image::kLastSection) sizes[kind] = sz;
    }
    for (uint32_t k = 1; k <= image::kLastSection; ++k) {
      if (k != static_cast<uint32_t>(image::SectionKind::Code)) REQUIRE(sizes[k] > 0);
    }
    return std::move(*part);
  }();
  return bytes;
}

const std::vector<uint8_t>& sink_image() {
  static const std::vector<uint8_t> bytes = compile_k_bytes(R"(
class Node(var next: Node?, var x: Int)
fun sum(n: Node?): Int {
  var cur = n
  var acc = 0
  while (cur != null) {
    acc = acc + cur!!.x
    cur = cur!!.next
  }
  return acc
}
fun main(): Int {
  val a = Node(null, 10)
  val b = Node(a, 32)
  return sum(b)
}
)",
                                                            "sink.kit");
  return bytes;
}

void put_u32(std::vector<uint8_t>& b, std::size_t at, uint32_t v) {
  REQUIRE(at <= b.size() && b.size() - at >= 4);
  for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
}

void put_u64(std::vector<uint8_t>& b, std::size_t at, uint64_t v) {
  REQUIRE(at <= b.size() && b.size() - at >= 8);
  for (int i = 0; i < 8; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
}

// Recomputes the header checksum after a deliberate edit.
void fix_checksum(std::vector<uint8_t>& b) {
  REQUIRE(b.size() >= image::kChecksumOffset + 8);
  std::memset(b.data() + image::kChecksumOffset, 0, 8);
  uint64_t h = image::fnv1a64(b);
  put_u64(b, image::kChecksumOffset, h);
}

bool contains(std::string_view hay, std::string_view needle) {
  bool ok = hay.find(needle) != std::string_view::npos;
  if (!ok) std::println(stderr, "  '{}' not found in '{}'", needle, hay);
  return ok;
}

}  // namespace

TEST(image_load_examples_and_run) {
  std::vector<fs::path> paths;
  for (const std::string& dir : {std::string(KIT_EXAMPLES_DIR), std::string(KIT_SOURCE_DIR) + "/tests/data/programs"}) {
    for (const auto& entry : fs::directory_iterator(dir)) {
      if (entry.path().extension() == ".kit") paths.push_back(entry.path());
    }
  }
  std::ranges::sort(paths);
  CHECK(paths.size() >= 10);
  for (const fs::path& p : paths) {
    std::vector<uint8_t> bytes = compile_k_bytes(read_text(p), p.filename().string());
    auto loaded = image::load(bytes);
    if (!loaded) std::println(stderr, "  {}: {}", p.filename().string(), loaded.error());
    REQUIRE(loaded.has_value());
    if (p.filename() == "fib.kit") {
      Vm vm(*loaded);
      Value arg = Value::of_i32(20);
      auto r = vm.call(loaded->entry_name(), std::span(&arg, 1));
      REQUIRE(r.has_value());
      CHECK_EQ(r->to_string(), std::string("6765"));
    }
  }
}

TEST(image_roundtrip_typed_refs_intern) {
  std::vector<uint8_t> bytes = compile_k_bytes(R"(import kit.core.*;
class Node(var next: Node?, var v: Int)
fun touch(
  node: Node,
  other: Node?,
  any: Any?,
  holes: Array<Node?>?,
  rows: Array<Array<Int>?>
): Int {
  return node.v + (other?.v ?: 0) + (if (any == null) 0 else 1) + (holes?.size ?: 0) + rows.size
}
fun main(): Int = touch(Node(null, 1), null, null, null, arrayOfNulls<Array<Int>?>(0))
)");
  auto loaded = image::load(bytes);
  REQUIRE(loaded.has_value());
  const Function* fn = nullptr;
  for (const Function& f : loaded->functions) {
    if (f.name == "touch" || f.name.ends_with(".touch")) {
      fn = &f;
      break;
    }
  }
  REQUIRE(fn != nullptr);
  for (const RegInfo& r : fn->regs) CHECK(r.type == *parse_type(to_string(r.type)));
  auto reg = [&](std::string_view name) {
    for (const RegInfo& r : fn->regs)
      if (r.name == name) return r.type;
    return Type::void_();
  };
  CHECK_EQ(to_string(reg("node")), std::string("ref<Node>"));
  CHECK_EQ(to_string(reg("other")), std::string("ref<Node?>"));
  CHECK_EQ(to_string(reg("any")), std::string("ref<Any?>"));
  CHECK_EQ(to_string(reg("holes")), std::string("ref<Array<Node?>?>"));
  CHECK_EQ(to_string(reg("rows")), std::string("ref<Array<Array<i32>?>>"));
}

TEST(image_truncated) {
  if (gc_stress_env()) return;
  const std::vector<uint8_t>& bytes = compact_image();
  for (bool checksum : {true, false}) {
    for (std::size_t n = 0; n < bytes.size(); ++n) {
      auto r = image::load(std::span(bytes).first(n), {.verify_checksum = checksum, .link = false});
      CHECK(!r.has_value());
    }
  }
}

TEST(image_bit_flips_detected) {
  if (gc_stress_env()) return;
  std::vector<uint8_t> bytes = compact_image();
  int undetected = 0;
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    for (int bit = 0; bit < 8; ++bit) {
      bytes[i] ^= static_cast<uint8_t>(1 << bit);
      if (image::load(bytes, {.link = false}).has_value()) ++undetected;
      bytes[i] ^= static_cast<uint8_t>(1 << bit);
    }
  }
  CHECK_EQ(undetected, 0);
}

// Without the checksum, corrupt data reaches the structural checks. Nothing may
// crash (run under ASan).
TEST(image_bit_flips_without_checksum) {
  if (gc_stress_env()) return;
  std::vector<uint8_t> bytes = compact_image();
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    for (int bit = 0; bit < 8; ++bit) {
      bytes[i] ^= static_cast<uint8_t>(1 << bit);
      (void)image::load(bytes, {.verify_checksum = false, .link = false});
      bytes[i] ^= static_cast<uint8_t>(1 << bit);
    }
  }
}

TEST(image_random_corruption) {
  if (gc_stress_env()) return;
  const std::vector<uint8_t>& orig = sink_image();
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
    (void)image::load(b, {.verify_checksum = false});
  }
}

TEST(image_errors) {
  const std::vector<uint8_t>& bytes = sink_image();
  REQUIRE(bytes.size() >= image::kHeaderSize);
  {
    auto r = image::load(std::vector<uint8_t>{});
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), "truncated"));
  }
  {
    auto b = bytes;
    b[0] = 'X';
    auto r = image::load(b);
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), "not a kit image"));
  }
  for (uint32_t version : {0u, 1u, 23u, 30u}) {
    auto b = bytes;
    put_u32(b, 8, version);
    fix_checksum(b);
    auto r = image::load(b);
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), std::format("unsupported image format version {}", version)));
  }
  {
    auto b = bytes;
    b[b.size() - 1] ^= 1;
    auto r = image::load(b);
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), "checksum mismatch"));
  }
}

// Unknown section kinds are skipped (forward compatibility).
TEST(image_unknown_section_kind_skipped) {
  std::vector<uint8_t> b = sink_image();
  REQUIRE(b.size() >= image::kHeaderSize);
  auto orig = image::load(b);
  REQUIRE(orig.has_value());

  uint32_t count = b[16] | (b[17] << 8);
  std::size_t table_end = image::kHeaderSize + count * image::kSectionEntrySize;
  std::vector<uint8_t> entry(image::kSectionEntrySize, 0);
  put_u32(entry, 0, 99);
  b.insert(b.begin() + static_cast<std::ptrdiff_t>(table_end), entry.begin(), entry.end());
  put_u32(b, 16, count + 1);
  for (uint32_t i = 0; i < count; ++i) {
    std::size_t at = image::kHeaderSize + i * image::kSectionEntrySize + 8;
    uint64_t off = 0;
    for (int k = 0; k < 8; ++k) off |= uint64_t{b[at + static_cast<std::size_t>(k)]} << (8 * k);
    off += image::kSectionEntrySize;
    put_u64(b, at, off);
  }
  fix_checksum(b);
  auto r = image::load(b);
  if (!r) std::println(stderr, "  {}", r.error());
  REQUIRE(r.has_value());
  CHECK(*r == *orig);
}

TEST(image_exe_footer) {
  fs::path dir = fs::temp_directory_path() / std::format("kit_image_test_{}", ::getpid());
  fs::create_directories(dir);
  std::vector<uint8_t> runtime = {0x7f, 'E', 'L', 'F', 1, 2, 3};
  const std::vector<uint8_t>& img = sink_image();
  std::string out = (dir / "app").string();

  std::vector<uint8_t> exe = runtime;
  exe.resize(image::kImageAlign, 0);
  exe.insert(exe.end(), img.begin(), img.end());
  std::size_t footer_off = exe.size();
  exe.resize(footer_off + image::kFooterSize, 0);
  std::memcpy(exe.data() + footer_off, image::kExeMagic, sizeof(image::kExeMagic));
  put_u64(exe, footer_off + 8, image::kImageAlign);
  put_u64(exe, footer_off + 16, img.size());
  put_u32(exe, footer_off + 24, image::kFormatVersion);
  put_u32(exe, footer_off + 28, 0);
  put_u64(exe, footer_off + 32, image::fnv1a64(img));
  REQUIRE(image::write_file_atomic(out, exe, 0755).has_value());

  auto embedded = image::read_embedded_image(out);
  REQUIRE(embedded.has_value());
  REQUIRE(embedded->has_value());
  CHECK(**embedded == img);
  auto mapped = image::map_embedded_image(out);
  REQUIRE(mapped.has_value());
  CHECK(std::ranges::equal(*mapped, img));

  put_u32(exe, footer_off + 24, 30);
  REQUIRE(image::write_file_atomic(out, exe, 0755).has_value());
  auto old = image::read_embedded_image(out);
  REQUIRE(!old.has_value());
  CHECK(contains(old.error(), "embedded image has format version 30"));
  CHECK(contains(image::map_embedded_image(out).error(), "embedded image has format version 30"));
  put_u32(exe, footer_off + 24, image::kFormatVersion);

  // A damaged image is caught by the footer checksum.
  exe[image::kImageAlign + 40] ^= 0x10;
  REQUIRE(image::write_file_atomic(out, exe, 0755).has_value());
  auto bad = image::read_embedded_image(out);
  REQUIRE(!bad.has_value());
  CHECK(contains(bad.error(), "checksum mismatch"));

  // No footer: a plain binary.
  REQUIRE(image::write_file_atomic(out, runtime, 0755).has_value());
  auto none = image::read_embedded_image(out);
  REQUIRE(none.has_value());
  CHECK(!none->has_value());
  CHECK(image::map_embedded_image(out).value().empty());
  fs::remove_all(dir);
}

// With an index of its functions, a module decodes each on first use, and they are what a full load makes.
TEST(image_lazy_functions) {
  const std::vector<uint8_t>& bytes = sink_image();
  std::vector<uint32_t> offsets;
  auto all = image::load(bytes, {.function_offsets = &offsets});
  REQUIRE(all.has_value());
  REQUIRE(offsets.size() == all->functions.size());
  const std::vector<uint64_t> names = image::index_names(*all);
  auto lazy = image::load(bytes, {.functions = {offsets, names}});
  REQUIRE(lazy.has_value());
  CHECK(lazy->functions.empty());
  REQUIRE(lazy->function_count() == all->functions.size());
  CHECK(lazy->classes == all->classes);
  CHECK(lazy->structs == all->structs);
  std::size_t overloaded = 0;
  for (uint32_t i = 0; i < offsets.size(); ++i) {
    const Function& fn = all->functions[i];
    CHECK_EQ(lazy->index_of(fn.name + fn.sig()), all->index_of(fn.name + fn.sig()));
    CHECK_EQ(lazy->index_of(fn.name), all->index_of(fn.name));
    overloaded += all->index_of(fn.name) == kUnresolved;
    CHECK(lazy->function(i) == fn);
  }
  CHECK(overloaded > 0);
  CHECK_EQ(lazy->index_of("no such function"), kUnresolved);
  CHECK(lazy->find(lazy->entry_name()) == &lazy->function(lazy->index_of(lazy->entry_name())));

  // An index of another image is not used.
  offsets.pop_back();
  auto other = image::load(bytes, {.functions = {offsets, names}});
  REQUIRE(other.has_value());
  CHECK_EQ(other->functions.size(), all->functions.size());
}

TEST(image_64bit_const_pool_and_run) {
  std::vector<uint8_t> img = compile_k_bytes(R"(
fun main(x: Long): Long {
  var r = 5000000000000L + x - -9000000000000L
  val f = 3.25 * 2.5
  if (f > 8.0) return r
  return -1L
}
)");
  auto loaded = image::load(img);
  REQUIRE(loaded.has_value());
  Vm vm(*loaded);
  Value arg = Value::of_i64(1000000000000LL);
  auto res = vm.call(loaded->entry_name(), std::span(&arg, 1));
  REQUIRE(res.has_value());
  CHECK_EQ(res->as_i64(), 15000000000000LL);
}

TEST(image_roundtrip_switch_and_corrupt) {
  std::vector<uint8_t> img = compile_k_bytes(R"(
fun dispatch(x: Int): Int {
  return when (x) {
    -1 -> 20
    0 -> 30
    1 -> 40
    else -> 0
  }
}
fun main(): Int = dispatch(0)
)");
  REQUIRE(image::load(img).has_value());
  REQUIRE(img.size() > image::kHeaderSize + 10);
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
  for (uint64_t shrink : {uint64_t{1}, uint64_t{8}, fn_size / 2}) {
    auto b = img;
    uint64_t new_size = fn_size - shrink;
    put_u64(b, fn_entry + 16, new_size);
    fix_checksum(b);
    auto r = image::load(b);
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), "corrupt image:"));
  }
}

// Stack traces name each frame's file, line and column, also in code with inlined calls rebuilt through SSA
// (docs/internals/ir.md "Source positions").
TEST(image_source_positions) {
  const std::vector<uint8_t> bytes = compile_k_bytes(R"(fun divide(a: Int, b: Int): Int = a / b
fun mid(a: Int, b: Int): Int {
  val x = divide(a, b)
  return x + 1
}
fun run(n: Int, b: Int): Int {
  var s = 0
  for (i in 0..<n) s += mid(i, 1)
  return s + mid(s, b)
}
fun main(): Int = run(1, 1)
)");
  auto loaded = image::load(bytes);
  REQUIRE(loaded.has_value());

  const std::string_view want =
      "division by zero\n  at divide (t.kit:1:37)\n  at mid (t.kit:3:11)\n  at run (t.kit:9:14)";
  JitOptions plain = JitOptions::from_env();
  plain.inlining = plain.ssa = false;
  for (const JitOptions& options : {JitOptions{}, plain}) {
    Vm vm(*loaded, HeapOptions{}, options);
    auto run = [&](int32_t n, int32_t b) {
      std::vector<Value> args{Value::of_i32(n), Value::of_i32(b)};
      return vm.call("run", args);
    };
    auto cold = run(1, 0);
    REQUIRE(!cold.has_value());
    CHECK_EQ(cold.error(), want);
    for (int i = 0; i < 3000; ++i) REQUIRE(run(100, 1).has_value());
    auto hot = run(1, 0);
    REQUIRE(!hot.has_value());
    CHECK_EQ(hot.error(), want);
    if (options.inlining) {
      CHECK(vm.jit().stats().inlined > 0);
      CHECK(vm.jit().stats().ssa_views > 0);
    }
  }

  // A damaged position table is rejected: `divide`'s first mark moved past its instructions.
  const Function* divide = loaded->find("divide");
  REQUIRE(divide != nullptr);
  REQUIRE(!divide->blocks.empty() && !divide->blocks[0].marks.empty());
  const SourceMark first = divide->blocks[0].marks[0];
  CHECK_EQ(divide->sources.at(first.file), std::string("t.kit"));
  // The table's first entry: the instruction (shifted past the "file follows" bit), the line and the column.
  const std::array<uint8_t, 3> entry{static_cast<uint8_t>(first.instr * 2), static_cast<uint8_t>(first.line * 2),
                                     static_cast<uint8_t>(first.column)};
  auto b = bytes;
  auto at = std::ranges::search(b, entry);
  REQUIRE(!at.empty());
  b[static_cast<std::size_t>(at.begin() - b.begin())] = 0x7e;  // instruction 63
  fix_checksum(b);
  auto bad = image::load(b);
  REQUIRE(!bad.has_value());
  CHECK(contains(bad.error(), "source positions: instruction out of range"));
}

// A class with an inline array: the field flag survives the Kit encoder, the loaded class has the tail layout,
// and the module runs.
TEST(image_inline_array_field_flag) {
  std::vector<uint8_t> bytes = compile_k_bytes(R"(
class Buf(val tag: Int, n: Int) {
  private inline val data = Array<Int>(n) { i -> i * 2 }
  fun total(): Int {
    var s = 0
    for (x in data) s += x
    return s + tag
  }
}
class Frozen(n: Int) {
  private inline val b: ImmutableArray<UByte> = ImmutableArray<UByte>(n) { i -> i.toUByte() }
  fun size(): Int = b.size
}
class Plain(val x: Int)
fun main(): Int = Buf(5, 4).total() + Frozen(3).size()
)");
  auto loaded = image::load(bytes);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  int inline_fields = 0;
  for (const ClassInfo& c : loaded->classes) {
    for (const FieldInfo& f : c.fields) {
      const bool is_inline = f.name == "data" || f.name == "b";
      // std's String keeps its bytes inline too.
      CHECK_EQ(f.inline_array, is_inline && (c.name == "Buf" || c.name == "Frozen" || c.name == "String"));
      if (f.inline_array) {
        ++inline_fields;
        CHECK_EQ(f.readonly, true);  // a `val`
      }
    }
  }
  CHECK_EQ(inline_fields, 3);  // Buf, Frozen and String
  Vm vm(*loaded);
  auto r = vm.call("main", {});
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  CHECK_EQ(r->as_i32(), 12 + 5 + 3);
}

TEST(image_c_interop_bindings) {
  auto missing = image::load(compile_k_bytes(R"(
    @C("missing_symbol") external fun f(): Int
    fun main() = f()
  )"));
  REQUIRE(!missing);
  CHECK(contains(missing.error(), "unresolved C symbol 'missing_symbol'"));

  auto mismatch = image::load(compile_k_bytes(R"(
    @C("native_add") external fun f(a: Int, b: Int): Double
    fun main() = f(1, 2)
  )"));
  REQUIRE(!mismatch);
  CHECK(contains(mismatch.error(), "signature mismatch for C symbol 'native_add'"));
}

// --- constrained integer widths --------------------------------------------------

namespace {

constexpr uint8_t kWidthTag = 26, kArrayTag = 18, kClassTag = 16, kNullableTag = 0x80;

uint32_t get_u32(const std::vector<uint8_t>& b, std::size_t at) {
  REQUIRE(at <= b.size() && b.size() - at >= 4);
  uint32_t v = 0;
  for (int i = 0; i < 4; ++i) v |= uint32_t{b[at + static_cast<std::size_t>(i)]} << (8 * i);
  return v;
}

// The offset of every entry of the Types section: its tag byte.
std::vector<std::size_t> type_entries(const std::vector<uint8_t>& b) {
  const uint32_t sections = get_u32(b, 16);
  for (uint32_t i = 0; i < sections; ++i) {
    const std::size_t entry = image::kHeaderSize + i * image::kSectionEntrySize;
    if (get_u32(b, entry) != static_cast<uint32_t>(image::SectionKind::Types)) continue;
    std::size_t at = get_u32(b, entry + 8);
    const uint32_t count = get_u32(b, at);
    at += 4;
    std::vector<std::size_t> out;
    for (uint32_t t = 0; t < count; ++t) {
      out.push_back(at);
      const uint8_t tag = b[at++] & static_cast<uint8_t>(~kNullableTag);
      if (tag == kClassTag || tag == 23 || tag == 20 || tag == 25) at += 4 + 4 + 4 * get_u32(b, at + 4);
      else if (tag == 19 || tag == kArrayTag || tag == 21 || tag == 22 || tag == 24) at += 4;
      else if (tag == kWidthTag) at += 2;
    }
    return out;
  }
  REQUIRE(false);
  return {};
}

std::vector<uint8_t> widths_image() {
  return compile_k_bytes(R"(
struct P(val a: UInt3, val b: Int13?)
class Box<T>(val v: T)
fun f(x: UInt3): Int = x.toInt()
fun f(x: UInt8): Int = 1000 + x.toInt()
fun g(x: Int33?, y: Array<Int>, z: Box<Int>): UInt63 = 1
fun main(): Int = f(truncate<UInt3>(5))
)");
}

}  // namespace

TEST(image_type_parameter_position) {
  auto img = compile_k_bytes("fun <T> identity(v: T): T = v\nfun main(): Int = identity(42)\n");
  for (auto at : type_entries(img)) {
    if (img[at] != 19) continue;
    CHECK_EQ(get_u32(img, at + 1), 0u);
    put_u32(img, at + 1, 65536);
    fix_checksum(img);
    auto loaded = image::load(img);
    REQUIRE(!loaded.has_value());
    CHECK(contains(loaded.error(), "invalid type parameter"));
    return;
  }
  REQUIRE(false);
}

TEST(image_width_types_roundtrip) {
  const std::vector<uint8_t> img = widths_image();
  auto loaded = image::load(img);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  std::vector<std::string> sigs;
  bool saw_optional = false;
  for (const Function& fn : loaded->functions) {
    if (fn.name == "f") sigs.push_back(fn.sig());
    if (fn.name != "g") continue;
    // Stored as the smallest same-signed integer, spelled with the logical width.
    CHECK(fn.regs[0].type == Type::constrained(33, true).or_null());
    CHECK(fn.regs[0].type.kind == TypeKind::I64);
    CHECK(fn.ret == Type::constrained(63, false));
    CHECK(fn.ret.kind == TypeKind::U64);
    CHECK_EQ(to_string(fn.regs[0].type), std::string("i33?"));
    saw_optional = true;
  }
  CHECK(saw_optional);
  std::ranges::sort(sigs);
  CHECK(sigs == (std::vector<std::string>{"[u3]", "[u8]"}));
  CHECK(Type::constrained(3, false) != Type::u8());
  CHECK(parse_type("u13").value() == Type::constrained(13, false));
  CHECK(!parse_type("u64x").has_value());
  CHECK(is_reserved_type_name("i7"));
  CHECK(!is_reserved_type_name("i64x"));
}

// A host is not held to a width: the function normalizes what it reads.
TEST(image_width_params_normalize_untrusted_values) {
  auto loaded = image::load(widths_image());
  REQUIRE(loaded.has_value());
  Vm vm(*loaded);
  Value arg{Type::constrained(3, false), 201};
  auto res = vm.call("f[u3]", std::span(&arg, 1));
  if (!res) std::println(stderr, "  {}", res.error());
  REQUIRE(res.has_value());
  CHECK_EQ(res->as_i32(), 1);
  Value plain = Value{Type::u8(), 1};
  CHECK(!vm.call("f[u3]", std::span(&plain, 1)).has_value());
}

TEST(image_width_types_rejected) {
  const std::vector<uint8_t> img = widths_image();
  std::size_t width_at = 0, array_at = 0, class_at = 0;
  uint32_t width_index = 0;
  const std::vector<std::size_t> entries = type_entries(img);
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const uint8_t tag = img[entries[i]] & static_cast<uint8_t>(~kNullableTag);
    if (tag == kWidthTag && width_at == 0) {
      width_at = entries[i];
      width_index = static_cast<uint32_t>(i);
    }
  }
  for (std::size_t i = width_index + 1; i < entries.size(); ++i) {
    if (img[entries[i]] == kArrayTag) array_at = entries[i];
    if (img[entries[i]] == kClassTag && get_u32(img, entries[i] + 5) == 1) class_at = entries[i];
  }
  REQUIRE(width_at != 0);

  auto rejects = [&](std::vector<uint8_t> b, std::string_view needle) {
    fix_checksum(b);
    auto r = image::load(b);
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), needle));
  };
  for (uint8_t width : {0, 8, 16, 32, 64, 200}) {
    auto b = img;
    b[width_at + 1] = width;
    rejects(std::move(b), "invalid integer width");
  }
  {
    auto b = img;
    b[width_at + 2] = 2;
    rejects(std::move(b), "invalid signedness");
  }
  // A width can be neither an array element nor a type argument.
  REQUIRE(array_at != 0);
  {
    auto b = img;
    put_u32(b, array_at + 1, width_index);
    rejects(std::move(b), "invalid array element type");
  }
  REQUIRE(class_at != 0);
  {
    auto b = img;
    put_u32(b, class_at + 9, width_index);
    rejects(std::move(b), "invalid type argument");
  }
}

TEST(image_packed_struct) {
  if (gc_stress_env()) return;
  const auto bytes = compile_k_bytes(R"(
import kit.core.*

enum Mode { Direct = 0, Disp8, Disp32, Register = 3 }
packed struct Rgb(var r: Byte, var g: Byte, var b: Byte)
packed struct Crossing(var tag: UInt7, var address: UInt64)

@BigEndian
packed struct Instruction : Byte {
    @BitOffset(0) var mode: Mode
    var opcode: UInt5
    var flag: Boolean
    @BitOffset(0) var raw: Byte
}
fun main(): Int {
    val colors = Array<Rgb>(2)
    val records = Array<Crossing>(2)
    var ins = Instruction(mode = Mode.Register, opcode = 17)
    ins.flag = true
    return ins.raw.toInt()
}
)");
  REQUIRE(get_u32(bytes, 8) == image::kFormatVersion);
  auto loaded = image::load(bytes);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  REQUIRE(loaded.has_value());
  const auto* st = loaded->find_struct("Instruction");
  REQUIRE(st != nullptr);
  CHECK_EQ(st->size, 1u);
  CHECK_EQ(st->align, 1u);
  REQUIRE(st->packed);
  CHECK(st->packed->big_endian);
  CHECK_EQ(st->packed->backing_bits, 8);
  REQUIRE(st->packed->fields.size() == 4u);
  CHECK_EQ(st->packed->fields[0].bit_width, 2);
  CHECK_EQ(st->packed->fields[1].bit_offset, 2u);
  CHECK(st->packed->fields[1].type == Type::constrained(5, false));
  CHECK(st->packed->fields[2].type == Type::bool_());
  CHECK(st->packed->fields[3].writable);
  Vm vm(*loaded);
  const auto* value_layout = vm.types().value_layout(Type::struct_(st->name));
  REQUIRE(value_layout != nullptr);
  CHECK_EQ(value_layout->size, 1u);
  CHECK_EQ(value_layout->opt.flag, 1u);
  CHECK_EQ(value_layout->opt.size, 2u);
  CHECK(value_layout->ref_runs.empty());
  const auto* colors = vm.types().mt_for(Type::ref_array(Type::struct_("Rgb")));
  const auto* records = vm.types().mt_for(Type::ref_array(Type::struct_("Crossing")));
  REQUIRE(colors != nullptr);
  REQUIRE(records != nullptr);
  CHECK_EQ(colors->component_size, 3u);
  CHECK_EQ(records->component_size, 9u);
  auto result = vm.call(loaded->entry_name(), {});
  REQUIRE(result.has_value());
  CHECK_EQ(result->as_i32(), 0xe3);
}

TEST(image_packed_struct_rejects_malformed_metadata) {
  if (gc_stress_env()) return;
  const std::array<SourceFile, 1> files{{
      {"packed.kit", "packed struct Record(var raw: Byte, @BitOffset(1) var bit: Boolean) : Byte", "pack"},
  }};
  const std::array<ModuleSpec, 1> modules{{{"pack", {}}}};
  auto part = compile_module(files, modules, "pack");
  if (!part) std::println(stderr, "  {}", part.error());
  REQUIRE(part.has_value());
  REQUIRE(image::load(*part, {.link = false}).has_value());

  size_t sec = 0;
  for (uint32_t i = 0; i < get_u32(*part, 16); ++i) {
    const auto entry = image::kHeaderSize + i * image::kSectionEntrySize;
    if (get_u32(*part, entry) == static_cast<uint32_t>(image::SectionKind::Structs))
      sec = get_u32(*part, entry + 8);
  }
  REQUIRE(sec != 0);
  REQUIRE(get_u32(*part, sec) == 1u);
  const auto size = sec + 8;
  const auto align = sec + 12;
  const auto physical_type = sec + 32;
  const auto physical_offset = sec + 36;
  const auto after_meta = [&](size_t at) { return at + (((*part)[at] & 0x80) ? 9 : 1); };
  const auto flags = after_meta(after_meta(sec + 40)) + 4;  // no type parameters
  REQUIRE((*part)[flags] == 1u);
  REQUIRE(get_u32(*part, flags + 3) == 2u);
  const auto raw = flags + 7;
  const auto bit = raw + 15;
  const auto reject = [&](std::string_view message, auto mutate) {
    auto bad = *part;
    mutate(bad);
    fix_checksum(bad);
    auto result = image::load(bad, {.link = false});
    REQUIRE(!result.has_value());
    CHECK(contains(result.error(), message));
  };

  reject("requires alignment 1", [&](auto& b) { put_u32(b, align, 2); });
  reject("size 1 to 4096", [&](auto& b) { put_u32(b, size, 4097); });
  reject("one physical u8 field per byte", [&](auto& b) { put_u32(b, size, 2); });
  reject("invalid physical byte field", [&](auto& b) { put_u32(b, physical_offset, 1); });
  reject("invalid physical byte field", [&](auto& b) { put_u32(b, physical_type, get_u32(b, bit + 4)); });
  reject("invalid packed flags", [&](auto& b) { b[flags] = 5; });
  reject("invalid packed flags", [&](auto& b) { b[flags] = 2; });
  reject("invalid backing width", [&](auto& b) { b[flags + 1] = 24; });
  reject("invalid backing width", [&](auto& b) { b[flags + 1] = 16; });
  reject("outside the packed storage", [&](auto& b) { put_u32(b, bit + 8, 0xFFFFFFFFu); });
  reject("invalid bit width for type", [&](auto& b) { b[bit + 12] = 2; });
  reject("invalid packed field writable flag", [&](auto& b) { b[bit + 14] = 2; });
  reject("overlaps bits with conflicting mutability", [&](auto& b) { b[raw + 14] = 0; });
}
