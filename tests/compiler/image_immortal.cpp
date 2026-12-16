// Immortal classes and `const.obj` / `const.entries` through the image (format version 30): the Kit encoder writes a
// hand-built module (no source syntax makes one yet), the C++ reader loads it, the Kit linker remaps it across module
// parts, `kit ir inspect` shows it, and the VM refuses to run it.
#include <string>
#include <string_view>
#include <vector>

#include "compiler/image_support.h"
#include "compiler/support.h"
#include "image/image.h"
#include "ir/printer.h"
#include "ir/parser.h"

using namespace image_test;

namespace {

const char* kDriver = R"(import kit.collection.*; import kit.core.*;
private fun noArgs(): ArrayList<IrType> = ArrayList<IrType>()

private fun function(m: IrModule, name: String, ret: String): IrFunction {
    val f = IrFunction(name, parseIrType(ret), false)
    m.functions.add(f)
    return f
}

private fun block(f: IrFunction): IrBlock {
    val b = IrBlock("entry")
    f.blocks.add(b)
    return b
}

private fun immortalClass(m: IrModule, name: String, count: Int, init: String, param: String) {
    val c = IrClass(name, false, false, null)
    c.immortalCount = count
    if (!init.isEmpty()) {
        val params = ArrayList<IrType>()
        params.add(parseIrType(param))
        c.immortalInit = IrDeclTarget(IrQualName(init, noArgs()), IrSignature(params))
    }
    m.classes.add(c)
}

// The classes and their initializers.
private fun declarations(): IrModule {
    val m = IrModule()
    immortalClass(m, "Zero", 1, "", "")
    immortalClass(m, "Config", 1, "Config::__init", "ref<Config>")
    immortalClass(m, "Op", 3, "Op::__init", "ref<ImmutableArray<Op>>")
    val config = function(m, "Config::__init", "void")
    config.params.add(IrReg("this", parseIrType("ref<Config>")))
    block(config).add(IrRet(null))
    val op = function(m, "Op::__init", "void")
    op.params.add(IrReg("entries", parseIrType("ref<ImmutableArray<Op>>")))
    block(op).add(IrRet(null))
    return m
}

// `main` uses the classes of `declarations`, which are in another part when linked.
private fun addMain(m: IrModule) {
    val main = function(m, "main", "i32")
    main.locals.add(IrReg("z", parseIrType("ref<Zero>")))
    main.locals.add(IrReg("c", parseIrType("ref<Config>")))
    main.locals.add(IrReg("o", parseIrType("ref<Op>")))
    main.locals.add(IrReg("es", parseIrType("ref<ImmutableArray<Op>>")))
    main.locals.add(IrReg("r", parseIrType("i32")))
    val b = block(main)
    b.add(IrConstObj("z", IrQualName("Zero", noArgs()), 0))
    b.add(IrConstObj("c", IrQualName("Config", noArgs()), 0))
    b.add(IrConstObj("o", IrQualName("Op", noArgs()), 2))
    b.add(IrConstEntries("es", IrQualName("Op", noArgs())))
    b.add(IrUnary("r", "array.len", "es"))
    b.add(IrRet("r"))
    m.entry = IrDeclTarget(IrQualName("main", noArgs()), IrSignature(ArrayList<IrType>()))
}

private fun immortalModule(): IrModule {
    val m = declarations()
    addMain(m)
    return m
}

fun immortalHex() {
    println(imageHex(encodeImage(immortalModule())))
}

fun immortalLinkedHex() {
    val user = IrModule()
    addMain(user)
    val parts = ArrayList<ImgImage>()
    parts.add(try! readImage(encodeImagePart(user)))
    parts.add(try! readImage(encodeImagePart(declarations())))
    val img = try linkImages(parts) catch {
        else -> {
            println("ERROR: ${ex.message}")
            return
        }
    }
    println(imageHex(encodeImage(img)))
}

fun immortalDump() {
    val img = try! readImage(encodeImage(immortalModule()))
    for (e in verifyImage(img)) println("VERIFY: " + e)
    println(printImage(img, ImagePrintOptions(true, false, false, "")))
}

fun immortalKir() {
    println(immortalModule().printToString())
}

fun immortalUnknownInit() {
    val m = IrModule()
    immortalClass(m, "A", 1, "nope", "ref<A>")
    val parts = ArrayList<ImgImage>()
    parts.add(try! readImage(encodeImagePart(m)))
    try linkImages(parts) catch {
        else -> {
            println("ERROR: ${ex.message}")
            return
        }
    }
    println("linked")
}
)";

