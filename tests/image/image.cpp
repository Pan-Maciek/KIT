// Binary module image tests: round trips of every example and test module,
// and robustness against truncated / corrupted / mismatched images.

#include <algorithm>
#include <climits>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <unistd.h>

#include "support/compile_helper.h"
#include "image/exe.h"
#include "image/image.h"
#include "ir/builder.h"
#include "ir/verifier.h"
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

Module finish_verified(Module m, std::string_view name) {
  std::expected<void, std::string> linked = m.link();
  if (!linked) std::println(stderr, "  {}: {}", name, linked.error());
  REQUIRE(linked.has_value());
  auto errors = verify(m);
  for (const auto& e : errors) std::println(stderr, "  {}: {}", name, e);
  REQUIRE(errors.empty());
  return m;
}

Module make_kitchen_sink() {
  Module m;
  {
    FunctionBuilder b("main", Type::i64());
    Reg x = b.param("x", Type::i32());
    Reg y = b.param("y", Type::f64());
    Reg a = b.reg("a", Type::i64());
    Reg bflag = b.reg("b", Type::bool_());
    Reg d = b.reg("d", Type::f64());
    Reg r = b.reg("r", Type::ref());
    Reg n = b.reg("n", Type::i32());
    Reg arr = b.reg("arr", Type::ref_array(Type::i32()).or_null());
    BlockId entry = b.block("entry");
    BlockId later = b.block("later");
    b.at(entry);
    b.const_i64(a, INT64_MIN);
    b.const_i64(a, INT64_MAX);
    b.const_f64(d, 0.1);
    b.const_f64(d, -1e+300);
    b.const_f64(d, std::numeric_limits<double>::infinity());
    b.const_f64(d, -std::numeric_limits<double>::infinity());
    b.binary_imm_f64(Op::Add, d, d, 2.5, TypeKind::F64);
    b.binary_imm_f64(Op::Mul, d, d, -0.0, TypeKind::F64);
    b.const_bool(bflag, true);
    b.binary_imm(Op::Xor, bflag, bflag, 0, TypeKind::Bool);
    b.const_null(r);
    b.binary(Op::Eq, bflag, r, r, TypeKind::Ref);
    b.const_i32(n, INT32_MIN);
    b.binary(Op::Shl, n, n, x, TypeKind::I32);
    b.unary(Op::Neg, d, y, TypeKind::F64);
    b.unary(Op::I32ToI64, a, x);
    b.call(kNoReg, "helper", {x, bflag});
    b.call(a, "helper64", {});
    b.br(bflag, later, entry);
    b.at(later);
    b.unary(Op::ArrayLen, n, arr);
    b.array_store_imm(Op::ArrayStore, arr, -1, n, TypeKind::I32);
    b.binary(Op::ArrayLoad, n, arr, n, TypeKind::I32);
    b.ret(a);
    m.functions.push_back(b.finish());
  }
  {
    FunctionBuilder b("helper", Type::void_());
    b.param("p", Type::i32());
    b.param("q", Type::bool_());
    BlockId entry = b.block("entry");
    b.at(entry);
    b.ret();
    m.functions.push_back(b.finish());
  }
  {
    FunctionBuilder b("helper64", Type::i64());
    Reg v = b.reg("v", Type::i64());
    BlockId entry = b.block("entry");
    b.at(entry);
    b.mov(v, v);
    b.ret(v);
    m.functions.push_back(b.finish());
  }
  return finish_verified(std::move(m), "kitchen_sink");
}

