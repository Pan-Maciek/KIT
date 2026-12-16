// `throw` and exception handlers through the image (format version 28+): the Kit encoder writes a
// hand-built module (no source syntax makes one yet), the C++ reader loads it and it runs, the Kit
// linker and writer keep the handler table, and `kit ir inspect` shows it.
#include <algorithm>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "compiler/image_support.h"
#include "compiler/support.h"
#include "image/image.h"
#include "ir/printer.h"

using namespace image_test;

namespace {

const char* kDriver = R"(import kit.collection.*; import kit.core.*;
private fun regsOf(names: Array<String>, types: Array<String>): ArrayList<IrReg> {
    val out = ArrayList<IrReg>()
    for (i in 0 until names.size) out.add(IrReg(names[i], parseIrType(types[i])))
    return out
}

private fun noArgs(): ArrayList<IrType> = ArrayList<IrType>()

private fun declared(m: IrModule, name: String, ret: String): IrFunction {
    val f = IrFunction(name, parseIrType(ret), false)
    m.functions.add(f)
    return f
}

private fun labelled(f: IrFunction, label: String): IrBlock {
    val b = IrBlock(label)
    f.blocks.add(b)
    return b
}

private fun throwingModule(): IrModule {
    val m = IrModule()
    m.classes.add(IrClass("Exception", true, false, null))
    val boom = IrClass("Boom", false, false, null)
    boom.fields.add(IrField("code", parseIrType("i32"), false))
    boom.ifaceImpls.add(IrIfaceImpl(IrQualName("Exception", noArgs())))
    m.classes.add(boom)

    val thrower = declared(m, "thrower", "void")
    thrower.params.addAll(regsOf(arrayOf("x"), arrayOf("i32")))
    thrower.locals.addAll(regsOf(arrayOf("e"), arrayOf("ref<Boom>")))
    val t = labelled(thrower, "entry")
    t.add(IrNewOp("e", IrQualName("Boom", noArgs())))
    t.add(IrFieldStore("field.store.i32", "e", IrMemberRef("Boom", "code"), "x"))
    t.add(IrThrow("e"))

    val main = declared(m, "main", "i32")
    main.locals.addAll(regsOf(arrayOf("x", "c", "ex"), arrayOf("i32", "i32", "ref<Boom>")))
    val entry = labelled(main, "entry")
    entry.add(IrConst("x", "const.i32", irInt(41)))
    entry.add(IrJmp("try"))
    val body = labelled(main, "try")
    val params = ArrayList<IrType>()
    params.add(parseIrType("i32"))
    val args = ArrayList<String>()
    args.add("x")
    body.add(IrCall(null, "call", IrDeclTarget(IrQualName("thrower", noArgs()), IrSignature(params)), args))
    body.add(IrRet("x"))
    val handler = labelled(main, "handler")
    handler.add(IrFieldOp("c", "field.load.i32", "ex", IrMemberRef("Boom", "code")))
    handler.add(IrRet("c"))
    main.handlers.add(IrHandler("Boom", "try", "try", "handler", "ex"))
    m.entry = IrDeclTarget(IrQualName("main", noArgs()), IrSignature(ArrayList<IrType>()))
    return m
}

fun imageExceptionsHex() {
    println(imageHex(encodeImage(throwingModule())))
}

// The same module through the reader, the linker and the writer of a read image.
fun imageExceptionsLinkedHex() {
    val parts = ArrayList<ImgImage>()
    parts.add(try! readImage(encodeImagePart(throwingModule())))
    val img = try linkImages(parts) catch {
        else -> {
            println("ERROR: ${ex.message}")
            return
        }
    }
    println(imageHex(encodeImage(img)))
}

fun imageExceptionsDump() {
    val img = try readImage(encodeImage(throwingModule())) catch {
        else -> {
            println("ERROR: ${ex.message}")
            return
        }
    }
    for (e in verifyImage(img)) println("VERIFY: " + e)
    println(printImage(img, defaultImagePrintOptions()))
}

// A module without handlers, for patching into an image of version 27.
fun imageExceptionsOldHex() {
    val m = IrModule()
    m.classes.add(IrClass("Exception", false, false, null))
    val f = declared(m, "main", "void")
    f.locals.addAll(regsOf(arrayOf("e"), arrayOf("ref<Exception>")))
    val b = labelled(f, "entry")
    b.add(IrNewOp("e", IrQualName("Exception", noArgs())))
    b.add(IrThrow("e"))
    println(imageHex(encodeImage(m)))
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

// The image as version 27 laid it out: without the (empty) handler table of its only function,
// which sits before the block count (1) and the block's label and instruction count (2).
void remove_empty_handler_table(std::vector<uint8_t>& bytes) {
  auto u32 = [&](std::size_t at) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | bytes[at + static_cast<std::size_t>(i)];
    return v;
  };
  for (uint32_t s = 0; s < u32(16); ++s) {
    const std::size_t entry = 32 + 24 * std::size_t{s};
    if (u32(entry) != 4) continue;  // the functions section
    const std::size_t offset = u32(entry + 8), size = u32(entry + 16);
    for (std::size_t at = offset; at + 16 <= offset + size; ++at) {
      if (u32(at) != 0 || u32(at + 4) != 1 || u32(at + 12) != 2) continue;
      const auto first = bytes.begin() + static_cast<std::ptrdiff_t>(at);
      const auto end = bytes.begin() + static_cast<std::ptrdiff_t>(offset + size);
      std::copy(first + 4, end, first);
      std::fill(end - 4, end, uint8_t{0});
      bytes[entry + 16] = static_cast<uint8_t>(size - 4);
      bytes[entry + 17] = static_cast<uint8_t>((size - 4) >> 8);
      return;
    }
  }
  REQUIRE(false);
}

}  // namespace

