// The Kit string and type pools (compiler/image/Tables.k), the header, section
// table and checksum (compiler/image/ImageWriter.k) produce the same bytes as
// the native writer (src/image/image.cpp):
//
//   - an empty module matches byte for byte (normal and part), so the header,
//     padding and checksum are exact;
//   - the pools of a module with globals of every type form match, in the
//     native interning order;
//   - a generic function's `#T` resolves to its index in the declaration's
//     type-parameter list, like the native parser's.
//
// The Kit side is a driver compiled with the compiler's own sources, so it
// reads the real IrModule, Tables and ImageWriter; the native side is
// image::save, the oracle.
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "compiler/support.h"
#include "image/image.h"
#include "ir/parser.h"

namespace {

std::string read_source(const std::string& rel) {
  std::ifstream in(std::string(KIT_SOURCE_DIR) + "/" + rel);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// The compiler and driver sources, as the build compiles them: the test driver
// needs the real IrModule, Tables and ImageWriter.
std::vector<SourceFile> compiler_sources() {
  std::vector<SourceFile> files;
  std::ifstream list(std::string(KIT_SOURCE_DIR) + "/compiler/sources.txt");
  std::string line;
  while (std::getline(list, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;
    files.push_back({line, read_source("compiler/" + line)});
  }
  for (const auto& entry : std::filesystem::directory_iterator(std::string(KIT_SOURCE_DIR) + "/driver/src")) {
    std::string name = entry.path().filename().string();
    files.push_back({"driver/src/" + name, read_source("driver/src/" + name)});
  }
  return files;
}

const char* kDriver = R"(
fun imageTablesHex(b: ImmutableArray<UByte>): String {
    val digits = "0123456789abcdef"
    val sb = StringBuilder()
    for (i in 0 until b.size) {
        val v = b[i].toInt()
        sb.append(digits.substring(v shr 4, (v shr 4) + 1))
        sb.append(digits.substring(v and 15, (v and 15) + 1))
    }
    return sb.toString()
}

// Globals of every type form, in the order the native module below has them.
fun imageTablesModule(): IrModule {
    val m = IrModule()
    val deps = ArrayList<String>()
    deps.add("std")
    m.modules.add(IrModuleDecl("app", "1.0.0", deps, false))
    m.globals.add(IrGlobal("g_i32", IrNamed("i32", false), null))
    m.globals.add(IrGlobal("g_string", IrRefType(IrNamed("String", true), false), null))
    m.globals.add(IrGlobal("g_array", IrRefType(IrArrayType("Array", IrNamed("u8", false), false), false), null))
    m.globals.add(IrGlobal("g_imarray",
        IrRefType(IrArrayType("ImmutableArray", IrNamed("u8", false), false), false), null))
    m.globals.add(IrGlobal("g_roarray",
        IrRefType(IrArrayType("ReadOnlyArray", IrNamed("u8", false), false), false), null))
    val fnParams = ArrayList<IrType>()
    fnParams.add(IrNamed("i32", false))
    m.globals.add(IrGlobal("g_fn", IrRefType(IrFuncType(fnParams, IrNamed("bool", false), false), false), null))
    m.globals.add(IrGlobal("g_box", IrRefType(IrNamed("Box<i32>", false), false), null))
    m.globals.add(IrGlobal("g_struct", IrStructType("Point"), null))
    m.globals.add(IrGlobal("g_byref", IrByrefType(IrNamed("i32", false)), null))
    m.globals.add(IrGlobal("g_param_array",
        IrRefType(IrArrayType("Array", IrParamType("0", false), false), false), null))
    m.globals.add(IrGlobal("g_ref", IrRefType(null, true), null))
    m.globals.add(IrGlobal("g_nested",
        IrRefType(IrArrayType("Array", IrArrayType("Array", IrNamed("i32", false), false), false), false), null))
    m.globals.add(IrGlobal("g_nullable_array",
        IrRefType(IrArrayType("Array", IrNamed("i32", false), true), false), null))
    m.globals.add(IrGlobal("g_any", IrRefType(IrNamed("Any", false), false), null))
    return m
}

// The type pool of `fun f<#U, #T>(%x: #T): i32`: `i32`, then `#T` (index 1).
// The strings come first in the native order, so `#T`'s name index matches:
// the globals section's entry name, the function's name, its type parameters.
fun imageTablesParamTypes(): ImmutableArray<UByte> {
    val tps = ArrayList<IrTypeParam>()
    tps.add(IrTypeParam("U", null, false))
    tps.add(IrTypeParam("T", null, false))
    val tables = Tables()
    tables.str("")
    tables.str("f")
    tables.str("U")
    tables.str("T")
    tables.type(IrNamed("i32", false), tps)
    tables.type(IrParamType("T", false), tps)
    return tables.typesSection()
}

fun imageTablesTest() {
    println(imageTablesHex(encodeImage(IrModule())))
    println(imageTablesHex(encodeImagePart(IrModule())))
    println(imageTablesHex(encodeImage(imageTablesModule())))
    println(imageTablesHex(imageTablesParamTypes()))
}
)";

const char* kParamFunction = R"(fun f<#U, #T>(%x: #T): i32
entry:
  ret %x
end
)";

// The same globals as imageTablesModule(), built with the native Type
// constructors (the parser would want declarations for Box and Point, whose
// sections the encoder writes in step 5).
Module typed_module() {
  Module m;
  ModuleDef def;
  def.name = "app";
  def.version = "1.0.0";
  def.dependencies = {"std"};
  m.modules.push_back(std::move(def));

  std::array<Type, 1> box_args{Type::i32()};
  std::array<Type, 1> fn_params{Type::i32()};
  auto global = [&](std::string name, Type type) {
    GlobalInfo g;
    g.name = std::move(name);
    g.type = type;
    m.globals.push_back(std::move(g));
  };
  global("g_i32", Type::i32());
  global("g_string", Type::ref_string().or_null());
  global("g_array", Type::ref_array(Type::u8()));
  global("g_imarray", Type::ref_array(Type::u8(), ArrayKind::Immutable));
  global("g_roarray", Type::ref_array(Type::u8(), ArrayKind::ReadOnly));
  global("g_fn", Type::ref_func(fn_params, Type::bool_()));
  global("g_box", Type::ref_class("Box", box_args));
  global("g_struct", Type::struct_("Point"));
  global("g_byref", Type::byref(Type::i32()));
  global("g_param_array", Type::ref_array(Type::param("0", 0)));
  global("g_ref", Type::ref());
  global("g_nested", Type::ref_array(Type::ref_array(Type::i32())));
  global("g_nullable_array", Type::ref_array(Type::i32()).or_null());
  global("g_any", Type::ref_class("Any"));
  return m;
}

uint32_t read_u32(const std::vector<uint8_t>& b, std::size_t at) {
  REQUIRE(at + 4 <= b.size());
  uint32_t v = 0;
  for (int i = 0; i < 4; ++i) v |= uint32_t{b[at + static_cast<std::size_t>(i)]} << (8 * i);
  return v;
}

uint64_t read_u64(const std::vector<uint8_t>& b, std::size_t at) {
  REQUIRE(at + 8 <= b.size());
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v |= uint64_t{b[at + static_cast<std::size_t>(i)]} << (8 * i);
  return v;
}

// One section of an image, located through its section table.
std::vector<uint8_t> section_bytes(const std::vector<uint8_t>& image, uint32_t kind) {
  const uint32_t count = read_u32(image, 16);
  for (uint32_t i = 0; i < count; ++i) {
    const std::size_t entry = 32 + static_cast<std::size_t>(i) * 24;
    if (read_u32(image, entry) != kind) continue;
    const auto offset = static_cast<std::size_t>(read_u64(image, entry + 8));
    const auto size = static_cast<std::size_t>(read_u64(image, entry + 16));
    REQUIRE(offset + size <= image.size());
    return std::vector<uint8_t>(image.begin() + static_cast<std::ptrdiff_t>(offset),
                                image.begin() + static_cast<std::ptrdiff_t>(offset + size));
  }
  CHECK(false);
  return {};
}

std::vector<uint8_t> from_hex(std::string_view hex) {
  auto digit = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
  };
  REQUIRE(hex.size() % 2 == 0);
  std::vector<uint8_t> out;
  out.reserve(hex.size() / 2);
  for (std::size_t i = 0; i < hex.size(); i += 2) {
    int hi = digit(hex[i]), lo = digit(hex[i + 1]);
    REQUIRE(hi >= 0 && lo >= 0);
    out.push_back(static_cast<uint8_t>(hi * 16 + lo));
  }
  return out;
}