Module make_heap_sink() {
  Module m;
  ClassInfo node;
  node.name = "Node";
  node.fields.push_back({"next", Type::ref_class("Node").or_null(), false, {}});
  node.fields.push_back({"value", Type::i32(), false, {}});
  node.fields.push_back({"big", Type::i64(), false, {}});
  node.fields.push_back({"ratio", Type::f64(), false, {}});
  node.fields.push_back({"flag", Type::bool_(), false, {}});
  node.fields.push_back({"tag", Type::u8(), false, {}});
  node.fields.push_back({"anything", Type::ref(), false, {}});
  m.classes.push_back(std::move(node));
  ClassInfo empty;
  empty.name = "Empty";
  m.classes.push_back(std::move(empty));

  FunctionBuilder b("main", Type::i32());
  Reg n = b.param("n", Type::i32());
  Reg rnode = b.reg("node", Type::ref_class("Node"));
  Reg other = b.reg("other", Type::ref_class("Node").or_null());
  Reg s = b.reg("s", Type::ref_string());
  Reg ints = b.reg("ints", Type::ref_array(Type::i32()));
  Reg longs = b.reg("longs", Type::ref_array(Type::i64()));
  Reg fs = b.reg("fs", Type::ref_array(Type::f64()));
  Reg bs = b.reg("bs", Type::ref_array(Type::bool_()));
  Reg bytes = b.reg("bytes", Type::ref_array(Type::u8()));
  Reg nodes = b.reg("nodes", Type::ref_array(Type::ref_class("Node")));
  Reg grid = b.reg("grid", Type::ref_array(Type::ref_array(Type::i32())));
  Reg any = b.reg("any", Type::ref());
  Reg anys = b.reg("anys", Type::ref_array(Type::ref()));
  Reg strs = b.reg("strs", Type::ref_array(Type::ref_string()));
  Reg i = b.reg("i", Type::i32());
  Reg l = b.reg("l", Type::i64());
  Reg f = b.reg("f", Type::f64());
  Reg bflag = b.reg("b", Type::bool_());
  Reg maybe = b.reg("maybe", Type::ref_class("Node").or_null());
  Reg holes = b.reg("holes", Type::ref_array(Type::ref_class("Node").or_null()).or_null());
  Reg rows = b.reg("rows", Type::ref_array(Type::ref_array(Type::i32()).or_null()));
  Reg ns = b.reg("ns", Type::ref_string().or_null());
  BlockId entry = b.block("entry");
  b.at(entry);
  b.new_object(rnode, "Node");
  b.new_object(other, "Node");
  b.field_store(Op::FieldStore, rnode, "Node", "next", other, TypeKind::Ref);
  b.field_load(Op::FieldLoad, other, rnode, "Node", "next", TypeKind::Ref);
  b.field_store(Op::FieldStore, rnode, "Node", "value", n, TypeKind::I32);
  b.field_load(Op::FieldLoad, i, rnode, "Node", "value", TypeKind::I32);
  b.field_store(Op::FieldStore, rnode, "Node", "big", l, TypeKind::I64);
  b.field_load(Op::FieldLoad, l, rnode, "Node", "big", TypeKind::I64);
  b.field_store(Op::FieldStore, rnode, "Node", "ratio", f, TypeKind::F64);
  b.field_load(Op::FieldLoad, f, rnode, "Node", "ratio", TypeKind::F64);
  b.field_store(Op::FieldStore, rnode, "Node", "flag", bflag, TypeKind::Bool);
  b.field_load(Op::FieldLoad, bflag, rnode, "Node", "flag", TypeKind::Bool);
  b.field_store(Op::FieldStore, rnode, "Node", "tag", i, TypeKind::U8);
  b.field_load(Op::FieldLoad, i, rnode, "Node", "tag", TypeKind::U8);
  b.field_store(Op::FieldStore, rnode, "Node", "anything", any, TypeKind::Ref);
  b.field_load(Op::FieldLoad, any, rnode, "Node", "anything", TypeKind::Ref);
  b.const_str(s, "plain");
  b.const_str(s, "esc \"q\" \\ \t \n \x01 \x7f \xc3\xa9 \xe2\x9c\x93");
  b.const_str(s, "");
  b.const_str(s, "plain");
  b.unary(Op::StringLen, i, s);
  b.unary(Op::ArrayNew, ints, n, TypeKind::I32);
  b.unary(Op::ArrayNew, longs, n, TypeKind::I64);
  b.unary(Op::ArrayNew, fs, n, TypeKind::F64);
  b.unary(Op::ArrayNew, bs, n, TypeKind::Bool);
  b.unary(Op::ArrayNew, bytes, n, TypeKind::U8);
  b.unary(Op::ArrayNew, nodes, n, TypeKind::Ref);
  b.unary(Op::ArrayNew, grid, n, TypeKind::Ref);
  b.unary(Op::ArrayNew, anys, n, TypeKind::Ref);
  b.unary(Op::ArrayNew, strs, n, TypeKind::Ref);
  b.unary(Op::ArrayNew, holes, n, TypeKind::Ref);
  b.unary(Op::ArrayNew, rows, n, TypeKind::Ref);
  b.const_null(maybe);
  b.const_null(ns);
  b.array_store_imm(Op::ArrayStore, holes, 0, maybe, TypeKind::Ref);
  b.binary_imm(Op::ArrayLoad, maybe, holes, 0, TypeKind::Ref);
  b.unary(Op::NonNull, rnode, maybe);
  b.array_store_imm(Op::ArrayStore, rows, 0, ints, TypeKind::Ref);
  b.mov(maybe, rnode);
  b.unary(Op::StringLen, i, ns);
  b.unary(Op::ArrayLen, i, grid);
  b.array_store_imm(Op::ArrayStore, ints, 0, i, TypeKind::I32);
  b.binary(Op::ArrayLoad, i, ints, i, TypeKind::I32);
  b.array_store(Op::ArrayStore, longs, i, l, TypeKind::I64);
  b.binary_imm(Op::ArrayLoad, l, longs, 1, TypeKind::I64);
  b.array_store_imm(Op::ArrayStore, fs, 0, f, TypeKind::F64);
  b.binary_imm(Op::ArrayLoad, f, fs, 0, TypeKind::F64);
  b.array_store_imm(Op::ArrayStore, bs, 0, bflag, TypeKind::Bool);
  b.binary_imm(Op::ArrayLoad, bflag, bs, 0, TypeKind::Bool);
  b.array_store_imm(Op::ArrayStore, bytes, 0, i, TypeKind::U8);
  b.binary_imm(Op::ArrayLoad, i, bytes, 0, TypeKind::U8);
  b.array_store_imm(Op::ArrayStore, nodes, 0, rnode, TypeKind::Ref);
  b.binary_imm(Op::ArrayLoad, rnode, nodes, 0, TypeKind::Ref);
  b.array_store_imm(Op::ArrayStore, grid, 0, ints, TypeKind::Ref);
  b.binary_imm(Op::ArrayLoad, ints, grid, 0, TypeKind::Ref);
  b.array_store_imm(Op::ArrayStore, anys, 0, any, TypeKind::Ref);
  b.array_store_imm(Op::ArrayStore, strs, 0, s, TypeKind::Ref);
  b.effect(Op::Print, i, TypeKind::I32);
  b.effect(Op::Print, l, TypeKind::I64);
  b.effect(Op::Print, f, TypeKind::F64);
  b.effect(Op::Print, bflag, TypeKind::Bool);
  b.effect(Op::Print, s, TypeKind::Ref);
  b.ret(i);
  m.functions.push_back(b.finish());
  return finish_verified(std::move(m), "heap_sink");
}

