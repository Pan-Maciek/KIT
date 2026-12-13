// The declaration sections of the Kit image encoder match the native writer
// (src/image/image.cpp `save`): Modules, Globals, Classes, Structs and the
// function headers (registers, type parameters, captures, native binding, meta).
//
// A driver compiled with the compiler's own sources builds one hand-made
// IrModule per section. For Modules/Globals its printed `.kir` text is parsed
// and saved natively, so the two sides read the same program; the Classes,
// Structs and Functions cases are built directly on both sides (the native
// `ClassInfo`/`StructInfo`/`Function` structs), because `parse_module` demands a
// complete program with matching implementations and bodies.
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "compiler/image_support.h"
#include "compiler/support.h"
#include "image/image.h"

using namespace image_test;

namespace {

const char* kDriver = R"(
// The image's hex, then the module's text (the native side parses it where the
// declarations are a consistent program).
fun imageSectionsPrint(m: IrModule) {
    println(imageHex(encodeImage(m)))
    println("---")
    println(m.printToString())
}

fun imageSectionsModulesModule(): IrModule {
    val m = IrModule()
    val deps = ArrayList<String>()
    deps.add("std")
    deps.add("util")
    m.modules.add(IrModuleDecl("a", "1.2.3", deps, false))
    m.modules.add(IrModuleDecl("b", "", ArrayList<String>(), true))
    m.globals.add(IrGlobal("g1", IrNamed("i32", false), null))
    m.globals.add(IrGlobal("g2", IrRefType(IrNamed("String", false), false),
        IrDeclTarget(IrQualName("init", ArrayList<IrType>()), IrSignature(ArrayList<IrType>()))))
    m.globals.add(IrGlobal("g3", IrByrefType(IrNamed("i32", false)), null))
    val g4 = IrGlobal("g4", IrNamed("bool", false), null)
    g4.meta = IrMeta("private", "", "", "p.k")
    m.globals.add(g4)
    val g5 = IrGlobal("g5", IrNamed("u8", false), null)
    g5.meta = IrMeta("internal", "cell", "o", "")
    m.globals.add(g5)
    m.entry = IrDeclTarget(IrQualName("main", ArrayList<IrType>()), IrSignature(ArrayList<IrType>()))
    m.functions.add(IrFunction("init", IrNamed("i32", false), true))
    m.functions.add(IrFunction("main", IrNamed("i32", false), true))
    return m
}

fun imageSectionsClassesModule(): IrModule {
    val m = IrModule()
    val parentArgs = ArrayList<IrType>()
    parentArgs.add(IrRefType(IrNamed("String", false), false))
    parentArgs.add(IrParamType("T", false))
    val base = IrClass("Base", false, true, IrQualName("Parent", parentArgs))
    base.typeParams.add(IrTypeParam("T", null, false))
    base.typeParams.add(IrTypeParam("U", IrRefType(IrNamed("String", false), false), false))
    base.meta = IrMeta("internal", "tuple", "owner", "file.k")
    val i1 = ArrayList<IrType>()
    i1.add(IrNamed("i32", false))
    base.superInterfaces.add(IrQualName("I1", i1))
    base.superInterfaces.add(IrQualName("I2", ArrayList<IrType>()))
    val fx = IrField("x", IrNamed("i32", false), true)
    fx.meta = IrMeta("private", "", "", "a.k")
    base.fields.add(fx)
    base.fields.add(IrField("y", IrRefType(IrArrayType("Array", IrParamType("T", false), false), false), false))
    val vd = IrVMethod("m", ArrayList<IrType>(), IrParamType("T", false),
        IrDeclTarget(IrQualName("impl", ArrayList<IrType>()), IrSignature(ArrayList<IrType>())))
    vd.meta = IrMeta("internal", "", "", "")
    base.vdecls.add(vd)
    val overrideParams = ArrayList<IrType>()
    overrideParams.add(IrRefType(IrNamed("Parent<#T>", false), false))
    base.overrides.add(IrOverride("Parent", "m", IrSignature(overrideParams),
        IrDeclTarget(IrQualName("impl2", ArrayList<IrType>()), IrSignature(ArrayList<IrType>()))))
    val ifaceArgs = ArrayList<IrType>()
    ifaceArgs.add(IrNamed("i32", false))
    ifaceArgs.add(IrRefType(IrNamed("String", false), false))
    val ii = IrIfaceImpl(IrQualName("I", ifaceArgs))
    ii.entries.add(IrIfaceEntry("n", IrSignature(ArrayList<IrType>()),
        IrDeclTarget(IrQualName("implN", ArrayList<IrType>()), IrSignature(ArrayList<IrType>()))))
    base.ifaceImpls.add(ii)
    val shapeArgs = ArrayList<IrType>()
    shapeArgs.add(IrNamed("i32", false))
    val shapeImpl = IrIfaceImpl(IrQualName("Shape", shapeArgs))
    val drawSig = ArrayList<IrType>()
    drawSig.add(IrParamType("T", false))
    shapeImpl.entries.add(IrIfaceEntry("draw", IrSignature(drawSig),
        IrDeclTarget(IrQualName("implDraw", ArrayList<IrType>()), IrSignature(ArrayList<IrType>()))))
    base.ifaceImpls.add(shapeImpl)
    m.classes.add(base)
    val iface = IrClass("Shape", true, false, null)
    iface.typeParams.add(IrTypeParam("T", null, false))
    iface.superInterfaces.add(IrQualName("J", ArrayList<IrType>()))
    val drawParams = ArrayList<IrType>()
    drawParams.add(IrParamType("T", false))
    iface.vdecls.add(IrVMethod("draw", drawParams, IrNamed("void", false), null))
    m.classes.add(iface)
    return m
}

fun imageSectionsStructsModule(): IrModule {
    val m = IrModule()
    val s = IrStruct("Point", 8, 4)
    s.equals = IrDeclTarget(IrQualName("eq", ArrayList<IrType>()), IrSignature(ArrayList<IrType>()))
    s.hash = IrDeclTarget(IrQualName("hash", ArrayList<IrType>()), IrSignature(ArrayList<IrType>()))
    s.fields.add(IrStructField("x", IrNamed("u8", false), 0))
    val y = IrStructField("y", IrNamed("i32", false), 4)
    y.meta = IrMeta("private", "", "", "p.k")
    s.fields.add(y)
    s.meta = IrMeta("internal", "structBox", "Point", "")
    m.structs.add(s)
    return m
}

fun imageSectionsFunctionsModule(): IrModule {
    val m = IrModule()
    val f = IrFunction("f", IrNamed("i32", false), false)
    f.typeParams.add(IrTypeParam("T", null, true))
    f.typeParams.add(IrTypeParam("U", IrRefType(IrNamed("String", false), false), false))
    f.captures.add(IrRefType(IrNamed("String", false), false))
    f.params.add(IrReg("this", IrRefType(IrNamed("Base<#T>", false), false)))
    f.params.add(IrReg("x", IrParamType("T", false)))
    f.locals.add(IrReg("y", IrNamed("i32", false)))
    f.native = "rtF"
    f.meta = IrMeta("private", "lambda", "Base", "l.k")
    m.functions.add(f)
    val g = IrFunction("g", IrNamed("void", false), true)
    g.params.add(IrReg("x", IrNamed("u8", false)))
    m.functions.add(g)
    return m
}

fun imageSectionsModulesCase() { imageSectionsPrint(imageSectionsModulesModule()) }
fun imageSectionsClassesCase() { imageSectionsPrint(imageSectionsClassesModule()) }
fun imageSectionsStructsCase() { imageSectionsPrint(imageSectionsStructsModule()) }
fun imageSectionsFunctionsCase() { imageSectionsPrint(imageSectionsFunctionsModule()) }
)";