// The section kind containing byte `at`, for a mismatch report.
std::string section_at(const std::vector<uint8_t>& image, std::size_t at) {
  static constexpr std::string_view kNames[] = {"", "Strings", "Types", "Classes", "Functions",
                                                "Globals", "Code", "Structs", "Modules", "Refs"};
  if (at < 32) return "header";
  const uint32_t count = read_u32(image, 16);
  for (uint32_t i = 0; i < count; ++i) {
    const std::size_t entry = 32 + static_cast<std::size_t>(i) * 24;
    const auto kind = read_u32(image, entry);
    const auto offset = static_cast<std::size_t>(read_u64(image, entry + 8));
    const auto size = static_cast<std::size_t>(read_u64(image, entry + 16));
    if (at >= offset && at < offset + size)
      return kind < std::size(kNames) ? std::string(kNames[kind]) : "kind " + std::to_string(kind);
  }
  return "section table";
}

void check_same_bytes(const std::string& kit_hex, const std::vector<uint8_t>& native, const char* what) {
  const std::vector<uint8_t> kit = from_hex(kit_hex);
  if (kit == native) return;
  std::size_t at = 0;
  while (at < kit.size() && at < native.size() && kit[at] == native[at]) ++at;
  std::println(stderr, "  {}: first difference at byte {} ({}): kit {}", what, at,
               at < native.size() ? section_at(native, at) : std::string("end"),
               at < kit.size() ? std::to_string(kit[at]) : std::string("end of image"));
  std::println(stderr, "  native {} bytes, kit {} bytes", native.size(), kit.size());
  CHECK(kit == native);
}

}  // namespace

