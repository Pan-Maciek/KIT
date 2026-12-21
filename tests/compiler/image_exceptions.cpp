// `throw` and exception handlers through the image: the Kit encoder writes a
// hand-built module, the C++ reader loads it and it runs, the Kit
// linker and writer keep the handler table, and `kit ir inspect` shows it.
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "compiler/image_support.h"
#include "compiler/support.h"
#include "image/image.h"

using namespace image_test;

namespace {

const char* kDriver = R"(import kit.collection.*; import kit.core.*;
private fun regsOf(names: Array<String>, types: Array<String>): ArrayList<IrReg> {
    val out = ArrayList<IrReg>()
    for (i in 0..<names.size) out.add(IrReg(names[i], IrTypes.parse(types[i])))
    return out
}

private fun declared(m: IrModule, name: String, ret: String): IrFunction {
    val f = IrFunction(name, IrTypes.parse(ret), BindingKind.None)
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
    boom.fields.add(IrField("code", IrTypes.parse("i32"), false))
    boom.ifaceImpls.add(IrIfaceImpl(IrQualName.simple("Exception")))
    m.classes.add(boom)

    val thrower = declared(m, "thrower", "void")
    thrower.params.addAll(regsOf(arrayOf("x"), arrayOf("i32")))
    thrower.locals.addAll(regsOf(arrayOf("e"), arrayOf("ref<Boom>")))
    val t = labelled(thrower, "entry")
    t.add(IrNewOp("e", IrQualName.simple("Boom")))
    t.add(IrFieldStore(irOpInfo("field.store.i32"), "e", IrMemberRef(IrQualName.simple("Boom"), "code"), "x"))
    t.add(IrThrow("e"))

    val main = declared(m, "main", "i32")
    main.locals.addAll(regsOf(arrayOf("x", "c", "ex"), arrayOf("i32", "i32", "ref<Boom>")))
    val entry = labelled(main, "entry")
    entry.add(IrConst("x", irOpInfo("const.i32"), IrIntImm(41)))
    entry.add(IrJmp("try"))
    val body = labelled(main, "try")
    val params = ArrayList<IrType>()
    params.add(IrTypes.parse("i32"))
    val args = ArrayList<String>()
    args.add("x")
    body.add(IrCall(null, irOpInfo("call"), IrDeclTarget(IrQualName.simple("thrower"), IrSignature(params)), args))
    body.add(IrRet("x"))
    val handler = labelled(main, "handler")
    handler.add(IrFieldOp("c", irOpInfo("field.load.i32"), "ex", IrMemberRef(IrQualName.simple("Boom"), "code")))
    handler.add(IrRet("c"))
    main.handlers.add(IrHandler("Boom", "try", "try", "handler", "ex"))
    m.entry = IrDeclTarget(IrQualName.simple("main"), IrSignature(ArrayList<IrType>()))
    return m
}

fun imageExceptionsHex() {
    println(imageHex(encodeImage(throwingModule())))
}

// The same module through the reader, the linker and the writer of a read image.
fun imageExceptionsLinkedHex() {
    val parts = ArrayList<ImgImage>()
    parts.add(try! readImage(encodeImagePart(throwingModule())))
    val index = try linkImages(parts) catch {
        else -> {
            println("ERROR: ${ex.message}")
            return
        }
    }
    println(imageHex(encodeImage(index.img)))
}

fun imageExceptionsDump() {
    val img = try readImage(encodeImage(throwingModule())) catch {
        else -> {
            println("ERROR: ${ex.message}")
            return
        }
    }
    for (e in verifyImage(img)) println("VERIFY: " + e)
    println(printImage(img, ImagePrintOptions(true, true, false, "")))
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

}  // namespace

TEST(image_exceptions_roundtrip_and_run) {
  std::vector<SourceFile> files = compiler_sources();
  files.push_back({"image_hex.kit", kHexDriver});
  files.push_back({"image_exceptions_test.kit", kDriver});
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
    const Function* main = loaded->find("main");
    REQUIRE(main && main->handlers.size() == 1);
    const auto& handler = main->handlers.front();
    CHECK_EQ(handler.catch_class, "Boom");
    CHECK_EQ(main->blocks.at(handler.start_block).label, "try");
    CHECK_EQ(handler.start_block + 1, handler.end_block);
    CHECK_EQ(main->blocks.at(handler.handler_block).label, "handler");
    CHECK_EQ(main->regs.at(handler.ex_reg).name, "ex");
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
}

TEST(image_bootstrap_uses_prototype_format) {
  if (gc_stress_env()) return;
  std::ifstream in(std::string(KIT_SOURCE_DIR) + "/bootstrap/kit.kimg", std::ios::binary);
  REQUIRE(in.good());
  const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  REQUIRE(bytes.size() >= image::kHeaderSize);
  CHECK_EQ(bytes[8], image::kFormatVersion);
  auto loaded = image::load(bytes);
  if (!loaded) std::println(stderr, "  {}", loaded.error());
  CHECK(loaded.has_value());
}