struct Case {
  std::string hex;
  std::string kir;
};

// The compiler plus the driver, compiled once and shared by the tests.
const Module& driver_module() {
  static std::unique_ptr<Module> module = []() -> std::unique_ptr<Module> {
    std::vector<SourceFile> files = compiler_sources();
    files.push_back({"image_hex.k", kHexDriver});
    files.push_back({"image_sections_test.k", kDriver});
    auto r = compile_files(std::move(files));
    if (!r.ok()) {
      std::println(stderr, "  {}", r.error_text);
      return nullptr;
    }
    return std::make_unique<Module>(std::move(*r.module));
  }();
  REQUIRE(module != nullptr);
  return *module;
}

Case run_case(const char* entry) {
  Vm vm(driver_module());
  std::string out;
  vm.capture_output = &out;
  auto v = vm.call(entry, {});
  if (!v) std::println(stderr, "  runtime error: {}", v.error());
  REQUIRE(v.has_value());
  constexpr std::string_view kMarker = "\n---\n";
  const auto at = out.find(kMarker);
  REQUIRE(at != std::string::npos);
  return {out.substr(0, at), out.substr(at + kMarker.size())};
}

// The same declarations as imageSectionsModulesModule().
Module modules_module() {
  Module m;
  m.modules.push_back(ModuleDef{"a", "1.2.3", {"std", "util"}, false});
  m.modules.push_back(ModuleDef{"b", "", {}, true});
  auto global = [&](std::string name, Type type, std::string init, DeclMeta meta = {}) {
    GlobalInfo g;
    g.name = std::move(name);
    g.type = type;
    g.init = std::move(init);
    g.meta = std::move(meta);
    m.globals.push_back(std::move(g));
  };
  global("g1", Type::i32(), "");
  global("g2", Type::ref_string(), "init[]");
  global("g3", Type::byref(Type::i32()), "");
  global("g4", Type::bool_(), "", DeclMeta{Visibility::Private, GeneratedKind::Source, "", "p.k"});
  global("g5", Type::u8(), "", DeclMeta{Visibility::Internal, GeneratedKind::Cell, "o", ""});
  m.entry = "main[]";
  auto extern_fn = [&](std::string name) {
    Function f;
    f.name = std::move(name);
    f.ret = Type::i32();
    f.is_extern = true;
    m.functions.push_back(std::move(f));
  };
  extern_fn("init");
  extern_fn("main");
  return m;
}