// Every example .k program compiled through kitc.
std::vector<std::pair<std::string, Module>> example_modules() {
  std::vector<std::pair<std::string, Module>> out;
  for (const auto& entry : fs::directory_iterator(KIT_EXAMPLES_DIR)) {
    const fs::path& p = entry.path();
    if (p.extension() != ".k") continue;
    auto r = compile(read_text(p), p.string());
    if (!r.ok()) std::println(stderr, "  {}", r.error_text);
    REQUIRE(r.ok());
    out.emplace_back(p.filename().string(), std::move(*r.module));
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
  // Deterministic: saving the loaded module gives the same bytes.
  CHECK(image::save(*loaded) == bytes);
}

std::vector<uint8_t> sink_image() { return image::save(make_heap_sink()); }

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
  check_round_trip(make_kitchen_sink(), "kitchen_sink");
  check_round_trip(make_heap_sink(), "heap_sink");
  check_round_trip(Module{}, "empty");
  Module ge;
  ge.globals.push_back({"g_i", Type::i32(), "", {}});
  ge.globals.push_back({"g_u", Type::u8(), "", {}});
  ge.globals.push_back({"g_s", Type::ref_string(), "", {}});
  ge.functions.push_back(FunctionBuilder::make_extern("kit.rt.exit", {{"code", Type::i32()}}, Type::void_()));
  FunctionBuilder fb("main", Type::i32());
  Reg x = fb.reg("x", Type::i32());
  Reg s = fb.reg("s", Type::ref_string());
  BlockId entry = fb.block("entry");
  fb.at(entry);
  fb.global_load(Op::GlobalLoad, x, "g_i", TypeKind::I32);
  fb.binary_imm(Op::Add, x, x, 1, TypeKind::I32);
  fb.global_store(Op::GlobalStore, "g_i", x, TypeKind::I32);
  fb.const_str(s, "hi");
  fb.global_store(Op::GlobalStore, "g_s", s, TypeKind::Ref);
  fb.call(kNoReg, "kit.rt.exit", {x});
  fb.ret(x);
  ge.functions.push_back(fb.finish());
  check_round_trip(finish_verified(std::move(ge), "globals_extern"), "globals_extern");
}

