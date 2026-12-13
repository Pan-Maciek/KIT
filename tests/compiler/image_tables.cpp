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
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "compiler/image_support.h"
#include "compiler/support.h"
#include "image/image.h"
#include "ir/parser.h"

using namespace image_test;

namespace {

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