std::array<Type, 1> one(Type t) { return {t}; }

// The same declarations as imageSectionsClassesModule().
Module classes_module() {
  Module m;
  ClassInfo base;
  base.name = "Base";
  base.parent = "Parent";
  base.parent_args = {Type::ref_string(), Type::param("T", 0)};
  base.is_abstract = true;
  base.type_params = {TypeParam{"T", Type::void_()}, TypeParam{"U", Type::ref_string()}};
  base.super_interfaces = {"I1", "I2"};
  base.super_interface_args = {{Type::i32()}, {}};
  base.meta = DeclMeta{Visibility::Internal, GeneratedKind::TupleShape, "owner", "file.k"};
  FieldInfo fx;
  fx.name = "x";
  fx.type = Type::i32();
  fx.readonly = true;
  fx.meta = DeclMeta{Visibility::Private, GeneratedKind::Source, "", "a.k"};
  base.fields.push_back(fx);
  FieldInfo fy;
  fy.name = "y";
  fy.type = Type::ref_array(Type::param("T", 0));
  base.fields.push_back(fy);
  VMethodInfo vd;
  vd.name = "m";
  vd.ret = Type::param("T", 0);
  vd.impl = "impl[]";
  vd.meta = DeclMeta{Visibility::Internal, GeneratedKind::Source, "", ""};
  base.vdecls.push_back(vd);
  OverrideInfo ov;
  ov.cls = "Parent";
  ov.name = "m";
  ov.sig = "[ref<Parent<#T>>]";
  ov.impl = "impl2[]";
  base.overrides.push_back(ov);
  IfaceImplInfo ii;
  ii.iface = "I";
  ii.iface_args = {Type::i32(), Type::ref_string()};
  ii.entries.push_back(IfaceEntryInfo{"n", "[]", "implN[]"});
  base.iface_impls.push_back(ii);
  IfaceImplInfo shape_impl;
  shape_impl.iface = "Shape";
  shape_impl.iface_args = {Type::i32()};
  shape_impl.entries.push_back(IfaceEntryInfo{"draw", "[#T]", "implDraw[]"});
  base.iface_impls.push_back(shape_impl);
  m.classes.push_back(base);

  ClassInfo iface;
  iface.name = "Shape";
  iface.is_interface = true;
  iface.type_params = {TypeParam{"T", Type::void_()}};
  iface.super_interfaces = {"J"};
  iface.super_interface_args = {{}};
  VMethodInfo draw;
  draw.name = "draw";
  draw.params = {Type::param("T", 0)};
  draw.ret = Type::void_();
  iface.vdecls.push_back(draw);
  m.classes.push_back(iface);
  m.canonicalize_decl_sigs();
  return m;
}

// The same declarations as imageSectionsStructsModule().
Module structs_module() {
  Module m;
  StructInfo s;
  s.name = "Point";
  s.size = 8;
  s.align = 4;
  s.equals_fn = "eq[]";
  s.hash_fn = "hash[]";
  StructField x;
  x.name = "x";
  x.type = Type::u8();
  s.fields.push_back(x);
  StructField y;
  y.name = "y";
  y.type = Type::i32();
  y.offset = 4;
  y.meta = DeclMeta{Visibility::Private, GeneratedKind::Source, "", "p.k"};
  s.fields.push_back(y);
  s.meta = DeclMeta{Visibility::Internal, GeneratedKind::StructBox, "Point", ""};
  m.structs.push_back(s);
  return m;
}

// The same declarations as imageSectionsFunctionsModule().
Module functions_module() {
  Module m;
  Function f;
  f.name = "f";
  f.ret = Type::i32();
  f.type_params = {TypeParam{"T", Type::void_()}, TypeParam{"U", Type::ref_string()}};
  f.num_this_tparams = 1;
  f.captures = {Type::ref_string()};
  f.regs = {{"this", Type::ref_class("Base", one(Type::param("T", 0)))},
            {"x", Type::param("T", 0)},
            {"y", Type::i32()}};
  f.num_params = 2;
  f.native_name = "rtF";
  f.meta = DeclMeta{Visibility::Private, GeneratedKind::Lambda, "Base", "l.k"};
  m.functions.push_back(f);

  Function g;
  g.name = "g";
  g.ret = Type::void_();
  g.is_extern = true;
  g.regs = {{"x", Type::u8()}};
  g.num_params = 1;
  m.functions.push_back(g);
  return m;
}

}  // namespace

TEST(image_modules_and_globals_sections_match_native) {
  Case c = run_case("imageSectionsModulesCase");
  check_same_bytes(c.hex, image::save(modules_module()), "modules and globals");
}

TEST(image_class_section_matches_native) {
  Case c = run_case("imageSectionsClassesCase");
  check_same_bytes(c.hex, image::save(classes_module()), "classes");
}

TEST(image_struct_section_matches_native) {
  Case c = run_case("imageSectionsStructsCase");
  check_same_bytes(c.hex, image::save(structs_module()), "structs");
}

TEST(image_function_headers_match_native) {
  Case c = run_case("imageSectionsFunctionsCase");
  check_same_bytes(c.hex, image::save(functions_module()), "function headers");
}