// The instruction stream is compact: an `add.i32 %y, %x, %x` costs 5 bytes
// (opcode + modifier + three registers), not a fixed 15-byte record.
TEST(image_compact_instruction_stream) {
  auto module_with = [](int adds) {
    Module m;
    FunctionBuilder fb("f", Type::i32());
    Reg x = fb.param("x", Type::i32());
    Reg y = fb.reg("y", Type::i32());
    BlockId entry = fb.block("entry");
    fb.at(entry);
    for (int i = 0; i < adds; ++i) fb.binary(Op::Add, y, x, x, TypeKind::I32);
    fb.ret(y);
    m.functions.push_back(fb.finish());
    return finish_verified(std::move(m), "compact");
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
  Module m = make_heap_sink();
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
    Value arg = Value::of_i32(20);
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
  Module m;
  FunctionBuilder fb("main", Type::i32());
  Reg x = fb.reg("x", Type::i32());
  BlockId entry = fb.block("entry");
  fb.at(entry);
  fb.ret(x);
  m.functions.push_back(fb.finish());
  m = finish_verified(std::move(m), "t");
  m.functions[0].blocks[0].instrs[0].a = 7;  // out-of-range register
  auto r = image::load_verified(image::save(m));
  REQUIRE(!r.has_value());
  CHECK(contains(r.error(), "corrupt image: verifier:"));
}

// The loader rejects an instruction modifier that is not a spelling of its base
// opcode (before the verifier runs).
TEST(image_invalid_modifier) {
  Module m;
  FunctionBuilder fb("main", Type::i32());
  Reg x = fb.reg("x", Type::i32());
  BlockId entry = fb.block("entry");
  fb.at(entry);
  fb.const_i32(x, 1);
  fb.ret(x);
  m.functions.push_back(fb.finish());
  m = finish_verified(std::move(m), "t");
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
  CHECK(*r == make_heap_sink());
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
  Module m;
  FunctionBuilder fb("f", Type::ref_array(Type::i32(), ArrayKind::Immutable));
  Reg a = fb.param("a", Type::ref_array(Type::i32()));
  fb.param("r", Type::ref_array(Type::i32(), ArrayKind::ReadOnly).or_null());
  Reg s = fb.reg("s", Type::ref_array(Type::i32(), ArrayKind::Immutable));
  fb.reg("n", Type::ref_array(Type::ref_array(Type::i32(), ArrayKind::Immutable).or_null(), ArrayKind::ReadOnly).or_null());
  BlockId entry = fb.block("entry");
  fb.at(entry);
  fb.unary(Op::ArrayFreeze, s, a);
  fb.ret(s);
  m.functions.push_back(fb.finish());
  check_round_trip(finish_verified(std::move(m), "array_kinds"), "array_kinds");
}

TEST(image_roundtrip_trap) {
  Module m;
  FunctionBuilder fb("fail_check", Type::i32());
  Reg c = fb.param("c", Type::bool_());
  Reg x = fb.reg("x", Type::i32());
  BlockId entry = fb.block("entry");
  BlockId ok = fb.block("ok");
  BlockId bad = fb.block("bad");
  fb.at(entry);
  fb.br(c, ok, bad);
  fb.at(ok);
  fb.const_i32(x, 7);
  fb.ret(x);
  fb.at(bad);
  fb.trap("boom \"here\"\n\t\xe2\x9c\x93");
  m.functions.push_back(fb.finish());
  check_round_trip(finish_verified(std::move(m), "trap_roundtrip"), "trap_roundtrip");
}

TEST(image_64bit_const_pool_and_rejection) {
  Module m;
  FunctionBuilder fb("main", Type::i64());
  Reg x = fb.param("x", Type::i64());
  Reg u = fb.reg("u", Type::u64());
  Reg f = fb.reg("f", Type::f64());
  Reg b = fb.reg("b", Type::bool_());
  Reg r = fb.reg("r", Type::i64());
  BlockId entry = fb.block("entry");
  BlockId ok = fb.block("ok");
  BlockId bad = fb.block("bad");
  fb.at(entry);
  fb.const_i64(r, 5000000000000LL);
  fb.binary(Op::Add, r, r, x, TypeKind::I64);
  fb.binary_imm(Op::Sub, r, r, -9000000000000LL, TypeKind::I64);
  fb.unary(Op::I64ToU64, u, r);
  fb.binary_imm(Op::Add, u, u, static_cast<int64_t>(UINT64_MAX), TypeKind::U64);
  fb.const_f64(f, 3.25);
  fb.binary_imm_f64(Op::Mul, f, f, 2.5, TypeKind::F64);
  fb.binary_imm_f64(Op::Gt, b, f, 8.0, TypeKind::F64);
  fb.br(b, ok, bad);
  fb.at(ok);
  fb.unary(Op::U64ToI64, r, u);
  fb.ret(r);
  fb.at(bad);
  fb.const_i64(r, -1);
  fb.ret(r);
  m.functions.push_back(fb.finish());
  m = finish_verified(std::move(m), "consts64_img");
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
  Module m;
  FunctionBuilder fb("dispatch", Type::i32());
  Reg x = fb.param("x", Type::i32());
  Reg r = fb.reg("r", Type::i32());
  BlockId entry = fb.block("entry");
  BlockId lo = fb.block("lo");
  BlockId neg = fb.block("neg");
  BlockId zero = fb.block("zero");
  BlockId one = fb.block("one");
  BlockId hi = fb.block("hi");
  BlockId def = fb.block("def");
  BlockId last = fb.block("last");
  fb.at(entry);
  fb.switch_(x, def, {{INT32_MIN, lo}, {-1, neg}, {0, zero}, {1, one}, {INT32_MAX, hi}});
  auto ret_const = [&](BlockId blk, int32_t v) {
    fb.at(blk);
    fb.const_i32(r, v);
    fb.ret(r);
  };
  ret_const(lo, 10);
  ret_const(neg, 20);
  ret_const(zero, 30);
  ret_const(one, 40);
  ret_const(hi, 50);
  fb.at(def);
  fb.switch_(x, last, {});
  ret_const(last, 0);
  m.functions.push_back(fb.finish());
  m = finish_verified(std::move(m), "switch_mod");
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