TEST(image_exceptions_roundtrip_and_run) {
  std::vector<SourceFile> files = compiler_sources();
  files.push_back({"image_hex.k", kHexDriver});
  files.push_back({"image_exceptions_test.k", kDriver});
  auto compiled = compile_files(std::move(files));
  if (!compiled.ok()) std::println(stderr, "  {}", compiled.error_text);
  REQUIRE(compiled.ok());
  HeapOptions heap;
  heap.initial_size = std::size_t{64} << 20;
  heap.stress_from_env = false;
  Vm compiler(*compiled.module, heap);

  for (std::string_view driver : {"imageExceptionsHex", "imageExceptionsLinkedHex"}) {
    auto loaded = image::load(decode_hex(run(compiler, driver)));
    if (!loaded) std::println(stderr, "  {}", loaded.error());
    REQUIRE(loaded.has_value());
    const std::string text = print_module(*loaded);
    CHECK(contains(text, "throw %e"));
    CHECK(contains(text, "  catch Boom [try, try] -> handler(%ex)\n"));
    Vm vm(*loaded);
    auto r = vm.call("main", {});
    if (!r) std::println(stderr, "  {}", r.error());
    REQUIRE(r.has_value());
    CHECK_EQ(r->as_i32(), 41);
  }

  const std::string dump = run(compiler, "imageExceptionsDump");
  // (The verifier accepts the module: nothing it reports is in the dump.)
  if (dump.find("VERIFY:") != std::string::npos) std::println(stderr, "{}", dump);
  CHECK(dump.find("VERIFY:") == std::string::npos);
  CHECK(contains(dump, "throw %e"));
  CHECK(contains(dump, "  catch Boom [try, try] -> handler(%ex)"));

  // Versions before 28 have no `throw`.
  std::vector<uint8_t> old = decode_hex(run(compiler, "imageExceptionsOldHex"));
  REQUIRE(image::load(old, {.verify_checksum = false}).has_value());
  remove_empty_handler_table(old);
  old[8] = 27;
  auto r = image::load(old, {.verify_checksum = false});
  REQUIRE(!r.has_value());
  CHECK(contains(r.error(), "invalid opcode"));
}

// The bootstrap seed, written in an older format version, still loads.
TEST(image_older_version_loads) {
  if (gc_stress_env()) return;
  std::ifstream in(std::string(KIT_SOURCE_DIR) + "/bootstrap/kit.kimg", std::ios::binary);
  REQUIRE(in.good());
  const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  auto loaded = image::load(bytes);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  CHECK(loaded.has_value());
}