std::string run(Vm& vm, std::string_view function) {
  std::string out;
  vm.capture_output = &out;
  auto r = vm.call(function, {});
  if (!r) std::println(stderr, "  runtime error: {}", r.error());
  REQUIRE(r.has_value());
  vm.capture_output = nullptr;
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out;
}

std::vector<uint8_t> decode_hex(std::string_view hex) {
  auto digit = [](char c) { return static_cast<uint8_t>(c <= '9' ? c - '0' : c - 'a' + 10); };
  std::vector<uint8_t> out(hex.size() / 2);
  for (std::size_t i = 0; i < out.size(); ++i)
    out[i] = static_cast<uint8_t>((digit(hex[2 * i]) << 4) | digit(hex[2 * i + 1]));
  return out;
}

void check_loaded(const Module& m) {
  const ClassInfo* zero = m.find_class("Zero");
  const ClassInfo* config = m.find_class("Config");
  const ClassInfo* op = m.find_class("Op");
  REQUIRE(zero && config && op);
  CHECK_EQ(zero->immortal_count, 1u);
  CHECK(zero->immortal_init.empty());
  CHECK_EQ(zero->immortal_init_index, kUnresolved);
  CHECK_EQ(config->immortal_count, 1u);
  REQUIRE(config->immortal_init_index < m.functions.size());
  CHECK_EQ(m.functions[config->immortal_init_index].name, std::string("Config::__init"));
  CHECK_EQ(op->immortal_count, 3u);
  REQUIRE(op->immortal_init_index < m.functions.size());
  CHECK_EQ(m.functions[op->immortal_init_index].name, std::string("Op::__init"));
  const std::string text = print_module(m);
  CHECK(contains(text, "class Zero immortal 1\n"));
  CHECK(contains(text, "class Config immortal 1 init Config::__init"));
  CHECK(contains(text, "class Op immortal 3 init Op::__init"));
  CHECK(contains(text, "%o = const.obj Op, 2\n"));
  CHECK(contains(text, "%es = const.entries Op\n"));
}

}  // namespace

TEST(image_immortal_roundtrip_and_link) {
  std::vector<SourceFile> files = compiler_sources();
  files.push_back({"image_hex.k", kHexDriver});
  files.push_back({"image_immortal_test.k", kDriver});
  auto compiled = compile_files(std::move(files));
  if (!compiled.ok()) std::println(stderr, "  {}", compiled.error_text);
  REQUIRE(compiled.ok());
  HeapOptions heap;
  heap.initial_size = std::size_t{64} << 20;
  heap.stress_from_env = false;
  Vm compiler(*compiled.module, heap);

  for (std::string_view driver : {"immortalHex", "immortalLinkedHex"}) {
    const std::vector<uint8_t> bytes = decode_hex(run(compiler, driver));
    auto loaded = image::load(bytes);
    if (!loaded) std::println(stderr, "  {}", loaded.error());
    REQUIRE(loaded.has_value());
    check_loaded(*loaded);
    // Not run yet: the VM rejects the body with a message instead of crashing.
    Vm vm(*loaded);
    auto r = vm.call("main", {});
    REQUIRE(!r.has_value());
    CHECK(contains(r.error(), "'const.obj' is not supported by this runtime yet"));
    // Version 29 has neither the class flag nor the instructions.
    std::vector<uint8_t> old = bytes;
    old[8] = 29;
    auto rejected = image::load(old, {.verify_checksum = false});
    REQUIRE(!rejected.has_value());
    CHECK(contains(rejected.error(), "invalid class flags"));
  }

  const std::string dump = run(compiler, "immortalDump");
  if (dump.find("VERIFY:") != std::string::npos) std::println(stderr, "{}", dump);
  CHECK(dump.find("VERIFY:") == std::string::npos);
  CHECK(contains(dump, "class Op immortal 3 init Op::__init"));
  CHECK(contains(dump, "%o = const.obj Op, 2"));
  CHECK(contains(dump, "%es = const.entries Op"));

  // The Kit printer's text is what the .kir parser reads.
  const std::string kir = run(compiler, "immortalKir");
  auto parsed = parse_module(kir, "immortal.kir");
  if (!parsed) std::println(stderr, "{}\n{}", parsed.error(), kir);
  REQUIRE(parsed.has_value());
  check_loaded(*parsed);

  CHECK(contains(run(compiler, "immortalUnknownInit"), "class 'A': unknown initializer function 'nope"));
}