TEST(image_tables_and_header_match_native_writer) {
  std::vector<SourceFile> files = compiler_sources();
  files.push_back({"image_tables_test.k", kDriver});
  auto r = compile_files(std::move(files));
  if (!r.ok()) std::println(stderr, "  {}", r.error_text);
  REQUIRE(r.ok());

  Vm vm(*r.module);
  std::string out;
  vm.capture_output = &out;
  auto v = vm.call("imageTablesTest", {});
  if (!v) std::println(stderr, "  runtime error: {}", v.error());
  REQUIRE(v.has_value());

  std::vector<std::string> lines;
  std::istringstream text(out);
  for (std::string line; std::getline(text, line);) lines.push_back(line);
  REQUIRE(lines.size() == 4);

  check_same_bytes(lines[0], image::save(Module{}), "empty module");
  check_same_bytes(lines[1], image::save(Module{}, image::SaveOptions{.part = true}), "empty module part");
  check_same_bytes(lines[2], image::save(typed_module()), "globals and type forms");

  auto parsed = parse_module(kParamFunction, "param.kir");
  if (!parsed) std::println(stderr, "  {}", parsed.error());
  REQUIRE(parsed.has_value());
  check_same_bytes(lines[3], section_bytes(image::save(*parsed), 2), "type parameter types");
}
